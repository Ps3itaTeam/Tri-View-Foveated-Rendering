// ScopeLens.hpp -- [SCOPE LENS fix161 22.12.2026] the exact lens of a scope, measured while the game runs.
//
// The lens stands still against the scope's camera (both hang on the rifle), whatever the rifle does. SuperTAA's lens_map
// pass writes what a fovea view sees around the camera's axis as a map of heights: N x N cells of CELL metres across the
// axis, in each the place along the axis of the surface nearest to the eye. In that map the lens is the smooth round
// disc at the axis: the rubber rim around it rises steeply, a hand in front is neither round nor smooth nor at the same
// place twice. Some measurements that agree make the lens (its middle, radius, place and curvature); it is measured on
// all the time, so another scope is learned by itself. Plain C++ without the engine: tests/supertaa/gpu/lens_test.cpp.
#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <vector>

namespace d3d12 {

struct ScopeLens {
    static constexpr uint32_t N = 80;           // cells per side
    static constexpr float CELL = 0.001f;       // metres
    static constexpr float H_MIN = -1.5f;       // a cell's value v: H_MIN + v * H_STEP metres along the axis
    static constexpr float H_STEP = 0.00005f;
    static constexpr uint32_t EMPTY = 0xFFFFFFFFu;

    bool valid{false};
    float x{0.0f};      // the middle, across the axis (metres; the camera's right and up)
    float y{0.0f};
    float r{0.0f};      // radius
    float h{0.0f};      // the middle, along the axis
    float gx{0.0f};     // tilt
    float gy{0.0f};
    float k{0.0f};      // bulge: height = h + gx dx + gy dy + k (dx^2 + dy^2)

    bool agrees(const ScopeLens& o) const {
        return std::abs(h - o.h) < 0.0008f && std::abs(r - o.r) < 0.0012f && std::hypot(x - o.x, y - o.y) < 0.0012f;
    }

    void blend(const ScopeLens& o, float a) {
        x += (o.x - x) * a;
        y += (o.y - y) * a;
        r += (o.r - r) * a;
        h += (o.h - h) * a;
        gx += (o.gx - gx) * a;
        gy += (o.gy - gy) * a;
        k += (o.k - k) * a;
    }

    // why the last map was no lens (for the log)
    enum Why : int { OK = 0, NOTHING_AT_AXIS, SIZE, NOT_ROUND, HALF_SEEN, NOT_SMOOTH };

    // one map -> the lens in it
    static ScopeLens measure(const uint32_t* map, Why& why) {
        ScopeLens out{};
        const auto at = [&](int cx, int cy) { return map[(size_t)cy * N + cx]; };
        const auto height = [&](int cx, int cy) { return H_MIN + (float)at(cx, cy) * H_STEP; };
        const auto pos = [](int c) { return ((float)c + 0.5f - (float)N * 0.5f) * CELL; };

        // the surface at the axis: the middle height of the cells within 4 mm
        std::vector<std::pair<float, std::pair<int, int>>> seeds{};

        for (int cy = 0; cy < (int)N; ++cy) {
            for (int cx = 0; cx < (int)N; ++cx) {
                if (at(cx, cy) != EMPTY && std::hypot(pos(cx), pos(cy)) < 0.004f) {
                    seeds.push_back({height(cx, cy), {cx, cy}});
                }
            }
        }

        if (seeds.size() < 20) {
            why = NOTHING_AT_AXIS;
            return out;
        }

        std::nth_element(seeds.begin(), seeds.begin() + (ptrdiff_t)(seeds.size() / 2), seeds.end());
        const auto start = seeds[seeds.size() / 2].second;

        // everything that goes on smoothly from there (`fit`: and lies on it)
        std::array<uint8_t, N * N> in{};
        const auto flood = [&](const ScopeLens* fit) {
            in.fill(0);
            std::vector<std::pair<int, int>> open{start};
            in[(size_t)start.second * N + start.first] = 1;

            while (!open.empty()) {
                const auto [cx, cy] = open.back();
                open.pop_back();
                const float hc = height(cx, cy);
                constexpr int DX[4]{1, -1, 0, 0};
                constexpr int DY[4]{0, 0, 1, -1};

                for (int i = 0; i < 4; ++i) {
                    const int nx = cx + DX[i];
                    const int ny = cy + DY[i];

                    if (nx < 0 || ny < 0 || nx >= (int)N || ny >= (int)N || at(nx, ny) == EMPTY || in[(size_t)ny * N + nx] != 0 ||
                        std::abs(height(nx, ny) - hc) > 0.0007f || (fit != nullptr && std::abs(height(nx, ny) - fit->height_at(pos(nx), pos(ny))) > 0.0005f)) {
                        continue;
                    }

                    in[(size_t)ny * N + nx] = 1;
                    open.push_back({nx, ny});
                }
            }
        };

        // size, middle and roundness of what is in; the least squares surface over its cells within `reach` of the middle
        float round = 0.0f;
        float rms = 0.0f;
        const auto shape = [&](float reach) {
            double n = 0, sx = 0, sy = 0, s2 = 0;

            for (int cy = 0; cy < (int)N; ++cy) {
                for (int cx = 0; cx < (int)N; ++cx) {
                    if (in[(size_t)cy * N + cx] != 0) {
                        n += 1;
                        sx += pos(cx);
                        sy += pos(cy);
                        s2 += (double)pos(cx) * pos(cx) + (double)pos(cy) * pos(cy);
                    }
                }
            }

            out.x = (float)(sx / n);
            out.y = (float)(sy / n);
            const double r2 = n * CELL * CELL / 3.14159265358979;
            out.r = (float)std::sqrt(r2);
            const double spread = s2 / n - (sx / n) * (sx / n) - (sy / n) * (sy / n);
            round = spread > 0 ? (float)(r2 / (2.0 * spread)) : 0.0f; // 1 for a disc, less for anything else

            // height = a0 + a1 u + a2 v + a3 (u^2 + v^2), u and v in centimetres
            double m[4][5]{};

            for (int pass = 0; pass < 2; ++pass) {
                double err = 0, cnt = 0;

                for (int cy = 0; cy < (int)N; ++cy) {
                    for (int cx = 0; cx < (int)N; ++cx) {
                        const double u = (pos(cx) - out.x) * 100.0;
                        const double v = (pos(cy) - out.y) * 100.0;

                        if (in[(size_t)cy * N + cx] == 0 || u * u + v * v > (double)reach * reach * 1e4) {
                            continue;
                        }

                        const double b[4]{1.0, u, v, u * u + v * v};

                        if (pass == 0) {
                            for (int i = 0; i < 4; ++i) {
                                for (int j = 0; j < 4; ++j) {
                                    m[i][j] += b[i] * b[j];
                                }

                                m[i][4] += b[i] * height(cx, cy);
                            }
                        } else {
                            const double e = height(cx, cy) - out.height_at(pos(cx), pos(cy));
                            err += e * e;
                            cnt += 1;
                        }
                    }
                }

                if (pass == 0) {
                    for (int i = 0; i < 4; ++i) {
                        int p = i;

                        for (int j = i + 1; j < 4; ++j) {
                            if (std::abs(m[j][i]) > std::abs(m[p][i])) {
                                p = j;
                            }
                        }

                        if (std::abs(m[p][i]) < 1e-12) {
                            return false;
                        }

                        for (int j = 0; j < 5; ++j) {
                            std::swap(m[i][j], m[p][j]);
                        }

                        for (int q = 0; q < 4; ++q) {
                            if (q != i) {
                                const double f = m[q][i] / m[i][i];

                                for (int j = i; j < 5; ++j) {
                                    m[q][j] -= f * m[i][j];
                                }
                            }
                        }
                    }

                    out.h = (float)(m[0][4] / m[0][0]);
                    out.gx = (float)(m[1][4] / m[1][1] * 100.0);
                    out.gy = (float)(m[2][4] / m[2][2] * 100.0);
                    out.k = (float)(m[3][4] / m[3][3] * 1e4);
                } else {
                    rms = cnt > 0 ? (float)std::sqrt(err / cnt) : 1.0f;
                }
            }

            return true;
        };

        flood(nullptr);

        if (!shape(1.0f)) {
            why = SIZE;
            return out;
        }

        // the rim goes on smoothly from the lens: grown outwards from the axis for as long as it stays on one surface
        if (rms > 0.0002f || out.r > 0.032f) {
            ScopeLens inner{};
            bool found = false;

            for (float reach = 0.005f; reach < 0.034f; reach += 0.001f) {
                // (around the axis, not the middle of what was flooded)
                const auto all = in;

                for (int cy = 0; cy < (int)N; ++cy) {
                    for (int cx = 0; cx < (int)N; ++cx) {
                        if (std::hypot(pos(cx), pos(cy)) > reach) {
                            in[(size_t)cy * N + cx] = 0;
                        }
                    }
                }

                const bool ok = shape(1.0f) && rms < 0.00012f;
                in = all;

                if (!ok) {
                    break;
                }

                inner = out;
                found = true;
            }

            if (!found) {
                why = NOT_SMOOTH;
                return out;
            }

            flood(&inner);

            if (!shape(1.0f)) {
                why = SIZE;
                return out;
            }
        }

        // how much of its edge borders on cells nothing was seen in (a lens seen past the rim, or cut by the view's edge)
        uint32_t edge = 0;
        uint32_t unseen = 0;

        for (int cy = 1; cy + 1 < (int)N; ++cy) {
            for (int cx = 1; cx + 1 < (int)N; ++cx) {
                if (in[(size_t)cy * N + cx] == 0) {
                    continue;
                }

                constexpr int DX[4]{1, -1, 0, 0};
                constexpr int DY[4]{0, 0, 1, -1};

                for (int i = 0; i < 4; ++i) {
                    if (in[(size_t)(cy + DY[i]) * N + cx + DX[i]] == 0) {
                        ++edge;
                        unseen += at(cx + DX[i], cy + DY[i]) == EMPTY ? 1u : 0u;
                    }
                }
            }
        }

        why = out.r < 0.005f || out.r > 0.032f ? SIZE
              : round < 0.97f                  ? NOT_ROUND
              : unseen * 4 > edge              ? HALF_SEEN
              : rms > 0.0003f || std::hypot(out.gx, out.gy) > 0.3f ? NOT_SMOOTH : OK;
        out.valid = why == OK;
        return out;
    }

    float height_at(float px, float py) const {
        const float u = px - x;
        const float v = py - y;
        return h + gx * u + gy * v + k * (u * u + v * v);
    }
};

// the measurements over the frames
struct ScopeLensTracker {
    static constexpr uint32_t AGREE = 5;

    ScopeLens lens{};  // what holds now (valid = learned)
    ScopeLens cand{};  // measurements in a row that agree
    uint32_t count{0};
    ScopeLens::Why why{ScopeLens::NOTHING_AT_AXIS};

    // true: the lens was learned, or is another one now
    bool add(const uint32_t* map) {
        const auto m = ScopeLens::measure(map, why);

        if (!m.valid) {
            return false; // (a hand in front, the lens out of the view: what is known stays)
        }

        if (lens.valid && lens.agrees(m)) {
            lens.blend(m, 0.1f);
            count = 0;
            return false;
        }

        if (count != 0 && cand.agrees(m)) {
            ++count;
            cand.blend(m, 1.0f / (float)count);
        } else {
            cand = m;
            count = 1;
        }

        if (count < AGREE) {
            return false;
        }

        lens = cand;
        count = 0;
        return true;
    }

    void reset() { *this = {}; }
};

} // namespace d3d12
