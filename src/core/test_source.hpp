#pragma once
#include "frame.hpp"
namespace whiskey {
class TestSource {
public:
    static Frame make(uint32_t w,uint32_t h,uint64_t signal_index,uint32_t signal_fps=60,uint32_t unique_fps=30);
};
}
