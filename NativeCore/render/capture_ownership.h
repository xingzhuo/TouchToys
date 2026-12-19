#pragma once
#include <windows.h>
#include <winrt/base.h>
#include <memory>
#include <string>

namespace touchtoys::render {
// One logical capture-pool owner across cooperating processes in this
// Windows session. More conservative than per-monitor ownership: a pool
// may capture several monitors, but another pool cannot capture at all.
// No wait, thread, or mutex recursion. The named object's existence is
// the claim, and references retained by frame delegates keep it alive.
class CaptureOwnership {
    winrt::handle guard_;
    explicit CaptureOwnership(winrt::handle guard):guard_(std::move(guard)){}
public:
    static constexpr wchar_t Name[]=L"Local\\TouchToys.Atrium.CaptureOwner.v1";
    CaptureOwnership(const CaptureOwnership&)=delete;
    CaptureOwnership& operator=(const CaptureOwnership&)=delete;
    static std::shared_ptr<CaptureOwnership> TryAcquire(const wchar_t* name=Name)noexcept{
        if(!name||!*name)return {};
        try{
            SetLastError(ERROR_SUCCESS);
            winrt::handle guard{CreateEventW(nullptr,TRUE,FALSE,name)};
            const auto error=GetLastError();
            if(!guard||error==ERROR_ALREADY_EXISTS)return {};
            return std::shared_ptr<CaptureOwnership>(new CaptureOwnership(std::move(guard)));
        }catch(...){return {};}
    }
    // If the owner cannot confirm removal, deliberately retain the OS
    // claim until process exit. Do not allow a second capture on error.
    void Poison()noexcept{if(guard_)static_cast<void>(guard_.detach());}
};
}
