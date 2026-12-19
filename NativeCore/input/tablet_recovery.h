#pragma once
#include "tablet_device_identity.h"
namespace touchtoys::input {
enum class TabletRecoveryAction { NoMutation, AlreadyRestored, EnableExact, Refuse };
inline TabletRecoveryAction DecideTabletRecovery(bool intent,const TabletValidatedTarget& expected,const TabletDeviceIdentity& actual,ULONG status,ULONG problem)noexcept{
    if(!intent)return TabletRecoveryAction::NoMutation;
    if(!TabletIdEqual(expected.instance,actual.instance)||!TabletIdEqual(expected.parent,actual.parent)||
        !actual.hidClass||!actual.consumerControl||actual.systemControl)return TabletRecoveryAction::Refuse;
    if(actual.started&&actual.healthy&&(status&DN_STARTED)&&!(status&DN_HAS_PROBLEM)&&problem==0)return TabletRecoveryAction::AlreadyRestored;
    if(TabletDisabledStatus(status,problem)&&!actual.started)return TabletRecoveryAction::EnableExact;
    return TabletRecoveryAction::Refuse;
}
// The anonymous inherited event is set before every disable attempt and
// cleared only after positive restoration proof. It survives worker exit
// while the supervisor holds its handle. It is not a durable reboot journal.
class TabletMutationIntent {
    HANDLE event_{};
public:
    explicit TabletMutationIntent(HANDLE event):event_(event){}
    bool Mark()const noexcept{return event_&&SetEvent(event_)!=FALSE;}
    bool Clear()const noexcept{return event_&&ResetEvent(event_)!=FALSE;}
    bool Pending()const noexcept{return event_&&WaitForSingleObject(event_,0)==WAIT_OBJECT_0;}
    bool Known()const noexcept{if(!event_)return false;const auto r=WaitForSingleObject(event_,0);return r==WAIT_OBJECT_0||r==WAIT_TIMEOUT;}
};
inline bool RecoverTabletVolumeTarget(const TabletValidatedTarget& target,const TabletMutationIntent& intent){
    if(!intent.Known())return false;
    if(!intent.Pending())return true;
    for(unsigned retry=0;retry<3;++retry){
        auto node=TabletLocateNode(target.instance);
        auto info=node?ReadTabletDeviceIdentity(*node):std::nullopt;
        ULONG status{},problem{};
        if(!node||!info||CM_Get_DevNode_Status(&status,&problem,*node,0)!=CR_SUCCESS){Sleep(200);continue;}
        auto action=DecideTabletRecovery(true,target,*info,status,problem);
        if(action==TabletRecoveryAction::AlreadyRestored)return intent.Clear();
        if(action==TabletRecoveryAction::Refuse)return false;
        if(action==TabletRecoveryAction::EnableExact){
            if(CM_Enable_DevNode(*node,0)==CR_SUCCESS){
                for(unsigned attempt=0;attempt<5;++attempt){
                    auto fresh=TabletLocateNode(target.instance);
                    auto state=fresh?ReadTabletDeviceIdentity(*fresh):std::nullopt;
                    if(fresh&&state&&CM_Get_DevNode_Status(&status,&problem,*fresh,0)==CR_SUCCESS&&
                        DecideTabletRecovery(true,target,*state,status,problem)==TabletRecoveryAction::AlreadyRestored)return intent.Clear();
                    Sleep(100);
                }
            }
        }
        Sleep(200);
    }
    return false;
}
}