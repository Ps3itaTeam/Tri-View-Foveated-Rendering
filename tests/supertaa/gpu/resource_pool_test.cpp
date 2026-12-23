// Test of d3d12::ResourcePool ([SCOPE POOL fix169]): "a scope switched on and off" as the engine does it (some images and buffers made
// by CreateCommittedResource, cleared, used, released), several times, with the next session's start from the file. What is
// checked: every resource works, the second time and in a new session all come from the kept memory, a resource still alive is
// never given twice, other calls go through untouched. Run by resource_pool_test.sh.
#include <windows.h>
#include <d3d12.h>
#include <cmath>
#include <cstdio>
#include <string>
#include "ResourcePool.hpp"
using Microsoft::WRL::ComPtr;
using d3d12::ResourcePool;

static ComPtr<ID3D12Device> dev;
static ComPtr<ID3D12CommandQueue> queue;
static ComPtr<ID3D12CommandAllocator> alloc;
static ComPtr<ID3D12GraphicsCommandList> cmd;
static ComPtr<ID3D12Fence> fence;
static UINT64 value = 0;
static int bad = 0;
static void check(bool ok, const char* what) { std::printf("%s %s\n", ok ? "ok   " : "WRONG", what); bad += ok ? 0 : 1; }

static void run() {
    cmd->Close();
    ID3D12CommandList* l[]{cmd.Get()};
    queue->ExecuteCommandLists(1, l);
    queue->Signal(fence.Get(), ++value);
    HANDLE e = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    fence->SetEventOnCompletion(value, e);
    WaitForSingleObject(e, 60000);
    CloseHandle(e);
    alloc->Reset();
    cmd->Reset(alloc.Get(), nullptr);
}

struct Set { std::vector<ComPtr<ID3D12Resource>> r; double ms{0}; };

static bool together = true;
static Set make() {
    Set s;
    run();
    ResourcePool::get().frame(); // (a frame without the scope, as there always is)
    if (together) { ResourcePool::get().begin(); }
    LARGE_INTEGER a, b, f;
    QueryPerformanceFrequency(&f);
    QueryPerformanceCounter(&a);
    for (int i = 0; i < 40; ++i) {
        D3D12_HEAP_PROPERTIES hp{}; hp.Type = D3D12_HEAP_TYPE_DEFAULT;
        D3D12_RESOURCE_DESC d{}; d.DepthOrArraySize = 1; d.SampleDesc.Count = 1; d.MipLevels = 1;
        D3D12_CLEAR_VALUE c{}; const D3D12_CLEAR_VALUE* cp = nullptr;
        D3D12_RESOURCE_STATES st = D3D12_RESOURCE_STATE_RENDER_TARGET;
        d.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D; d.Width = 614 >> (i % 4); d.Height = 614 >> (i % 4);
        if (i % 5 == 4) { d.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER; d.Width = 65536 * (1 + i % 3); d.Height = 1; d.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR; d.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS; st = D3D12_RESOURCE_STATE_COMMON; }
        else if (i % 10 == 3) { hp.Type = D3D12_HEAP_TYPE_UPLOAD; d.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER; d.Width = 4096; d.Height = 1; d.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR; st = D3D12_RESOURCE_STATE_GENERIC_READ; }
        else if (i % 5 == 3) { d.Format = DXGI_FORMAT_R32_TYPELESS; d.Flags = D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL; c.Format = DXGI_FORMAT_D32_FLOAT; c.DepthStencil.Depth = 0; cp = &c; st = D3D12_RESOURCE_STATE_DEPTH_WRITE; }
        else { d.Format = i % 2 ? DXGI_FORMAT_R11G11B10_FLOAT : DXGI_FORMAT_R16G16B16A16_FLOAT; d.Flags = D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET | D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS; c.Format = d.Format; cp = &c; }
        ComPtr<ID3D12Resource> r;
        if (FAILED(dev->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &d, st, cp, IID_PPV_ARGS(&r)))) { check(false, "a resource could not be made"); }
        s.r.push_back(r);
    }
    if (together) { ResourcePool::get().end(); }
    QueryPerformanceCounter(&b);
    s.ms = 1000.0 * (double)(b.QuadPart - a.QuadPart) / (double)f.QuadPart;
    return s;
}

// every render target cleared to its own colour and read back
static bool works(Set& s, float seed, bool cleared_by_pool = false) {
    D3D12_DESCRIPTOR_HEAP_DESC hd{}; hd.Type = D3D12_DESCRIPTOR_HEAP_TYPE_RTV; hd.NumDescriptors = 64;
    ComPtr<ID3D12DescriptorHeap> rtv; dev->CreateDescriptorHeap(&hd, IID_PPV_ARGS(&rtv));
    const UINT step = dev->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
    D3D12_HEAP_PROPERTIES hp{}; hp.Type = D3D12_HEAP_TYPE_READBACK;
    D3D12_RESOURCE_DESC b{}; b.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER; b.Width = 256 * 64; b.Height = 1; b.DepthOrArraySize = 1; b.MipLevels = 1; b.SampleDesc.Count = 1; b.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    ComPtr<ID3D12Resource> rb; dev->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &b, D3D12_RESOURCE_STATE_COPY_DEST, nullptr, IID_PPV_ARGS(&rb));
    std::vector<int> which;
    for (int i = 0; i < (int)s.r.size(); ++i) {
        const auto d = s.r[i]->GetDesc();
        if (d.Format != DXGI_FORMAT_R16G16B16A16_FLOAT) { continue; }
        D3D12_CPU_DESCRIPTOR_HANDLE h{rtv->GetCPUDescriptorHandleForHeapStart().ptr + (SIZE_T)which.size() * step};
        dev->CreateRenderTargetView(s.r[i].Get(), nullptr, h);
        const float c[4]{seed + (float)i, 0, 0, 1};
        if (!cleared_by_pool) { cmd->ClearRenderTargetView(h, c, 0, nullptr); }
        D3D12_RESOURCE_BARRIER br{}; br.Transition.pResource = s.r[i].Get(); br.Transition.StateBefore = D3D12_RESOURCE_STATE_RENDER_TARGET; br.Transition.StateAfter = D3D12_RESOURCE_STATE_COPY_SOURCE;
        cmd->ResourceBarrier(1, &br);
        D3D12_TEXTURE_COPY_LOCATION to{}, from{}; to.pResource = rb.Get(); to.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT; to.PlacedFootprint.Offset = 512 * which.size();
        to.PlacedFootprint.Footprint = {DXGI_FORMAT_R16G16B16A16_FLOAT, 1, 1, 1, 256}; from.pResource = s.r[i].Get();
        const D3D12_BOX box{(UINT)d.Width - 1, d.Height - 1, 0, (UINT)d.Width, d.Height, 1};
        cmd->CopyTextureRegion(&to, 0, 0, 0, &from, &box);
        which.push_back(i);
    }
    run();
    void* p = nullptr; rb->Map(0, nullptr, &p);
    bool ok = !which.empty();
    for (size_t k = 0; k < which.size(); ++k) {
        const uint16_t h = *(const uint16_t*)((const char*)p + 512 * k);
        const float v = std::ldexp(1.0f + (float)(h & 1023) / 1024.0f, (h >> 10) - 15);
        ok = ok && (cleared_by_pool ? h == 0 : std::abs(v - (seed + (float)which[k])) < 0.1f);
    }
    rb->Unmap(0, nullptr);
    return ok;
}

int main(int argc, char**) {
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    const bool second = argc > 1;
    if (FAILED(D3D12CreateDevice(nullptr, D3D_FEATURE_LEVEL_11_0, IID_PPV_ARGS(&dev)))) { std::printf("no device\n"); return 1; }
    D3D12_COMMAND_QUEUE_DESC qd{};
    dev->CreateCommandQueue(&qd, IID_PPV_ARGS(&queue));
    dev->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&alloc));
    dev->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, alloc.Get(), nullptr, IID_PPV_ARGS(&cmd));
    dev->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&fence));
    auto& pool = ResourcePool::get();
    pool.start(dev.Get(), queue.Get(), "pool_test.bin");
    pool.finish();
    pool.frame();

    if (!second) {
        auto a = make();
        pool.learn_this_frame();
        const auto s = pool.frame();
        std::printf("first time %.2f ms: %u kept, %u not\n", a.ms, s.served, s.made);
        check(s.served == 0 && s.made == 40, "the first time everything is made by the original call");
        check(works(a, 1), "and works");
        pool.finish();
    }
    for (int i = 0; i < 4; ++i) {
        auto a = make();
        if (i == 0) { pool.learn_this_frame(); }
        const auto s = pool.frame();
        std::printf("again %.2f ms: %u kept, %u not; %u of %u heaps, %.1f MB\n", a.ms, s.served, s.made, s.ready, s.heaps, (double)s.bytes / 1048576.0);
        check(s.served == 40 && s.made == 0, second && i == 0 ? "a new session: all from the kept memory at once" : "all from the kept memory");
        if (i == 3) { check(works(a, 0, true), "nothing of the last time is left in them: they hold their clear value"); continue; }
        check(works(a, 10.0f * (float)(i + 1)), "and they work");
        together = i != 1; // (the third time each one is set up at once)
    }
    {
        auto a = make();
        auto b = make(); // (the first ones still alive)
        const auto s = pool.frame();
        check(s.served == 0 && s.made == 40, "what is alive is not given a second time");
        const bool wa = works(a, 3), wb = works(b, 50);
        check(wa && wb, "both sets work side by side");
    }
    {
        pool.enable(false);
        auto a = make();
        pool.enable(true);
        const auto s = pool.frame();
        check(s.served == 0, "switched off: nothing from it");
        check(works(a, 5), "and works");
    }
    std::printf("%s, device %08lx\n", bad == 0 ? "ALL OK" : "FAILED", (unsigned long)dev->GetDeviceRemovedReason());
    return bad;
}
