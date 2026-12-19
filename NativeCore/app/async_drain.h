#pragma once
#include <windows.h>
#include <memory>
#include <mutex>
#include <cstdint>
#include <utility>
#include <algorithm>
#include <type_traits>
#include <stdexcept>
namespace touchtoys::app {
enum class DrainStatus { Open, Pending, Drained, Failed, TimedOut };
// One terminal admission gate per feature process. A ticket proves that an
// admitted operation reached its explicit completion, not that it succeeded.
// No polling thread. The owner can wait on Event() plus a one-shot deadline.
class AsyncDrain {
    struct State {
        std::mutex mutex;
        HANDLE event=CreateEventW(nullptr,TRUE,FALSE,nullptr);
        unsigned pending{};
        bool closed{},failed{},timedOut{},eventReleased{};
        uint64_t deadline{};
        ~State(){if(event)CloseHandle(event);}
        void Signal()noexcept{
            if(event&&(failed||timedOut||(closed&&!pending))&&!SetEvent(event))failed=true;
        }
    };
    std::shared_ptr<State> state_=std::make_shared<State>();
public:
    class Ticket {
        std::shared_ptr<State> state_;
        friend class AsyncDrain;
        explicit Ticket(std::shared_ptr<State> s):state_(std::move(s)){}
        void End(bool completed)noexcept{
            auto s=std::move(state_);if(!s)return;
            std::lock_guard lock(s->mutex);
            if(!completed||!s->pending)s->failed=true;
            if(s->closed&&s->pending&&GetTickCount64()>=s->deadline)s->timedOut=true;
            if(s->pending)--s->pending;
            s->Signal();
        }
    public:
        Ticket()=default;
        Ticket(const Ticket&)=delete;
        Ticket& operator=(const Ticket&)=delete;
        Ticket(Ticket&& other)noexcept:state_(std::move(other.state_)){}
        Ticket& operator=(Ticket&& other)noexcept{
            if(this!=&other){End(false);state_=std::move(other.state_);}return *this;
        }
        ~Ticket(){End(false);}
        explicit operator bool()const noexcept{return bool(state_);}
        void Complete()noexcept{End(true);}
    };
    AsyncDrain()=default;
    AsyncDrain(const AsyncDrain&)=delete;
    Ticket Admit()noexcept{
        std::lock_guard lock(state_->mutex);
        if(state_->closed||state_->failed||!state_->event||state_->pending>=64){
            if(!state_->closed){state_->failed=true;state_->Signal();}
            return {};
        }
        ++state_->pending;return Ticket(state_);
    }
    void Close(uint64_t budget)noexcept{
        const auto now=GetTickCount64();
        std::lock_guard lock(state_->mutex);
        if(!state_->closed){state_->closed=true;state_->deadline=now+budget;
            if(state_->deadline<now)state_->deadline=UINT64_MAX;}
        if(!state_->event&&!state_->eventReleased)state_->failed=true;
        if(state_->pending&&now>=state_->deadline)state_->timedOut=true;
        state_->Signal();
    }
    // Nonterminal release proof for features which may later restart.
    bool IdleConfirmed()noexcept{
        std::lock_guard lock(state_->mutex);
        return !state_->pending&&!state_->failed&&!state_->timedOut&&(state_->event||state_->eventReleased);
    }
    DrainStatus Status()noexcept{
        const auto now=GetTickCount64();
        std::lock_guard lock(state_->mutex);
        if(state_->failed)return DrainStatus::Failed;
        if(state_->timedOut)return DrainStatus::TimedOut;
        if(!state_->closed)return DrainStatus::Open;
        if(!state_->pending)return DrainStatus::Drained;
        if(now>=state_->deadline){state_->timedOut=true;state_->Signal();return DrainStatus::TimedOut;}
        return DrainStatus::Pending;
    }
    // Owner-thread terminal operation: only after all waiters have returned
    // and all admitted tickets completed. A failed close stays failed.
    bool ReleaseEvent()noexcept{
        std::lock_guard lock(state_->mutex);
        if(!state_->closed||state_->pending||state_->failed||state_->timedOut)return false;
        if(state_->eventReleased)return true;
        auto event=std::exchange(state_->event,nullptr);
        if(!event||!CloseHandle(event)){state_->failed=true;return false;}
        state_->eventReleased=true;return true;
    }
    HANDLE Event()const noexcept{return state_->event;}
    DWORD RemainingMs()noexcept{
        std::lock_guard lock(state_->mutex);
        const auto now=GetTickCount64();
        if(!state_->closed||state_->failed||state_->timedOut||!state_->pending||now>=state_->deadline)return 0;
        return static_cast<DWORD>((std::min)(state_->deadline-now,uint64_t(MAXDWORD-1)));
    }
};
// A delegate owns the lease for its entire lifetime, including retained copies.
// Successful ABI removal alone does not prove the final delegate reference is gone.
class CallbackLifetime {
    AsyncDrain::Ticket ticket_;
public:
    explicit CallbackLifetime(AsyncDrain& drain):ticket_(drain.Admit()){
        if(!ticket_)throw std::runtime_error("callback lifetime admission rejected");
    }
    CallbackLifetime(const CallbackLifetime&)=delete;
    CallbackLifetime& operator=(const CallbackLifetime&)=delete;
    ~CallbackLifetime(){ticket_.Complete();}
};
template<class Fn> auto TrackedCallback(AsyncDrain& drain,Fn&& fn){
    struct State {
        CallbackLifetime lifetime; // destroyed last, after captured callback data
        std::decay_t<Fn> callback;
        State(AsyncDrain& d,Fn&& f):lifetime(d),callback(std::forward<Fn>(f)){}
    };
    auto state=std::make_shared<State>(drain,std::forward<Fn>(fn));
    return [state](auto&&... args){state->callback(std::forward<decltype(args)>(args)...);};
}
}