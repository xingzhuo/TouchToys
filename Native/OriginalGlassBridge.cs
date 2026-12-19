using System;
using System.Runtime.InteropServices;
using System.Threading;
using Microsoft.UI.Dispatching;
using Microsoft.Win32.SafeHandles;
using TouchAssistant.Core;
using System.Collections.Generic;

namespace TouchAssistant.Native;

// Explicitly scoped to the isolated original Ball host; ordinary UI never
// loads the rendering DLL. All native calls execute on the HWND owner thread.
internal sealed class OriginalGlassBridge {
    private const string Library="TouchToysOriginalGlassBridge.dll";
    [StructLayout(LayoutKind.Sequential)]
    internal struct Shape {
        internal float Left,Top,Right,Bottom,Radius,Opacity;
    }
    [StructLayout(LayoutKind.Sequential)]
    internal struct Wheel {
        internal float X,Y,Scale,Progress,Visibility;
    }
    [DllImport(Library,ExactSpelling=true)]
    private static extern int TT_BallGlassUpdateWheelV1(in Shape shape,in Wheel wheel,int width,int height,byte[]? pixels,nuint bytes);
    [DllImport(Library,ExactSpelling=true)]
    private static extern int TT_BallGlassAttachV1(nint hwnd,in Guid token,uint backendPid,in BallGlassStyle style,in Shape shape,int width,int height,byte[]? pixels,nuint bytes,out nint wake);
    [StructLayout(LayoutKind.Sequential)]
    private struct SharedDescriptor{
        internal uint Width,Height,Generation,AdapterLow;
        internal int AdapterHigh;
    }
    [StructLayout(LayoutKind.Sequential)]
    private struct SharedMonitor{internal int Left,Top,Right,Bottom;}
    [DllImport(Library,ExactSpelling=true)]
    private static extern int TT_BallGlassPrepareSharedV1(nint hwnd);
    [DllImport(Library,ExactSpelling=true)]
    private static extern int TT_BallGlassUnprepareSharedV1(nint hwnd);
    [DllImport(Library,ExactSpelling=true)]
    private static extern int TT_BallGlassAttachSharedV1(nint hwnd,in Guid token,uint backendPid,in SharedDescriptor descriptor,in SharedMonitor bounds,
        nint texture,nint revoked,in BallGlassStyle style,in Shape shape,int width,int height,byte[]? pixels,nuint bytes,out nint wake);
    [DllImport(Library,ExactSpelling=true)]
    private static extern int TT_BallGlassUpdateV1(in Shape shape,int width,int height,byte[]? pixels,nuint bytes);
    [DllImport(Library,ExactSpelling=true)]
    private static extern int TT_BallGlassRenderV1();
    [DllImport(Library,ExactSpelling=true)]
    private static extern int TT_BallGlassCloseV1();
    [DllImport(Library,ExactSpelling=true)]
    private static extern int TT_ArkGlassBeginV1(in Guid token,uint backendPid,uint bubbleCount,in BallGlassStyle style,out nint wake);
    [DllImport(Library,ExactSpelling=true)]
    private static extern int TT_ArkGlassAttachNodeV1(uint index,nint hwnd,in Shape shape,int width,int height,byte[]? pixels,nuint bytes);
    [DllImport(Library,ExactSpelling=true)]
    private static extern int TT_ArkGlassUpdateNodeV1(uint index,nint hwnd,in Shape shape,int width,int height,byte[]? pixels,nuint bytes);
    [DllImport(Library,ExactSpelling=true)]
    private static extern int TT_ArkGlassDetachNodeV1(uint index,nint hwnd);
    [DllImport(Library,ExactSpelling=true)]
    private static extern int TT_ArkGlassRenderV1();
    [DllImport(Library,ExactSpelling=true)]
    private static extern int TT_ArkGlassWakeV1();
    [DllImport(Library,ExactSpelling=true)]
    private static extern int TT_ArkGlassCloseV1();
    [DllImport(Library,ExactSpelling=true)]
    private static extern int TT_GamepadGlassBeginV1(in Guid token,uint backendPid,uint generation,in BallGlassStyle style,out nint wake);
    [DllImport(Library,ExactSpelling=true)]
    private static extern int TT_GamepadGlassNodeV1(nint hwnd,in GamepadGlassGeometry shape,int width,int height,byte[]? pixels,nuint bytes);
    private bool ark,gamepad;
    private sealed class FrameWait:WaitHandle{
        internal FrameWait(nint handle){SafeWaitHandle=new SafeWaitHandle(handle,true);}
    }
    private readonly DispatcherQueue queue;
    private readonly Func<bool> live;
    private readonly Action failed;
    private readonly Action presented;
    private FrameWait? frame,sharedFrame,sharedRevoked;
    private RegisteredOneShot? registration,sharedRegistration,revokeRegistration;
    private readonly AsyncWorkLifetime callbacks=new();
    private static readonly List<OriginalGlassBridge> uncertainRetirement=new();
    private bool closed,attached,failedState,firstPresented,started;
    private int stopped,frameWidth,frameHeight;
    internal bool AwaitingPresent=>attached&&!firstPresented;
    internal OriginalGlassBridge(DispatcherQueue queue,Func<bool> live,Action failed,Action presented){
        this.queue=queue;this.live=live;this.failed=failed;this.presented=presented;
    }
    private void RequireOwner(){
        if(!queue.HasThreadAccess)throw new InvalidOperationException("Original glass requires the window owner thread.");
    }
    private static bool ValidFrame(int width,int height,byte[]? pixels)=>width is >0 and <=4096&&height is >0 and <=4096&&
        (long)width*height*4<=16*1024*1024&&(pixels==null||(long)width*height*4==pixels.LongLength);
    // 0 = clean refusal, 1 = attached (still hidden), -1 = fatal/close host.
    // No fallback on uncertain native cleanup.
    internal int Attach(nint hwnd,Guid token,uint backendPid,BallGlassStyle style,Shape shape,int width,int height,byte[]? pixels){
        RequireOwner();
        if(closed||attached||failedState||!live()||token==Guid.Empty||backendPid==0||!ValidFrame(width,height,pixels))return 0;
        try{
            int result=TT_BallGlassAttachV1(hwnd,in token,backendPid,in style,in shape,width,height,pixels,(nuint)(pixels?.Length??0),out nint wake);
            if(result==0)return 0;
            attached=true;
            if(result!=1||wake==0){failedState=true;return -1;}
            frame=new FrameWait(wake);frameWidth=width;frameHeight=height;
            return 1;
        }catch(DllNotFoundException){return 0;}catch(EntryPointNotFoundException){return 0;}
        catch{failedState=true;return -1;}
    }
    [DllImport(Library,ExactSpelling=true)]private static extern ulong TT_BallGlassPrepareSharedDetailV1();
    internal static string SharedPreparationDetail{
        get{try{
            ulong v=TT_BallGlassPrepareSharedDetailV1();
            return $"stage={(uint)v}, detail={(uint)(v>>32)}";
        }catch{return "bridge diagnostic unavailable";}}
    }
    internal static int PrepareSharedWindow(nint hwnd){
        try{return TT_BallGlassPrepareSharedV1(hwnd);}
        catch(DllNotFoundException){return 0;}catch(EntryPointNotFoundException){return 0;}catch{return -1;}
    }
    internal static bool UnprepareSharedWindow(nint hwnd){
        try{if(TT_BallGlassUnprepareSharedV1(hwnd)==1)return true;}catch{}Win32.RecordGraphicsReleaseFailure();return false;
    }
    // Only called for an offer from the independently verified native pipe.
    // Synthetic protocol fixtures never enter this path.
    internal static void DiscardSharedOffer(NativeSettingsClient.SharedBackdropOffer offer){
        using var texture=new SafeWaitHandle((nint)offer.Texture,true);
        using var frame=new SafeWaitHandle((nint)offer.Frame,true);
        using var revoked=new SafeWaitHandle((nint)offer.Revoked,true);
    }
    internal int AttachShared(nint hwnd,Guid token,uint backendPid,NativeSettingsClient.SharedBackdropOffer offer,Shape shape,int width,int height,byte[]? pixels){
        RequireOwner();
        using var texture=new SafeWaitHandle((nint)offer.Texture,true);
        if(closed||attached||failedState||!live()||token==Guid.Empty||backendPid==0||!ValidFrame(width,height,pixels)){
            using var droppedFrame=new SafeWaitHandle((nint)offer.Frame,true);
            using var droppedRevoke=new SafeWaitHandle((nint)offer.Revoked,true);
            return -1;
        }
        sharedFrame=new FrameWait((nint)offer.Frame);sharedRevoked=new FrameWait((nint)offer.Revoked);
        var descriptor=new SharedDescriptor{Width=offer.Width,Height=offer.Height,Generation=offer.Generation,AdapterLow=offer.AdapterLow,AdapterHigh=offer.AdapterHigh};
        var bounds=new SharedMonitor{Left=offer.Left,Top=offer.Top,Right=offer.Right,Bottom=offer.Bottom};
        var style=offer.Style;
        try{
            int result=TT_BallGlassAttachSharedV1(hwnd,in token,backendPid,in descriptor,in bounds,texture.DangerousGetHandle(),
                sharedRevoked.SafeWaitHandle.DangerousGetHandle(),in style,in shape,width,height,pixels,(nuint)(pixels?.Length??0),out nint wake);
            attached=result!=0;
            if(result!=1||wake==0){failedState=true;return -1;}
            frame=new FrameWait(wake);frameWidth=width;frameHeight=height;return 1;
        }catch{attached=true;failedState=true;return -1;}
    }
    [DllImport(Library,ExactSpelling=true)]private static extern int TT_ArkGlassPrepareSharedV1(nint hwnd);
    [DllImport(Library,ExactSpelling=true)]private static extern int TT_ArkGlassUnprepareSharedV1(nint hwnd);
    [DllImport(Library,ExactSpelling=true)]private static extern int TT_ArkGlassBeginSharedV1(in Guid token,uint backendPid,uint bubbleCount,in SharedDescriptor descriptor,in SharedMonitor bounds,nint texture,nint revoked,in BallGlassStyle style,out nint wake);
    internal static int PrepareArkSharedWindow(nint hwnd){
        try{return TT_ArkGlassPrepareSharedV1(hwnd);}
        catch(DllNotFoundException){return 0;}catch(EntryPointNotFoundException){return 0;}catch{return -1;}
    }
    internal static bool UnprepareArkSharedWindow(nint hwnd){
        try{if(TT_ArkGlassUnprepareSharedV1(hwnd)==1)return true;}catch{}Win32.RecordGraphicsReleaseFailure();return false;
    }
    internal int BeginArkShared(Guid token,uint backendPid,int bubbleCount,NativeSettingsClient.SharedBackdropOffer offer){
        RequireOwner();
        if(closed||attached||failedState||!live()||token==Guid.Empty||backendPid==0||bubbleCount is <0 or >128){DiscardSharedOffer(offer);return -1;}
        ark=true;
        using var texture=new SafeWaitHandle((nint)offer.Texture,true);
        sharedFrame=new FrameWait((nint)offer.Frame);sharedRevoked=new FrameWait((nint)offer.Revoked);
        var descriptor=new SharedDescriptor{Width=offer.Width,Height=offer.Height,Generation=offer.Generation,AdapterLow=offer.AdapterLow,AdapterHigh=offer.AdapterHigh};
        var bounds=new SharedMonitor{Left=offer.Left,Top=offer.Top,Right=offer.Right,Bottom=offer.Bottom};
        var style=offer.Style;
        try{
            int result=TT_ArkGlassBeginSharedV1(in token,backendPid,(uint)bubbleCount,in descriptor,in bounds,texture.DangerousGetHandle(),sharedRevoked.SafeWaitHandle.DangerousGetHandle(),in style,out nint wake);
            attached=result!=0;
            if(result!=1||wake==0){failedState=true;return -1;}
            frame=new FrameWait(wake);return 1;
        }catch{attached=true;failedState=true;return -1;}
    }
    internal int BeginArk(Guid token,uint backendPid,int bubbleCount,BallGlassStyle style){
        RequireOwner();
        if(closed||attached||failedState||!live()||token==Guid.Empty||backendPid==0||bubbleCount is <0 or >128)return 0;
        ark=true;
        try{
            int result=TT_ArkGlassBeginV1(in token,backendPid,(uint)bubbleCount,in style,out nint wake);
            if(result==0)return 0;
            attached=true;
            if(result!=1||wake==0){failedState=true;return -1;}
            frame=new FrameWait(wake);return 1;
        }catch(DllNotFoundException){return 0;}catch(EntryPointNotFoundException){return 0;}
        catch{failedState=true;return -1;}
    }
    [DllImport(Library,ExactSpelling=true)]private static extern int TT_GamepadGlassPrepareSharedV1(nint hwnd);
    [DllImport(Library,ExactSpelling=true)]private static extern int TT_GamepadGlassUnprepareSharedV1(nint hwnd);
    [DllImport(Library,ExactSpelling=true)]private static extern int TT_GamepadGlassBeginSharedV1(in Guid token,uint backendPid,uint generation,in SharedDescriptor descriptor,in SharedMonitor bounds,nint texture,nint revoked,in BallGlassStyle style,out nint wake);
    [DllImport(Library,ExactSpelling=true)]private static extern int TT_GamepadGlassSuspendSharedV1(uint generation);
    [DllImport(Library,ExactSpelling=true)]private static extern int TT_GamepadGlassRebindSharedV1(uint generation);
    internal static int PrepareGamepadSharedWindow(nint hwnd){
        try{return TT_GamepadGlassPrepareSharedV1(hwnd);}
        catch(DllNotFoundException){return 0;}catch(EntryPointNotFoundException){return 0;}catch{return -1;}
    }
    internal static bool UnprepareGamepadSharedWindow(nint hwnd){
        try{if(TT_GamepadGlassUnprepareSharedV1(hwnd)==1)return true;}catch{}Win32.RecordGraphicsReleaseFailure();return false;
    }
    internal int BeginGamepadShared(Guid token,uint backendPid,uint generation,NativeSettingsClient.SharedBackdropOffer offer){
        RequireOwner();
        if(closed||attached||failedState||!live()||token==Guid.Empty||backendPid==0||generation==0){DiscardSharedOffer(offer);return -1;}
        ark=gamepad=true;
        using var texture=new SafeWaitHandle((nint)offer.Texture,true);
        sharedFrame=new FrameWait((nint)offer.Frame);sharedRevoked=new FrameWait((nint)offer.Revoked);
        var descriptor=new SharedDescriptor{Width=offer.Width,Height=offer.Height,Generation=offer.Generation,AdapterLow=offer.AdapterLow,AdapterHigh=offer.AdapterHigh};
        var bounds=new SharedMonitor{Left=offer.Left,Top=offer.Top,Right=offer.Right,Bottom=offer.Bottom};
        var style=offer.Style;
        try{
            int result=TT_GamepadGlassBeginSharedV1(in token,backendPid,generation,in descriptor,in bounds,texture.DangerousGetHandle(),sharedRevoked.SafeWaitHandle.DangerousGetHandle(),in style,out nint wake);
            attached=result!=0;
            if(result!=1||wake==0){failedState=true;return -1;}
            frame=new FrameWait(wake);return 1;
        }catch{attached=true;failedState=true;return -1;}
    }
    internal bool SuspendGamepadShared(uint generation){
        RequireOwner();
        if(closed||failedState||!gamepad||!attached||sharedFrame==null||!live())return false;
        try{
            if(TT_GamepadGlassSuspendSharedV1(generation)==1){firstPresented=false;return true;}
        }catch{}
        Fail();return false;
    }
    internal bool RebindGamepadShared(uint generation){
        RequireOwner();
        if(closed||failedState||!gamepad||!attached||sharedFrame==null||!live())return false;
        try{
            if(TT_GamepadGlassRebindSharedV1(generation)==1){firstPresented=false;return true;}
        }catch{}
        Fail();return false;
    }
    internal int BeginGamepad(Guid token,uint backendPid,uint generation,BallGlassStyle style){
        RequireOwner();
        if(closed||attached||failedState||!live()||token==Guid.Empty||backendPid==0||generation==0)return 0;
        ark=gamepad=true;
        try{
            int result=TT_GamepadGlassBeginV1(in token,backendPid,generation,in style,out nint wake);
            if(result==0)return 0;
            attached=true;
            if(result!=1||wake==0){failedState=true;return -1;}
            frame=new FrameWait(wake);return 1;
        }catch(DllNotFoundException){return 0;}catch(EntryPointNotFoundException){return 0;}
        catch{failedState=true;return -1;}
    }
    internal bool GamepadNode(nint hwnd,GamepadGlassGeometry shape,int width,int height,byte[]? pixels,bool changedGeometry){
        RequireOwner();
        if(!gamepad||closed||!attached||failedState||!live()||hwnd==0||!ValidFrame(width,height,pixels))return false;
        try{if(TT_GamepadGlassNodeV1(hwnd,in shape,width,height,pixels,(nuint)(pixels?.Length??0))==1){if(changedGeometry)firstPresented=false;return true;}}catch{}
        Fail();return false;
    }
    internal bool ArkNode(int index,nint hwnd,Shape shape,int width,int height,byte[]? pixels,bool add,bool resized){
        RequireOwner();
        if(!ark||gamepad||closed||!attached||failedState||!live()||index is <0 or >128||hwnd==0||!ValidFrame(width,height,pixels))return false;
        try{
            int result=add?TT_ArkGlassAttachNodeV1((uint)index,hwnd,in shape,width,height,pixels,(nuint)(pixels?.Length??0)):
                TT_ArkGlassUpdateNodeV1((uint)index,hwnd,in shape,width,height,pixels,(nuint)(pixels?.Length??0));
            if(result==1){if(add||resized)firstPresented=false;return true;}
        }catch{}
        Fail();return false;
    }
    internal bool ArkDetach(int index,nint hwnd){
        RequireOwner();
        if(!ark||gamepad||closed||!attached||failedState||!live()||index is <0 or >128||hwnd==0)return false;
        try{if(TT_ArkGlassDetachNodeV1((uint)index,hwnd)==1)return true;}catch{}
        Fail();return false;
    }
    internal bool ArkWake(){
        RequireOwner();
        if(!ark||closed||!attached||failedState||!live())return false;
        try{if(TT_ArkGlassWakeV1()==1)return true;}catch{}
        Fail();return false;
    }
    // First call after the original host shows the converted HWND.
    internal bool Start(){
        RequireOwner();
        if(closed||!attached||failedState||started||Volatile.Read(ref stopped)!=0||frame==null)return false;
        started=true;
        if(!RenderAndArm())return false;
        if(sharedFrame==null)return true;
        try{
            if(sharedRevoked==null)return false;
            revokeRegistration=new RegisteredOneShot(sharedRevoked,callbacks,()=>{
                if(Volatile.Read(ref stopped)==0&&!queue.TryEnqueue(Fail))Interlocked.Exchange(ref stopped,1);
            });
            ArmSharedFrame();return true;
        }catch{Fail();return false;}
    }
    private void ArmSharedFrame(){
        if(closed||failedState||Volatile.Read(ref stopped)!=0)return;
        sharedRegistration=new RegisteredOneShot(sharedFrame!,callbacks,()=>{
            if(Volatile.Read(ref stopped)!=0)return;
            if(!queue.TryEnqueue(()=>{
                if(closed||failedState||Volatile.Read(ref stopped)!=0)return;
                sharedRegistration=null; // completed one-shot, callback activity is separately drained
                try{if(RenderOnce())ArmSharedFrame();}catch{Fail();}
            }))Interlocked.Exchange(ref stopped,1);
        });
    }
    internal bool Update(Shape shape,int width,int height,byte[]? pixels,Wheel? wheel=null){
        RequireOwner();
        if(ark||closed||!attached||failedState||!live()||!ValidFrame(width,height,pixels))return false;
        try{
            if((wheel is Wheel w?TT_BallGlassUpdateWheelV1(in shape,in w,width,height,pixels,(nuint)(pixels?.Length??0)):TT_BallGlassUpdateV1(in shape,width,height,pixels,(nuint)(pixels?.Length??0)))==1){
                if(width!=frameWidth||height!=frameHeight){firstPresented=false;frameWidth=width;frameHeight=height;}
                return true;
            }
        }catch{}
        Fail();return false;
    }
    private bool RenderOnce(){
        RequireOwner();
        if(closed||!attached||failedState||!live()){Fail();return false;}
        int result=ark?TT_ArkGlassRenderV1():TT_BallGlassRenderV1();
        if(result<0){Fail();return false;}
        if(result==1&&!firstPresented){firstPresented=true;presented();}
        if(closed||failedState||!live()){Fail();return false;}
        return true;
    }
    private bool RenderAndArm(){
        RequireOwner();
        try{
            if(Volatile.Read(ref stopped)!=0||!RenderOnce()||Volatile.Read(ref stopped)!=0)return false;
            registration=new RegisteredOneShot(frame!,callbacks,()=>{
                if(Volatile.Read(ref stopped)!=0)return;
                if(!queue.TryEnqueue(()=>{
                    if(closed||failedState||Volatile.Read(ref stopped)!=0)return;
                    registration=null;
                    RenderAndArm();
                }))Interlocked.Exchange(ref stopped,1);
            });
            return true;
        }catch{Fail();return false;}
    }
    private void Fail(){
        if(closed||failedState)return;
        failedState=true;Interlocked.Exchange(ref stopped,1);failed();
    }
    // Callback only enqueues; it never invokes native or waits for the UI.
    // Close is terminal; do not reuse or fall back if either wait or drain
    // cannot be confirmed. Retain process guard until actual host exit.
    internal bool Close(){
        RequireOwner();
        if(closed)return !failedState;
        closed=true;Interlocked.Exchange(ref stopped,1);
        long deadline=Environment.TickCount64+250;
        var drained=callbacks.Close();
        bool StopWait(ref RegisteredOneShot? wait){
            if(wait==null)return true;
            if(!wait.Retire(deadline,drained))return false;
            wait=null;return true;
        }
        bool waitReleased=StopWait(ref registration)&StopWait(ref sharedRegistration)&StopWait(ref revokeRegistration);
        waitReleased=drained.Wait(RegisteredOneShot.Remaining(deadline))&&waitReleased;
        bool nativeReleased=!attached;
        if(attached){try{nativeReleased=(ark?TT_ArkGlassCloseV1():TT_BallGlassCloseV1())==1;}catch{nativeReleased=false;}}
        if(waitReleased&&nativeReleased){frame?.Dispose();frame=null;sharedFrame?.Dispose();sharedFrame=null;sharedRevoked?.Dispose();sharedRevoked=null;}
        failedState=!waitReleased||!nativeReleased;
        if(failedState){
            Win32.RecordGraphicsReleaseFailure();
            // Keep uncertain wait/source handles rooted until actual process exit.
            lock(uncertainRetirement)uncertainRetirement.Add(this);
        }
        return !failedState;
    }
}
