#pragma once
#include <cstdint>
#include <cstddef>
#include <vector>
#include <limits>
#include <stdexcept>
namespace whiskey {
struct Frame {
    uint32_t width{}, height{};
    int64_t pts100ns{};
    std::vector<uint8_t> bgra;
    bool valid() const noexcept {
        return width && height && width <= 8192 && height <= 8192 &&
            bgra.size() == static_cast<size_t>(width) * height * 4;
    }
};
}
