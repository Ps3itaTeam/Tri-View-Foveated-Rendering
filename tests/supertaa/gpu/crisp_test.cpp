// [CRISP fix171] d3d12::SuperTAA, both kinds, on a scene with the exact answer known (tests/supertaa/crisp/make_scenes.py): the pictures for the
// measures, and the time of both, one after the other.
//   crisp_test.exe <scene.bin> <out.bin or -> <kind 0 = fix170, 1 = the new one> [rounds] [scale 1 or 2] [interface: 1 = its copies are there but it drew nothing, 2 = writing that stands still on the screen]
#include <windows.h>
#include <d3d12.h>
#include <dxgi1_4.h>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <vector>
#include "SuperTAA.hpp"
#include "UiMotion.hpp"
using d3d12::ComPtr;
using d3d12::SuperTAA;
static ComPtr<ID3D12Device> dev; static ComPtr<ID3D12CommandQueue> q; static ComPtr<ID3D12CommandAllocator> al; static ComPtr<ID3D12GraphicsCommandList> cmd; static ComPtr<ID3D12Fence> fe; static UINT64 fv = 0;
static void run() { cmd->Close(); ID3D12CommandList* l[]{cmd.Get()}; q->ExecuteCommandLists(1, l); q->Signal(fe.Get(), ++fv); HANDLE e = CreateEventW(nullptr, FALSE, FALSE, nullptr); fe->SetEventOnCompletion(fv, e); WaitForSingleObject(e, 600000); CloseHandle(e); al->Reset(); cmd->Reset(al.Get(), nullptr); }
static ComPtr<ID3D12Resource> buf(UINT64 n, D3D12_HEAP_TYPE t) { D3D12_HEAP_PROPERTIES hp{}; hp.Type = t; D3D12_RESOURCE_DESC d{}; d.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER; d.Width = n; d.Height = 1; d.DepthOrArraySize = 1; d.MipLevels = 1; d.SampleDesc.Count = 1; d.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR; ComPtr<ID3D12Resource> r; dev->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &d, t == D3D12_HEAP_TYPE_UPLOAD ? D3D12_RESOURCE_STATE_GENERIC_READ : D3D12_RESOURCE_STATE_COPY_DEST, nullptr, IID_PPV_ARGS(&r)); return r; }
static ComPtr<ID3D12Resource> tex(UINT w, UINT h, DXGI_FORMAT f) { D3D12_HEAP_PROPERTIES hp{}; hp.Type = D3D12_HEAP_TYPE_DEFAULT; D3D12_RESOURCE_DESC d{}; d.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D; d.Width = w; d.Height = h; d.DepthOrArraySize = 1; d.MipLevels = 1; d.Format = f; d.SampleDesc.Count = 1; d.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS; ComPtr<ID3D12Resource> r; dev->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &d, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, nullptr, IID_PPV_ARGS(&r)); return r; }
static void bar(ID3D12Resource* r, D3D12_RESOURCE_STATES a, D3D12_RESOURCE_STATES b) { D3D12_RESOURCE_BARRIER x{}; x.Transition.pResource = r; x.Transition.Subresource = ~0u; x.Transition.StateBefore = a; x.Transition.StateAfter = b; cmd->ResourceBarrier(1, &x); }
static void up(ID3D12Resource* t, const void* p, UINT bpp) { auto d = t->GetDesc(); UINT pitch = ((UINT)d.Width * bpp + 255) & ~255u; auto u = buf((UINT64)pitch * d.Height, D3D12_HEAP_TYPE_UPLOAD); char* m; u->Map(0, nullptr, (void**)&m); for (UINT y = 0; y < d.Height; y++) memcpy(m + (size_t)y * pitch, (const char*)p + (size_t)y * d.Width * bpp, d.Width * bpp); bar(t, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_COPY_DEST); D3D12_TEXTURE_COPY_LOCATION a{}, b{}; a.pResource = t; b.pResource = u.Get(); b.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT; b.PlacedFootprint.Footprint = {d.Format, (UINT)d.Width, d.Height, 1, pitch}; cmd->CopyTextureRegion(&a, 0, 0, 0, &b, nullptr); bar(t, D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_UNORDERED_ACCESS); run(); }
int main(int c, char** v) {
    setvbuf(stdout, nullptr, _IONBF, 0);
    if (c < 4) return 1;
    D3D12CreateDevice(nullptr, D3D_FEATURE_LEVEL_11_0, IID_PPV_ARGS(&dev)); D3D12_COMMAND_QUEUE_DESC qd{}; dev->CreateCommandQueue(&qd, IID_PPV_ARGS(&q)); dev->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&al)); dev->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, al.Get(), nullptr, IID_PPV_ARGS(&cmd)); dev->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&fe));
    std::ifstream f(v[1], std::ios::binary); int h[4]; f.read((char*)h, 16); const int W = h[0], H = h[1], N = h[2]; const size_t P = (size_t)W * H; std::vector<float> mask(P); f.read((char*)mask.data(), P * 4);
    const int ui = c > 6 ? atoi(v[6]) : 0, scale1 = c > 5 ? atoi(v[5]) : 2, kind = atoi(v[3]), rounds = c > 4 ? atoi(v[4]) : 0; const bool save = strcmp(v[2], "-") != 0; std::ofstream o; if (save) o.open(v[2], std::ios::binary);
    auto C = tex(W, H, DXGI_FORMAT_R32G32B32A32_FLOAT), M = tex(W, H, DXGI_FORMAT_R32G32_FLOAT), D = tex(W, H, DXGI_FORMAT_R32_FLOAT), O = tex(W, H, DXGI_FORMAT_R32G32B32A32_FLOAT);
    auto U0 = tex(W, H, DXGI_FORMAT_R32G32B32A32_FLOAT), U1 = tex(W, H, DXGI_FORMAT_R32G32B32A32_FLOAT); d3d12::UiMotion um; SuperTAA t{}; SuperTAA::Params p{}; p.s.crisp = kind == 1; p.s.scale = scale1; p.depth_k[1] = 0.01f; p.depth_k[2] = 1.0f; p.depth_k_valid = true; t.set_crisp(true); t.set_ui_motion(ui != 0); if (!t.prepare(dev.Get(), W, H, W, H, scale1)) { printf("prepare: %s\n", t.last_error()); return 1; }
    constexpr auto UAV = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
    std::vector<float> b(P * 9 + 2), a4(P * 4), a2(P * 2), a1(P); UINT pitch = (W * 16 + 255) & ~255u; auto rb = buf((UINT64)pitch * H, D3D12_HEAP_TYPE_READBACK); char* m; rb->Map(0, nullptr, (void**)&m);
    for (int n = 0; n < N; n++) {
        f.read((char*)b.data(), b.size() * 4); if (!f) { printf("short\n"); return 1; } const float* r = b.data() + 2;
        for (size_t i = 0; i < P; i++) { for (int k = 0; k < 3; k++) a4[i * 4 + k] = r[i * 3 + k]; a4[i * 4 + 3] = 1; a2[i * 2] = r[P * 3 + i * 2] / W * 2; a2[i * 2 + 1] = r[P * 3 + i * 2 + 1] / H * -2; a1[i] = 0.01f / r[P * 5 + i]; }
        if (ui != 0) {
            up(U0.Get(), a4.data(), 16);
            if (ui == 2) for (int y = 20; y < 60; y++) for (int x = 40; x < 360; x++) if ((x / 3) % 4 == 0 || (y - 20) % 14 < 2) for (int k = 0; k < 3; k++) a4[((size_t)y * W + x) * 4 + k] = 0.8f;
            up(U1.Get(), a4.data(), 16);
            d3d12::UiMotion::Constants uk{}; ((float*)&uk)[3] = 1.0f; // (the panels: known, no motion)
            p.ui_hud = U0.Get(); p.ui_fin = U1.Get(); p.ui_motion = um.write(dev.Get(), uk);
        }
        up(C.Get(), a4.data(), 16); up(M.Get(), a2.data(), 8); up(D.Get(), a1.data(), 4); p.jitter_x = b[0]; p.jitter_y = b[1];
        if (!t.dispatch(dev.Get(), cmd.Get(), C.Get(), M.Get(), D.Get(), UAV, O.Get(), p)) { printf("dispatch: %s\n", t.last_error()); return 1; }
        if (save) { bar(O.Get(), UAV, D3D12_RESOURCE_STATE_COPY_SOURCE); D3D12_TEXTURE_COPY_LOCATION x{}, y{}; y.pResource = O.Get(); x.pResource = rb.Get(); x.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT; x.PlacedFootprint.Footprint = {DXGI_FORMAT_R32G32B32A32_FLOAT, (UINT)W, (UINT)H, 1, pitch}; cmd->CopyTextureRegion(&x, 0, 0, 0, &y, nullptr); bar(O.Get(), D3D12_RESOURCE_STATE_COPY_SOURCE, UAV); }
        run();
        if (save) for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) o.write(m + (size_t)y * pitch + x * 16, 12);
    }
    printf("interface pass %d, kind asked %d ran %d, device %08lx\n", t.last_ui_motion() ? 1 : 0, kind, t.last_crisp() ? 1 : 0, (unsigned long)dev->GetDeviceRemovedReason());
    for (int i = 0; i < rounds; i++) { for (int k = 0; k < 2; k++) { p.s.crisp = k == 1; t.dispatch(dev.Get(), cmd.Get(), C.Get(), M.Get(), D.Get(), UAV, O.Get(), p); run(); auto t0 = std::chrono::steady_clock::now(); for (int z = 0; z < 4; z++) { t.dispatch(dev.Get(), cmd.Get(), C.Get(), M.Get(), D.Get(), UAV, O.Get(), p); } run(); printf("%s %.1f  ", k ? "new" : "old", std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count() / 4); } printf("\n"); }
}
