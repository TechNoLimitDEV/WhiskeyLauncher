#pragma once

#include "../core/frame.hpp"

#include <cstddef>
#include <memory>
#include <string>
#include <vector>

namespace whiskey {

// Media Foundation video capture. Open/read/close must be called on the same
// capture worker thread. read() waits at most one second for a frame callback;
// device/driver shutdown itself can still block. Output is top-down BGRA8/SDR.
class MfCapture {
public:
    MfCapture();
    ~MfCapture();
    MfCapture(const MfCapture&) = delete;
    MfCapture& operator=(const MfCapture&) = delete;

    [[nodiscard]] static std::vector<std::wstring> enumerate();
    bool open(std::size_t index, std::string& error);
    bool read(Frame& out, std::string& error);
    void close() noexcept;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace whiskey
