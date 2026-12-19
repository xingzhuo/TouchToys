#pragma once
#include <windows.h>
#include <winrt/base.h>
#include <string>

namespace touchtoys::render {
// Cooperative capability, not a security boundary against same-user code.
// Event remains unsignalled until native owner positively reserves capture.
enum class GlassPermitKind{Ball,Dial,Ark,Pad,Gamepad};
inline std::wstring BallGlassPermitName(GUID token,DWORD backend,DWORD host,GlassPermitKind kind=GlassPermitKind::Ball,unsigned count=0,uint32_t generation=0,uint64_t fingerprint=0){
    wchar_t id[40]{};
    if(!backend||!host||InlineIsEqualGUID(token,GUID{})||!StringFromGUID2(token,id,40)||(kind==GlassPermitKind::Gamepad?(!generation||!fingerprint||count<1||count>8):(generation||fingerprint||(kind==GlassPermitKind::Ark?count>128:count!=0))))return {};
    return std::wstring(kind==GlassPermitKind::Gamepad?L"Local\\TouchToys.Atrium.GamepadPermit.v1.":kind==GlassPermitKind::Pad?L"Local\\TouchToys.Atrium.PadPermit.v1.":kind==GlassPermitKind::Ark?L"Local\\TouchToys.Atrium.ArkPermit.v1.":kind==GlassPermitKind::Dial?L"Local\\TouchToys.Atrium.DialPermit.v1.":L"Local\\TouchToys.Atrium.BallPermit.v1.")+id+L"."+std::to_wstring(backend)+L"."+std::to_wstring(host)+(kind==GlassPermitKind::Gamepad?L"."+std::to_wstring(generation)+L"."+std::to_wstring(count)+L"."+std::to_wstring(fingerprint):kind==GlassPermitKind::Ark?L"."+std::to_wstring(count):L"");
}
class ExternalCapturePermit {
    winrt::handle event_;
    bool fault_{};
public:
    bool Prepare(GUID token,DWORD backend,DWORD host,GlassPermitKind kind=GlassPermitKind::Ball,unsigned count=0,uint32_t generation=0,uint64_t fingerprint=0)noexcept{
        if(event_||fault_)return false;
        try{
            auto name=BallGlassPermitName(token,backend,host,kind,count,generation,fingerprint);
            if(name.empty())return false;
            SetLastError(ERROR_SUCCESS);
            winrt::handle event{CreateEventW(nullptr,TRUE,FALSE,name.c_str())};
            const auto error=GetLastError();
            if(!event||error==ERROR_ALREADY_EXISTS)return false;
            event_=std::move(event);return true;
        }catch(...){return false;}
    }
    bool Publish()noexcept{return !fault_&&event_&&SetEvent(event_.get())!=FALSE;}
    bool Revoke()noexcept{
        if(!event_)return !fault_;
        const bool reset=ResetEvent(event_.get())!=FALSE;
        const bool closed=CloseHandle(event_.detach())!=FALSE;
        if(!reset||!closed)fault_=true;
        return !fault_;
    }
    ~ExternalCapturePermit(){Revoke();}
    static winrt::handle Open(GUID token,DWORD backend,DWORD host,GlassPermitKind kind=GlassPermitKind::Ball,unsigned count=0,uint32_t generation=0,uint64_t fingerprint=0)noexcept{
        try{
            auto name=BallGlassPermitName(token,backend,host,kind,count,generation,fingerprint);
            if(!name.empty())return winrt::handle{OpenEventW(SYNCHRONIZE,FALSE,name.c_str())};
        }catch(...){}
        return {};
    }
    static bool Live(HANDLE permit,HANDLE backend,HANDLE revoked)noexcept{
        return permit&&backend&&revoked&&WaitForSingleObject(permit,0)==WAIT_OBJECT_0&&
            WaitForSingleObject(backend,0)==WAIT_TIMEOUT&&WaitForSingleObject(revoked,0)==WAIT_TIMEOUT;
    }
};
}
