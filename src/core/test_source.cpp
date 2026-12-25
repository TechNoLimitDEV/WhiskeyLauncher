#include "test_source.hpp"
#include <algorithm>
namespace whiskey {
Frame TestSource::make(uint32_t w,uint32_t h,uint64_t index,uint32_t signal_fps,uint32_t unique_fps) {
    if(!w||!h||w>8192||h>8192||!signal_fps||!unique_fps||unique_fps>signal_fps)
        throw std::invalid_argument("invalid test source mode");
    const auto n=index*unique_fps/signal_fps;
    Frame f{w,h,static_cast<int64_t>(index*10000000ULL/signal_fps),std::vector<uint8_t>(size_t(w)*h*4)};
    const bool cut=(n/180)%2;
    const uint32_t bx=static_cast<uint32_t>((n*12)%w);
    for(uint32_t y=0;y<h;++y) for(uint32_t x=0;x<w;++x) {
        const auto i=(size_t(y)*w+x)*4;
        const bool block=((x+w-bx)%w)<std::max(1u,w/5)&&y>h/4&&y<h*3/4;
        const bool hud=x<w/6 && y>h*5/6 && ((x/8+y/8)%2==0);
        const uint8_t stripe=((x/32+y/32+n/2)%2)?30:0;
        f.bgra[i]=hud?255:block?45:static_cast<uint8_t>(cut?190+stripe:20+stripe+y*70/h);
        f.bgra[i+1]=hud?255:block?120:static_cast<uint8_t>(cut?120+stripe:45+stripe+x*70/w);
        f.bgra[i+2]=hud?255:block?240:static_cast<uint8_t>(cut?200+stripe:55+stripe);
        f.bgra[i+3]=255;
    }
    return f;
}
}
