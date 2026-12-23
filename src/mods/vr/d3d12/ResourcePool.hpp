// ResourcePool.hpp -- [SCOPE POOL fix169 22.12.2026] video memory kept for what the engine makes again and again.
//
// Log of fix168: each time a rifle scope is switched on the engine makes some 79 images and buffers for the scope camera's
// layer, all in one frame, with CreateCommittedResource: 38 ms, half a millisecond each whatever their size, for the driver gets
// new video memory for every one of them (and gives it back when the scope is let down). Here the engine still makes and
// releases its own resources, by the same call and with the same description; only the memory stays: a heap for each of them,
// made ahead by a thread of its own, and the resource placed in it (CreatePlacedResource: no memory to get, some
// microseconds).
//   * what is needed is learned: the resources made in the frame a scope was switched on. It is written to a file, so that the
//     next session has the memory ready before the first look through a scope.
//   * a heap serves one description only, so what lies in it from the last time has the same layout. Render targets and depth
//     images are set up again before the engine uses them (DiscardResource and a clear, as D3D12 asks for of a placed resource):
//     one small command list for all of them, sent at the end of the engine's BeginRendering, where it makes them.
//   * a heap is free again when the resource in it is destroyed (an object of ours hangs on the resource and goes with it): the
//     engine destroys nothing the graphics card still works with.
//   * no free heap, another description, anything that fails: the original call, as without this.
// tests/supertaa/gpu/resource_pool_test.cpp.
#pragma once

#include <d3d12.h>
#include <wrl/client.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <future>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

#include <utility/PointerHook.hpp>

namespace d3d12 {
class ResourcePool {
public:
    static constexpr size_t MAX_KEYS = 192;
    static constexpr uint64_t MAX_BYTES = 1024ull * 1024ull * 1024ull;

    static ResourcePool& get() {
        static ResourcePool* p = new ResourcePool{}; // (never freed: the hook may be called to the very end)
        return *p;
    }

    // once: the device's CreateCommittedResource, and what the last session learned
    void start(ID3D12Device* device, ID3D12CommandQueue* queue, const std::filesystem::path& file) {
        if (m_started || device == nullptr || queue == nullptr) {
            return;
        }

        m_started = true;
        m_device = device;
        m_queue = queue;

        D3D12_DESCRIPTOR_HEAP_DESC h{};
        h.NumDescriptors = 1; // (read when the clear is recorded: one is enough)
        h.Type = D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
        const bool a = SUCCEEDED(device->CreateDescriptorHeap(&h, IID_PPV_ARGS(&m_rtv)));
        h.Type = D3D12_DESCRIPTOR_HEAP_TYPE_DSV;
        const bool b = SUCCEEDED(device->CreateDescriptorHeap(&h, IID_PPV_ARGS(&m_dsv)));

        if (!a || !b || FAILED(device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&m_fence))) || next_slot() == nullptr) {
            return; // (nothing is hooked: all as without this)
        }

        m_file = file;
        load();
        // ID3D12Device: ... CreateCommittedResource 27
        auto** vtable = *(void***)device;
        m_original.store(vtable[27], std::memory_order_release);

        try {
            m_hook = std::make_unique<PointerHook>(&vtable[27], (void*)&hooked);
        } catch (...) {
            m_hook.reset();
        }

        build();
    }

    // (for the log) resources known from the last session's file
    size_t known_at_start() const { return m_known; }

    void enable(bool on) { m_on.store(on, std::memory_order_relaxed); }

    // this frame's new resources are wanted again (a scope was switched on in it)
    void learn_this_frame() { m_learn.store(true, std::memory_order_relaxed); }

    // the engine's BeginRendering: what is made in it is set up at its end, all at once (anywhere else: at once)
    void begin() { m_together.store(true, std::memory_order_release); }

    void end() {
        m_together.store(false, std::memory_order_release);
        flush();
    }

    struct Stats {
        uint32_t served{0};
        uint32_t made{0};  // of the kinds kept here, by the original call
        uint32_t other{0}; // of kinds that are not
        uint32_t heaps{0};
        uint32_t ready{0};
        uint64_t bytes{0};
    };

    // once a frame, always by the same thread
    Stats frame() {
        Stats s{};
        std::vector<Key> made{};
        let_go();
        {
            std::scoped_lock _{m_mtx};
            made.swap(m_made);
            s.served = m_served;
            m_served = 0;

            for (const auto& e : m_entries) {
                ++s.heaps;
                s.ready += e->ready.load(std::memory_order_acquire) ? 1u : 0u;
                s.bytes += e->bytes;
            }
        }

        s.made = (uint32_t)made.size();
        s.other = m_other.exchange(0, std::memory_order_relaxed);
        m_recent[2] = std::move(m_recent[1]);
        m_recent[1] = std::move(m_recent[0]);
        m_recent[0] = std::move(made);

        if (m_learn.exchange(false, std::memory_order_relaxed) && m_on.load(std::memory_order_relaxed)) {
            // (the engine's threads are up to a frame apart: the frame in which the most was made)
            learn(*std::max_element(std::begin(m_recent), std::end(m_recent), [](const auto& a, const auto& b) { return a.size() < b.size(); }));

            for (auto& m : m_recent) {
                m.clear();
            }
        }

        return s;
    }

    // (tests) waits for the thread that makes the heaps
    void finish() {
        if (m_worker.valid()) {
            m_worker.get();
        }
    }

private:
    // everything two calls have to have in common (no padding left undefined: compared as bytes, and written to the file)
    struct Key {
        uint32_t heap, dimension, width_lo, width_hi, height, depth, mips, format, samples, quality, layout, flags, state, has_clear, clear_format;
        float clear[4];

        bool operator==(const Key& o) const { return std::memcmp(this, &o, sizeof(Key)) == 0; }
    };

    struct Entry {
        Key key{};
        Microsoft::WRL::ComPtr<ID3D12Heap> heap{};
        std::atomic<bool> ready{false};
        std::atomic<bool> busy{false};
        std::atomic<bool> dead{false};
        uint64_t bytes{0};
        uint32_t used{0}; // the last time it was of use (m_generation)
    };

    // hangs on a placed resource: goes with it
    class Watcher final : public IUnknown {
    public:
        explicit Watcher(std::shared_ptr<Entry> e) : m_entry{std::move(e)} {}

        HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid, void** out) override {
            if (out == nullptr) {
                return E_POINTER;
            }

            if (iid == __uuidof(IUnknown)) {
                *out = this;
                AddRef();
                return S_OK;
            }

            *out = nullptr;
            return E_NOINTERFACE;
        }

        ULONG STDMETHODCALLTYPE AddRef() override { return ++m_refs; }

        ULONG STDMETHODCALLTYPE Release() override {
            const ULONG n = --m_refs;

            if (n == 0) {
                m_entry->busy.store(false, std::memory_order_release);
                delete this;
            }

            return n;
        }

    private:
        std::shared_ptr<Entry> m_entry;
        std::atomic<ULONG> m_refs{1};
    };

    using CreateFn = HRESULT(STDMETHODCALLTYPE*)(ID3D12Device*, const D3D12_HEAP_PROPERTIES*, D3D12_HEAP_FLAGS, const D3D12_RESOURCE_DESC*, D3D12_RESOURCE_STATES,
        const D3D12_CLEAR_VALUE*, REFIID, void**);

    static HRESULT STDMETHODCALLTYPE hooked(ID3D12Device* device, const D3D12_HEAP_PROPERTIES* hp, D3D12_HEAP_FLAGS hf, const D3D12_RESOURCE_DESC* desc,
        D3D12_RESOURCE_STATES state, const D3D12_CLEAR_VALUE* clear, REFIID iid, void** out) {
        auto& p = get();
        const auto original = (CreateFn)p.m_original.load(std::memory_order_acquire);
        // (nothing special: the graphics card's own memory, or a buffer to write to it or to read from it)
        if (!p.m_on.load(std::memory_order_relaxed) || hp == nullptr || desc == nullptr || out == nullptr) {
            return original(device, hp, hf, desc, state, clear, iid, out);
        }

        if ((hp->Type != D3D12_HEAP_TYPE_DEFAULT && !(desc->Dimension == D3D12_RESOURCE_DIMENSION_BUFFER && (hp->Type == D3D12_HEAP_TYPE_UPLOAD || hp->Type == D3D12_HEAP_TYPE_READBACK))) ||
            hp->CreationNodeMask > 1 || hp->VisibleNodeMask > 1 || ((uint32_t)hf & ~0x1000u) != 0 ||
            ((uint32_t)desc->Flags & ((uint32_t)D3D12_RESOURCE_FLAG_ALLOW_CROSS_ADAPTER | (uint32_t)D3D12_RESOURCE_FLAG_ALLOW_SIMULTANEOUS_ACCESS)) != 0) {
            p.m_other.fetch_add(1, std::memory_order_relaxed);
            return original(device, hp, hf, desc, state, clear, iid, out);
        }

        // (the game's device: by another of its interfaces, perhaps)
        if (device != p.m_device && device != p.m_device_too.load(std::memory_order_relaxed)) {
            Microsoft::WRL::ComPtr<IUnknown> a{};
            Microsoft::WRL::ComPtr<IUnknown> b{};

            if (FAILED(device->QueryInterface(IID_PPV_ARGS(&a))) || FAILED(p.m_device->QueryInterface(IID_PPV_ARGS(&b))) || a != b) {
                return original(device, hp, hf, desc, state, clear, iid, out);
            }

            p.m_device_too.store(device, std::memory_order_relaxed);
        }

        const Key key = key_of(*desc, hp->Type, state, clear);
        std::shared_ptr<Entry> entry{};
        {
            std::scoped_lock _{p.m_mtx};

            for (const auto& e : p.m_entries) {
                if (e->ready.load(std::memory_order_acquire) && !e->busy.load(std::memory_order_acquire) && !e->dead.load(std::memory_order_relaxed) && e->key == key) {
                    e->busy.store(true, std::memory_order_relaxed);
                    e->used = p.m_generation;
                    entry = e;
                    break;
                }
            }
        }

        if (entry != nullptr) {
            void* made = nullptr;

            if (SUCCEEDED(device->CreatePlacedResource(entry->heap.Get(), 0, desc, state, clear, iid, &made)) && made != nullptr) {
                Microsoft::WRL::ComPtr<ID3D12Object> object{};
                auto* watcher = new Watcher{entry}; // (from here on its end sets the entry free)
                const bool hangs = SUCCEEDED(((IUnknown*)made)->QueryInterface(IID_PPV_ARGS(&object))) && SUCCEEDED(object->SetPrivateDataInterface(WATCHER_ID, watcher));
                watcher->Release(); // (the resource holds it now, or nobody does)

                if (hangs) {
                    constexpr uint32_t DRAWN = (uint32_t)D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET | (uint32_t)D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL;
                    Microsoft::WRL::ComPtr<ID3D12Resource> resource{};
                    {
                        std::scoped_lock _{p.m_mtx};
                        ++p.m_served;

                        if (((uint32_t)desc->Flags & DRAWN) != 0 && SUCCEEDED(object.As(&resource))) {
                            p.m_fresh.push_back({resource, key});
                        }
                    }

                    if (resource != nullptr && !p.m_together.load(std::memory_order_acquire)) {
                        p.flush();
                    }

                    *out = made;
                    return S_OK;
                }

                object.Reset();
                ((IUnknown*)made)->Release();
            } else {
                entry->dead.store(true, std::memory_order_relaxed); // (never tried again)
                entry->busy.store(false, std::memory_order_release);
            }
        }

        const HRESULT hr = original(device, hp, hf, desc, state, clear, iid, out);

        if (SUCCEEDED(hr)) {
            std::scoped_lock _{p.m_mtx};

            if (p.m_made.size() < MAX_KEYS * 2) {
                p.m_made.push_back(key);
            }
        }

        return hr;
    }

    static Key key_of(const D3D12_RESOURCE_DESC& d, D3D12_HEAP_TYPE heap, D3D12_RESOURCE_STATES state, const D3D12_CLEAR_VALUE* clear) {
        Key k{};
        k.heap = (uint32_t)heap;
        k.dimension = (uint32_t)d.Dimension;
        k.width_lo = (uint32_t)d.Width;
        k.width_hi = (uint32_t)(d.Width >> 32);
        k.height = d.Height;
        k.depth = d.DepthOrArraySize;
        k.mips = d.MipLevels;
        k.format = (uint32_t)d.Format;
        k.samples = d.SampleDesc.Count;
        k.quality = d.SampleDesc.Quality;
        k.layout = (uint32_t)d.Layout;
        k.flags = (uint32_t)d.Flags;
        k.state = (uint32_t)state;

        if (clear != nullptr) {
            k.has_clear = 1;
            k.clear_format = (uint32_t)clear->Format;

            if (((uint32_t)d.Flags & D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL) != 0) {
                k.clear[0] = clear->DepthStencil.Depth;
                k.clear[1] = (float)clear->DepthStencil.Stencil;
            } else {
                std::memcpy(k.clear, clear->Color, sizeof(k.clear));
            }
        }

        return k;
    }

    static D3D12_RESOURCE_DESC desc_of(const Key& k) {
        D3D12_RESOURCE_DESC d{};
        d.Dimension = (D3D12_RESOURCE_DIMENSION)k.dimension;
        d.Width = (uint64_t)k.width_lo | ((uint64_t)k.width_hi << 32);
        d.Height = k.height;
        d.DepthOrArraySize = (UINT16)k.depth;
        d.MipLevels = (UINT16)k.mips;
        d.Format = (DXGI_FORMAT)k.format;
        d.SampleDesc.Count = k.samples;
        d.SampleDesc.Quality = k.quality;
        d.Layout = (D3D12_TEXTURE_LAYOUT)k.layout;
        d.Flags = (D3D12_RESOURCE_FLAGS)k.flags;
        return d;
    }

    struct Fresh {
        Microsoft::WRL::ComPtr<ID3D12Resource> resource{};
        Key key{};
    };

    struct Slot {
        Microsoft::WRL::ComPtr<ID3D12CommandAllocator> allocator{};
        Microsoft::WRL::ComPtr<ID3D12GraphicsCommandList> list{};
        std::vector<Fresh> resources{}; // (held until the graphics card is through with the list)
        uint64_t value{0};
    };

    // a command list that is not in use, open (null: it cannot be made)
    Slot* next_slot() {
        const uint64_t done = m_fence->GetCompletedValue();

        for (auto& s : m_slots) {
            if (s->value <= done) {
                s->resources.clear();

                if (s->value == 0) {
                    return s.get();
                }

                if (SUCCEEDED(s->allocator->Reset()) && SUCCEEDED(s->list->Reset(s->allocator.Get(), nullptr))) {
                    s->value = 0;
                    return s.get();
                }
            }
        }

        auto s = std::make_unique<Slot>();

        if (FAILED(m_device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&s->allocator))) ||
            FAILED(m_device->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, s->allocator.Get(), nullptr, IID_PPV_ARGS(&s->list)))) {
            return nullptr;
        }

        m_slots.push_back(std::move(s));
        return m_slots.back().get();
    }

    // the images given out since the last time: discarded, and cleared to their own clear value, before the engine's first use
    void flush() {
        std::scoped_lock lock{m_flush_mtx};
        std::vector<Fresh> fresh{};
        {
            std::scoped_lock _{m_mtx};
            fresh.swap(m_fresh);
        }

        if (fresh.empty()) {
            return;
        }

        auto* slot = next_slot();

        if (slot == nullptr) {
            return;
        }

        auto* list = slot->list.Get();
        std::vector<D3D12_RESOURCE_BARRIER> to{};
        std::vector<D3D12_RESOURCE_BARRIER> back{};

        for (const auto& f : fresh) {
            const auto want = is_depth(f.key) ? D3D12_RESOURCE_STATE_DEPTH_WRITE : D3D12_RESOURCE_STATE_RENDER_TARGET;

            if ((uint32_t)want != f.key.state) {
                D3D12_RESOURCE_BARRIER b{};
                b.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
                b.Transition.pResource = f.resource.Get();
                b.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
                b.Transition.StateBefore = (D3D12_RESOURCE_STATES)f.key.state;
                b.Transition.StateAfter = want;
                to.push_back(b);
                std::swap(b.Transition.StateBefore, b.Transition.StateAfter);
                back.push_back(b);
            }
        }

        if (!to.empty()) {
            list->ResourceBarrier((UINT)to.size(), to.data());
        }

        for (const auto& f : fresh) {
            list->DiscardResource(f.resource.Get(), nullptr);
            clear(list, f);
        }

        if (!back.empty()) {
            list->ResourceBarrier((UINT)back.size(), back.data());
        }

        slot->resources = std::move(fresh);
        slot->value = ++m_value;

        if (FAILED(list->Close())) {
            slot->value = UINT64_MAX; // (never used again)
            return;
        }

        ID3D12CommandList* lists[]{list};
        m_queue->ExecuteCommandLists(1, lists);
        m_queue->Signal(m_fence.Get(), m_value);
    }

    // (frees what the last list held, once a frame)
    void let_go() {
        std::unique_lock lock{m_flush_mtx, std::try_to_lock};

        if (!lock.owns_lock() || m_fence == nullptr) {
            return;
        }

        const uint64_t done = m_fence->GetCompletedValue();

        for (auto& s : m_slots) {
            if (s->value != 0 && s->value <= done && !s->resources.empty()) {
                s->resources.clear();
            }
        }
    }

    static bool is_depth(const Key& k) { return (k.flags & (uint32_t)D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL) != 0; }

    void clear(ID3D12GraphicsCommandList* list, const Fresh& f) {
        const auto& k = f.key;

        if (k.has_clear == 0 || k.clear_format == 0 || k.dimension != D3D12_RESOURCE_DIMENSION_TEXTURE2D || k.samples != 1) {
            return; // (the discard is enough for D3D12)
        }

        for (uint32_t mip = 0; mip < (std::max)(k.mips, 1u); ++mip) {
            if (is_depth(k)) {
                D3D12_DEPTH_STENCIL_VIEW_DESC v{};
                v.Format = (DXGI_FORMAT)k.clear_format;
                v.ViewDimension = D3D12_DSV_DIMENSION_TEXTURE2DARRAY;
                v.Texture2DArray.MipSlice = mip;
                v.Texture2DArray.ArraySize = k.depth;
                const auto at = m_dsv->GetCPUDescriptorHandleForHeapStart();
                m_device->CreateDepthStencilView(f.resource.Get(), &v, at);
                const bool stencil = v.Format == DXGI_FORMAT_D24_UNORM_S8_UINT || v.Format == DXGI_FORMAT_D32_FLOAT_S8X24_UINT;
                list->ClearDepthStencilView(at, stencil ? D3D12_CLEAR_FLAG_DEPTH | D3D12_CLEAR_FLAG_STENCIL : D3D12_CLEAR_FLAG_DEPTH, k.clear[0], (UINT8)k.clear[1], 0, nullptr);
            } else {
                D3D12_RENDER_TARGET_VIEW_DESC v{};
                v.Format = (DXGI_FORMAT)k.clear_format;
                v.ViewDimension = D3D12_RTV_DIMENSION_TEXTURE2DARRAY;
                v.Texture2DArray.MipSlice = mip;
                v.Texture2DArray.ArraySize = k.depth;
                const auto at = m_rtv->GetCPUDescriptorHandleForHeapStart();
                m_device->CreateRenderTargetView(f.resource.Get(), &v, at);
                list->ClearRenderTargetView(at, k.clear, 0, nullptr);
            }
        }
    }

    // what had to be made by the original call although a scope was switched on: a heap for each from now on
    void learn(const std::vector<Key>& made) {
        {
            std::scoped_lock _{m_mtx};
            ++m_generation;

            if (made.empty()) {
                return;
            }

            // (what was of no use the last few times makes room: another resolution, another optic)
            std::erase_if(m_entries, [&](const auto& e) {
                return !e->busy.load(std::memory_order_acquire) && (e->dead.load(std::memory_order_relaxed) || (e->ready.load(std::memory_order_acquire) && e->used + 4 < m_generation));
            });

            for (const auto& k : made) {
                if (m_entries.size() >= MAX_KEYS) {
                    break;
                }

                auto e = std::make_shared<Entry>();
                e->key = k;
                e->used = m_generation;
                m_entries.push_back(std::move(e));
            }
        }

        save();
        build();
    }

    // the heaps, one after the other, by a thread of its own
    void build() {
        if (m_worker.valid()) {
            if (m_worker.wait_for(std::chrono::seconds(0)) != std::future_status::ready) {
                m_again.store(true);
                return;
            }

            m_worker.get();
        }

        m_worker = std::async(std::launch::async, [this]() {
            do {
                m_again.store(false);
                std::vector<std::shared_ptr<Entry>> todo{};
                uint64_t bytes = 0;
                {
                    std::scoped_lock _{m_mtx};

                    for (const auto& e : m_entries) {
                        bytes += e->bytes;

                        if (!e->ready.load(std::memory_order_acquire) && !e->dead.load(std::memory_order_relaxed)) {
                            todo.push_back(e);
                        }
                    }
                }

                for (const auto& e : todo) {
                    const auto desc = desc_of(e->key);
                    const auto info = m_device->GetResourceAllocationInfo(0, 1, &desc);

                    if (info.SizeInBytes == 0 || info.SizeInBytes == UINT64_MAX || bytes + info.SizeInBytes > MAX_BYTES) {
                        e->dead.store(true, std::memory_order_relaxed);
                        continue;
                    }

                    D3D12_HEAP_DESC h{};
                    h.SizeInBytes = info.SizeInBytes;
                    h.Alignment = info.Alignment;
                    h.Properties.Type = (D3D12_HEAP_TYPE)e->key.heap;
                    // (one kind of resource per heap: right for every graphics card)
                    h.Flags = desc.Dimension == D3D12_RESOURCE_DIMENSION_BUFFER ? D3D12_HEAP_FLAG_ALLOW_ONLY_BUFFERS
                              : ((uint32_t)desc.Flags & (D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET | D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL)) != 0
                                  ? D3D12_HEAP_FLAG_ALLOW_ONLY_RT_DS_TEXTURES
                                  : D3D12_HEAP_FLAG_ALLOW_ONLY_NON_RT_DS_TEXTURES;

                    if (FAILED(m_device->CreateHeap(&h, IID_PPV_ARGS(&e->heap)))) {
                        e->dead.store(true, std::memory_order_relaxed);
                        continue;
                    }

                    bytes += info.SizeInBytes;
                    {
                        std::scoped_lock _{m_mtx};
                        e->bytes = info.SizeInBytes;
                    }
                    e->ready.store(true, std::memory_order_release);
                    std::this_thread::sleep_for(std::chrono::milliseconds(1)); // (the driver is not held up)
                }
            } while (m_again.load());
        });
    }

    static constexpr uint32_t MAGIC = 0x31505152; // "RQP1"

    void load() {
        std::ifstream f{m_file, std::ios::binary};
        uint32_t head[3]{};

        if (!f || !f.read((char*)head, sizeof(head)) || head[0] != MAGIC || head[1] != sizeof(Key) || head[2] > MAX_KEYS) {
            return;
        }

        std::vector<Key> keys(head[2]);

        if (head[2] == 0 || !f.read((char*)keys.data(), (std::streamsize)(keys.size() * sizeof(Key)))) {
            return;
        }

        std::scoped_lock _{m_mtx};

        for (const auto& k : keys) {
            // (a damaged file: nothing that is no resource at all)
            const bool sane = (k.heap == D3D12_HEAP_TYPE_DEFAULT || (k.dimension == D3D12_RESOURCE_DIMENSION_BUFFER && (k.heap == D3D12_HEAP_TYPE_UPLOAD || k.heap == D3D12_HEAP_TYPE_READBACK))) &&
                              k.dimension >= D3D12_RESOURCE_DIMENSION_BUFFER && k.dimension <= D3D12_RESOURCE_DIMENSION_TEXTURE3D && (k.width_lo | k.width_hi) != 0 && k.height != 0 &&
                              k.depth != 0 && k.depth <= 16384 && k.mips <= 15 && k.samples >= 1 && k.samples <= 8 &&
                              (k.dimension == D3D12_RESOURCE_DIMENSION_BUFFER || (k.width_hi == 0 && k.width_lo <= 16384 && k.height <= 16384));

            if (sane) {
                auto e = std::make_shared<Entry>();
                e->key = k;
                m_entries.push_back(std::move(e));
                ++m_known;
            }
        }
    }

    void save() {
        std::vector<Key> keys{};
        {
            std::scoped_lock _{m_mtx};

            for (const auto& e : m_entries) {
                if (!e->dead.load(std::memory_order_relaxed)) {
                    keys.push_back(e->key);
                }
            }
        }

        std::ofstream f{m_file, std::ios::binary | std::ios::trunc};
        const uint32_t head[3]{MAGIC, (uint32_t)sizeof(Key), (uint32_t)keys.size()};
        f.write((const char*)head, sizeof(head));
        f.write((const char*)keys.data(), (std::streamsize)(keys.size() * sizeof(Key)));
    }

    // {6B0C5C1E-6C0B-4B57-9D0C-51E3B7A2F169}
    static constexpr GUID WATCHER_ID{0x6b0c5c1e, 0x6c0b, 0x4b57, {0x9d, 0x0c, 0x51, 0xe3, 0xb7, 0xa2, 0xf1, 0x69}};

    bool m_started{false};
    size_t m_known{0};
    ID3D12Device* m_device{nullptr};
    std::atomic<ID3D12Device*> m_device_too{nullptr};
    ID3D12CommandQueue* m_queue{nullptr};
    std::filesystem::path m_file{};
    std::atomic<void*> m_original{nullptr};
    std::unique_ptr<PointerHook> m_hook{};
    std::atomic<bool> m_on{true};
    std::atomic<bool> m_learn{false};
    std::atomic<bool> m_again{false};
    std::atomic<uint32_t> m_other{0};
    std::mutex m_mtx{};
    std::vector<std::shared_ptr<Entry>> m_entries{};
    std::vector<Key> m_made{};
    std::vector<Key> m_recent[3]{}; // (frame() only)
    std::vector<Fresh> m_fresh{};
    std::atomic<bool> m_together{false};
    std::mutex m_flush_mtx{};
    std::vector<std::unique_ptr<Slot>> m_slots{};
    Microsoft::WRL::ComPtr<ID3D12Fence> m_fence{};
    uint64_t m_value{0};
    Microsoft::WRL::ComPtr<ID3D12DescriptorHeap> m_rtv{};
    Microsoft::WRL::ComPtr<ID3D12DescriptorHeap> m_dsv{};
    uint32_t m_served{0};
    uint32_t m_generation{0};
    std::future<void> m_worker{};
};
} // namespace d3d12
