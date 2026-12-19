using System;
using System.IO;
using System.IO.Pipes;
using System.Runtime.InteropServices;
using Microsoft.Win32.SafeHandles;
using Microsoft.UI.Xaml;
namespace TouchAssistant.Native;

// Only navigation, never settings writes, OS actions or input authorization.
// Sender HWND/PID is a consistency check, not authentication against same-user
// software capable of sending window messages.
internal sealed class HybridNavigationSurface:IDisposable {
    private delegate nint Subclass(nint h,uint m,nuint w,nint l,nuint id,nuint data);
    [DllImport("comctl32.dll")] private static extern bool SetWindowSubclass(nint h,Subclass callback,nuint id,nuint data);
    [DllImport("comctl32.dll")] private static extern bool RemoveWindowSubclass(nint h,Subclass callback,nuint id);
    [DllImport("comctl32.dll")] private static extern nint DefSubclassProc(nint h,uint m,nuint w,nint l);
    [DllImport("user32.dll",CharSet=CharSet.Unicode)] private static extern uint RegisterWindowMessage(string name);
    [DllImport("user32.dll")] private static extern uint GetWindowThreadProcessId(nint hwnd,out uint pid);
    private readonly uint message;
    private readonly NativeOwnerLifetime owner;
    private readonly nint hwnd;
    private readonly Subclass callback;
    private readonly Func<bool,bool> enqueue;
    private bool disposed;
    internal HybridNavigationSurface(Window window,NativeOwnerLifetime owner,Func<bool,bool> enqueue){
        this.enqueue=enqueue;this.owner=owner;
        if(!owner.IsLive)throw new IOException("Native owner is not live.");
        message=RegisterWindowMessage("TouchToys.Hybrid.Navigation.v1");
        hwnd=UI.Ui.Handle(window);callback=Procedure;
        if(message==0||!SetWindowSubclass(hwnd,callback,919,0))throw new IOException("Cannot attach hybrid navigation.");
        window.Closed+=(_,_)=>Dispose();
    }
    internal void VerifyOwner(NamedPipeClientStream pipe){
        if(disposed)throw new IOException("Native navigation closed.");
        owner.BindOrVerify(pipe);
    }
    private nint Procedure(nint h,uint m,nuint w,nint l,nuint id,nuint data){
        if(m==message){
            if(disposed||(l!=1&&l!=2)||!owner.IsLive||
                GetWindowThreadProcessId((nint)w,out uint pid)==0||!owner.Owns(pid))return 0;
            try{return enqueue(l==2)?1:0;}catch{return 0;}
        }
        if(m==0x82)Dispose();
        return DefSubclassProc(h,m,w,l);
    }
    public void Dispose(){
        if(disposed)return;disposed=true;RemoveWindowSubclass(hwnd,callback,919);
    }
}