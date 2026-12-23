// GPU test of the pass that finds the lens of a scope (d3d12::SuperTAA, LENS_SHADER; [SCOPE LENS fix160]): a drawn-up scope
// with a rifle and a hand at several places, distances and angles, its depth as the engine stores it; which pixels lose
// their history, by what they show, and whether the lens holds anything of the frames before. Built and run by lens_test.sh.
#include <windows.h>
#include <d3d12.h>
#include <d3d12shader.h>
#include <d3dcompiler.h>
#include <dxgi1_4.h>

#include <algorithm>
#include <array>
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


// ---- the scene: a scope (tube, flat rim, lens a little inside), the rifle under it, a hand beside it, a wall far behind ----
enum Id : int { WALL = 0, LENS, RIM, INSIDE, OUTSIDE, GUN_TOP, GUN_BACK, HAND, IDS };
static const char* NAMES[IDS]{"wall", "LENS", "rim", "tube inside", "tube outside", "rifle top", "rifle back", "hand"};

struct V { double x, y, z; };
static V operator+(V a, V b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
static V operator-(V a, V b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
static V operator*(double s, V a) { return {s * a.x, s * a.y, s * a.z}; }
static double dot(V a, V b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
static V cross(V a, V b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
static V unit(V a) { return (1.0 / std::sqrt(dot(a, a))) * a; }

struct Scope {
    bool hand{false}; // a hand between the eye and the lens
    double off{0};    // the camera's axis beside the lens's middle
    V eyepiece;       // world: the middle of the rim
    V dir;            // the way it points
    double r;         // the lens
    double curve;     // the lens's radius of curvature (0 = flat), bulging to the eye
    bool lens_depth;  // the lens is in the depth
    bool open;        // ... and without it one sees through the tube
    double cam_along; // the camera's place along the axis from the eyepiece
};

static double hit(const Scope& s, V o, V d, int& id) {
    double best = 1e9;
    id = WALL;
    const V a = s.dir;
    const V side = unit(cross(a, V{0, 1, 0}));
    const V up = cross(side, a);
    const auto take = [&](double t, int what) { if (t > 0.005 && t < best) { best = t; id = what; } };
    const V rel = o - s.eyepiece;
    const double da = dot(d, a);
    const double ro = s.r + 0.005; // outer radius

    // the wall 6 m away
    if (da != 0.0) { take((6.0 - dot(rel, a)) / da, WALL); }

    // cylinders: outside and inside
    for (int k = 0; k < 2; ++k) {
        const double rad = k == 0 ? ro : s.r;
        const V dp = d - da * a;
        const V rp = rel - dot(rel, a) * a;
        const double A = dot(dp, dp), B = 2 * dot(dp, rp), C = dot(rp, rp) - rad * rad;
        const double D = B * B - 4 * A * C;
        if (D > 0 && A > 1e-12) {
            for (const double sg : {-1.0, 1.0}) {
                const double t = (-B + sg * std::sqrt(D)) / (2 * A);
                const double z = dot(rel + t * d, a);
                if (z > (k == 0 ? 0.0 : 0.012) && z < 0.28) { take(t, k == 0 ? OUTSIDE : INSIDE); }
            }
        }
    }

    const auto plane = [&](double z, double r0, double r1, int what) {
        if (std::abs(da) < 1e-9) { return; }
        const double t = (z - dot(rel, a)) / da;
        const V q = rel + t * d;
        const V qp = q - dot(q, a) * a;
        const double r = std::sqrt(dot(qp, qp));
        if (r >= r0 && r <= r1) { take(t, what); }
    };
    plane(0.0, s.r + 0.003, ro, RIM);
    // the rim's inside: a funnel from the lens (12 mm deep, 3 mm wider at the front)
    {
        const double g = 0.003 / 0.012, r0 = s.r + 0.003; // radius = r0 - g z
        const V dp = d - da * a, rp = rel - dot(rel, a) * a;
        const double z0 = dot(rel, a), A = dot(dp, dp) - g * g * da * da, B = 2 * (dot(dp, rp) + g * da * (r0 - g * z0)), C = dot(rp, rp) - (r0 - g * z0) * (r0 - g * z0);
        const double D = B * B - 4 * A * C;
        if (D > 0 && std::abs(A) > 1e-12) {
            for (const double sg : {-1.0, 1.0}) {
                const double t = (-B + sg * std::sqrt(D)) / (2 * A), z = z0 + t * da;
                if (z > 0 && z < 0.0125) { take(t, INSIDE); }
            }
        }
    }
    if (s.hand) { // its back a little bent, 2 cm in front of the rim, over half of the scope
        const V c = rel - (0.10 * a + 0.045 * side + 0.02 * up);
        const double B = 2 * dot(d, c), C = dot(c, c) - 0.12 * 0.12, A = dot(d, d), D = B * B - 4 * A * C;
        if (D > 0) {
            const double t = (-B - std::sqrt(D)) / (2 * A);
            if (dot(rel + t * d, side) > 0.004) { take(t, HAND); }
        }
    }

    if (s.lens_depth) {
        if (s.curve == 0.0) {
            plane(0.012, 0.0, s.r, LENS);
        } else {
            const V c = rel - (0.012 + s.curve - 0.0) * a; // sphere's middle on the axis, its near cap towards the eye
            const double B = 2 * dot(d, c), C = dot(c, c) - s.curve * s.curve, A = dot(d, d), D = B * B - 4 * A * C;
            if (D > 0) {
                const double t = (-B - std::sqrt(D)) / (2 * A);
                const V q = rel + t * d;
                const V qp = q - dot(q, a) * a;
                if (dot(qp, qp) <= s.r * s.r) { take(t, LENS); }
            }
        }
    } else if (!s.open) {
        plane(0.27, 0.0, s.r, LENS); // the front glass
    }

    // the rifle: a box under the scope (its top 4 cm under the axis), its back towards the eye
    {
        const double du = dot(d, up), ds = dot(d, side);
        if (std::abs(du) > 1e-9) {
            const double t = (-0.04 - dot(rel, up)) / du;
            const V q = rel + t * d;
            if (std::abs(dot(q, side)) < 0.02 && dot(q, a) > -0.05 && dot(q, a) < 0.4) { take(t, GUN_TOP); }
        }
        if (std::abs(da) > 1e-9) {
            const double t = (-0.05 - dot(rel, a)) / da;
            const V q = rel + t * d;
            if (std::abs(dot(q, side)) < 0.02 && dot(q, up) < -0.04 && dot(q, up) > -0.12) { take(t, GUN_BACK); }
        }
        (void)ds;
    }

    // the hand: a ball beside the scope
    {
        const V c = rel - (0.10 * a + (-0.085) * side + (-0.03) * up);
        const double B = 2 * dot(d, c), C = dot(c, c) - 0.045 * 0.045, A = dot(d, d), D = B * B - 4 * A * C;
        if (D > 0) { take((-B - std::sqrt(D)) / (2 * A), HAND); }
    }
    return best;
}

int main() {
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    int bad = 0;
    {
        const char* src = SuperTAA::lens_source();
        ComPtr<ID3DBlob> code, errors;
        const HRESULT hr = D3DCompile(src, std::strlen(src), "lens", nullptr, nullptr, "lens", "cs_5_0", 0, 0, &code, &errors);
        std::printf("compile lens hr=0x%08lx %s\n", (unsigned long)hr, errors ? (const char*)errors->GetBufferPointer() : "");
        ComPtr<ID3D12ShaderReflection> refl;
        if (FAILED(hr) || FAILED(D3DReflect(code->GetBufferPointer(), code->GetBufferSize(), IID_PPV_ARGS(&refl)))) { return 1; }
        auto* cb = refl->GetConstantBufferByName("Params");
        D3D12_SHADER_BUFFER_DESC bd{};
        cb->GetDesc(&bd);
        const std::pair<const char*, size_t> want[]{{"g_size", offsetof(SuperTAA::LensK, size)}, {"g_jitter", offsetof(SuperTAA::LensK, jitter)},
            {"g_depth_k", offsetof(SuperTAA::LensK, depth_k)}, {"g_ray", offsetof(SuperTAA::LensK, ray)}, {"g_axis_pos", offsetof(SuperTAA::LensK, axis_pos)},
            {"g_back", offsetof(SuperTAA::LensK, back)}, {"g_axis_dir", offsetof(SuperTAA::LensK, axis_dir)}, {"g_flags", offsetof(SuperTAA::LensK, flags)},
            {"g_side", offsetof(SuperTAA::LensK, side)}, {"g_radius", offsetof(SuperTAA::LensK, radius)}, {"g_up", offsetof(SuperTAA::LensK, up)},
            {"g_tol", offsetof(SuperTAA::LensK, tol)}, {"g_lens", offsetof(SuperTAA::LensK, lens)}, {"g_tilt", offsetof(SuperTAA::LensK, tilt)}, {"g_aa", offsetof(SuperTAA::LensK, aa)}, {"g_first", offsetof(SuperTAA::LensK, first)}};
        for (const auto& [n, o] : want) {
            D3D12_SHADER_VARIABLE_DESC vd{};
            if (FAILED(cb->GetVariableByName(n)->GetDesc(&vd)) || vd.StartOffset != o) { std::printf("  %s MISMATCH\n", n); ++bad; }
        }
        if (bd.Size != sizeof(SuperTAA::LensK)) { std::printf("  size MISMATCH\n"); ++bad; }
        std::printf("layout %s\n", bad == 0 ? "ok" : "WRONG");
    }

    if (FAILED(D3D12CreateDevice(nullptr, D3D_FEATURE_LEVEL_11_0, IID_PPV_ARGS(&g_dev)))) { std::printf("no device\n"); return 1; }
    D3D12_COMMAND_QUEUE_DESC qd{};
    g_dev->CreateCommandQueue(&qd, IID_PPV_ARGS(&g_queue));
    g_dev->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&g_alloc));
    g_dev->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, g_alloc.Get(), nullptr, IID_PPV_ARGS(&g_cmd));
    g_dev->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&g_fence));
    g_event = CreateEventW(nullptr, FALSE, FALSE, nullptr);

    constexpr UINT W = 480, H = 480;
    const auto PS = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
    const auto UA = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
    auto color = make_tex(W, H, DXGI_FORMAT_R16G16B16A16_FLOAT, PS, false);
    auto motion = make_tex(W, H, DXGI_FORMAT_R32G32_FLOAT, PS, false);
    auto depth = make_tex(W, H, DXGI_FORMAT_R32_FLOAT, PS, false);
    auto out = make_tex(W, H, DXGI_FORMAT_R16G16B16A16_FLOAT, UA, true);

    struct Case { const char* name; double dist, side, up, tilt_y, tilt_x, r, curve, off, cam, half; bool learned, hand; };
    const Case cases[]{
        {"at the eye, 6 cm", 0.06, 0, 0, 0, 0, 0.018, 0, 0, 0.60, 0.35, true, false},
        {"15 cm", 0.15, 0.005, -0.004, 3, -2, 0.018, 0, 0.002, 0.45, 0.25, true, false},
        {"15 cm, a hand in front", 0.15, 0.005, -0.004, 3, -2, 0.018, 0, 0.002, 0.45, 0.25, true, true},
        {"35 cm", 0.35, 0.02, -0.01, 6, 4, 0.018, 0, 0, 0.45, 0.25, true, false},
        {"35 cm, a hand in front", 0.35, 0.02, -0.01, 6, 4, 0.018, 0, 0, 0.45, 0.25, true, true},
        {"55 cm, turned 25 deg", 0.55, 0.03, -0.02, 25, 0, 0.018, 0, 0, 0.45, 0.25, true, false},
        {"big scope, bulging lens", 0.18, 0.004, 0, 4, 3, 0.024, 0.08, 0.003, 0.0, 0.25, true, false},
        {"small scope", 0.20, 0, 0.003, -5, 2, 0.012, 0, 0, 0.28, 0.25, true, false},
        {"not measured yet", 0.15, 0, 0, 1, 1, 0.018, 0, 0, 0.45, 0.25, false, false},
        {"no scope in the view", 0.35, 0.60, 0, 0, 0, 0.018, 0, 0, 0.10, 0.25, false, false},
    };

    for (const auto& c : cases) {
        // the eye somewhere in a large world, turned 40 degrees; a camera looks along its -z
        const V eye{1234.5, 87.25, -2310.75};
        const double yaw = 40.0 * 3.14159265358979 / 180.0;
        const V back{std::sin(yaw), 0, std::cos(yaw)}, right{std::cos(yaw), 0, -std::sin(yaw)}, up{0, 1, 0};
        const auto world = [&](V v) { return v.x * right + v.y * up + v.z * back; };
        const double ty = c.tilt_y * 3.14159265358979 / 180.0, tx = c.tilt_x * 3.14159265358979 / 180.0;
        Scope s{};
        s.dir = world(unit(V{std::sin(ty), std::sin(tx), -1.0}));
        s.eyepiece = eye + world(V{c.side, c.up, -c.dist});
        s.r = c.r; s.curve = c.curve; s.lens_depth = true; s.open = false; s.cam_along = c.cam; s.hand = c.hand; s.off = c.off;

        // a fovea's projection: a part of the eye's view beside its middle
        const double cx = 0.04, cy = -0.03, hx = c.half, hy = c.half;
        float proj[16]{}, view[16]{};
        const double n = 0.02;
        proj[0] = (float)(1.0 / hx); proj[5] = (float)(1.0 / hy); proj[8] = (float)(cx / hx); proj[9] = (float)(cy / hy); proj[11] = -1.0f; proj[14] = (float)n;
        const V rows[3]{right, up, back};
        for (int r = 0; r < 3; ++r) {
            view[r] = (float)rows[r].x; view[4 + r] = (float)rows[r].y; view[8 + r] = (float)rows[r].z; view[12 + r] = (float)-dot(rows[r], eye);
        }

        SuperTAA::Params p{};
        p.jitter_x = 0.31f; p.jitter_y = -0.22f;
        p.depth_k[0] = 0; p.depth_k[1] = (float)n; p.depth_k[2] = 1; p.depth_k[3] = 0; p.depth_k_valid = true;
        const V aside = unit(cross(s.dir, V{0, 1, 0})), above = cross(aside, s.dir);
        const V cam = s.eyepiece + s.cam_along * s.dir + s.off * aside;
        // (as TemporalUpscaler::scope_lens)
        const float pos[3]{(float)cam.x, (float)cam.y, (float)cam.z}, dir[3]{(float)s.dir.x, (float)s.dir.y, (float)s.dir.z};
        const V ax[2]{aside, above};
        auto& l = p.lens;
        for (int r = 0; r < 3; ++r) {
            double at = view[12 + r], to = 0;
            for (int k = 0; k < 3; ++k) { at += (double)view[k * 4 + r] * pos[k]; to += (double)view[k * 4 + r] * dir[k]; }
            l.axis_pos[r] = (float)at; l.axis_dir[r] = (float)to;
            l.side[r] = (float)dot(rows[r], ax[0]); l.up[r] = (float)dot(rows[r], ax[1]);
        }
        l.ray[0] = 1.0f / proj[0]; l.ray[1] = 1.0f / proj[5];
        l.ray[2] = -proj[8] / (proj[11] * proj[0]); l.ray[3] = -proj[9] / (proj[11] * proj[5]);
        l.back = 1.0f / proj[11]; l.valid = true;

        std::vector<float> dz(W * H), mv(W * H * 2, 0.0f);
        std::vector<uint16_t> col(W * H * 4);
        std::vector<int> ids(W * H);
        for (UINT y = 0; y < H; ++y) {
            for (UINT x = 0; x < W; ++x) {
                const double u = (x + 0.5 - p.jitter_x) / W * 2 - 1, v = 1 - (y + 0.5 - p.jitter_y) / H * 2;
                // clip.x = p0 x + p8 z, w = -z: x / -z = (ndc + p8) / p0
                const V d = world(V{(u + proj[8]) / proj[0], (v + proj[9]) / proj[5], -1.0});
                int id = 0;
                const double t = hit(s, eye, d, id);
                dz[y * W + x] = (float)(n / t);
                ids[y * W + x] = id;
            }
        }
        upload(depth.Get(), PS, dz.data(), 4);
        upload(motion.Get(), PS, mv.data(), 8);

        SuperTAA taa{};
        // the lens measured in another view of the same scope (20 cm from the eye, nothing in front), as the game does it
        if (c.learned) {
            Scope t = s;
            t.hand = false;
            const V e2 = s.eyepiece - 0.20 * s.dir + 0.004 * above;
            SuperTAA::Params q{};
            q.depth_k[1] = (float)n; q.depth_k[2] = 1; q.depth_k_valid = true;
            const V b2 = -1.0 * s.dir, rows2[3]{aside, above, b2};
            for (int r = 0; r < 3; ++r) {
                q.lens.axis_pos[r] = (float)dot(rows2[r], cam - e2);
                q.lens.axis_dir[r] = (float)dot(rows2[r], s.dir);
                q.lens.side[r] = (float)dot(rows2[r], aside);
                q.lens.up[r] = (float)dot(rows2[r], above);
            }
            q.lens.ray[0] = q.lens.ray[1] = 0.25f;
            q.lens.back = -1; q.lens.valid = true;
            std::vector<float> d2(W * H);
            for (UINT y = 0; y < H; ++y) {
                for (UINT x = 0; x < W; ++x) {
                    const double u = ((x + 0.5) / W * 2 - 1) * 0.25, v = (1 - (y + 0.5) / H * 2) * 0.25;
                    int id = 0;
                    d2[y * W + x] = (float)(n / hit(t, e2, u * aside + v * above + s.dir, id));
                }
            }
            upload(depth.Get(), PS, d2.data(), 4);
            upload(motion.Get(), PS, mv.data(), 8);
            upload(color.Get(), PS, col.data(), 8);
            d3d12::ScopeLensTracker tr{};
            for (int f = 0; f < 12; ++f) {
                q.lens.measure_frame = f;
                if (!taa.dispatch(g_dev.Get(), g_cmd.Get(), color.Get(), motion.Get(), depth.Get(), PS, out.Get(), q)) { std::printf("%s\n", taa.last_error()); return 1; }
                run_list();
                while (const uint32_t* map = taa.take_lens_map(f)) { tr.add(map); }
            }
            const auto& L = tr.lens;
            std::printf("  measured: %s middle %.2f %.2f radius %.2f along %.2f mm bulge %.2f why %d\n", L.valid ? "yes" : "NO", L.x * 1e3, L.y * 1e3, L.r * 1e3, L.h * 1e3, L.k, (int)tr.why);
            bad += !L.valid || std::abs(L.r - s.r) > 0.0008 || std::abs(L.x + s.off) > 0.0005 || std::abs(L.h - (0.012 - s.cam_along)) > 0.0004;
            p.lens.known = L;
            upload(depth.Get(), PS, dz.data(), 4);
        }
        p.lens.aa = 0.5f;
        std::vector<char> image[2];
        for (int run = 0; run < 2; ++run) {
            // 0: the last frame alone; 1: after others of another brightness (the guide read below is this one's)
            taa.invalidate();
            for (int f = run == 1 ? 0 : 7; f < 8; ++f) {
                for (UINT i = 0; i < W * H; ++i) {
                    const uint16_t half[4]{0x3000, 0x3400, 0x3800, 0x3A00}; // 0.125 .. 0.75
                    const uint16_t v = f == 7 ? half[1] : half[(i / 7 + i / W / 5 + f) & 3];
                    col[i * 4] = col[i * 4 + 1] = col[i * 4 + 2] = v; col[i * 4 + 3] = 0x3C00;
                }
                upload(color.Get(), PS, col.data(), 8);
                if (!taa.dispatch(g_dev.Get(), g_cmd.Get(), color.Get(), motion.Get(), depth.Get(), PS, out.Get(), p)) {
                    std::printf("dispatch failed: %s\n", taa.last_error()); return 1;
                }
                run_list();
            }
            image[run] = download(out.Get(), UA, 8);
        }
        const auto guide = download(taa.m_guide.Get(), UA, 8);
        size_t n_id[IDS]{}, m_id[IDS]{};
        size_t lens_in = 0, lens_same = 0;
        for (UINT y = 0; y < H; ++y) {
            for (UINT x = 0; x < W; ++x) {
                const UINT i = y * W + x;
                uint16_t z;
                std::memcpy(&z, guide.data() + i * 8 + 4, 2);
                ++n_id[ids[i]];
                m_id[ids[i]] += (z & 0x7FFF) == 0;
                bool inner = x > 3 && y > 3 && x + 3 < W && y + 3 < H && (ids[i] == LENS || (s.open && ids[i] == WALL && (z & 0x7FFF) == 0));
                for (int k = 0; inner && k < 4; ++k) {
                    const int dx[4]{3, -3, 0, 0}, dy[4]{0, 0, 3, -3};
                    uint16_t z2;
                    std::memcpy(&z2, guide.data() + ((y + dy[k]) * W + x + dx[k]) * 8 + 4, 2);
                    inner = (z2 & 0x7FFF) == 0;
                }
                if (inner) { ++lens_in; lens_same += std::memcmp(image[0].data() + i * 8, image[1].data() + i * 8, 6) == 0; }
            }
        }
        std::printf("%-40s", c.name);
        for (int k = 0; k < IDS; ++k) { if (n_id[k] > 0) { std::printf(" | %s %.1f%% of %zu", NAMES[k], 100.0 * m_id[k] / n_id[k], n_id[k]); } }
        std::printf(" | no trace of earlier frames in %zu of %zu\n", lens_same, lens_in);
        bad += c.learned && m_id[LENS] < 0.99 * n_id[LENS];
        bad += c.learned && (m_id[RIM] > 0 || m_id[INSIDE] > 0.2 * n_id[INSIDE]);
        bad += lens_in - lens_same > lens_in / 1000; // (a pixel at the steep rim of a bulging lens may be left out)
        for (const int k : {OUTSIDE, GUN_TOP, GUN_BACK, HAND}) { bad += m_id[k] > 8; }
        bad += !s.open && m_id[WALL] > 0.001 * n_id[WALL];
    }

    // ---- the lens's own anti-aliasing: slanted stripes on a lens that fills the view, moved by the jitter only, against the
    //      exact picture (the mean of every pixel); off, and at three strengths
    {
        std::vector<float> dz(W * H, 0.02f / 0.1f), mv(W * H * 2, 0.0f);
        upload(depth.Get(), PS, dz.data(), 4);
        upload(motion.Get(), PS, mv.data(), 8);
        const auto light = [](double x, double y) { // linear
            const double d = x * 0.93 + y * 0.37 + 6.0 * std::sin(y * 0.01);
            const double m = d - 9.0 * std::floor(d / 9.0);
            return (float)(m < 3.2 ? 0.6 : 0.05);
        };
        const auto to_half = [](float v) { // (positive, normal)
            uint32_t b;
            std::memcpy(&b, &v, 4);
            return (uint16_t)(((b >> 23) - 112) << 10 | (b >> 13 & 0x3FF));
        };
        const auto from_half = [](uint16_t h) { return h == 0 ? 0.0f : std::ldexp(1.0f + (h & 0x3FF) / 1024.0f, (h >> 10) - 15); };
        std::vector<float> exact(W * H);
        for (UINT y = 0; y < H; ++y) for (UINT x = 0; x < W; ++x) {
            double m = 0;
            for (int j = 0; j < 8; ++j) for (int i = 0; i < 8; ++i) { m += light(x + (i + 0.5) / 8, y + (j + 0.5) / 8); }
            exact[y * W + x] = (float)std::pow(m / 64, 1 / 2.2);
        }
        double err0 = 0, fl0 = 0;
        for (const float aa : {0.0f, 0.25f, 0.5f, 1.0f}) {
            SuperTAA taa{};
            SuperTAA::Params p{};
            p.depth_k[1] = 0.02f; p.depth_k[2] = 1; p.depth_k_valid = true;
            auto& l = p.lens;
            l.valid = true; l.aa = aa; l.back = -1; l.ray[0] = l.ray[1] = 0.25f;
            l.axis_dir[2] = -1; l.side[0] = 1; l.up[1] = 1;
            l.known.valid = true; l.known.r = 0.2f; l.known.h = 0.1f;
            constexpr int FR = 16;
            std::vector<double> s1(W * H), s2(W * H);
            double err = 0;
            size_t cnt = 0;
            for (int f = 0; f < FR; ++f) {
                const auto hal = [](int i, int b) { double q = 1, r = 0; for (; i > 0; i /= b) { q /= b; r += q * (i % b); } return r; };
                p.jitter_x = (float)(hal(f + 1, 2) - 0.5); p.jitter_y = (float)(hal(f + 1, 3) - 0.5);
                std::vector<uint16_t> col(W * H * 4, 0x3C00);
                for (UINT y = 0; y < H; ++y) for (UINT x = 0; x < W; ++x) {
                    // (the engine's picture is display encoded: here with the plain 2.2 curve)
                    const uint16_t v = to_half((float)std::pow(light(x + 0.5 - p.jitter_x, y + 0.5 - p.jitter_y), 1 / 2.2));
                    for (int k = 0; k < 3; ++k) { col[(y * W + x) * 4 + k] = v; }
                }
                upload(color.Get(), PS, col.data(), 8);
                if (!taa.dispatch(g_dev.Get(), g_cmd.Get(), color.Get(), motion.Get(), depth.Get(), PS, out.Get(), p)) { std::printf("%s\n", taa.last_error()); return 1; }
                run_list();
                const auto o = download(out.Get(), UA, 8);
                for (UINT y = 16; y < H - 16; ++y) for (UINT x = 16; x < W - 16; ++x) {
                    uint16_t h;
                    std::memcpy(&h, o.data() + (y * W + x) * 8, 2);
                    const double v = from_half(h), e = v - exact[y * W + x];
                    s1[y * W + x] += v; s2[y * W + x] += v * v; err += e * e; ++cnt;
                }
            }
            double fl = 0;
            for (UINT y = 16; y < H - 16; ++y) for (UINT x = 16; x < W - 16; ++x) {
                const double m = s1[y * W + x] / FR;
                fl += std::sqrt(std::max(0.0, s2[y * W + x] / FR - m * m));
            }
            err = std::sqrt(err / cnt); fl /= (double)cnt / FR;
            std::printf("lens anti-aliasing %.2f: error of a frame %.4f, flicker %.4f\n", aa, err, fl);
            if (aa == 0.0f) { err0 = err; fl0 = fl; } else { bad += !(err < err0) || !(fl < 0.85 * fl0); }
        }
    }
    std::printf("%s\n", bad == 0 ? "ALL OK" : "FAILED");
    return bad;
}
