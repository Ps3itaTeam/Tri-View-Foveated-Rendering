// CPU test of ScopeLens::measure and the tracker: g++ -std=c++20 -I ../../../src/mods/vr/d3d12 scope_lens_test.cpp
#include <cstdio>
#include <functional>
#include <random>
#include "ScopeLens.hpp"
using d3d12::ScopeLens;
static std::vector<uint32_t> make(const std::function<double(double, double)>& f, double noise = 0.00002, unsigned seed = 1) {
    std::mt19937 g(seed);
    std::normal_distribution<double> nd(0, noise);
    std::vector<uint32_t> m(ScopeLens::N * ScopeLens::N);
    for (uint32_t y = 0; y < ScopeLens::N; ++y) for (uint32_t x = 0; x < ScopeLens::N; ++x) {
        const double h = f((x + 0.5 - ScopeLens::N / 2.0) * 0.001, (y + 0.5 - ScopeLens::N / 2.0) * 0.001);
        m[y * ScopeLens::N + x] = h > 100 ? ScopeLens::EMPTY : (uint32_t)((h + nd(g) + 1.5) / ScopeLens::H_STEP + 0.5);
    }
    return m;
}
int main() {
    int bad = 0;
    const double H = -0.45;
    const auto scope = [&](double R, double cx, double cy, double k, int rim) {
        return [=](double x, double y) {
            const double r = std::hypot(x - cx, y - cy), lens = H + k * r * r;
            if (r < R) return lens;
            const double e = r - R, at = H + k * R * R;
            if (rim == 0) return e < 0.008 ? at - 0.012 : 1000.0;                     // a step
            if (rim == 1) return e < 0.004 ? at - 3 * e : e < 0.01 ? at - 0.012 : 1000.0; // a funnel
            if (rim == 2) return e < 0.012 ? at - std::sqrt(std::max(0.0, 0.006 * 0.006 - (e - 0.006) * (e - 0.006))) : 1000.0; // a rubber ring lying on it
            return e < 0.008 ? at - 0.006 * (1 - std::cos(std::min(e / 0.006, 1.0) * 1.57)) : 1000.0; // going on smoothly from it
        };
    };
    const auto check = [&](const char* n, const std::vector<uint32_t>& m, bool want, double R = 0, double cx = 0, double cy = 0, double tol = 0.0008) {
        ScopeLens::Why why{};
        const auto l = ScopeLens::measure(m.data(), why);
        bool ok = l.valid == want;
        if (want) ok = ok && std::abs(l.r - R) < tol && std::hypot(l.x - cx, l.y - cy) < 0.0006;
        std::printf("%-44s %s (valid %d why %d, r %.2f mid %.2f %.2f h %.2f)\n", n, ok ? "ok" : "WRONG", l.valid, (int)why, l.r * 1e3, l.x * 1e3, l.y * 1e3, l.h * 1e3);
        bad += !ok;
    };
    const char* rims[]{"step", "funnel", "ring", "smooth"};
    for (int rim = 0; rim < 4; ++rim) for (double R : {0.008, 0.018, 0.026}) for (double k : {0.0, -6.0, 6.0}) {
        char n[80];
        std::snprintf(n, sizeof n, "rim %s, radius %.0f, bulge %.0f", rims[rim], R * 1e3, k);
        check(n, make(scope(R, 0.002, -0.001, k, rim)), true, R, 0.002, -0.001, rim == 3 ? 0.003 : 0.0008); // (no edge to find in the last one: a little of the rim goes with it)
    }
    check("the back of a hand", make([](double x, double y) { return -0.5 + 0.08 - std::sqrt(0.08 * 0.08 - x * x) + 0.1 * y + 0.0008 * std::sin(x * 700) * std::sin(y * 500); }), false);
    check("a flat wall", make([](double, double) { return -0.5; }), false);
    check("half of the lens behind a hand", make([&](double x, double y) { return x > 0.003 ? -0.5 + x * x * 5 : scope(0.018, 0, 0, 0, 1)(x, y); }), false);
    check("lens cut by the view's edge", make([&](double x, double y) { return x > 0.004 ? 1000.0 : scope(0.018, 0, 0, 0, 1)(x, y); }), false);
    check("nothing", make([](double, double) { return 1000.0; }), false);
    // the tracker: learned, kept under a hand, another scope learned
    d3d12::ScopeLensTracker t{};
    int learned_at = -1;
    for (int i = 0; i < 20; ++i) if (t.add(make(scope(0.018, 0, 0, 0, 1), 0.0001, i).data()) && learned_at < 0) learned_at = i;
    const auto first = t.lens;
    for (int i = 0; i < 200; ++i) t.add(make([i](double x, double y) { return -0.5 + 5 * x * x + 3 * y * y + 0.0002 * i; }).data());
    const bool kept = t.lens.valid && t.lens.h == first.h;
    int other = -1;
    for (int i = 0; i < 20; ++i) if (t.add(make(scope(0.012, 0, 0, 0, 0), 0.0001, i).data())) other = i;
    std::printf("tracker: learned at %d, kept under a hand %d, another scope at %d (radius %.1f)\n", learned_at, kept, other, t.lens.r * 1e3);
    bad += learned_at != 4 || !kept || other != 4 || std::abs(t.lens.r - 0.012) > 0.001;
    std::printf("%s\n", bad == 0 ? "ALL OK" : "FAILED");
    return bad;
}
