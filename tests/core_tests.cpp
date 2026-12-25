#include "core/cadence.hpp"
#include "core/test_source.hpp"
#include "core/latest_frame.hpp"
#include <cmath>
#include <iostream>
#include <stdexcept>
using namespace whiskey;
void require(bool v,const char* why){if(!v) throw std::runtime_error(why);}
int main(){
    Cadence c; unsigned repeats=0, unique=0;
    for(unsigned i=0;i<120;++i){
        auto f=TestSource::make(320,180,i);
        require(f.valid(),"test image validity"); auto s=c.observe(f);
        if(s.kind==FrameKind::repeated)++repeats;else ++unique;
        if(i==119){require(std::abs(s.input_fps-60)<0.1,"capture FPS");require(std::abs(s.unique_fps-30)<0.2,"unique FPS");}
    }
    require(repeats==60&&unique==60,"duplicated 30->60 cadence");
    auto f=TestSource::make(320,180,120);
    for(size_t i=0;i<f.bgra.size();i+=4) f.bgra[i]=f.bgra[i+1]=f.bgra[i+2]=255;
    require(c.observe(f).kind==FrameKind::scene_cut,"scene cut");
    f.pts100ns=0;require(c.observe(f).kind==FrameKind::unique,"negative clock reset");
    require(c.observe(Frame{}).kind==FrameKind::invalid,"invalid frame");
    LatestFrame m;m.publish(TestSource::make(32,32,1));m.publish(TestSource::make(32,32,2));
    require(m.dropped()==1&&m.take()->pts100ns==333333&&!m.take(),"latest mailbox");
    bool invalid=false;try{(void)TestSource::make(0,32,0);}catch(const std::invalid_argument&){invalid=true;}
    require(invalid,"input validation");
    std::cout<<"All 7 core scenarios passed\n";
}
