#pragma once

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <cstdint>
#include <memory>
#include <string>
#include "../../core/frame.hpp"

namespace whiskey {

// One synchronous frame in flight, with persistent texture/upload allocations.
// Render and resize must be called on the window/render thread.
class Dx12Renderer {
public:
    Dx12Renderer();
    ~Dx12Renderer();
    Dx12Renderer(const Dx12Renderer&) = delete;
    Dx12Renderer& operator=(const Dx12Renderer&) = delete;

    bool initialize(HWND window, std::string& error);
    bool render(const Frame& frame, float sharpen, float contrast,
                float saturation, bool bypass, std::string& error);
    bool resize(std::uint32_t width, std::uint32_t height, std::string& error);
    // GPU copy and fullscreen draw duration; excludes HDMI and CPU wait.
    double gpu_ms() const;
    std::wstring adapter_name() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace whiskey
