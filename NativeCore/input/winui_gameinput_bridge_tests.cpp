#include "gameinput_source.h"
#include <cstdio>
#include <thread>
using namespace touchtoys::input;
struct Wire{uint32_t slot,connected;XINPUT_GAMEPAD pad;};
static_assert(sizeof(Wire)==20);
extern "C" __declspec(dllimport) int WINAPI TT_ControllerStartV1(HANDLE*)noexcept;
extern "C" __declspec(dllimport) int WINAPI TT_ControllerStartDetailV1(unsigned*,HRESULT*)noexcept;
extern "C" __declspec(dllimport) int WINAPI TT_ControllerTakeV1(Wire*)noexcept;
extern "C" __declspec(dllimport) int WINAPI TT_ControllerContinueV1()noexcept;
extern "C" __declspec(dllimport) int WINAPI TT_ControllerStopV1()noexcept;
int main(){
    int failures=0;
    auto check=[&](bool ok,const char* text){std::printf("%s %s\n",ok?"PASS":"FAIL",text);if(!ok)++failures;};
    Wire sample{};
    check(TT_ControllerStartV1(nullptr)==0&&TT_ControllerTakeV1(&sample)==-1&&TT_ControllerContinueV1()==-1&&TT_ControllerStopV1()==-1,"invalid and inactive ABI refused");
    ControllerEventQueue queue;
    XINPUT_GAMEPAD pressed{};pressed.wButtons=XINPUT_GAMEPAD_A;
    check(queue.Push({0,XboxSample::From({}),1})&&queue.Push({0,XboxSample::From(pressed),2})&&queue.Push({0,XboxSample::From({}),3})&&queue.Push({0,{},4}),"synthetic ordered samples queued");
    auto neutral=queue.Pop(),down=queue.Pop(),up=queue.Pop(),disconnect=queue.Pop();
    check(neutral&&down&&up&&disconnect&&neutral->sample.connected&&neutral->sample.neutral&&down->sample.raw.wButtons==XINPUT_GAMEPAD_A&&up->sample.raw.wButtons==0&&!disconnect->sample.connected&&!queue.Pop(),"neutral press release disconnect preserved");
    winrt::init_apartment();
    for(int cycle=0;cycle<2;++cycle){
        HANDLE raw{};
        const int start=TT_ControllerStartV1(&raw);
        winrt::handle wake(raw);
        if(start==0){check(!wake,"GameInput unavailable clean refusal");break;}
        if(start!=1||!wake){
            unsigned stage{};HRESULT error{};
            TT_ControllerStartDetailV1(&stage,&error);
            std::printf("GameInput startup diagnostic: stage=%u HRESULT=0x%08lX\n",stage,static_cast<unsigned long>(error));
            check(false,"GameInput start fault");break;
        }
        HANDLE duplicate{};
        check(TT_ControllerStartV1(&duplicate)==-1&&!duplicate,"second session denied");
        int wrongThread=0;
        std::thread peer([&]{wrongThread=TT_ControllerStopV1();});peer.join();
        check(wrongThread==-1,"wrong thread cannot stop owner");
        check(TT_ControllerStopV1()==1&&TT_ControllerTakeV1(&sample)==-1,"owner stops with confirmed release");
    }
    winrt::uninit_apartment();return failures?1:0;
}