using System;
using System.Runtime.InteropServices;
using System.Threading;
using TouchAssistant.Core;

namespace TouchAssistant.Services;

[ComVisible(true), Guid("657804FA-D6AD-4496-8A60-352752AF4F89"), InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
public interface IEndpointVolumeNotice
{
    [PreserveSig] int OnNotify(nint notification);
}
[StructLayout(LayoutKind.Sequential)]
public struct EndpointPropertyKey { public Guid Format; public uint Property; }
[ComVisible(true), Guid("7991EEC9-7E89-4D85-8390-6C703CEC60C0"), InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
public interface IEndpointDeviceNotice
{
    [PreserveSig] int OnDeviceStateChanged([MarshalAs(UnmanagedType.LPWStr)] string id,uint state);
    [PreserveSig] int OnDeviceAdded([MarshalAs(UnmanagedType.LPWStr)] string id);
    [PreserveSig] int OnDeviceRemoved([MarshalAs(UnmanagedType.LPWStr)] string id);
    [PreserveSig] int OnDefaultDeviceChanged(int flow,int role,[MarshalAs(UnmanagedType.LPWStr)] string? id);
    [PreserveSig] int OnPropertyValueChanged([MarshalAs(UnmanagedType.LPWStr)] string id,EndpointPropertyKey key);
}

// Demand-bound endpoint subscription. Callbacks copy values and queue a signal;
// they never call COM, own a window, unregister themselves, or mutate audio.
[ComVisible(true), ClassInterface(ClassInterfaceType.None)]
public sealed class AudioEndpointWatch : IDisposable,IEndpointDeviceNotice
{
    private Action<bool>? changed;
    private readonly Func<long> writeVersion;
    internal AudioNoticeMailbox Notices{get;}=new();
    private IMMDeviceEnumerator? enumerator;
    private IAudioEndpointVolume? endpoint;
    private nint deviceNotice,volumeNotice;
    private bool sourceRegistered,volumeRegistered,disposed,releaseFailed;
    internal AudioEndpointWatch(Action<bool> callback,Func<long> version){changed=callback;writeVersion=version;}
    private static void Fault(Exception e)=>SystemControl.RecordReleaseFailure(e,"AudioEndpointWatch.Release");
    private static void Release(object? value){if(value!=null)try{Marshal.ReleaseComObject(value);}catch(Exception e){Fault(e);}}
    private void ReleaseNotice(ref nint notice){if(notice==0)return;var pointer=notice;notice=0;try{Marshal.Release(pointer);}catch(Exception e){releaseFailed=true;Fault(e);}}
    private void Checked(Func<int> action){try{Marshal.ThrowExceptionForHR(action());}catch(Exception e){releaseFailed=true;Fault(e);}}
    private void Signal(bool rebind){try{Volatile.Read(ref changed)?.Invoke(rebind);}catch(Exception e){Diagnostics.Error(e,"AudioEndpointWatch.Callback");}}
    internal void VolumeChanged(long generation,nint notification)
    {
        try{
            bool valid=AudioNotificationHeader.TryDecode(notification,out var header);
            // Local writes already read back from that endpoint. Do not publish
            // the intermediate level-then-mute notification as the final result.
            if(valid&&header.Context==AudioNoticeMailbox.LocalWriteContext)return;
            if(Notices.Publish(generation,new(header.Scalar,header.Muted!=0,writeVersion(),valid)))Signal(false);
        }catch(Exception e){Diagnostics.Error(e,"AudioEndpointWatch.VolumeCallback");}
    }
    private void OutputChanged(){Notices.Invalidate();Signal(true);}
    int IEndpointDeviceNotice.OnDefaultDeviceChanged(int flow,int role,string? id){if(flow==0&&role==0)OutputChanged();return 0;}
    int IEndpointDeviceNotice.OnDeviceStateChanged(string id,uint state){OutputChanged();return 0;}
    int IEndpointDeviceNotice.OnDeviceAdded(string id){OutputChanged();return 0;}
    int IEndpointDeviceNotice.OnDeviceRemoved(string id){OutputChanged();return 0;}
    int IEndpointDeviceNotice.OnPropertyValueChanged(string id,EndpointPropertyKey key)=>0;
    internal void Start()
    {
        if(disposed)return;
        enumerator=(IMMDeviceEnumerator)new MMDeviceEnumerator();
        deviceNotice=Marshal.GetComInterfaceForObject(this,typeof(IEndpointDeviceNotice));
        Marshal.ThrowExceptionForHR(enumerator.RegisterEndpointNotificationCallback(deviceNotice));sourceRegistered=true;
        Rebind();
    }
    private void Unbind()
    {
        Notices.Invalidate();
        if(endpoint is {} old){endpoint=null;if(volumeRegistered)Checked(()=>old.UnregisterControlChangeNotify(volumeNotice));volumeRegistered=false;Release(old);}
        ReleaseNotice(ref volumeNotice);
    }
    internal void Rebind()
    {
        if(disposed||releaseFailed||enumerator==null)return;
        Unbind();if(releaseFailed)return;IMMDevice? device=null;object? next=null;
        long generation=Notices.BeginBinding();bool bound=false;
        try{
            if(enumerator.GetDefaultAudioEndpoint(0,0,out device)<0)return;
            var id=typeof(IAudioEndpointVolume).GUID;
            Marshal.ThrowExceptionForHR(device.Activate(ref id,23,0,out next));
            var output=(IAudioEndpointVolume)next;
            volumeNotice=Marshal.GetComInterfaceForObject(new EndpointVolumeNotice(this,generation),typeof(IEndpointVolumeNotice));
            Marshal.ThrowExceptionForHR(output.RegisterControlChangeNotify(volumeNotice));
            volumeRegistered=true;endpoint=output;next=null;bound=true;
        }catch(Exception e){Diagnostics.Error(e,"AudioEndpointWatch.Bind");}
        finally{if(!bound){Notices.Invalidate(generation);ReleaseNotice(ref volumeNotice);}Release(next);Release(device);}
    }
    public void Dispose()
    {
        if(disposed)return;disposed=true;Interlocked.Exchange(ref changed,null);Notices.Close();
        Unbind();
        if(enumerator is {} source){enumerator=null;if(sourceRegistered)Checked(()=>source.UnregisterEndpointNotificationCallback(deviceNotice));sourceRegistered=false;Release(source);}
        ReleaseNotice(ref deviceNotice);
    }
}

// One callback identity per registration: a late old-device notification can
// never be mistaken for a notification from the newly bound endpoint.
[ComVisible(true), ClassInterface(ClassInterfaceType.None)]
public sealed class EndpointVolumeNotice : IEndpointVolumeNotice
{
    private readonly AudioEndpointWatch owner;
    private readonly long generation;
    internal EndpointVolumeNotice(AudioEndpointWatch owner,long generation){this.owner=owner;this.generation=generation;}
    int IEndpointVolumeNotice.OnNotify(nint notification){owner.VolumeChanged(generation,notification);return 0;}
}
