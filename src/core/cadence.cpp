#include "cadence.hpp"
#include <algorithm>
#include <cmath>
namespace whiskey {
void Cadence::reset(){ have_previous_=false; arrivals_.clear(); unique_.clear(); w_=h_=0; }
double Cadence::fps(const std::deque<int64_t>& q) {
    return q.size()<2 || q.back()<=q.front() ? 0.0 :
        (q.size()-1)*10000000.0/(q.back()-q.front());
}
void Cadence::push(std::deque<int64_t>& q,int64_t t) {
    q.push_back(t);
    while(q.size()>2 && t-q.front()>20000000) q.pop_front();
}
Cadence::Signature Cadence::signature(const Frame& f) {
    Signature s{};
    for(size_t y=0;y<grid_h;++y) for(size_t x=0;x<grid_w;++x) {
        size_t py=(2*y+1)*f.height/(2*grid_h),px=(2*x+1)*f.width/(2*grid_w);
        for(size_t c=0;c<3;++c) s[(y*grid_w+x)*3+c]=f.bgra[(py*f.width+px)*4+c];
    }
    return s;
}
CadenceSample Cadence::observe(const Frame& f) {
    if(!f.valid()) return {FrameKind::invalid,0,fps(arrivals_),fps(unique_)};
    if(w_!=f.width||h_!=f.height||(!arrivals_.empty() && (f.pts100ns<=arrivals_.back()||f.pts100ns-arrivals_.back()>20000000))) reset();
    w_=f.width;h_=f.height;
    const auto sig=signature(f);
    double d=0;
    if(have_previous_) {
        for(size_t i=0;i<sig.size();++i) d+=std::abs(int(sig[i])-int(previous_[i]));
        d/=sig.size()*255.0;
    }
    FrameKind kind=!have_previous_?FrameKind::unique:d<0.002?FrameKind::repeated:d>0.28?FrameKind::scene_cut:FrameKind::unique;
    previous_=sig;have_previous_=true;push(arrivals_,f.pts100ns);
    if(kind!=FrameKind::repeated) push(unique_,f.pts100ns);
    // Expire old unique observations even on a static screen; this is image cadence, not game FPS.
    while(!unique_.empty() && f.pts100ns-unique_.front()>20000000) unique_.pop_front();
    return {kind,d,fps(arrivals_),fps(unique_)};
}
}
