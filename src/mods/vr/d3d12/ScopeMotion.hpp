// ScopeMotion.hpp -- [SCOPE PICTURE fix165 22.12.2026] how the picture in a scope's lens moves from frame to frame.
//
// The lens shows the finished picture of the scope's own camera, laid flat on the glass: a point s of the lens (metres
// from its middle) shows what lies at the tangent k * s of that camera. When the camera turns, what the lens shows moves
// by the turn / k, whatever the glass itself does. Two things are not known beforehand and are learned while the game
// runs, from the shifts SuperTAA's lens passes measure in the picture itself:
//   share  how much of the camera's picture the visible glass shows (k = share * tangent of half the field of view / radius;
//          0.80 for the first scope measured)
//   lag    whether the glass shows the picture of this frame or of the one before (one before, as measured)
// Plain C++ without the engine: tests/supertaa/gpu/scope_picture_test.cpp.
#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace d3d12 {

// where the scope's camera stood in one frame
struct ScopeView {
    int64_t frame{-1};
    float side[3]{};
    float up[3]{};
    float dir[3]{};
    float tan_half{0.0f}; // tangent of half its field of view (0 = not known)
};

struct ScopeMotion {
    static constexpr float SHARE = 0.80f;
    static constexpr int LAGS = 2;

    // a tangent (x, y, 1) of the picture now -> of the earlier one: (x, y, 1) * m, divided by its third part
    struct Step {
        bool valid{false};
        float m[3][3]{{1, 0, 0}, {0, 1, 0}, {0, 0, 1}};
        float k{0.0f};      // tangent per metre of glass, now ...
        float k_prev{0.0f}; // ... and in the earlier frame (another zoom)
    };

    // one measured shift, taken from the GPU some frames after `step` was made
    struct Sample {
        bool valid{false};
        float turn[LAGS][2]{}; // the shift each lag would give, as tangents
        float tan_half{0.0f};
        float radius{0.0f};
    };

    float share{SHARE};
    int lag{1};

    static void turn(const ScopeView& now, const ScopeView& before, float m[3][3]) {
        const float* a[3]{now.side, now.up, now.dir};
        const float* b[3]{before.side, before.up, before.dir};

        for (int i = 0; i < 3; ++i) {
            for (int j = 0; j < 3; ++j) {
                m[i][j] = a[i][0] * b[j][0] + a[i][1] * b[j][1] + a[i][2] * b[j][2];
            }
        }
    }

    float k_of(float tan_half, float radius) const { return tan_half > 0.0f && radius > 0.0f ? share * tan_half / radius : 0.0f; }

    // from the picture of frame `now` to the one of frame `before`; `view(frame)` gives the camera of a frame (frame < 0: not known)
    template <typename F>
    Step step(F&& view, int64_t now, int64_t before, float radius, Sample* sample = nullptr) const {
        Step s{};
        const ScopeView a = view(now - lag);
        const ScopeView b = view(before - lag);
        const ScopeView shown = a.frame >= 0 ? a : view(now);
        s.k = s.k_prev = k_of(shown.tan_half, radius);

        if (a.frame >= 0 && b.frame >= 0 && s.k > 0.0f) {
            turn(a, b, s.m);
            s.k_prev = k_of(b.tan_half, radius);
            s.valid = s.k_prev > 0.0f && s.m[2][2] > 0.5f;
        }

        if (sample != nullptr) {
            *sample = {};
            sample->tan_half = shown.tan_half;
            sample->radius = radius;
            sample->valid = s.valid && std::abs(s.k / (std::max)(s.k_prev, 1e-6f) - 1.0f) < 1e-3f;

            for (int l = 0; l < LAGS; ++l) {
                const ScopeView c = view(now - l);
                const ScopeView d = view(before - l);
                float m[3][3]{};

                if (c.frame < 0 || d.frame < 0) {
                    sample->valid = false;
                    break;
                }

                turn(c, d, m);
                sample->turn[l][0] = m[2][0] / m[2][2];
                sample->turn[l][1] = m[2][1] / m[2][2];
            }
        }

        return s;
    }

    // the shift that was found for a sample: metres on the glass. The errors are in the shifts (the lens trembles by parts
    // of a pixel far from the world's middle), so the shifts are fitted to the turns.
    void learn(const Sample& s, float dx, float dy) {
        if (!s.valid || s.tan_half <= 0.0f || s.radius <= 0.0f || !std::isfinite(dx + dy)) {
            return;
        }

        const float unit = s.tan_half / s.radius; // (as if share were 1)
        const float x = dx * unit;
        const float y = dy * unit;
        float most = 0.0f;

        for (int l = 0; l < LAGS; ++l) {
            most = (std::max)(most, std::hypot(s.turn[l][0], s.turn[l][1]));
        }

        if (most < 0.0002f || most > 0.05f) {
            return; // (next to still, or a jump)
        }

        m_dd = m_dd * KEEP + x * x + y * y;

        for (int l = 0; l < LAGS; ++l) {
            m_tt[l] = m_tt[l] * KEEP + s.turn[l][0] * s.turn[l][0] + s.turn[l][1] * s.turn[l][1];
            m_td[l] = m_td[l] * KEEP + s.turn[l][0] * x + s.turn[l][1] * y;
        }

        if (++m_count < 12) {
            return;
        }

        const auto fit = [&](int l) { return m_tt[l] * m_dd > 0.0f && m_td[l] > 0.0f ? m_td[l] * m_td[l] / (m_tt[l] * m_dd) : 0.0f; }; // (correlation squared)
        int best = lag;

        for (int l = 0; l < LAGS; ++l) {
            if (fit(l) > fit(best) + 0.10f) {
                best = l; // (clearly better only: at an even turn both say the same)
            }
        }

        if (fit(best) > 0.6f && m_tt[best] > 4e-6f) {
            lag = best;
            share += 0.2f * (std::clamp(m_tt[best] / m_td[best], 0.3f, 1.6f) - share);
        }
    }

    void reset() { *this = {}; }

private:
    static constexpr float KEEP = 0.99f;
    float m_dd{0.0f};
    float m_tt[LAGS]{};
    float m_td[LAGS]{};
    uint32_t m_count{0};
};

} // namespace d3d12
