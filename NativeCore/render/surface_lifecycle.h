#pragma once
namespace touchtoys::render {
// Both the restoration request and the readback must succeed.
template<class Write,class Read>
bool RestoreAffinity(unsigned long previous,Write&& write,Read&& read)noexcept{
    unsigned long current{};
    return write(previous)&&read(current)&&current==previous;
}
// A reservation outlives revocation: only the exact owner process exit
// can permit native capture admission again. All operations on owner thread.
class ExternalCaptureReservation{
    unsigned long owner_{};
public:
    bool Held()const noexcept{return owner_!=0;}
    bool Begin(unsigned long pid,bool quiescent,bool captureAvailable,bool otherGlassConfigured)noexcept{
        if(!pid||Held()||!quiescent||!captureAvailable||otherGlassConfigured)return false;
        owner_=pid;return true;
    }
    bool End(unsigned long pid,bool actualExit)noexcept{
        if(!Held()||pid!=owner_||!actualExit)return false;
        owner_=0;return true;
    }
    unsigned long Owner()const noexcept{return owner_;}
};
// Local pools may be idle while an external presentation still owns capture.
inline bool TerminalGraphicsQuiescent(bool terminal,bool localIdle,const ExternalCaptureReservation& external)noexcept{
    return terminal&&localIdle&&!external.Held();
}
enum class SurfaceTransition {Idle,Release,Create,Render,Fail};
// Invisible windows do not need capture, GPU surfaces or composition targets.
// Invalid visible surfaces retain the caller's existing fallback behavior.
constexpr SurfaceTransition SurfaceLifecycle(bool visible,bool allocated,bool valid)noexcept{
    if(!visible)return allocated?SurfaceTransition::Release:SurfaceTransition::Idle;
    if(!valid)return SurfaceTransition::Fail;
    return allocated?SurfaceTransition::Render:SurfaceTransition::Create;
}
}