#pragma once
#include <windows.h>
namespace touchtoys::input {
// A named event is used as a lifetime lease, not a signal. The name exists
// while the owning process holds a handle and disappears on process exit.
class InputOwner {
    HANDLE lease_{};
    bool releaseFault_{};
public:
    InputOwner()=default;
    InputOwner(const InputOwner&)=delete;
    InputOwner& operator=(const InputOwner&)=delete;
    ~InputOwner(){Release();}
    bool Acquire(const wchar_t* name=L"Local\\TouchToys.EdgeInput.Owner.v1") noexcept {
        if(releaseFault_)return false;
        if(lease_) return true;
        auto handle=CreateEventW(nullptr,TRUE,FALSE,name);
        if(!handle) return false;
        if(GetLastError()==ERROR_ALREADY_EXISTS) { if(!CloseHandle(handle))releaseFault_=true; return false; }
        lease_=handle; return true;
    }
    bool Held() const noexcept { return lease_!=nullptr; }
    void Release() noexcept {
        if(lease_) { if(!CloseHandle(lease_))releaseFault_=true; lease_=nullptr; }
    }
    bool Released()const noexcept{return !lease_&&!releaseFault_;}
};
}
