#pragma once
#include <windows.h>
#include <thread>
namespace touchtoys::input {
// The native thread handle is signalled only once the entry has returned.
// On timeout the caller retains the entire owner; no detach or forced kill.
inline bool JoinWithin(std::thread& worker,DWORD budget)noexcept{
    if(!worker.joinable())return true;
    if(WaitForSingleObject(worker.native_handle(),budget)!=WAIT_OBJECT_0)return false;
    try{worker.join();return true;}catch(...){return false;}
}
}
