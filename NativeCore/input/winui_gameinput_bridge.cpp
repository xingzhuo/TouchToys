#include "gameinput_source.h"
using namespace touchtoys::input;
namespace {
struct Session{
    DWORD thread=GetCurrentThreadId();
    winrt::handle wake{CreateEventW(nullptr,FALSE,FALSE,nullptr)};
    GameInputSource source;
    bool CloseWake()noexcept{
        const HANDLE handle=wake.detach();
        return !handle||CloseHandle(handle)!=FALSE;
    }
};
Session* session{};
bool fault{};
unsigned lastStage{};
HRESULT lastError{S_OK};
SRWLOCK lock=SRWLOCK_INIT;
struct Guard{bool held=TryAcquireSRWLockExclusive(&lock)!=FALSE;~Guard(){if(held)ReleaseSRWLockExclusive(&lock);}};
bool Owner()noexcept{return session&&session->thread==GetCurrentThreadId();}
struct Wire{uint32_t slot,connected;XINPUT_GAMEPAD pad;};
static_assert(sizeof(Wire)==20);
}
extern "C" __declspec(dllexport) int WINAPI TT_ControllerStartV1(HANDLE* wake)noexcept{
    if(wake)*wake=nullptr;
    Guard g;if(!g.held||fault||session)return -1;
    if(!wake)return 0;
    try{
        auto candidate=std::make_unique<Session>();
        if(!candidate->wake)return 0;
        if(!candidate->source.Start(nullptr,GameInputDelivery::Full,candidate->wake.get())){
            lastStage=candidate->source.StartStage();lastError=candidate->source.StartError();
            const bool wakeClosed=candidate->CloseWake();if(!candidate->source.ShutdownConfirmed()||!wakeClosed){fault=true;return -1;}
            return 0;
        }
        if(!DuplicateHandle(GetCurrentProcess(),candidate->wake.get(),GetCurrentProcess(),wake,SYNCHRONIZE,FALSE,0)){
            candidate->source.Stop();
            const bool wakeClosed=candidate->CloseWake();if(!candidate->source.ShutdownConfirmed()||!wakeClosed){fault=true;return -1;}
            return 0;
        }
        session=candidate.release();return 1;
    }catch(...){fault=true;return -1;}
}
extern "C" __declspec(dllexport) int WINAPI TT_ControllerTakeV1(Wire* value)noexcept{
    Guard g;if(!g.held||fault||!Owner()||!value)return -1;
    try{
        if(session->source.Failed())return -1;
        auto event=session->source.Pop();if(!event)return 0;
        *value={uint32_t(event->pad),event->sample.connected?1u:0u,event->sample.raw};return 1;
    }catch(...){return -1;}
}
extern "C" __declspec(dllexport) int WINAPI TT_ControllerContinueV1()noexcept{
    Guard g;if(!g.held||fault||!Owner())return -1;
    return session->source.ContinueDrain()?1:-1;
}
extern "C" __declspec(dllexport) int WINAPI TT_ControllerStopV1()noexcept{
    Guard g;if(!g.held||!Owner())return -1;
    session->source.Stop();
    const bool wakeClosed=session->CloseWake();if(!session->source.ShutdownConfirmed()||!wakeClosed)fault=true;
    delete session;session=nullptr;return fault?-1:1;
}
extern "C" __declspec(dllexport) int WINAPI TT_ControllerStartDetailV1(unsigned* stage,HRESULT* error)noexcept{
    Guard g;if(!g.held||!stage||!error)return 0;
    *stage=lastStage;*error=lastError;return 1;
}