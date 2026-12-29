using System;
using System.Collections.Generic;
using System.Linq;
using System.Runtime.InteropServices;
using System.Threading;
using TouchAssistant.Models;

namespace TouchAssistant.Native;

// Global low-level keyboard listener for the optional physical-key bindings.
// Power-button combinations cannot be seen by WH_KEYBOARD_LL; they remain in the
// configuration UI but are only triggered when the OS exposes them as a key.
internal sealed class PhysicalKeyService : IDisposable
{
    private readonly SettingsStore store;
    private readonly Win32.HookProc callback;
    private readonly HashSet<int> down = new();
    private readonly HashSet<PhysicalKeyBinding> fired = new();
    private nint hook,mouseHook;private readonly Win32.HookProc mouseCallback;
    private Thread? thread;
    private volatile uint threadId;
    private volatile bool disposed;
    private bool releaseUnconfirmed, finalized;
    private volatile Action<int>? recording;
    private readonly HashSet<int> penHookDown=new();
    private readonly HashSet<int> penHotkeys=new();private int penHotkeyStamp=-1;private volatile int wantedPenGestures;
    internal static string GlobalPenStatus {get;private set;}="";
    [DllImport("user32",SetLastError=true)]private static extern bool RegisterHotKey(nint window,int id,uint modifiers,uint key);
    [DllImport("user32")]private static extern bool UnregisterHotKey(nint window,int id);
    private void StoreSettingsChanged(){if(store.ChangesInclude(SettingsChangeScope.PhysicalInput))SettingsChanged();}
    private void SettingsChanged(){if(disposed)return;wantedPenGestures=TabletRuntime.InputPaused?0:store.Value.PhysicalKeys.Where(b=>b.Source=="PenTail"&&b.HasActiveAction).Aggregate(0,(mask,b)=>mask|(b.PenGesture=="Click"?1:b.PenGesture=="DoubleClick"?2:4));if(threadId!=0)PostThreadMessage(threadId,0x8021,0,0);}
    private void RefreshPenHotkeys(){
        int stamp=disposed?0:wantedPenGestures;if(stamp==penHotkeyStamp)return;penHotkeyStamp=stamp;
        ReleasePenHotkeys();bool conflict=penHotkeys.Count!=0;
        if(conflict)return; // no competing hotkey after failed removal
        foreach(var (key,gesture) in new[]{(0x83,"Click"),(0x82,"DoubleClick"),(0x81,"LongPress")}){
            if((stamp&(gesture=="Click"?1:gesture=="DoubleClick"?2:4))==0)continue;
            if(RegisterHotKey(0,key,0x4008,(uint)key))penHotkeys.Add(key);else{conflict=true;Services.Diagnostics.Event("PhysicalKeys.PenGlobal","Registration failed; Gesture="+gesture+"; Error="+Marshal.GetLastWin32Error());}
        }
        Services.Diagnostics.State("PhysicalKeys.PenGlobal",$"Registered={penHotkeys.Count}; Conflict={conflict}");
        GlobalPenStatus=conflict?"全局笔尾快捷键被占用":penHotkeys.Count>0?"全局笔尾快捷键已启用":"";
    }
    internal IDisposable Record(Action<int> callback){if(disposed)return new Recording(()=>{});recording=callback;if(threadId!=0)PostThreadMessage(threadId,0x8022,0,0);return new Recording(()=>{if(recording==callback)recording=null;if(threadId!=0)PostThreadMessage(threadId,0x8022,0,0);});}
    sealed class Recording:IDisposable{Action? end;public Recording(Action end)=>this.end=end;public void Dispose(){end?.Invoke();end=null;}}

    [StructLayout(LayoutKind.Sequential)]
    private struct KbdLlHookStruct { public uint vkCode, scanCode, flags, time; public nint extraInfo; }
    [StructLayout(LayoutKind.Sequential)]
    private struct Msg { public nint hwnd; public uint message; public nuint wParam; public nint lParam; public uint time; public int x, y; public uint privateData; }

    [DllImport("user32")] private static extern nint SetWindowsHookEx(int id, Win32.HookProc callback, nint module, uint thread);
    [DllImport("user32")] private static extern bool UnhookWindowsHookEx(nint hook);
    [DllImport("user32")] private static extern int GetMessage(out Msg msg, nint hwnd, uint min, uint max);
    [DllImport("user32")] private static extern bool PeekMessage(out Msg msg,nint hwnd,uint min,uint max,uint remove);
    [DllImport("user32")] private static extern bool TranslateMessage(ref Msg msg);
    [DllImport("user32")] private static extern nint DispatchMessage(ref Msg msg);
    [DllImport("user32")] private static extern bool PostThreadMessage(uint threadId, uint msg, nuint wParam, nint lParam);
    [DllImport("kernel32")] private static extern uint GetCurrentThreadId();

    public PhysicalKeyService(SettingsStore settings)
    {
        store = settings;
        callback = Procedure;mouseCallback=MouseProcedure;
        thread = new Thread(Run) { IsBackground = true, Name = "TouchToys.PhysicalKeys" };
        store.Changed+=StoreSettingsChanged;TabletRuntime.Changed+=SettingsChanged;SettingsChanged();thread.Start();
    }

    private void Run()
    {
        try{
        // Publish the thread ID only after the message queue exists.
        PeekMessage(out _,0,0,0,0);threadId=GetCurrentThreadId();
        if(disposed)return;
        RefreshMouseHook();hook = SetWindowsHookEx(13, callback, Win32.GetModuleHandle(null), 0);RefreshPenHotkeys();
        int result=0;
        while (!disposed && (result=GetMessage(out var msg, 0, 0, 0)) > 0)
        {
            if(disposed)break;
            if(msg.message==0x8022){RefreshMouseHook();continue;}if(msg.message==0x8021){if(TabletRuntime.InputPaused){down.Clear();fired.Clear();}RefreshPenHotkeys();RefreshMouseHook();continue;}if(msg.message==0x312&&penHotkeys.Contains((int)msg.wParam)){App.CurrentApp.TriggerGlobalPen((int)msg.wParam switch{0x83=>"Click",0x82=>"DoubleClick",_=>"LongPress"});continue;}
            TranslateMessage(ref msg);
            DispatchMessage(ref msg);
        }
        if(result<0)releaseUnconfirmed=true;
        }catch(Exception error){releaseUnconfirmed=true;Services.Diagnostics.Error(error,"PhysicalKeys.Thread");}
        finally{
            ReleasePenHotkeys();ReleaseHook(ref mouseHook);ReleaseHook(ref hook);
            if(penHookDown.Count!=0)releaseUnconfirmed=true; // never synthesize physical key release
            down.Clear();fired.Clear();penHookDown.Clear();recording=null;threadId=0;finalized=true;
        }
    }
    private void ReleasePenHotkeys(){foreach(int id in penHotkeys.ToArray()){if(UnregisterHotKey(0,id))penHotkeys.Remove(id);else releaseUnconfirmed=true;}}
    private void ReleaseHook(ref nint value){if(value==0)return;if(UnhookWindowsHookEx(value))value=0;else releaseUnconfirmed=true;}

    [StructLayout(LayoutKind.Sequential)]private struct MouseInput{public Win32.POINT Point;public uint Data,Flags,Time;public nuint Extra;}
    private nint MouseProcedure(int code,nuint message,nint data){try{if(code>=0&&!disposed&&!TabletRuntime.InputPaused){var info=Marshal.PtrToStructure<MouseInput>(data);if((info.Flags&1)==0&&(info.Extra&0xffffff00)!=0xff515700){int key=message switch{0x201 or 0x202=>0x201,0x204 or 0x205=>0x202,0x207 or 0x208=>0x203,0x20B or 0x20C=>(info.Data>>16)==1?0x05:0x06,_=>0};if(key!=0){bool pressed=message is 0x201 or 0x204 or 0x207 or 0x20B;if(pressed)down.Add(key);else down.Remove(key);if(pressed){if(recording is {} capture)capture(key);else Match();}else fired.RemoveWhere(b=>!b.Keys.All(down.Contains));}}}}catch(Exception error){Services.Diagnostics.Error(error,"PhysicalKeys.Mouse");}return Win32.CallNextHookEx(mouseHook,code,message,data);}
    private void RefreshMouseHook(){bool needed=!disposed&&!TabletRuntime.InputPaused&&(recording!=null||store.Value.PhysicalKeys.Any(b=>b.Source is "Other" or "Keyboard"&&b.HasActiveAction&&b.Keys.Any(k=>k is 0x201 or 0x202 or 0x203 or 5 or 6)));if(needed&&mouseHook==0)mouseHook=SetWindowsHookEx(14,mouseCallback,Win32.GetModuleHandle(null),0);else if(!needed&&mouseHook!=0){ReleaseHook(ref mouseHook);}}
    private nint Procedure(int code, nuint wp, nint lp)
    {
        try
        {
            if (code >= 0&&!disposed)
            {
                uint message = (uint)wp;
                if (message is 0x100 or 0x104 or 0x101 or 0x105)
                {
                    var info = Marshal.PtrToStructure<KbdLlHookStruct>(lp);
                    // Windows owns Win+F18/F19/F20 on some systems, so RegisterHotKey
                    // alone cannot guarantee a background pen listener. Read the
                    // hardware sequence in the process-lifetime low-level hook.
                    int penKey=(int)info.vkCode;
                    bool penDown=message is 0x100 or 0x104;
                    if(penKey is >=0x81 and <=0x83){
                        int bit=penKey==0x83?1:penKey==0x82?2:4;
                        bool win=down.Contains(0x5B)||down.Contains(0x5C);
                        if(penDown&&wantedPenGestures!=0){string detail=$"Key={penKey:X}; Win={win}; Injected={(info.flags&0x10)!=0}; Wanted={wantedPenGestures}";ThreadPool.QueueUserWorkItem(_=>Services.Diagnostics.Event("PhysicalKeys.PenCandidate",detail));}
                        bool other=down.Contains(0x11)||down.Contains(0xA2)||down.Contains(0xA3)||down.Contains(0x12)||down.Contains(0xA4)||down.Contains(0xA5)||down.Contains(0x10)||down.Contains(0xA0)||down.Contains(0xA1);
                        if(!penDown&&penHookDown.Remove(penKey))return 1;
                        if(penDown&&!TabletRuntime.InputPaused&&win&&!other&&(wantedPenGestures&bit)!=0){
                            if(penHookDown.Add(penKey)){MaskPenWinRelease();App.CurrentApp.TriggerGlobalPen(penKey==0x83?"Click":penKey==0x82?"DoubleClick":"LongPress","KeyboardHook");}
                            return 1;
                        }
                    }
                    if(TabletRuntime.InputPaused)return Win32.CallNextHookEx(0,code,wp,lp);
                    // Track injected Win state too, but never swallow unrelated Win input.
                    if(penKey is 0x5B or 0x5C){if(penDown)down.Add(penKey);else down.Remove(penKey);}
                    if((info.flags&0x10)!=0)return Win32.CallNextHookEx(0,code,wp,lp);
                    int key = Services.KeyCatalog.Normalize((int)info.vkCode);
                    bool keyDown = message is 0x100 or 0x104;
                    if (keyDown) down.Add(key); else down.Remove(key);
                    if(keyDown&&recording is {} capture){capture(key);}else if (keyDown) Match();
                    if (!keyDown) fired.RemoveWhere(b=>!b.Keys.All(down.Contains));
                }
            }
        }
        catch { }
        return Win32.CallNextHookEx(0, code, wp, lp);
    }

    private void MaskPenWinRelease()
    {
        // A swallowed F-key leaves a bare Win press in the shell. Mark the
        // recognized chord as used before Win-up, without releasing the user's modifiers.
        var packets=new[]{new Win32.INPUT{type=1,data=new(){ki=new(){wVk=0xE8}}},new Win32.INPUT{type=1,data=new(){ki=new(){wVk=0xE8,dwFlags=2}}}};
        uint accepted=Win32.SendInput(2,packets,Marshal.SizeOf<Win32.INPUT>());
        if(accepted!=2){
            releaseUnconfirmed=true;
            if(accepted==1&&!DesktopVisibility.Locked&&InputDesktopState.CanInteract())
                Win32.SendInput(1,new[]{packets[1]},Marshal.SizeOf<Win32.INPUT>());
            Services.Diagnostics.Event("PhysicalKeys.PenGlobal","Win menu mask was not accepted");
        }
    }
    private void Match()
    {
        foreach (var binding in store.Value.PhysicalKeys)
        {
            if (!binding.HasActiveAction || binding.Source is not ("Keyboard" or "Other") || binding.Keys.Count == 0 || binding.Keys.Contains(PhysicalKeyBinding.PowerKey)) continue;
            if (fired.Contains(binding)) continue;
            if (binding.Keys.All(down.Contains))
            {
                fired.Add(binding);
                App.CurrentApp.TriggerPhysicalKey(binding.Action);
            }
        }
    }

    private bool exitTimedOut;
    public bool StopForHostExit()
    {
        if(!disposed){disposed=true;store.Changed-=StoreSettingsChanged;TabletRuntime.Changed-=SettingsChanged;recording=null;}
        uint target=threadId;if(target!=0)PostThreadMessage(target,0x12,0,0);
        bool joined=thread?.Join(500)==true;
        if(!joined)exitTimedOut=true;
        bool clean=joined&&!exitTimedOut&&finalized&&!releaseUnconfirmed&&hook==0&&mouseHook==0&&penHotkeys.Count==0;
        Services.Diagnostics.State("OriginalHost.PhysicalKeysExit",clean?"Confirmed":"Unconfirmed");return clean;
    }
    public void Dispose()=>StopForHostExit();
}
