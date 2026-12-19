using System;
using TouchAssistant.Models;
using TouchAssistant.Services;

namespace TouchAssistant.Native;

internal sealed partial class EdgeGesture
{
    private enum TopInput { Raw, Pointer, Relay }
    private sealed record TopContact(EdgeKind Edge, Win32.POINT Origin, TopInput Input,uint Id,
        long At, long Token,Core.TopPanelPull Pull);
    private TopContact? topPanelContact;
    private long nextTopPanelToken, deliveredTopPanel;
    private (EdgeKind Edge,TopInput Input,long At)? finishedTopPanel;

    // A visual panel can follow the live contact. Shortcuts/commands retain the prior
    // contact activation semantics and never get an artificial Begin/Update pair.
    private bool WantsTopPanel(EdgeKind edge)
    {
        var action=store.Value.EdgeGestures[(int)edge];
        return action.Enabled&&action.Kind==ActionKind.BuiltIn&&action.Command is "ControlCenter" or "Stage" or "Overview";
    }
    private bool TopContactMatches(TopInput input,uint id)=>topPanelContact is {} c&&c.Input==input&&c.Id==id;
    private bool StartTopPanel(EdgeKind edge,Win32.POINT point,TopInput input,uint id,bool canTap)
    {
        if(!WantsTopPanel(edge))return false;
        if(!RawTopLive||!Enabled(edge)||!InputDesktopState.CanInteract())return true;
        long now=Environment.TickCount64;
        if(finishedTopPanel is {} previous&&previous.Edge==edge&&previous.Input!=input&&now-previous.At<=150)return true;
        if(topPanelContact is {} active)
        {
            if(active.Input==input&&active.Id==id)return true;
            // Prefer the passive device stream before the panel appears, but never
            // switch input owners mid-drag or let an unrelated contact take over.
            double mergeRadius=24*Win32.Scale(active.Origin);
            if(active.Edge!=edge||input!=TopInput.Raw||active.Pull.Dragging||now-active.At>150||
               Math.Abs(point.X-active.Origin.X)>mergeRadius||Math.Abs(point.Y-active.Origin.Y)>mergeRadius)return true;
            canTap|=active.Pull.CanTap;
            point=active.Origin;
        }
        topPanelContact=new(edge,point,input,id,now,++nextTopPanelToken,new Core.TopPanelPull(point.X,point.Y,Win32.Scale(point),canTap));
        return true;
    }
    private void MoveTopPanel(TopInput input,uint id,Win32.POINT point,bool qualified=false)
    {
        if(!TopContactMatches(input,id)||topPanelContact is not {} c)return;
        var update=c.Pull.Move(point.X,point.Y,qualified);
        if(!update.Tracking)return;
        if(update.Began)EnqueueTopPanel(c,EdgePhase.Begin,0);
        EnqueueTopPanel(c,EdgePhase.Update,update.Distance);
    }
    private void EndTopPanel(TopInput input,uint id,bool cancel)
    {
        if(!TopContactMatches(input,id)||topPanelContact is not {} c)return;
        topPanelContact=null;
        finishedTopPanel=(c.Edge,c.Input,Environment.TickCount64);
        var end=c.Pull.End(cancel);
        if(end.Tap)EnqueueTopPanel(c,EdgePhase.ActivateTop,0);
        else if(end.Tracking)EnqueueTopPanel(c,end.Commit?EdgePhase.End:EdgePhase.Cancel,end.Distance,end.Commit);
    }
    private void StopTopPanel(TopInput? input=null)
    {
        if(topPanelContact is {} c&&(!input.HasValue||c.Input==input))
            EndTopPanel(c.Input,c.Id,true);
        if(!input.HasValue)finishedTopPanel=null;
    }
    private void EnqueueTopPanel(TopContact c,EdgePhase phase,double distance,bool commit=false)
    {
        int epoch=rawTopEpoch;
        dispatch.TryEnqueue(()=>{
            // A canceled, released or changed input source must not strand an
            // already-open preview, including after changing mode or locking.
            if(phase==EdgePhase.Cancel || epoch!=rawTopEpoch || !RawTopLive || !Enabled(c.Edge)||!WantsTopPanel(c.Edge)||!InputDesktopState.CanInteract()){
                if(deliveredTopPanel==c.Token){
                    deliveredTopPanel=0;
                    Swipe?.Invoke(new(c.Edge,EdgePhase.Cancel,c.Origin,distance,0){CompatibilityTopPanel=true});
                }
                return;
            }
            if(phase==EdgePhase.Begin){
                deliveredTopPanel=c.Token;
                if(tracking)Cancel();
            }else if(phase!=EdgePhase.ActivateTop&&deliveredTopPanel!=c.Token)return;
            if(phase==EdgePhase.End)deliveredTopPanel=0;
            if(phase!=EdgePhase.Update)Diagnostics.Edge($"Top {c.Input} panel {phase} edge={c.Edge}");
            Swipe?.Invoke(new(c.Edge,phase,c.Origin,distance,0){CompatibilityTopPanel=true,CommitTopPanel=commit});
        });
    }
}