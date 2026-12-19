#pragma once
#include "async_drain.h"
namespace touchtoys::app {
// The OS owns the pool threads; each submitted batch owns only its captures.
// Admission failure or abandonment is sticky. The lease ends after capture
// destruction, never when the application merely publishes a result.
template<class Fn> bool SubmitOnDemandWork(AsyncDrain& drain,Fn&& fn)noexcept{
    using Work=std::decay_t<Fn>;
    static_assert(std::is_nothrow_invocable_v<Work&>);
    struct Lifetime{
        AsyncDrain::Ticket ticket;
        bool finished{};
        explicit Lifetime(AsyncDrain::Ticket t)noexcept:ticket(std::move(t)){}
        ~Lifetime(){if(finished)ticket.Complete();}
    };
    struct Batch{
        Lifetime lifetime;
        Work work;
        Batch(AsyncDrain::Ticket t,Fn&& f):lifetime(std::move(t)),work(std::forward<Fn>(f)){}
        static void CALLBACK Invoke(PTP_CALLBACK_INSTANCE,void* raw)noexcept{
            std::unique_ptr<Batch> batch(static_cast<Batch*>(raw));
            batch->work();
            batch->lifetime.finished=true;
        }
    };
    auto ticket=drain.Admit();if(!ticket)return false;
    try{
        auto* batch=new Batch(std::move(ticket),std::forward<Fn>(fn));
        if(TrySubmitThreadpoolCallback(Batch::Invoke,batch,nullptr))return true;
        delete batch;return false;
    }catch(...){return false;}
}
}
