// GPU test of the picture in a scope's lens (d3d12::SuperTAA, PICTURE_SHADER, and ScopeMotion.hpp; [SCOPE PICTURE fix165]) on
// frames recorded in the game ("Record the rifle scope"): scope_frames.bin, made from a capture by scope_frames.py. Prints how
// much of the lens's picture flickers and what the motion learned; writes the fovea image of every frame. Run by scope_picture_test.sh.
#include <windows.h>
#include <d3d12.h>
#include <d3d12shader.h>
#include <d3dcompiler.h>
#include <dxgi1_4.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <deque>
#include <format>
#include <map>
#include <memory>
#include <mutex>
#include <sstream>
#include <string>
#include <utility>
#include <vector>
#include <wrl/client.h>

#define private public
#include "SuperTAA.hpp"
#include "ScopeMotion.hpp"
#undef private

using d3d12::ComPtr;
using d3d12::SuperTAA;

static ComPtr<ID3D12Device> g_dev;
static ComPtr<ID3D12CommandQueue> g_queue;
static ComPtr<ID3D12CommandAllocator> g_alloc;
static ComPtr<ID3D12GraphicsCommandList> g_cmd;
static ComPtr<ID3D12Fence> g_fence;
static HANDLE g_event;
static UINT64 g_fence_value = 0;

static void run_list() {
    g_cmd->Close();
    ID3D12CommandList* lists[]{g_cmd.Get()};
    g_queue->ExecuteCommandLists(1, lists);
    g_queue->Signal(g_fence.Get(), ++g_fence_value);
    g_fence->SetEventOnCompletion(g_fence_value, g_event);
    WaitForSingleObject(g_event, 120000);
    g_alloc->Reset();
    g_cmd->Reset(g_alloc.Get(), nullptr);
}

static ComPtr<ID3D12Resource> make_tex(UINT w, UINT h, DXGI_FORMAT fmt, D3D12_RESOURCE_STATES state, bool uav) {
    D3D12_HEAP_PROPERTIES hp{};
    hp.Type = D3D12_HEAP_TYPE_DEFAULT;
    D3D12_RESOURCE_DESC td{};
    td.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    td.Width = w;
    td.Height = h;
    td.DepthOrArraySize = 1;
    td.MipLevels = 1;
    td.Format = fmt;
    td.SampleDesc.Count = 1;
    td.Flags = uav ? D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS : D3D12_RESOURCE_FLAG_NONE;
    ComPtr<ID3D12Resource> r;
    g_dev->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &td, state, nullptr, IID_PPV_ARGS(&r));
    return r;
}

// uploads tightly packed rows (bytes_per_pixel each) into `tex` resting in `state`
static void upload(ID3D12Resource* tex, D3D12_RESOURCE_STATES state, const void* data, UINT bytes_per_pixel) {
    const auto td = tex->GetDesc();
    D3D12_PLACED_SUBRESOURCE_FOOTPRINT fp{};
    UINT64 total = 0;
    g_dev->GetCopyableFootprints(&td, 0, 1, 0, &fp, nullptr, nullptr, &total);
    D3D12_HEAP_PROPERTIES up{};
    up.Type = D3D12_HEAP_TYPE_UPLOAD;
    D3D12_RESOURCE_DESC bd{};
    bd.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    bd.Width = total;
    bd.Height = 1;
    bd.DepthOrArraySize = 1;
    bd.MipLevels = 1;
    bd.SampleDesc.Count = 1;
    bd.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    ComPtr<ID3D12Resource> buf;
    g_dev->CreateCommittedResource(&up, D3D12_HEAP_FLAG_NONE, &bd, D3D12_RESOURCE_STATE_GENERIC_READ, nullptr, IID_PPV_ARGS(&buf));
    void* p = nullptr;
    buf->Map(0, nullptr, &p);

    for (UINT y = 0; y < td.Height; ++y) {
        std::memcpy((char*)p + fp.Offset + (size_t)y * fp.Footprint.RowPitch, (const char*)data + (size_t)y * td.Width * bytes_per_pixel,
            (size_t)td.Width * bytes_per_pixel);
    }

    buf->Unmap(0, nullptr);
    D3D12_RESOURCE_BARRIER b{};
    b.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    b.Transition.pResource = tex;
    b.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
    b.Transition.StateBefore = state;
    b.Transition.StateAfter = D3D12_RESOURCE_STATE_COPY_DEST;
    g_cmd->ResourceBarrier(1, &b);
    D3D12_TEXTURE_COPY_LOCATION dst{};
    dst.pResource = tex;
    dst.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
    D3D12_TEXTURE_COPY_LOCATION src{};
    src.pResource = buf.Get();
    src.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
    src.PlacedFootprint = fp;
    g_cmd->CopyTextureRegion(&dst, 0, 0, 0, &src, nullptr);
    std::swap(b.Transition.StateBefore, b.Transition.StateAfter);
    g_cmd->ResourceBarrier(1, &b);
    run_list();
}

// `tex` (resting in `state`) as tightly packed rows
static std::vector<char> download(ID3D12Resource* tex, D3D12_RESOURCE_STATES state, UINT bytes_per_pixel) {
    std::vector<char> out;

    const auto td = tex->GetDesc();
    D3D12_PLACED_SUBRESOURCE_FOOTPRINT fp{};
    UINT64 total = 0;
    g_dev->GetCopyableFootprints(&td, 0, 1, 0, &fp, nullptr, nullptr, &total);
    D3D12_HEAP_PROPERTIES rp{};
    rp.Type = D3D12_HEAP_TYPE_READBACK;
    D3D12_RESOURCE_DESC bd{};
    bd.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    bd.Width = total;
    bd.Height = 1;
    bd.DepthOrArraySize = 1;
    bd.MipLevels = 1;
    bd.SampleDesc.Count = 1;
    bd.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    ComPtr<ID3D12Resource> buf;
    g_dev->CreateCommittedResource(&rp, D3D12_HEAP_FLAG_NONE, &bd, D3D12_RESOURCE_STATE_COPY_DEST, nullptr, IID_PPV_ARGS(&buf));
    D3D12_RESOURCE_BARRIER b{};
    b.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    b.Transition.pResource = tex;
    b.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
    b.Transition.StateBefore = state;
    b.Transition.StateAfter = D3D12_RESOURCE_STATE_COPY_SOURCE;
    g_cmd->ResourceBarrier(1, &b);
    D3D12_TEXTURE_COPY_LOCATION dst{};
    dst.pResource = buf.Get();
    dst.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
    dst.PlacedFootprint = fp;
    D3D12_TEXTURE_COPY_LOCATION src{};
    src.pResource = tex;
    src.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
    g_cmd->CopyTextureRegion(&dst, 0, 0, 0, &src, nullptr);
    std::swap(b.Transition.StateBefore, b.Transition.StateAfter);
    g_cmd->ResourceBarrier(1, &b);
    run_list();
    void* p = nullptr;
    buf->Map(0, nullptr, &p);

    for (UINT y = 0; y < td.Height; ++y) {
        const char* r = (const char*)p + fp.Offset + (size_t)y * fp.Footprint.RowPitch;
        out.insert(out.end(), r, r + (size_t)td.Width * bytes_per_pixel);
    }

    buf->Unmap(0, nullptr);
    return out;
}



struct FrameHead {
    float jitter[2], ray[4], back, pos[3], dir[3], side[3], up[3];
    float x, y, r, h, gx, gy, k;
    float w_side[3], w_up[3], w_dir[3], tan_half;
};

int main(int argc, char** argv) {
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    const bool on = argc < 2 || std::atoi(argv[1]) != 0;
    const float sharp = argc > 2 ? (float)std::atof(argv[2]) : 0.0f;
    const float frames = argc > 3 ? (float)std::atof(argv[3]) : 8.0f;
    const char* name = argc > 4 ? argv[4] : "scope_out.bin";
    const float share0 = argc > 5 ? (float)std::atof(argv[5]) : d3d12::ScopeMotion::SHARE;
    const int rounds = argc > 6 ? std::atoi(argv[6]) : 1;

    // the shader's block against the class's
    for (const char* e : {"PIC_MATCH", "PIC_PICK", "PIC_LOCAL", "PIC_ACCUM", "PIC_DRAW"}) {
        std::string entry = e;
        std::transform(entry.begin(), entry.end(), entry.begin(), ::tolower);
        const D3D_SHADER_MACRO def[2]{{e, "1"}, {nullptr, nullptr}};
        ComPtr<ID3DBlob> code, errors;
        const char* src = SuperTAA::picture_source();
        const HRESULT hr = D3DCompile(src, std::strlen(src), "picture", def, nullptr, entry.c_str(), "cs_5_0", 0, 0, &code, &errors);
        std::printf("compile %s hr=0x%08lx %s\n", entry.c_str(), (unsigned long)hr, errors ? (const char*)errors->GetBufferPointer() : "");
        ComPtr<ID3D12ShaderReflection> refl;
        if (FAILED(hr) || FAILED(D3DReflect(code->GetBufferPointer(), code->GetBufferSize(), IID_PPV_ARGS(&refl)))) { return 1; }
        auto* cb = refl->GetConstantBufferByName("Params");
        D3D12_SHADER_BUFFER_DESC bd{};
        cb->GetDesc(&bd);
        using K = SuperTAA::PictureK;
        const std::pair<const char*, size_t> want[]{{"g_size", offsetof(K, size)}, {"g_jitter", offsetof(K, jitter)}, {"g_ray", offsetof(K, ray)}, {"g_axis_pos", offsetof(K, axis_pos)},
            {"g_back", offsetof(K, back)}, {"g_axis_dir", offsetof(K, axis_dir)}, {"g_half", offsetof(K, half)}, {"g_side", offsetof(K, side)}, {"g_n", offsetof(K, n)},
            {"g_up", offsetof(K, up)}, {"g_foot", offsetof(K, foot)}, {"g_lens", offsetof(K, lens)}, {"g_tilt", offsetof(K, tilt)}, {"g_k", offsetof(K, k)}, {"g_k_prev", offsetof(K, k_prev)},
            {"g_m0", offsetof(K, m0)}, {"g_flags", offsetof(K, flags)}, {"g_m1", offsetof(K, m1)}, {"g_cap", offsetof(K, cap)}, {"g_m2", offsetof(K, m2)}, {"g_radius", offsetof(K, radius)},
            {"g_rect", offsetof(K, rect)}, {"g_hist", offsetof(K, hist)}, {"g_sharp", offsetof(K, sharp)}};
        for (const auto& [n, o] : want) {
            D3D12_SHADER_VARIABLE_DESC vd{};
            if (FAILED(cb->GetVariableByName(n)->GetDesc(&vd)) || vd.StartOffset != o) { std::printf("  %s MISMATCH\n", n); return 1; }
        }
        if (bd.Size != sizeof(K)) { std::printf("  size MISMATCH\n"); return 1; }
    }

    if (FAILED(D3D12CreateDevice(nullptr, D3D_FEATURE_LEVEL_11_0, IID_PPV_ARGS(&g_dev)))) { std::printf("no device\n"); return 1; }
    D3D12_COMMAND_QUEUE_DESC qd{};
    g_dev->CreateCommandQueue(&qd, IID_PPV_ARGS(&g_queue));
    g_dev->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&g_alloc));
    g_dev->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, g_alloc.Get(), nullptr, IID_PPV_ARGS(&g_cmd));
    g_dev->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&g_fence));
    g_event = CreateEventW(nullptr, FALSE, FALSE, nullptr);

    FILE* f = std::fopen("scope_frames.bin", "rb");
    int32_t dims[4]{};
    if (f == nullptr || std::fread(dims, 4, 4, f) != 4) { std::printf("no scope_frames.bin\n"); return 1; }
    const UINT W = dims[1], H = dims[2];
    constexpr auto STATE = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
    auto color = make_tex(W, H, DXGI_FORMAT_R10G10B10A2_UNORM, STATE, false);
    auto motion = make_tex(W, H, DXGI_FORMAT_R16G16B16A16_SNORM, STATE, false);
    auto depth = make_tex(W, H, DXGI_FORMAT_R32_FLOAT, STATE, false);
    auto out = make_tex(W, H, DXGI_FORMAT_R10G10B10A2_UNORM, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, true);
    SuperTAA taa;
    if (argc > 8 && std::atoi(argv[8]) != 0) { // [SCOPE START fix167] made ahead by a thread; reset and set up again on the way
        const auto ms = [](auto a, auto b) { return std::chrono::duration<double, std::milli>(b - a).count(); };
        taa.set_scope(2);
        const auto a = std::chrono::steady_clock::now();
        taa.prepare(g_dev.Get(), W, H, W, H, 2);
        const auto b = std::chrono::steady_clock::now();
        taa.reset();
        taa.prepare(g_dev.Get(), W, H, W, H, 2);
        const auto c = std::chrono::steady_clock::now();
        while (!taa.scope_ready()) { Sleep(1); }
        std::printf("prepare %.0f ms, reset and again %.0f ms, the thread's part done after %.0f ms, picture %s\n", ms(a, b), ms(b, c), ms(c, std::chrono::steady_clock::now()), taa.m_pic_ready ? "ready" : "MISSING");
    }
    d3d12::ScopeMotion mo{};
    mo.share = share0;
    std::map<uint32_t, d3d12::ScopeMotion::Sample> samples;
    std::vector<FrameHead> heads(dims[0]);
    std::vector<std::vector<char>> data(dims[0]);
    for (int i = 0; i < dims[0]; ++i) {
        data[i].resize((size_t)W * H * 16);
        if (std::fread(&heads[i], sizeof(FrameHead), 1, f) != 1 || std::fread(data[i].data(), 1, data[i].size(), f) != data[i].size()) { std::printf("short file\n"); return 1; }
    }
    std::fclose(f);
    std::vector<double> times;
    FILE* o = std::fopen(name, "wb");
    // (several rounds: the frames forwards and backwards)
    const int every = argc > 7 ? std::atoi(argv[7]) : 1; // (every n-th frame only: that much faster)
    const int n = (dims[0] + every - 1) / every, total = n * rounds;
    const auto at = [&](int t) { const int r = t / n, i = t % n; return (r % 2 == 0 ? i : n - 1 - i) * every; };
    const auto view = [&](int64_t t) {
        d3d12::ScopeView v{};
        if (t < 0 || t >= total) { return v; }
        const auto& h = heads[at((int)t)];
        v.frame = t; v.tan_half = h.tan_half;
        std::memcpy(v.side, h.w_side, 12); std::memcpy(v.up, h.w_up, 12); std::memcpy(v.dir, h.w_dir, 12);
        return v;
    };
    for (int t = 0; t < total; ++t) {
        const auto& h = heads[at(t)];
        const char* d = data[at(t)].data();
        upload(color.Get(), STATE, d, 4);
        upload(motion.Get(), STATE, d + (size_t)W * H * 4, 8);
        upload(depth.Get(), STATE, d + (size_t)W * H * 12, 4);
        SuperTAA::Params p{};
        p.s.stability = 1.6f; p.s.sharpen = 0.32f; p.s.box_resolve = true; p.s.dering = 1;
        p.mv_scale_x = 0.5f; p.mv_scale_y = -0.5f; p.jitter_x = h.jitter[0]; p.jitter_y = h.jitter[1];
        p.reverse_z = true; p.reset = t == 0;
        const float dk[4]{0.0f, -1.0f, 99.9999084f, 9.53673443e-05f};
        std::memcpy(p.depth_k, dk, 16); p.depth_k_valid = true;
        auto& l = p.lens;
        l.valid = true; l.aa = 0.5f; l.back = h.back;
        std::memcpy(l.ray, h.ray, 16); std::memcpy(l.axis_pos, h.pos, 12); std::memcpy(l.axis_dir, h.dir, 12); std::memcpy(l.side, h.side, 12); std::memcpy(l.up, h.up, 12);
        l.known.valid = true; l.known.x = h.x; l.known.y = h.y; l.known.r = h.r; l.known.h = h.h; l.known.gx = h.gx; l.known.gy = h.gy; l.known.k = h.k;
        SuperTAA::Found found{};
        while (taa.take_found(t, found)) {
            std::printf("  frame %d shift %.3f %.3f mm fit %.4f of %.4f points %u %s | share %.3f lag %d\n", (int)found.frame, found.metres[0] * 1000, found.metres[1] * 1000, found.least, found.mean,
                found.points, found.good ? "good" : "-", mo.share, mo.lag); // (every measured shift)
            if (found.good) { mo.learn(samples[found.id], found.metres[0], found.metres[1]); }
        }
        auto& q = l.picture;
        q.on = on; q.lens = 1; q.frames = frames; q.sharp = sharp; q.frame = t; q.id = (uint32_t)t;
        const int64_t before = taa.picture_frame(1);
        const auto st = mo.step(view, t, before >= 0 ? before : t, h.r, &samples[q.id]);
        q.carried = before >= 0; q.k = st.k; q.k_prev = st.k_prev; std::memcpy(q.m, st.m, sizeof(q.m));
        const auto d0 = std::chrono::steady_clock::now();
        if (!taa.dispatch(g_dev.Get(), g_cmd.Get(), color.Get(), motion.Get(), depth.Get(), STATE, out.Get(), p)) { std::printf("dispatch failed: %s\n", taa.last_error()); return 1; }
        if (t == 0) { std::printf("first dispatch (CPU) %.0f ms\n", std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - d0).count()); }
        LARGE_INTEGER c0{}, c1{}, fr{};
        QueryPerformanceCounter(&c0);
        run_list();
        QueryPerformanceCounter(&c1);
        QueryPerformanceFrequency(&fr);
        const double ms = 1000.0 * (double)(c1.QuadPart - c0.QuadPart) / (double)fr.QuadPart;
        if (t >= 4) { times.push_back(ms); } // (a frame's passes; only to compare with each other)
        const auto img = download(out.Get(), D3D12_RESOURCE_STATE_UNORDERED_ACCESS, 4);
        std::fwrite(img.data(), 1, img.size(), o);
    }
    if (on && taa.last_picture()) {
        FILE* g = std::fopen("scope_still.bin", "wb");
        for (auto* r : {taa.m_pic_past[taa.m_pic_at].Get(), taa.m_pic_glass[taa.m_pic_at].Get(), taa.m_pic_still[taa.m_pic_at].Get(), taa.m_pic_shift.Get()}) {
            const auto img = download(r, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, 8);
            std::fwrite(img.data(), 1, img.size(), g);
        }
        std::fclose(g);
    }
    std::fclose(o);
    std::sort(times.begin(), times.end());
    std::printf("time of a frame's passes: middle %.1f ms, least %.1f ms\n", times[times.size() / 2], times.front());
    std::printf("done, picture %s, share %.3f lag %d, removed %08lx\n", taa.last_picture() ? "on" : "off", mo.share, mo.lag, (unsigned long)g_dev->GetDeviceRemovedReason());
    return 0;
}
