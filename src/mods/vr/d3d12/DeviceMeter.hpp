// DeviceMeter.hpp -- [SCOPE KEEP fix168 22.12.2026] debug build only: how long the calls that make things on the graphics card take
// (textures and buffers, heaps, pipeline states), by every thread, so that the log can tell what a held frame was busy with.
#pragma once

#include "utility/ReleaseBuild.hpp"

#if !REVR_RELEASE
#include <d3d12.h>

#include <atomic>
#include <chrono>
#include <cstdint>
#include <format>
#include <memory>
#include <string>

#include <utility/PointerHook.hpp>

namespace d3d12 {
class DeviceMeter {
public:
    enum Kind : int { GRAPHICS_PSO = 0, COMPUTE_PSO, COMMITTED, HEAP, PLACED, KINDS };

    static DeviceMeter& get() {
        static DeviceMeter* m = new DeviceMeter{}; // (never freed: the hooks may be called to the very end)
        return *m;
    }

    // once
    void hook(ID3D12Device* device) {
        if (m_tried || device == nullptr) {
            return;
        }

        m_tried = true;
        auto** vtable = *(void***)device;
        // ID3D12Device: IUnknown 0-2, ID3D12Object 3-6, ... CreateGraphicsPipelineState 10, CreateComputePipelineState 11, ...
        // CreateCommittedResource 27, CreateHeap 28, CreatePlacedResource 29
        constexpr int INDEX[KINDS]{10, 11, 27, 28, 29};
        void* const mine[KINDS]{(void*)&graphics_pso, (void*)&compute_pso, (void*)&committed, (void*)&heap, (void*)&placed};

        for (int k = 0; k < KINDS; ++k) {
            m_original[k].store(vtable[INDEX[k]], std::memory_order_release);

            try {
                m_hooks[k] = std::make_unique<PointerHook>(&vtable[INDEX[k]], mine[k]);
            } catch (...) {
                m_hooks[k].reset();
            }
        }
    }

    // what was made since the last call
    std::string take() {
        constexpr const char* NAMES[KINDS]{"graphics pipelines", "compute pipelines", "committed resources", "heaps", "placed resources"};
        std::string text{};

        for (int k = 0; k < KINDS; ++k) {
            const auto n = m_count[k].exchange(0);
            const auto us = m_us[k].exchange(0);

            if (n != 0) {
                text += std::format("{}{} {} in {:.1f} ms", text.empty() ? "" : ", ", n, NAMES[k], (double)us / 1000.0);
            }
        }

        return text.empty() ? "nothing" : text;
    }

private:
    struct Timer {
        int kind;
        std::chrono::steady_clock::time_point t{std::chrono::steady_clock::now()};
        ~Timer() {
            auto& m = get();
            m.m_count[kind].fetch_add(1, std::memory_order_relaxed);
            m.m_us[kind].fetch_add((uint64_t)std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - t).count(), std::memory_order_relaxed);
        }
    };

    template <typename F>
    static F original(int k) { return (F)get().m_original[k].load(std::memory_order_acquire); }

    static HRESULT WINAPI graphics_pso(ID3D12Device* d, const D3D12_GRAPHICS_PIPELINE_STATE_DESC* desc, REFIID iid, void** out) {
        Timer t{GRAPHICS_PSO};
        return original<decltype(&graphics_pso)>(GRAPHICS_PSO)(d, desc, iid, out);
    }

    static HRESULT WINAPI compute_pso(ID3D12Device* d, const D3D12_COMPUTE_PIPELINE_STATE_DESC* desc, REFIID iid, void** out) {
        Timer t{COMPUTE_PSO};
        return original<decltype(&compute_pso)>(COMPUTE_PSO)(d, desc, iid, out);
    }

    static HRESULT WINAPI committed(ID3D12Device* d, const D3D12_HEAP_PROPERTIES* hp, D3D12_HEAP_FLAGS hf, const D3D12_RESOURCE_DESC* desc, D3D12_RESOURCE_STATES state,
        const D3D12_CLEAR_VALUE* clear, REFIID iid, void** out) {
        Timer t{COMMITTED};
        return original<decltype(&committed)>(COMMITTED)(d, hp, hf, desc, state, clear, iid, out);
    }

    static HRESULT WINAPI heap(ID3D12Device* d, const D3D12_HEAP_DESC* desc, REFIID iid, void** out) {
        Timer t{HEAP};
        return original<decltype(&heap)>(HEAP)(d, desc, iid, out);
    }

    static HRESULT WINAPI placed(ID3D12Device* d, ID3D12Heap* h, UINT64 offset, const D3D12_RESOURCE_DESC* desc, D3D12_RESOURCE_STATES state, const D3D12_CLEAR_VALUE* clear,
        REFIID iid, void** out) {
        Timer t{PLACED};
        return original<decltype(&placed)>(PLACED)(d, h, offset, desc, state, clear, iid, out);
    }

    bool m_tried{false};
    std::atomic<void*> m_original[KINDS]{};
    std::atomic<uint32_t> m_count[KINDS]{};
    std::atomic<uint64_t> m_us[KINDS]{};
    std::unique_ptr<PointerHook> m_hooks[KINDS]{};
};
} // namespace d3d12
#endif
