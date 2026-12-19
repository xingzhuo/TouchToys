#pragma once
#include <windows.h>
#include <atomic>
namespace touchtoys::input {
// Declared after OVERLAPPED and its backing buffer. Even exception/stop paths
// must keep both alive until the driver has completed the outstanding request.
class OverlappedReadGuard{
    HANDLE file_;
    OVERLAPPED& ov_;
    std::atomic_bool& fault_;
    bool pending_{};
public:
    OverlappedReadGuard(HANDLE file,OVERLAPPED& ov,std::atomic_bool& fault)noexcept:file_(file),ov_(ov),fault_(fault){}
    OverlappedReadGuard(const OverlappedReadGuard&)=delete;
    void Pending()noexcept{pending_=true;}
    void Completed()noexcept{pending_=false;}
    ~OverlappedReadGuard(){
        if(!pending_)return;
        if(!CancelIoEx(file_,&ov_)&&GetLastError()!=ERROR_NOT_FOUND)fault_=true;
        DWORD bytes{};
        do{
            if(GetOverlappedResult(file_,&ov_,&bytes,TRUE))break;
            if(HasOverlappedIoCompleted(&ov_))break;
            // Unexpected wait failure is not proof the driver released memory.
            fault_=true;Sleep(10);
        }while(true);
    }
};
}
