#pragma once
#include "frame.hpp"
#include <array>
#include <deque>
#include <cstddef>
namespace whiskey {
enum class FrameKind { unique, repeated, scene_cut, invalid };
struct CadenceSample { FrameKind kind; double difference; double input_fps; double unique_fps; };
class Cadence {
    static constexpr size_t grid_w=32, grid_h=18;
    using Signature=std::array<uint8_t,grid_w*grid_h*3>;
    Signature previous_{};
    bool have_previous_{false};
    uint32_t w_{},h_{};
    std::deque<int64_t> arrivals_,unique_;
    static double fps(const std::deque<int64_t>&);
    static void push(std::deque<int64_t>&,int64_t);
    static Signature signature(const Frame&);
public:
    void reset();
    CadenceSample observe(const Frame& frame);
};
}
