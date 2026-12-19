#pragma once
#include <windows.h>
#include <process.h>
#include <type_traits>
#include <memory>
#include <utility>
namespace touchtoys::app {
// Worker owns only its captured data. Closing the handle never cancels it.
// Reap is positive evidence of OS thread termination, not just a done flag.
class WaitableJobThread {
    HANDLE thread_{};
    bool closeFault_{};
    template<class Work> static unsigned __stdcall Entry(void* raw) noexcept {
        std::unique_ptr<Work> work(static_cast<Work*>(raw));
        (*work)();
        return 0;
    }
public:
    WaitableJobThread()=default;
    WaitableJobThread(const WaitableJobThread&)=delete;
    WaitableJobThread& operator=(const WaitableJobThread&)=delete;
    ~WaitableJobThread(){if(thread_)CloseHandle(thread_);}
    template<class Work> bool Start(Work&& work) noexcept {
        using Fn=std::decay_t<Work>;
        static_assert(std::is_nothrow_invocable_v<Fn&>);
        if(thread_||closeFault_)return false;
        try {
            auto raw=new Fn(std::forward<Work>(work));
            auto h=_beginthreadex(nullptr,0,&Entry<Fn>,raw,0,nullptr);
            if(!h){delete raw;return false;}
            thread_=reinterpret_cast<HANDLE>(h);
            return true;
        }catch(...){return false;}
    }
    bool Reap(DWORD budget=0) noexcept {
        if(closeFault_)return false;
        if(!thread_)return true;
        if(WaitForSingleObject(thread_,budget)!=WAIT_OBJECT_0)return false;
        if(!CloseHandle(thread_)){closeFault_=true;return false;}
        thread_=nullptr;return true;
    }
};
using TabletJobThread=WaitableJobThread;
}
