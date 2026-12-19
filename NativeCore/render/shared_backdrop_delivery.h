#pragma once
#include "shared_backdrop.h"

namespace touchtoys::render {
// Values are handles in the exact consumer process, never broker-local handles.
// This is an internal contract, not an exposed IPC wire format.
struct SharedBackdropDeliveryOffer {
    SharedBackdropDescriptor descriptor;
    uint64_t texture{},frame{},revoked{};
};
class SharedBackdropDelivery {
    winrt::handle process_,frame_,revoked_;
    DWORD pid_{},thread_=GetCurrentThreadId();
    uint32_t generation_{};
    bool offered_{},revoking_{},fault_{},published_{};
    bool Owner()const noexcept{return thread_==GetCurrentThreadId();}
    bool Alive()const noexcept{return process_&&WaitForSingleObject(process_.get(),0)==WAIT_TIMEOUT;}
public:
    SharedBackdropDelivery()=default;
    SharedBackdropDelivery(const SharedBackdropDelivery&)=delete;
    SharedBackdropDelivery& operator=(const SharedBackdropDelivery&)=delete;
    ~SharedBackdropDelivery(){Revoke();}
    // Caller must verify the presentation lease, exact independently enumerated
    // HWND set, monitor and WDA_EXCLUDEFROMCAPTURE before calling.
    bool Begin(HANDLE retainedProcess,DWORD pid,uint32_t generation)noexcept{
        if(!Owner()||process_||!retainedProcess||!pid||pid==GetCurrentProcessId()||!generation||
            GetProcessId(retainedProcess)!=pid||WaitForSingleObject(retainedProcess,0)!=WAIT_TIMEOUT)return false;
        DWORD ours{},theirs{};
        if(!ProcessIdToSessionId(pid,&theirs)||!ProcessIdToSessionId(GetCurrentProcessId(),&ours)||ours!=theirs)return false;
        HANDLE copy{};
        if(!DuplicateHandle(GetCurrentProcess(),retainedProcess,GetCurrentProcess(),&copy,
            PROCESS_DUP_HANDLE|PROCESS_QUERY_LIMITED_INFORMATION|SYNCHRONIZE,FALSE,0))return false;
        winrt::handle process{copy},frame{CreateEventW(nullptr,FALSE,FALSE,nullptr)},revoked{CreateEventW(nullptr,TRUE,FALSE,nullptr)};
        if(!frame||!revoked||WaitForSingleObject(process.get(),0)!=WAIT_TIMEOUT)return false;
        process_=std::move(process);frame_=std::move(frame);revoked_=std::move(revoked);pid_=pid;generation_=generation;
        return true;
    }
    bool Live(uint32_t generation)const noexcept{
        return Owner()&&generation&&generation==generation_&&!revoking_&&!fault_&&Alive();
    }
    bool Held()const noexcept{return bool(process_);}
    DWORD OwnerPid()const noexcept{return pid_;}
    bool Exited()const noexcept{return Owner()&&process_&&WaitForSingleObject(process_.get(),0)==WAIT_OBJECT_0;}
    uint32_t Generation()const noexcept{return generation_;}
    bool Published()const noexcept{return published_;}
    // No DUPLICATE_CLOSE_SOURCE: a remote handle may have been closed/reused.
    // Partial delivery failures quarantine this channel until exact process exit.
    std::optional<SharedBackdropDeliveryOffer> Offer(const SharedBackdropOffer& local)noexcept{
        if(!Live(local.descriptor.generation)||offered_||!local.descriptor.Valid()||!local.handle)return {};
        offered_=true;
        HANDLE texture{},frame{},revoke{};
        if(!DuplicateHandle(GetCurrentProcess(),local.handle,process_.get(),&texture,0,FALSE,DUPLICATE_SAME_ACCESS)||
            !DuplicateHandle(GetCurrentProcess(),frame_.get(),process_.get(),&frame,SYNCHRONIZE,FALSE,0)||
            !DuplicateHandle(GetCurrentProcess(),revoked_.get(),process_.get(),&revoke,SYNCHRONIZE,FALSE,0)){
            fault_=true;Revoke();return {};
        }
        if(!Alive()){Revoke();return {};}
        return SharedBackdropDeliveryOffer{local.descriptor,uint64_t(UINT_PTR(texture)),uint64_t(UINT_PTR(frame)),uint64_t(UINT_PTR(revoke))};
    }
    bool Notify(uint32_t generation,BackdropTransfer result)noexcept{
        if(!Live(generation)||!offered_)return false;
        if(result==BackdropTransfer::Busy)return true;
        if(result==BackdropTransfer::Ready&&SetEvent(frame_.get())){published_=true;return true;}
        fault_=true;Revoke();return false;
    }
    bool Revoke()noexcept{
        if(!process_)return true;
        revoking_=true;
        if(!revoked_||!SetEvent(revoked_.get()))fault_=true;
        return !fault_;
    }
    // No cooperative acknowledgement can certify remote references vanished.
    // Keep the scope quarantined until the retained process actually exits.
    bool ObserveExit()noexcept{
        if(!Owner())return false;
        if(!process_)return true;
        if(WaitForSingleObject(process_.get(),0)!=WAIT_OBJECT_0)return false;
        process_.close();frame_.close();revoked_.close();pid_=0;generation_=0;offered_=revoking_=fault_=published_=false;return true;
    }
};
}
