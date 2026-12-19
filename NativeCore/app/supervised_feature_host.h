#pragma once
#include "supervisor_lifecycle.h"
#include "supervised_drain.h"
#include "shutdown_evidence.h"
#include "render_loop.h"
namespace touchtoys::app {
// Positive ACK is deliberately separate from the cleanup itself. Never
// grant input authorization on the strength of this evidence.
inline int ConfirmSupervisedExit(const LifecycleHandles& h,const ShutdownEvidence& evidence)noexcept{
    const auto owner=WaitForSingleObject(h.owner,0);
    if(owner==WAIT_OBJECT_0)return 9;
    if(owner!=WAIT_TIMEOUT||!evidence.Clean()||
       WaitForSingleObject(h.stop,0)!=WAIT_OBJECT_0||WaitForSingleObject(h.clean,0)!=WAIT_TIMEOUT)return 4;
    if(WaitForSingleObject(h.owner,0)!=WAIT_TIMEOUT)return 9;
    return SetEvent(h.clean)?0:4;
}
// Non-activating feature host: owns ONLY an empty native RenderLoop and the
// caller's drain gate. Never create Panel, writer, hooks, shell recovery,
// input registration, graphics capture or any user-visible window here.
// Caller initializes STA. Fixture callers may supply isolated async tickets.
inline int RunNonActivatingFeatureHost(const LifecycleHandles& h,AsyncDrain& drain,DWORD budget){
    if(!h.Valid()||!SameOwnerUserSession(h.owner)||
       WaitForSingleObject(h.ready,0)!=WAIT_TIMEOUT||WaitForSingleObject(h.clean,0)!=WAIT_TIMEOUT)return 2;
    ShutdownEvidence evidence;
    // These resources were never acquired in this deliberately limited host.
    for(auto part:{ShutdownPart::Relay,ShutdownPart::Actions,ShutdownPart::Taskbar,
                   ShutdownPart::ParkedWindows,ShutdownPart::TabletLease,ShutdownPart::Settings})
        evidence.Record(part,true);
    int result=4;
    {
        RenderLoop loop;
        const auto owner=WaitForSingleObject(h.owner,0),stop=WaitForSingleObject(h.stop,0);
        if(owner==WAIT_OBJECT_0)return 9;
        if(owner!=WAIT_TIMEOUT||(stop!=WAIT_TIMEOUT&&stop!=WAIT_OBJECT_0))return 2;
        bool requested=false;
        if(stop==WAIT_OBJECT_0){requested=true;result=0;}
        else{
            if(!SetEvent(h.ready))return 3;
            result=loop.Run({},nullptr,{}, {h.owner,h.stop,[&](LifecycleWake wake){
                requested=wake==LifecycleWake::StopRequested;return requested?0:9;
            }});
        }
        // WM_QUIT or any unrequested exit cannot produce a clean ACK.
        if(result!=0||!requested)return result==9?9:4;
        const auto outcome=WaitForSupervisedDrain(drain,h.owner,budget);
        if(outcome==SupervisedDrainResult::OwnerExited)return 9;
        evidence.Record(ShutdownPart::AsyncWork,outcome==SupervisedDrainResult::Drained);
        auto& graphics=loop.Host().BeginTerminalCapture(0); evidence.Record(ShutdownPart::Graphics,graphics.Status()==DrainStatus::Drained&&loop.Host().TerminalQuiescent());
    }
    // RenderLoop has been destroyed; no production resources ever acquired.
    return ConfirmSupervisedExit(h,evidence);
}
inline int RunNonActivatingFeatureProbe(const LifecycleHandles& h){
    AsyncDrain drain;
    return RunNonActivatingFeatureHost(h,drain,2000);
}
}