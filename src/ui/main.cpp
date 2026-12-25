#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <shellapi.h>
#include <atomic>
#include <algorithm>
#include <exception>
#include <iomanip>
#include <chrono>
#include <cmath>
#include <cwchar>
#include <mutex>
#include <optional>
#include <sstream>
#include <string>
#include <thread>
#include "../core/cadence.hpp"
#include "../core/latest_frame.hpp"
#include "../core/test_source.hpp"
#include "../capture/mf_capture.hpp"
#include "../renderer/dx12/dx12_renderer.hpp"

namespace {
using namespace whiskey;
using namespace std::chrono;
constexpr UINT menu_bypass=100,menu_original=101,menu_cinematic=102,menu_performance=103,menu_fullscreen=104,menu_exit=105;
struct Profile { const wchar_t* name; float sharpen,contrast,saturation; };
constexpr Profile profiles[]={{L"Rockstar Original+",0.18f,1.0f,1.0f},{L"Vice City Cinematic",0.15f,1.10f,1.06f},{L"Performance 120 (spatial only)",0.0f,1.0f,1.0f}};
struct WindowState {
    bool fullscreen{},bypass{},resize{},minimized{};
    unsigned profile{};
    WINDOWPLACEMENT saved{sizeof(WINDOWPLACEMENT)};
    HMENU menu{};
};
std::wstring wide(const std::string& str){
    if(str.empty()) return {};
    int n=MultiByteToWideChar(CP_UTF8,0,str.data(),int(str.size()),nullptr,0);
    if(n<=0) return {str.begin(),str.end()};
    std::wstring out(n,L'\0'); MultiByteToWideChar(CP_UTF8,0,str.data(),int(str.size()),out.data(),n);return out;
}
void fullscreen(HWND hwnd,WindowState& s){
    if(!s.fullscreen){
        GetWindowPlacement(hwnd,&s.saved);
        MONITORINFO mi{sizeof(mi)};
        GetMonitorInfoW(MonitorFromWindow(hwnd,MONITOR_DEFAULTTONEAREST),&mi);
        SetMenu(hwnd,nullptr);
        SetWindowLongPtrW(hwnd,GWL_STYLE,WS_POPUP|WS_VISIBLE);
        SetWindowPos(hwnd,HWND_TOP,mi.rcMonitor.left,mi.rcMonitor.top,mi.rcMonitor.right-mi.rcMonitor.left,
            mi.rcMonitor.bottom-mi.rcMonitor.top,SWP_FRAMECHANGED|SWP_NOOWNERZORDER);
    }else{
        SetWindowLongPtrW(hwnd,GWL_STYLE,WS_OVERLAPPEDWINDOW|WS_VISIBLE); SetMenu(hwnd,s.menu);
        SetWindowPlacement(hwnd,&s.saved);
        SetWindowPos(hwnd,nullptr,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE|SWP_NOZORDER|SWP_FRAMECHANGED);
    }
    s.fullscreen=!s.fullscreen;
}
LRESULT CALLBACK WindowProc(HWND hwnd,UINT m,WPARAM wp,LPARAM lp){
    auto* s=reinterpret_cast<WindowState*>(GetWindowLongPtrW(hwnd,GWLP_USERDATA));
    switch(m){
    case WM_NCCREATE: {
        auto* cs=reinterpret_cast<CREATESTRUCTW*>(lp);
        SetWindowLongPtrW(hwnd,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(cs->lpCreateParams)); break;
    }
    case WM_SIZE:if(s){s->resize=true;s->minimized=wp==SIZE_MINIMIZED;}return 0;
    case WM_ERASEBKGND:return 1;
    case WM_KEYDOWN:
        if(s && !(lp&(1L<<30))){
            if(wp==VK_F2){s->bypass=!s->bypass;return 0;}
            if(wp==VK_F11){fullscreen(hwnd,*s);return 0;}
            if(wp==VK_F3){s->profile=(s->profile+1)%3;return 0;}
            if(wp==VK_ESCAPE&&s->fullscreen){fullscreen(hwnd,*s);return 0;}
        }break;
    case WM_COMMAND:
        if(s) switch(LOWORD(wp)){
            case menu_bypass:s->bypass=!s->bypass;return 0;
            case menu_original:s->profile=0;return 0;
            case menu_cinematic:s->profile=1;return 0;
            case menu_performance:s->profile=2;return 0;
            case menu_fullscreen:fullscreen(hwnd,*s);return 0;
            case menu_exit:DestroyWindow(hwnd);return 0;
        }break;
    case WM_DESTROY: PostQuitMessage(0);return 0;
    }
    return DefWindowProcW(hwnd,m,wp,lp);
}
struct Metrics {
    double input{},unique{};
    uint64_t repeats{},cuts{};
    std::wstring state=L"Starting";
};
struct Source {
    LatestFrame latest;
    std::mutex mx;
    Metrics metrics;
    std::jthread worker;
    void status(std::wstring v){std::scoped_lock l(mx);metrics.state=std::move(v);metrics.input=metrics.unique=0;}
    Metrics snapshot(){std::scoped_lock l(mx);return metrics;}
    void start(std::optional<size_t> device){
        worker=std::jthread([this,device](std::stop_token stop){
            try{
                Cadence cadence;
                auto publish=[&](Frame&& f){
                    auto c=cadence.observe(f);
                    if(c.kind==FrameKind::invalid) return;
                    {std::scoped_lock l(mx);metrics.input=c.input_fps;metrics.unique=c.unique_fps;
                     metrics.repeats+=c.kind==FrameKind::repeated;metrics.cuts+=c.kind==FrameKind::scene_cut;
                     metrics.state=device?L"Capture active":L"Synthetic test 30 unique / 60 signal";}
                    latest.publish(std::move(f));
                };
                if(!device){
                    auto start=steady_clock::now();uint64_t i=0;
                    while(!stop.stop_requested()){
                        publish(TestSource::make(640,360,i++));
                        std::this_thread::sleep_until(start+nanoseconds(i*1000000000ULL/60));
                        const auto elapsed=duration_cast<nanoseconds>(steady_clock::now()-start).count();
                        if(elapsed>0) i=std::max(i,static_cast<uint64_t>(elapsed)*60/1000000000);
                    }
                }else{
                    while(!stop.stop_requested()){
                        MfCapture capture;std::string err;
                        if(capture.open(*device,err)){
                            cadence.reset();status(L"Waiting for HDMI");
                            while(!stop.stop_requested()){
                                Frame f;
                                if(!capture.read(f,err)) break;
                                publish(std::move(f));
                            }
                            capture.close();
                        }
                        if(stop.stop_requested())break;
                        status(L"Capture disconnected: "+wide(err)+L" (retrying)");
                        for(int i=0;i<20&&!stop.stop_requested();++i)std::this_thread::sleep_for(milliseconds(50));
                    }
                }
            }catch(const std::exception& e){status(L"Source error: "+wide(e.what()));}
        });
    }
};
}
int WINAPI wWinMain(HINSTANCE instance,HINSTANCE,LPWSTR,int show){
    using namespace whiskey;
    std::optional<size_t> device;
    int argc=0;LPWSTR* argv=CommandLineToArgvW(GetCommandLineW(),&argc);
    bool list=false,bad=false;
    if(argv){
        for(int i=1;i<argc;++i){
            if(wcscmp(argv[i],L"--list")==0)list=true;
            else if(wcscmp(argv[i],L"--test")==0)device.reset();
            else if(wcscmp(argv[i],L"--capture")==0&&i+1<argc){
                try{std::wstring s=argv[++i];size_t pos=0;auto v=std::stoull(s,&pos);if(pos!=s.size()||s[0]==L'-')bad=true;else device=size_t(v);}catch(...){bad=true;}
            }else bad=true;
        }
        LocalFree(argv);
    }
    if(bad){MessageBoxW(nullptr,L"Usage: Whiskey.exe [--test | --capture INDEX | --list]",L"Whiskey",MB_OK|MB_ICONINFORMATION);return 2;}
    if(list){
        std::wostringstream msg;auto names=MfCapture::enumerate();
        for(size_t i=0;i<names.size();++i)msg<<i<<L": "<<names[i]<<L"\n";
        if(names.empty())msg<<L"No capture devices detected.";
        MessageBoxW(nullptr,msg.str().c_str(),L"Whiskey capture devices",MB_OK);return 0;
    }
    WindowState state;
    WNDCLASSEXW wc{sizeof(wc)};wc.lpfnWndProc=WindowProc;wc.hInstance=instance;
    wc.hCursor=LoadCursorW(nullptr,IDC_ARROW);wc.lpszClassName=L"WhiskeyWindow";
    if(!RegisterClassExW(&wc))return 1;
    state.menu=CreateMenu(); HMENU graphics=CreatePopupMenu();
    AppendMenuW(graphics,MF_STRING,menu_original,L"Rockstar Original+");
    AppendMenuW(graphics,MF_STRING,menu_cinematic,L"Vice City Cinematic");
    AppendMenuW(graphics,MF_STRING,menu_performance,L"Performance (spatial)");
    AppendMenuW(state.menu,MF_POPUP,reinterpret_cast<UINT_PTR>(graphics),L"Profiles");
    AppendMenuW(state.menu,MF_STRING,menu_bypass,L"Before/After (F2)");
    AppendMenuW(state.menu,MF_STRING,menu_fullscreen,L"Fullscreen (F11)");
    AppendMenuW(state.menu,MF_STRING,menu_exit,L"Exit");
    HWND hwnd=CreateWindowExW(0,wc.lpszClassName,L"Whiskey | Console graphics enhancement",
        WS_OVERLAPPEDWINDOW,CW_USEDEFAULT,CW_USEDEFAULT,1280,760,nullptr,state.menu,instance,&state);
    if(!hwnd)return 1;
    Dx12Renderer renderer;std::string error;
    if(!renderer.initialize(hwnd,error)){MessageBoxW(hwnd,wide(error).c_str(),L"Whiskey DX12 error",MB_OK|MB_ICONERROR);DestroyWindow(hwnd);return 1;}
    ShowWindow(hwnd,show);
    Source source;source.start(device);
    bool running=true;uint64_t count=0;double output_fps=0;auto last=steady_clock::now();
    std::optional<Frame> image;
    while(running){
        MSG msg;while(PeekMessageW(&msg,nullptr,0,0,PM_REMOVE)){
            if(msg.message==WM_QUIT){running=false;break;}TranslateMessage(&msg);DispatchMessageW(&msg);
        }
        if(!running)break;
        if(state.resize&&!state.minimized){
            RECT rc{};GetClientRect(hwnd,&rc);
            state.resize=false;
            if(rc.right>0&&rc.bottom>0&&!renderer.resize(uint32_t(rc.right),uint32_t(rc.bottom),error)){
                MessageBoxW(hwnd,wide(error).c_str(),L"Resize error",MB_OK|MB_ICONERROR);running=false;break;
            }
        }
        if(auto fresh=source.latest.take())image=std::move(fresh);
        if(image&&!state.minimized){
            const auto& p=profiles[state.profile];
            if(!renderer.render(*image,p.sharpen,p.contrast,p.saturation,state.bypass,error)){
                MessageBoxW(hwnd,wide(error).c_str(),L"Rendering error",MB_OK|MB_ICONERROR);break;
            }
            ++count;
        }else Sleep(10);
        auto now=steady_clock::now();auto dt=duration<double>(now-last).count();
        if(dt>=1.0){
            output_fps=count/dt;count=0;last=now;
            const auto m=source.snapshot();std::wostringstream title;
            title.precision(1);title<<std::fixed<<L"Whiskey | "<<m.state<<L" | "<<profiles[state.profile].name
                <<L" | "<<(state.bypass?L"Before":L"After")<<L" | signal "<<m.input<<L" / unique "<<m.unique
                <<L" / present calls "<<output_fps<<L" FPS | GPU ";
            if(renderer.gpu_ms()>0)title<<renderer.gpu_ms()<<L" ms";else title<<L"n/a";
            title<<L" | dropped "<<source.latest.dropped();
            if(image)title<<L" | "<<image->width<<L"x"<<image->height;
            title<<L" | "<<renderer.adapter_name();
            SetWindowTextW(hwnd,title.str().c_str());
        }
    }
    source.worker.request_stop();if(source.worker.joinable())source.worker.join();
    if(IsWindow(hwnd))DestroyWindow(hwnd);
    if(state.fullscreen&&state.menu)DestroyMenu(state.menu);
    return 0;
}
