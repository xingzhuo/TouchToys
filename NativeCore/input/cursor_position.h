#pragma once
#include <windows.h>
#include <optional>
#include <atomic>
namespace touchtoys::input {
inline bool SameCursorPoint(POINT a,POINT b)noexcept{return a.x==b.x&&a.y==b.y;}
// No relocation if the pointer has already left the pad. Re-read immediately
// before writing; do not retry if the user moves during the operation.
template<class Allowed,class Read,class Inside,class Target,class Write>
bool RelocatePadCursor(Allowed allowed,Read read,Inside inside,Target target,Write write)noexcept{
    if(!allowed())return false;
    const auto before=read();if(!before)return false;
    if(!inside(*before))return true;
    const auto destination=target(*before);
    if(!destination||inside(*destination)||!allowed())return false;
    const auto current=read();if(!current)return false;
    if(!inside(*current))return true;
    if(!SameCursorPoint(*before,*current)||!allowed()||!write(*destination)||!allowed())return false;
    const auto after=read();return after&&SameCursorPoint(*after,*destination)&&allowed();
}
inline std::atomic_bool PadCursorFault{};
inline bool PadCursorReleaseConfirmed()noexcept{return !PadCursorFault.load();}
inline void RecordPadCursor(bool clean)noexcept{if(!clean)PadCursorFault.store(true);}
}
