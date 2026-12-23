// [SCOPE EYE fix172] quadview::State::wide_side: when the shared wide view goes to the aiming eye and how.
//   g++ -std=c++20 -O1 -I shared/utility -I shared -I src -I src/mods -I src/mods/vr tests/scope_eye_test.cpp -o scope_eye_test -lpthread
#include <cstdio>
#include <functional>
#include <random>
#include <thread>
#include "QuadView.hpp"
using quadview::State;
static int64_t fr = 1000;
static int bad = 0;
struct R { float last, lo, hi, step; int turns; };
// `at`: ms -> distance and axis of the eyes (right, left); a frame every 11 ms
static R play(int ms, std::function<void(int, float&, float&, float&)> at) {
    auto& s = State::get();
    R r{0, 9, -9, 0, 0};
    float before = s.wide_side(fr);
    int eye = s.wide_side_eye();
    for (int t = 0; t < ms; t += 11) {
        float d = 0, ar = 0, al = 0;
        at(t, d, ar, al);
        if (d > 0) { s.scope_held(0, d + 0.01f, al, fr); s.scope_held(1, d, ar, fr); }
        ++fr;
        std::this_thread::sleep_for(std::chrono::milliseconds(11));
        const float v = s.wide_side(fr);
        float other = 9;
        std::thread([&] { other = State::get().wide_side(fr); }).join(); // (another thread: the same)
        if (other != v || s.wide_side(fr) != v) { ++bad; printf("  threads disagree\n"); }
        r.step = std::max(r.step, std::abs(v - before));
        before = v;
        r.lo = std::min(r.lo, v); r.hi = std::max(r.hi, v); r.last = v;
        if (s.wide_side_eye() != eye) { ++r.turns; eye = s.wide_side_eye(); }
    }
    return r;
}
static void want(const char* what, R r, bool ok) { printf("%-66s last %+.2f range %+.2f..%+.2f changes %d largest step %.1f mm  %s\n", what, r.last, r.lo, r.hi, r.turns, r.step * 29.5f, ok ? "ok" : "WRONG"); bad += !ok; }
int main() {
    std::mt19937 g{1};
    std::normal_distribution<float> n{0, 1};
    R r = play(600, [](int, float& d, float& a, float& l) { d = 0.35f; a = 0.004f; l = 0.061f; });
    want("scope on, held 35 cm away", r, r.last == 0 && r.turns == 0);
    r = play(900, [](int, float& d, float& a, float& l) { d = 0.16f; a = 0.004f; l = 0.061f; });
    want("16 cm", r, r.last == 0 && r.turns == 0);
    r = play(900, [](int t, float& d, float& a, float& l) { d = std::max(0.082f, 0.35f - t * 0.0006f); a = 0.004f; l = 0.061f; });
    want("brought to the right eye (8.2 cm)", r, r.last == 1 && r.turns == 1 && r.step < 0.1f);
    r = play(900, [&](int, float& d, float& a, float& l) { d = 0.12f + 0.008f * n(g); a = 0.01f + std::abs(0.004f * n(g)); l = 0.06f; });
    want("trembling around the limit of 12 cm", r, r.turns == 0 && r.lo == 1);
    r = play(300, [](int t, float& d, float& a, float& l) { d = t > 100 && t < 200 ? 0.0f : 0.09f; a = 0.004f; l = 0.061f; });
    want("the lens lost for 0.1 s", r, r.turns == 0 && r.lo == 1);
    r = play(700, [](int, float& d, float& a, float& l) { d = 0.2f; a = 0.004f; l = 0.061f; });
    want("taken away (20 cm)", r, r.last == 0 && r.turns == 1 && r.step < 0.1f);
    r = play(700, [](int, float& d, float& a, float& l) { d = 0.09f; a = 0.05f; l = 0.11f; });
    want("9 cm, but passing beside the face", r, r.last == 0 && r.turns == 0);
    r = play(700, [](int, float& d, float& a, float& l) { d = 0.09f; a = 0.0295f; l = 0.0295f; });
    want("9 cm, between the eyes", r, r.last == 0 && r.turns == 0);
    r = play(700, [](int, float& d, float& a, float& l) { d = 0.08f; a = 0.06f; l = 0.004f; });
    want("at the left eye", r, r.last == -1 && r.turns == 1);
    r = play(700, [](int, float& d, float&, float&) { d = 0; });
    want("scope put away", r, r.last == 0 && r.turns == 1);
    State::get().scope_eye_view.store(false);
    r = play(500, [](int, float& d, float& a, float& l) { d = 0.08f; a = 0.004f; l = 0.061f; });
    want("the option off", r, r.last == 0 && r.turns == 0);
    State::get().scope_eye_view.store(true);
    r = play(2500, [](int, float& d, float&, float&) { d = 0; });
    want("no scope: the view stands still, always", r, r.lo == 0 && r.hi == 0 && r.turns == 0); // [fix176]
    printf(bad ? "%d WRONG\n" : "all right\n", bad);
    return bad != 0;
}
