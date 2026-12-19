using System;
using System.Buffers.Binary;
using System.Diagnostics;
using System.IO;
using System.IO.Pipes;
using System.Runtime.InteropServices;
using Microsoft.Win32.SafeHandles;
using System.Linq;
using System.Security.Principal;
using System.Text.Json;
using System.Text.Json.Nodes;
using System.Threading;
using System.Threading.Tasks;

namespace TouchAssistant.Native;
internal sealed class NativeSettingsClient
{
    const uint Magic=0x32535454;
    const int Max=8*1024*1024, Header=28;
    readonly string name;
    readonly CancellationToken lifetime;
    readonly NativeOwnerLifetime? owner;
    readonly Core.AsyncWorkLifetime? scope;
    internal bool OwnerExited=>owner?.Exited==true;internal CancellationToken OwnerToken=>owner?.Token??default;
    internal sealed record Snapshot(Guid Revision, JsonObject Document);
    internal NativeSettingsClient(string testSuffix="",CancellationToken lifetime=default,NativeOwnerLifetime? owner=null,Core.AsyncWorkLifetime? scope=null){
        this.lifetime=lifetime;this.owner=owner;this.scope=scope;
        using var identity=WindowsIdentity.GetCurrent();
        using var process=Process.GetCurrentProcess();
        name=$"TouchToys.Settings.v2.{process.SessionId}.{identity.User!.Value}{testSuffix}";
    }
    internal Snapshot Read()=>ReadAsync().GetAwaiter().GetResult();
    internal async Task<Snapshot> ReadAsync(Action<NamedPipeClientStream>? connected=null){
        var (revision,body)=await Exchange(1,Guid.Empty,Array.Empty<byte>(),connected).ConfigureAwait(false);
        byte[] json=body;
        if(json.Length>=3&&json[0]==0xef&&json[1]==0xbb&&json[2]==0xbf)json=json[3..];
        return new(revision,JsonNode.Parse(json) as JsonObject??throw new IOException("Invalid settings snapshot"));
    }
    internal Guid Write(Guid expected,JsonObject document,bool import=false,Action<NamedPipeClientStream>? connected=null){
        return Exchange(import?3u:2u,expected,JsonSerializer.SerializeToUtf8Bytes(document),connected).GetAwaiter().GetResult().Item1;
    }
    internal async Task<bool> QueueCenterDialAsync(bool visible,Action<NamedPipeClientStream> connected){
        var (token,body)=await Exchange(visible?46u:47u,Guid.Empty,Array.Empty<byte>(),connected).ConfigureAwait(false);
        if(token!=Guid.Empty||body.Length!=1||body[0]>1)throw new IOException("Invalid center Dial admission.");
        return body[0]==1;
    }
    internal async Task<byte> QueryCenterDialHandoffAsync(Action<NamedPipeClientStream> connected){
        var (token,body)=await Exchange(48,Guid.Empty,Array.Empty<byte>(),connected).ConfigureAwait(false);
        if(token!=Guid.Empty||body.Length!=1||body[0]>8)throw new IOException("Invalid center Dial status.");
        return body[0];
    }
    internal enum SettingsRuntimeMode : byte { LayoutOnly=1, RelayRunning=2, Inactive=3 }
    internal static SettingsRuntimeMode DecodeSettingsRuntime(Guid token,byte[] body){
        if(token!=Guid.Empty||body.Length!=1||body[0]<1||body[0]>3)throw new IOException("Invalid native settings runtime mode.");
        return (SettingsRuntimeMode)body[0];
    }
    internal async Task<SettingsRuntimeMode> QuerySettingsRuntimeAsync(){
        var (token,body)=await Exchange(70,Guid.Empty,Array.Empty<byte>()).ConfigureAwait(false);
        return DecodeSettingsRuntime(token,body);
    }
    internal async Task<Guid> BeginGamepadEditAsync(Guid revision,int layout){
        if(revision==Guid.Empty||layout<0||layout>=128)throw new ArgumentException("Invalid gamepad edit revision or layout.");
        var request=new byte[4];BinaryPrimitives.WriteInt32LittleEndian(request,layout);
        var (token,body)=await Exchange(71,revision,request).ConfigureAwait(false);
        if(token==Guid.Empty||body.Length!=1||body[0]!=1)throw new IOException("Invalid native gamepad edit grant.");
        return token;
    }
    internal async Task CommitGamepadEditAsync(Guid token){
        if(token==Guid.Empty)throw new ArgumentException("Missing gamepad edit token.");
        var (reply,body)=await Exchange(72,token,Array.Empty<byte>()).ConfigureAwait(false);
        if(reply!=Guid.Empty||body.Length!=1||body[0]!=1)throw new IOException("Native gamepad save not confirmed.");
    }
    internal async Task CancelGamepadEditAsync(Guid token){
        var (reply,body)=await Exchange(73,token,Array.Empty<byte>()).ConfigureAwait(false);
        if(reply!=Guid.Empty||body.Length!=1||body[0]!=1)throw new IOException("Native gamepad edit cancellation not confirmed.");
    }
    internal static string RecordingEventName(Guid token)=>@"Local\TouchToys.Settings.Recording."+token.ToString("B").ToUpperInvariant();
    internal async Task<Guid> BeginPhysicalRecordingAsync(byte kind){
        if(kind!=1&&kind!=2)throw new ArgumentException("Invalid recording kind.");
        var (token,body)=await Exchange(74,Guid.Empty,new[]{kind}).ConfigureAwait(false);
        if(token==Guid.Empty||body.Length!=1||body[0]!=1)throw new IOException("Invalid native recording grant.");
        return token;
    }
    internal static uint[] DecodePhysicalRecording(Guid token,byte[] body,byte kind){
        if(token!=Guid.Empty||(kind!=1&&kind!=2)||body.Length<1||body.Length>129||(body.Length-1)%4!=0||body[0]!=kind)
            throw new IOException("Invalid native recording response.");
        var values=new uint[(body.Length-1)/4];
        for(int i=0;i<values.Length;i++){
            uint value=BinaryPrimitives.ReadUInt32LittleEndian(body.AsSpan(1+4*i,4));
            if(kind==1?!(value>0&&value<256)&&!(value>=0x201&&value<=0x203):value==0||(value&~0x3f3ffu)!=0)
                throw new IOException("Invalid recorded physical input.");
            values[i]=value;
        }
        return values;
    }
    internal async Task<uint[]> TakePhysicalRecordingAsync(Guid token,byte kind){
        if(token==Guid.Empty)throw new ArgumentException("Missing recording token.");
        var (reply,body)=await Exchange(75,token,Array.Empty<byte>()).ConfigureAwait(false);
        return DecodePhysicalRecording(reply,body,kind);
    }
    internal async Task EndPhysicalRecordingAsync(Guid token){
        var (reply,body)=await Exchange(76,token,Array.Empty<byte>()).ConfigureAwait(false);
        if(reply!=Guid.Empty||body.Length!=1||body[0]!=1)throw new IOException("Native recording release not confirmed.");
    }
    internal enum TabletReaderRuntime:byte { NotRequested,NotStarted,Connected,Disconnected,Error }
    internal enum TabletLeaseRuntime:byte { Idle,Starting,Ready,Blocked,Stopping,Restored,Failed,RestoreUnknown }
    internal sealed record TabletRuntimeSnapshot(TabletReaderRuntime Reader,TabletLeaseRuntime Lease,byte Flags,uint Error){
        internal bool Busy=>(Flags&2)!=0;
        internal bool AudioFailed=>(Flags&4)!=0;
        internal bool RelayRunning=>(Flags&8)!=0;
        internal bool ReloadBlocked=>(Flags&16)!=0;
    }
    internal static TabletRuntimeSnapshot DecodeTabletRuntime(Guid token,byte[] body){
        if(token!=Guid.Empty||body.Length!=8||body[0]!=1||body[1]>4||body[2]>7||(body[3]&~0x1f)!=0)
            throw new IOException("Invalid native tablet status.");
        uint error=BinaryPrimitives.ReadUInt32LittleEndian(body.AsSpan(4,4));
        if(((body[3]&1)!=0)!=(body[1]!=0)||(error!=0)!=(body[1]==4))
            throw new IOException("Inconsistent native tablet status.");
        return new((TabletReaderRuntime)body[1],(TabletLeaseRuntime)body[2],body[3],error);
    }
    internal async Task<TabletRuntimeSnapshot> QueryTabletRuntimeAsync(){
        var (token,body)=await Exchange(77,Guid.Empty,Array.Empty<byte>()).ConfigureAwait(false);
        return DecodeTabletRuntime(token,body);
    }
    internal sealed record TabletCandidate(string Path,string Name,string[] Volumes);
    internal sealed record TabletScanSnapshot(byte State,TabletCandidate[] Readers);
    internal static string TabletScanEventName(Guid token)=>@"Local\TouchToys.Settings.TabletScan."+token.ToString("B").ToUpperInvariant();
    internal async Task<Guid> BeginTabletScanAsync(Guid revision){
        if(revision==Guid.Empty)throw new ArgumentException("Missing tablet scan revision.");
        var (token,body)=await Exchange(78,revision,Array.Empty<byte>()).ConfigureAwait(false);
        if(token==Guid.Empty||body.Length!=1||body[0]!=1)throw new IOException("Invalid tablet scan grant.");
        return token;
    }
    internal static TabletScanSnapshot DecodeTabletScan(Guid token,byte[] body){
        if(token!=Guid.Empty||body.Length<1||body.Length>262145)throw new IOException("Invalid tablet scan response.");
        if((body[0]==1||body[0]==3)&&body.Length==1)return new(body[0],Array.Empty<TabletCandidate>());
        if(body[0]!=2||body.Length<3)throw new IOException("Invalid tablet scan state.");
        try{
            using var json=JsonDocument.Parse(body.AsMemory(1));
            var root=json.RootElement;
            if(root.ValueKind!=JsonValueKind.Array||root.GetArrayLength()>16)throw new IOException("Invalid tablet candidate count.");
            string Text(JsonElement value,int max){
                var text=value.GetString();
                if(string.IsNullOrEmpty(text)||text.Length>max||text.IndexOf('\0')>=0)throw new IOException("Invalid tablet candidate identity.");
                return text;
            }
            var readers=root.EnumerateArray().Select(item=>{
                if(item.ValueKind!=JsonValueKind.Object||item.EnumerateObject().Count()!=3)throw new IOException("Invalid tablet candidate.");
                var volumes=item.GetProperty("Volumes");
                if(volumes.ValueKind!=JsonValueKind.Array||volumes.GetArrayLength()>16)throw new IOException("Invalid tablet volume count.");
                var ids=volumes.EnumerateArray().Select(v=>Text(v,32767)).ToArray();
                if(ids.Distinct(StringComparer.OrdinalIgnoreCase).Count()!=ids.Length)throw new IOException("Duplicate tablet volume candidate.");
                return new TabletCandidate(Text(item.GetProperty("Path"),32767),Text(item.GetProperty("Name"),4096),ids);
            }).ToArray();
            if(readers.Select(r=>r.Path).Distinct(StringComparer.OrdinalIgnoreCase).Count()!=readers.Length)throw new IOException("Duplicate tablet reader candidate.");
            return new(2,readers);
        }catch(Exception error)when(error is JsonException or InvalidOperationException or System.Collections.Generic.KeyNotFoundException){
            throw new IOException("Invalid native tablet scan payload.",error);
        }
    }
    internal async Task<TabletScanSnapshot> ReadTabletScanAsync(Guid token){
        if(token==Guid.Empty)throw new ArgumentException("Missing tablet scan token.");
        var (reply,body)=await Exchange(79,token,Array.Empty<byte>()).ConfigureAwait(false);
        return DecodeTabletScan(reply,body);
    }
    internal async Task EndTabletScanAsync(Guid token){
        try{var (reply,body)=await Exchange(80,token,Array.Empty<byte>()).ConfigureAwait(false);
        if(reply!=Guid.Empty||body.Length!=1||body[0]!=1)throw new IOException("Tablet scan scope cancellation not confirmed.");}catch{Core.RegisteredOneShot.RecordFault();throw;}
    }
    internal sealed record TabletScanGrant(Guid Token,TabletCandidate[] Readers);
    internal async Task<TabletScanGrant> ScanTabletSelectionAsync(Guid revision,CancellationToken cancellation){
        Guid token=Guid.Empty;bool retained=false,attempted=false;
        try{
            cancellation.ThrowIfCancellationRequested();
            attempted=true;token=await BeginTabletScanAsync(revision).ConfigureAwait(false);
            using var signal=EventWaitHandle.OpenExisting(TabletScanEventName(token));
            using var budget=CancellationTokenSource.CreateLinkedTokenSource(cancellation,OwnerToken);
            budget.CancelAfter(TimeSpan.FromSeconds(17));
            await Core.RegisteredOneShot.WaitAsync(signal,budget.Token).ConfigureAwait(false);
            cancellation.ThrowIfCancellationRequested();
            var result=await ReadTabletScanAsync(token).ConfigureAwait(false);
            if(result.State!=2)throw new IOException("Tablet scan incomplete. No devices were selected.");
            cancellation.ThrowIfCancellationRequested();
            retained=true;return new(token,result.Readers);
        }finally{
            if(attempted&&!retained){if(OwnerExited)Core.RegisteredOneShot.RecordFault();else await EndTabletScanAsync(token).ConfigureAwait(false);}
        }
    }
    internal async Task<TabletCandidate[]> ScanTabletCandidatesAsync(Guid revision,CancellationToken cancellation){
        var grant=await ScanTabletSelectionAsync(revision,cancellation).ConfigureAwait(false);
        try{return grant.Readers;}finally{await EndTabletScanAsync(grant.Token).ConfigureAwait(false);}
    }
    internal async Task CommitTabletSelectionAsync(Guid token,int reader,int volume){
        if(token==Guid.Empty||reader<0||reader>=16||volume< -1||volume>=16)throw new ArgumentException("Invalid tablet selection.");
        var request=new byte[8];BinaryPrimitives.WriteInt32LittleEndian(request,reader);BinaryPrimitives.WriteInt32LittleEndian(request.AsSpan(4),volume);
        var (reply,body)=await Exchange(81,token,request).ConfigureAwait(false);
        if(reply!=Guid.Empty||body.Length!=1||body[0]!=1)throw new IOException("Tablet selection save not confirmed.");
    }
    internal sealed record TabletVerificationSnapshot(byte State,byte Failure,byte Step,byte Mask,byte Warmup,byte Coverage,byte LastGesture,byte Cleanup,uint Reports){
        internal bool Terminal=>State>=2&&Cleanup!=0;
        internal bool Passed=>State==2&&Step==15&&Cleanup==1;
    }
    internal static TabletVerificationSnapshot DecodeTabletVerification(Guid token,byte[] body){
        if(token!=Guid.Empty||body.Length!=13||body[0]!=1||body[1]>4||body[2]>6||body[3]>15||body[4]>7||body[5]>7||body[6]>1||body[7]>15||body[8]>2||
            (body[1]==2?body[3]!=15:body[3]>=15)||(body[1]<2&&(body[2]!=0||body[8]!=0)))
            throw new IOException("Invalid native tablet verification state.");
        return new(body[1],body[2],body[3],body[4],body[5],body[6],body[7],body[8],BinaryPrimitives.ReadUInt32LittleEndian(body.AsSpan(9)));
    }
    internal async Task<Guid> BeginTabletVerificationAsync(Guid revision){
        if(revision==Guid.Empty)throw new ArgumentException("Missing tablet verification revision.");
        var (token,body)=await Exchange(82,revision,Array.Empty<byte>()).ConfigureAwait(false);
        if(token==Guid.Empty||body.Length!=1||body[0]!=1)throw new IOException("Invalid tablet verification grant.");
        return token;
    }
    internal async Task<TabletVerificationSnapshot> ReadTabletVerificationAsync(Guid token){
        if(token==Guid.Empty)throw new ArgumentException("Missing tablet verification token.");
        var (reply,body)=await Exchange(83,token,Array.Empty<byte>()).ConfigureAwait(false);
        return DecodeTabletVerification(reply,body);
    }
    internal async Task EndTabletVerificationAsync(Guid token){
        try{var (reply,body)=await Exchange(84,token,Array.Empty<byte>()).ConfigureAwait(false);
        if(reply!=Guid.Empty||body.Length!=1||body[0]!=1)throw new IOException("Tablet verification cancellation not acknowledged.");}catch{Core.RegisteredOneShot.RecordFault();throw;}
    }
    internal async Task<TabletVerificationSnapshot> VerifyTabletAsync(Guid revision,IProgress<TabletVerificationSnapshot> progress,CancellationToken cancellation){
        Guid token=Guid.Empty;bool attempted=false;
        try{
            cancellation.ThrowIfCancellationRequested();
            attempted=true;token=await BeginTabletVerificationAsync(revision).ConfigureAwait(false);
            using var signal=EventWaitHandle.OpenExisting(TabletScanEventName(token));
            using var budget=CancellationTokenSource.CreateLinkedTokenSource(cancellation,OwnerToken);
            budget.CancelAfter(TimeSpan.FromSeconds(365));
            while(true){
                budget.Token.ThrowIfCancellationRequested();
                var snapshot=await ReadTabletVerificationAsync(token).ConfigureAwait(false);
                budget.Token.ThrowIfCancellationRequested();
                progress.Report(snapshot);
                if(snapshot.Terminal){if(snapshot.Cleanup!=1)Core.RegisteredOneShot.RecordFault();return snapshot;}
                await Core.RegisteredOneShot.WaitAsync(signal,budget.Token).ConfigureAwait(false);
            }
        }finally{if(attempted){if(OwnerExited)Core.RegisteredOneShot.RecordFault();else await EndTabletVerificationAsync(token).ConfigureAwait(false);}}
    }
    internal async Task SetTabletVolumeModeAsync(Guid revision,byte mode){
        if(revision==Guid.Empty||mode>2)throw new ArgumentException("Invalid tablet volume mode or revision.");
        var (reply,body)=await Exchange(85,revision,new[]{mode}).ConfigureAwait(false);
        if(reply!=Guid.Empty||body.Length!=1||body[0]!=1)throw new IOException("Tablet volume preference save not confirmed.");
    }
    internal byte DialState(bool? visible=null)=>DialStateAsync(visible).GetAwaiter().GetResult();
    internal async Task<byte> DialStateAsync(bool? visible=null,Action<NamedPipeClientStream>? connected=null){
        uint op=visible.HasValue?(visible.Value?5u:6u):4u;
        var (_,body)=await Exchange(op,Guid.Empty,Array.Empty<byte>(),connected).ConfigureAwait(false);
        if(body.Length!=1||body[0]>3||body[0]==2)throw new IOException("Invalid native runtime state.");
        return body[0];
    }
    internal async Task SetOverlayEnabledAsync(int component,bool enabled,Guid revision,Action<NamedPipeClientStream>? connected=null){
        if(component<0||component>3||revision==Guid.Empty)throw new ArgumentException("Invalid component or settings revision.");
        var (_,body)=await Exchange((uint)(8+component*2+(enabled?1:0)),revision,Array.Empty<byte>(),connected).ConfigureAwait(false);
        if(body.Length!=1||body[0]!=(enabled?3:1))throw new IOException("Invalid native settings acknowledgement.");
    }
    internal sealed record AudioState(int Level,bool Muted);
    internal async Task<AudioState?> AudioAsync(int? volume=null,bool? mute=null){
        if(volume.HasValue&&mute.HasValue||volume is <0 or >100)throw new ArgumentException("Invalid audio command.");
        uint op=volume.HasValue?(uint)(100+volume.Value):mute.HasValue?(mute.Value?18u:17u):16u;
        var (_,body)=await Exchange(op,Guid.Empty,Array.Empty<byte>()).ConfigureAwait(false);
        if(body.Length!=1)throw new IOException("Invalid native audio state.");
        if(body[0]==255)return null;
        if((body[0]&127)>100)throw new IOException("Invalid native audio level.");
        return new(body[0]&127,(body[0]&128)!=0);
    }
    internal async Task<int?> BrightnessAsync(int? level=null){
        if(level is <0 or >100)throw new ArgumentOutOfRangeException(nameof(level));
        uint op=level.HasValue?(uint)(300+level.Value):20u;
        var (_,body)=await Exchange(op,Guid.Empty,Array.Empty<byte>()).ConfigureAwait(false);
        if(body.Length!=1||body[0]>100&&body[0]!=255)throw new IOException("Invalid native brightness state.");
        return body[0]==255?null:body[0];
    }
    internal sealed record MediaSnapshot(byte Capabilities,Guid Token,string Title);
    internal async Task<MediaSnapshot> MediaSnapshotAsync(){
        var (token,body)=await Exchange(22,Guid.Empty,Array.Empty<byte>()).ConfigureAwait(false);
        if(body.Length<1||body.Length>2049||(body[0]==0?(token!=Guid.Empty||body.Length!=1):(body[0]<16||body[0]>31||token==Guid.Empty)))
            throw new IOException("Invalid media snapshot.");
        string title;
        try{title=new System.Text.UTF8Encoding(false,true).GetString(body,1,body.Length-1);}
        catch(System.Text.DecoderFallbackException e){throw new IOException("Invalid media title.",e);}
        return new(body[0],token,title);
    }
    internal async Task<bool> MediaCommandAsync(string operation,Guid token){
        if(token==Guid.Empty)throw new ArgumentException("Media token required.");
        uint op=operation switch{"Previous"=>23u,"Toggle"=>24u,"Next"=>25u,"Release"=>26u,_=>throw new ArgumentException("Invalid media command.")};
        var (replyToken,body)=await Exchange(op,token,Array.Empty<byte>()).ConfigureAwait(false);
        if(replyToken!=Guid.Empty||body.Length!=1||body[0]>1)throw new IOException("Invalid media command reply.");
        return body[0]==1;
    }
    internal async Task<byte> MediaCapabilitiesAsync(){
        var (_,body)=await Exchange(21,Guid.Empty,Array.Empty<byte>()).ConfigureAwait(false);
        if(body.Length!=1||body[0]!=0&&(body[0]<16||body[0]>31))throw new IOException("Invalid native media state.");
        return body[0];
    }
    internal async Task<Guid> SubscribeCenterAsync(){
        var (token,body)=await Exchange(27,Guid.Empty,Array.Empty<byte>()).ConfigureAwait(false);
        if(body.Length!=1||body[0]!=1||token==Guid.Empty)throw new IOException("Invalid center subscription.");
        return token;
    }
    internal static string CenterEventName(Guid token)=>@"Local\TouchToys.Center.Events."+token.ToString("B").ToUpperInvariant();
    internal async Task<byte> TakeCenterEventsAsync(Guid token){
        if(token==Guid.Empty)throw new ArgumentException("Center token required.");
        var (reply,body)=await Exchange(29,token,Array.Empty<byte>()).ConfigureAwait(false);
        if(reply!=Guid.Empty||body.Length!=1||body[0]>7)throw new IOException("Invalid center event mask.");
        return body[0];
    }
    internal async Task<bool> UnsubscribeCenterAsync(Guid token){
        if(token==Guid.Empty)throw new ArgumentException("Center token required.");
        var (reply,body)=await Exchange(28,token,Array.Empty<byte>()).ConfigureAwait(false);
        if(reply!=Guid.Empty||body.Length!=1||body[0]>1)throw new IOException("Invalid center release reply.");
        return body[0]==1;
    }
    internal async Task<byte> SystemSwitchesAsync(){
        var (_,body)=await Exchange(19,Guid.Empty,Array.Empty<byte>()).ConfigureAwait(false);
        if(body.Length!=1||(body[0]&15)>4||(body[0]>>4)>4)throw new IOException("Invalid native system state.");
        return body[0];
    }
#if !ORDINARY_ORIGINAL_HOST
    // Visual DTOs and leased transport belong to Hybrid and standalone fixtures.
    internal sealed record BallVisual(int X,int Y,bool Pressed,bool Moving,bool Wheel,int Selected);
    internal sealed record DialVisual(int X,int Y,bool Pressed,bool Inner,bool Moving,bool Menu,int Tool,double Angle);
    internal sealed record PadGeometry(int X,int Y,double Width,double Height);
    internal sealed record PadVisual(PadGeometry Geometry,int Contacts,bool Left,bool Right,bool Middle,bool Moving);
    internal sealed record ArkHeader(int X,int Y,int Count);
    internal sealed record ArkBubbleVisual(int X,int Y,bool Pinned,bool Visible);
    internal sealed record ArkVisual(ArkHeader Header,bool Expanded,bool AllPinned,bool Moving,int Pressed,int Held,ArkBubbleVisual[] Bubbles);
    internal sealed record GamepadNodeVisual(GamepadPresentationLayout.Node Key,int X,int Y,int Width,int Height,double Scale);
    internal sealed record GamepadNodeInventory(GamepadHeader Header,bool Visible,bool Leased,GamepadNodeVisual[] Nodes);
    internal sealed record GamepadHeader(int Layout,int Count);
    internal sealed record GamepadControlVisual(int X,int Y,int Width,int Height,int Direction,bool Pressed,double Dx,double Dy);
    internal sealed record GamepadVisual(GamepadHeader Header,GamepadControlVisual[] Controls);

    // The leased five-role transport is only used by Hybrid and standalone fixtures.
    internal sealed record BallPresentationGrant(Guid Token,int X,int Y);
    internal async Task<BallPresentationGrant> AcquireBallPresentationAsync(Action<NamedPipeClientStream> connected,byte[]? sharedProof=null){
        var (token,body)=await Exchange(31,Guid.Empty,sharedProof??Array.Empty<byte>(),connected).ConfigureAwait(false);
        if(token==Guid.Empty||body.Length!=9||body[0]!=9)throw new IOException("Invalid ball presentation grant.");
        return new(token,BinaryPrimitives.ReadInt32LittleEndian(body.AsSpan(1,4)),BinaryPrimitives.ReadInt32LittleEndian(body.AsSpan(5,4)));
    }
    private static BallVisual DecodeBallVisual(Guid token,byte[] body){
        if(token!=Guid.Empty||body.Length!=10||body[0]>7||body[9]>8||
            (body[9]!=0&&(body[0]&4)==0)||((body[0]&2)!=0&&(body[0]&1)==0))
            throw new IOException("Invalid ball visual state.");
        return new(BinaryPrimitives.ReadInt32LittleEndian(body.AsSpan(1,4)),BinaryPrimitives.ReadInt32LittleEndian(body.AsSpan(5,4)),
            (body[0]&1)!=0,(body[0]&2)!=0,(body[0]&4)!=0,body[9]-1);
    }
    // Reservation is not a capture grant: a future bridge must independently
    // acquire CaptureOwnership and verify its exact live presentation lease.
    internal sealed record BallGlassObservation(uint OwnerPid,bool Live,bool NativeQuiescent);
    internal async Task<BallGlassObservation> ObserveBallGlassAsync(Action<NamedPipeClientStream> connected,bool dial=false,bool ark=false,bool pad=false,bool gamepad=false){
        if((dial?1:0)+(ark?1:0)+(pad?1:0)+(gamepad?1:0)>1)throw new ArgumentException("Select one glass component.");
        var (reply,b)=await Exchange(gamepad?63u:pad?62u:ark?61u:dial?60u:59u,Guid.Empty,Array.Empty<byte>(),connected).ConfigureAwait(false);
        if(reply!=Guid.Empty||b.Length!=5||b[0]>3)throw new IOException("Invalid Ball glass observation.");
        uint owner=BinaryPrimitives.ReadUInt32LittleEndian(b.AsSpan(1,4));
        bool live=(b[0]&1)!=0,idle=(b[0]&2)!=0;
        if(live&&(owner==0||!idle))throw new IOException("Invalid live Ball glass owner.");
        return new(owner,live,idle);
    }
    internal sealed record SharedBackdropObservation(uint OwnerPid,uint Generation,bool Live,bool Published,bool LocalCapture);
    internal static SharedBackdropObservation DecodeSharedBackdropObservation(Guid token,byte[] body){
        if(token!=Guid.Empty||body.Length!=9||body[0]>7)throw new IOException("Invalid shared observation.");
        uint owner=BinaryPrimitives.ReadUInt32LittleEndian(body.AsSpan(1,4)),generation=BinaryPrimitives.ReadUInt32LittleEndian(body.AsSpan(5,4));
        bool live=(body[0]&1)!=0,published=(body[0]&2)!=0,local=(body[0]&4)!=0;
        if(owner==0?(generation!=0||body[0]!=0):generation==0||live&&!local)throw new IOException("Inconsistent shared observation.");
        return new(owner,generation,live,published,local);
    }
    internal async Task<SharedBackdropObservation> ObserveSharedBackdropAsync(Action<NamedPipeClientStream> connected){
        var (reply,body)=await Exchange(65,Guid.Empty,Array.Empty<byte>(),connected).ConfigureAwait(false);
        return DecodeSharedBackdropObservation(reply,body);
    }
    internal enum SharedObservationRole : byte { Ball, Dial, Pad, Ark, Gamepad }
    internal async Task<SharedBackdropObservation> ObserveRoleSharedBackdropAsync(SharedObservationRole role,Action<NamedPipeClientStream> connected,uint expectedPid=0){
        if(!Enum.IsDefined(role))throw new ArgumentOutOfRangeException(nameof(role));
        var query=new byte[5];query[0]=(byte)role;
        BinaryPrimitives.WriteUInt32LittleEndian(query.AsSpan(1),expectedPid);
        var (reply,body)=await Exchange(67,Guid.Empty,query,connected).ConfigureAwait(false);
        var result=DecodeSharedBackdropObservation(reply,body);
        if(expectedPid!=0&&result.OwnerPid!=0&&result.OwnerPid!=expectedPid)throw new IOException("Shared observation owner mismatch.");
        return result;
    }
    internal enum SharedAttemptStage:byte { None,Entered,LeaseOrMaterial,Package,NodeCount,NodeInventory,Monitor,Geometry,Exclusion,Delivery,
        HostState,DemandScope,DemandInventory,PeerPrivacy,NativeWindow,Registry,Capture,Export,Revalidation,OfferReady,Wire,Offered,Exception }
    internal sealed record SharedAttempt(uint Pid,SharedAttemptStage Stage);
    internal static SharedAttempt[] DecodeSharedAttempts(Guid token,byte[] body){
        if(token!=Guid.Empty||body.Length!=26||body[0]!=1)throw new IOException("Invalid shared attempt observation.");
        var attempts=new SharedAttempt[5];
        for(int i=0;i<attempts.Length;i++){
            uint pid=BinaryPrimitives.ReadUInt32LittleEndian(body.AsSpan(1+i*5,4));
            var stage=(SharedAttemptStage)body[5+i*5];
            if(!Enum.IsDefined(stage)||(pid==0)!=(stage==SharedAttemptStage.None))throw new IOException("Invalid shared attempt identity.");
            attempts[i]=new(pid,stage);
        }
        return attempts;
    }
    internal async Task<SharedAttempt[]> ObserveSharedAttemptsAsync(Action<NamedPipeClientStream> connected){
        var (reply,body)=await Exchange(69,Guid.Empty,Array.Empty<byte>(),connected).ConfigureAwait(false);
        return DecodeSharedAttempts(reply,body);
    }
    internal sealed record CaptureInventory(uint Sources,uint Channels,uint Active,uint Demands,uint ExternalOwner,ulong ReservedBytes,
        ulong Ball,ulong Dial,ulong Pad,ulong Ark,ulong Gamepad){
        internal ulong Source(SharedObservationRole role)=>role switch{SharedObservationRole.Ball=>Ball,SharedObservationRole.Dial=>Dial,
            SharedObservationRole.Pad=>Pad,SharedObservationRole.Ark=>Ark,SharedObservationRole.Gamepad=>Gamepad,_=>throw new ArgumentOutOfRangeException(nameof(role))};
    }
    internal static CaptureInventory DecodeCaptureInventory(Guid token,byte[] body){
        if(token!=Guid.Empty||body.Length!=69||body[0]!=1)throw new IOException("Invalid capture inventory.");
        uint U(int i)=>BinaryPrimitives.ReadUInt32LittleEndian(body.AsSpan(i,4));
        ulong L(int i)=>BinaryPrimitives.ReadUInt64LittleEndian(body.AsSpan(i,8));
        var r=new CaptureInventory(U(1),U(5),U(9),U(13),U(17),L(21),L(29),L(37),L(45),L(53),L(61));
        var sources=new[]{r.Ball,r.Dial,r.Pad,r.Ark,r.Gamepad}.Where(x=>x!=0).ToArray();
        if(r.Channels>5||r.Active>r.Channels||r.Demands>5||r.ReservedBytes>256UL*1024*1024||
            (r.Channels==0)!=(r.ReservedBytes==0)||(r.Sources==0&&r.Active!=0)||
            (r.ExternalOwner!=0&&(r.Sources!=0||r.Channels!=0||r.Demands!=0))||
            sources.Length>r.Active||sources.Length>r.Demands||sources.Distinct().Count()>r.Sources)
            throw new IOException("Inconsistent capture inventory.");
        return r;
    }
    internal async Task<CaptureInventory> ObserveCaptureInventoryAsync(Action<NamedPipeClientStream> connected){
        var (reply,body)=await Exchange(68,Guid.Empty,Array.Empty<byte>(),connected).ConfigureAwait(false);
        return DecodeCaptureInventory(reply,body);
    }
    internal sealed record SharedBackdropOffer(uint Generation,uint Width,uint Height,uint AdapterLow,int AdapterHigh,int Left,int Top,int Right,int Bottom,ulong Texture,ulong Frame,ulong Revoked,BallGlassStyle Style);
    internal static SharedBackdropOffer? DecodeSharedBackdropOffer(Guid token,byte[] body){
        if(token!=Guid.Empty||body.Length<1)throw new IOException("Invalid shared backdrop offer.");
        if(body[0]==0&&body.Length==1)return null;
        if(body[0]!=1||body.Length!=117)throw new IOException("Invalid shared backdrop offer length.");
        uint U(int i)=>BinaryPrimitives.ReadUInt32LittleEndian(body.AsSpan(i,4));
        int I(int i)=>BinaryPrimitives.ReadInt32LittleEndian(body.AsSpan(i,4));
        ulong H(int i)=>BinaryPrimitives.ReadUInt64LittleEndian(body.AsSpan(i,8));
        uint generation=U(1),width=U(5),height=U(9);
        int left=I(21),top=I(25),right=I(29),bottom=I(33);
        ulong texture=H(37),frame=H(45),revoked=H(53);
        static bool Handle(ulong v)=>v>0&&v<=long.MaxValue;
        if(generation==0||width==0||height==0||width>8192||height>8192||(ulong)width*height*4>128ul*1024*1024||
            (long)right-left!=width||(long)bottom-top!=height||left < -1000000||top < -1000000||right>1000000||bottom>1000000||
            !Handle(texture)||!Handle(frame)||!Handle(revoked)||texture==frame||texture==revoked||frame==revoked)
            throw new IOException("Invalid shared backdrop geometry or handles.");
        var styleBytes=new byte[57];styleBytes[0]=1;Buffer.BlockCopy(body,61,styleBytes,1,56);
        var style=BallGlassStyle.Decode(Guid.Empty,styleBytes)??throw new IOException("Missing shared style.");
        return new(generation,width,height,U(13),I(17),left,top,right,bottom,texture,frame,revoked,style);
    }
    internal async Task<SharedBackdropOffer?> AcquireSharedBackdropAsync(Guid token,Action<NamedPipeClientStream> connected){
        if(token==Guid.Empty)throw new ArgumentException("Presentation token required.");
        var (reply,body)=await Exchange(64,token,Array.Empty<byte>(),connected).ConfigureAwait(false);
        return DecodeSharedBackdropOffer(reply,body);
    }
    internal async Task<BallGlassStyle?> ReserveBallGlassAsync(Guid token,Action<NamedPipeClientStream> connected){
        if(token==Guid.Empty)throw new ArgumentException("Presentation token required.");
        var (reply,body)=await Exchange(58,token,Array.Empty<byte>(),connected).ConfigureAwait(false);
        return BallGlassStyle.Decode(reply,body);
    }
    internal async Task<BallVisual> ReadBallVisualAsync(Guid token){
        if(token==Guid.Empty)throw new ArgumentException("Presentation token required.");
        var (reply,body)=await Exchange(33,token,Array.Empty<byte>()).ConfigureAwait(false);
        return DecodeBallVisual(reply,body);
    }
    internal async Task<BallVisual> BallPointerAsync(Guid token,uint phase,uint sequence,int x,int y){
        if(token==Guid.Empty||phase is <1 or >7||sequence==0||x is <-1000000 or >1000000||y is <-1000000 or >1000000)
            throw new ArgumentException("Invalid presentation pointer sample.");
        var body=new byte[16];BinaryPrimitives.WriteUInt32LittleEndian(body.AsSpan(0,4),phase);
        BinaryPrimitives.WriteUInt32LittleEndian(body.AsSpan(4,4),sequence);
        BinaryPrimitives.WriteInt32LittleEndian(body.AsSpan(8,4),x);
        BinaryPrimitives.WriteInt32LittleEndian(body.AsSpan(12,4),y);
        var (reply,result)=await Exchange(32,token,body).ConfigureAwait(false);
        return DecodeBallVisual(reply,result);
    }
    private static DialVisual DecodeDialVisual(Guid token,byte[] body){
        if(token!=Guid.Empty||body.Length!=17||body[0]>15||((body[0]&6)!=0&&(body[0]&1)==0))throw new IOException("Invalid Dial visual state.");
        int tool=BinaryPrimitives.ReadInt32LittleEndian(body.AsSpan(9,4)),angle=BinaryPrimitives.ReadInt32LittleEndian(body.AsSpan(13,4));
        if(tool is <0 or >4095||angle is <-180000 or >180000)throw new IOException("Invalid Dial visual geometry.");
        return new(BinaryPrimitives.ReadInt32LittleEndian(body.AsSpan(1,4)),BinaryPrimitives.ReadInt32LittleEndian(body.AsSpan(5,4)),
            (body[0]&1)!=0,(body[0]&2)!=0,(body[0]&4)!=0,(body[0]&8)!=0,tool,angle/1000.0);
    }
    internal async Task<DialVisual> ReadDialVisualAsync(Guid token){
        if(token==Guid.Empty)throw new ArgumentException("Presentation token required.");
        var (reply,body)=await Exchange(37,token,Array.Empty<byte>()).ConfigureAwait(false);
        return DecodeDialVisual(reply,body);
    }
    internal async Task<DialVisual> DialPointerAsync(Guid token,uint phase,uint sequence,int x,int y){
        if(token==Guid.Empty||phase is <1 or >7||sequence==0||x is <-1000000 or >1000000||y is <-1000000 or >1000000)
            throw new ArgumentException("Invalid Dial pointer sample.");
        var body=new byte[16];BinaryPrimitives.WriteUInt32LittleEndian(body.AsSpan(0,4),phase);
        BinaryPrimitives.WriteUInt32LittleEndian(body.AsSpan(4,4),sequence);
        BinaryPrimitives.WriteInt32LittleEndian(body.AsSpan(8,4),x);
        BinaryPrimitives.WriteInt32LittleEndian(body.AsSpan(12,4),y);
        var (reply,result)=await Exchange(36,token,body).ConfigureAwait(false);
        return DecodeDialVisual(reply,result);
    }
    internal sealed record DialPresentationGrant(Guid Token,int X,int Y,int Tool);
    internal async Task<DialPresentationGrant> AcquireDialPresentationAsync(Action<NamedPipeClientStream> connected,byte[]? sharedProof=null){
        var (token,body)=await Exchange(35,Guid.Empty,sharedProof??Array.Empty<byte>(),connected).ConfigureAwait(false);
        if(token==Guid.Empty||body.Length!=13||body[0]!=9)throw new IOException("Invalid Dial presentation grant.");
        int tool=BinaryPrimitives.ReadInt32LittleEndian(body.AsSpan(9,4));
        if(tool is <0 or >4095)throw new IOException("Invalid Dial tool index.");
        return new(token,BinaryPrimitives.ReadInt32LittleEndian(body.AsSpan(1,4)),BinaryPrimitives.ReadInt32LittleEndian(body.AsSpan(5,4)),tool);
    }
    internal sealed record DialPresentationSnapshot(int X,int Y,bool Enabled,bool Visible,bool MenuOpen,int Tool,bool Leased=false);
    internal async Task<DialPresentationSnapshot> QueryDialPresentationAsync(Action<NamedPipeClientStream>? connected=null){
        var (token,body)=await Exchange(34,Guid.Empty,Array.Empty<byte>(),connected).ConfigureAwait(false);
        if(token!=Guid.Empty||body.Length!=13||body[0]>15||((body[0]&2)!=0&&(body[0]&1)==0)||((body[0]&4)!=0&&(body[0]&2)==0)||((body[0]&8)!=0&&(body[0]&7)!=1))
            throw new IOException("Invalid Dial presentation state.");
        int tool=BinaryPrimitives.ReadInt32LittleEndian(body.AsSpan(9,4));
        if(tool is <0 or >4095)throw new IOException("Invalid Dial tool index.");
        return new(BinaryPrimitives.ReadInt32LittleEndian(body.AsSpan(1,4)),BinaryPrimitives.ReadInt32LittleEndian(body.AsSpan(5,4)),
            (body[0]&1)!=0,(body[0]&2)!=0,(body[0]&4)!=0,tool,(body[0]&8)!=0);
    }
    internal sealed record PadPresentationSnapshot(PadGeometry Geometry,bool Enabled,bool Visible,bool Leased);
    internal sealed record PadPresentationGrant(Guid Token,PadGeometry Geometry);
    private static PadGeometry DecodePadGeometry(byte[] b){
        int x=BinaryPrimitives.ReadInt32LittleEndian(b.AsSpan(1,4)),y=BinaryPrimitives.ReadInt32LittleEndian(b.AsSpan(5,4));
        int w=BinaryPrimitives.ReadInt32LittleEndian(b.AsSpan(9,4)),h=BinaryPrimitives.ReadInt32LittleEndian(b.AsSpan(13,4));
        if(x is <-1000000 or >1000000||y is <-1000000 or >1000000||w is <180000 or >900000||h is <140000 or >700000)throw new IOException("Invalid Pad geometry.");
        return new(x,y,w/1000.0,h/1000.0);
    }
    internal async Task<PadPresentationSnapshot> QueryPadPresentationAsync(Action<NamedPipeClientStream>? connected=null){
        var (token,b)=await Exchange(38,Guid.Empty,Array.Empty<byte>(),connected).ConfigureAwait(false);
        if(token!=Guid.Empty||b.Length!=17||b[0] is not (0 or 1 or 3 or 9))throw new IOException("Invalid Pad presentation state.");
        return new(DecodePadGeometry(b),(b[0]&1)!=0,(b[0]&2)!=0,(b[0]&8)!=0);
    }
    internal async Task<PadPresentationGrant> AcquirePadPresentationAsync(Action<NamedPipeClientStream> connected,byte[]? sharedProof=null){
        var (token,b)=await Exchange(39,Guid.Empty,sharedProof??Array.Empty<byte>(),connected).ConfigureAwait(false);
        if(token==Guid.Empty||b.Length!=17||b[0]!=9)throw new IOException("Invalid Pad presentation grant.");
        return new(token,DecodePadGeometry(b));
    }
    private static PadVisual DecodePadVisual(Guid token,byte[] b){
        if(token!=Guid.Empty||b.Length!=18||b[0]>15||b[17]>8||(b[17]==0&&b[0]!=0)||((b[0]&8)!=0&&(b[0]&7)!=0))
            throw new IOException("Invalid Pad visual state.");
        return new(DecodePadGeometry(b),b[17],(b[0]&1)!=0,(b[0]&2)!=0,(b[0]&4)!=0,(b[0]&8)!=0);
    }
    internal async Task<PadVisual> ReadPadVisualAsync(Guid token,Action<NamedPipeClientStream>? connected=null){
        if(token==Guid.Empty)throw new ArgumentException("Presentation token required.");
        var (reply,b)=await Exchange(41,token,Array.Empty<byte>(),connected).ConfigureAwait(false);
        return DecodePadVisual(reply,b);
    }
    internal Task<PadVisual> PadPointerAsync(Guid token,PresentationRawContacts.Sample sample,Action<NamedPipeClientStream>? connected=null)=>
        PadPointerBatchAsync(token,new[]{sample},connected);
    internal async Task<PadVisual> PadPointerBatchAsync(Guid token,System.Collections.Generic.IReadOnlyList<PresentationRawContacts.Sample> samples,Action<NamedPipeClientStream>? connected=null){
        if(token==Guid.Empty||samples.Count is <1 or >8)throw new ArgumentException("Invalid Pad pointer batch.");
        var body=new byte[samples.Count*20];
        uint prior=0;
        for(int i=0;i<samples.Count;i++){
            var sample=samples[i];
            if(sample.Sequence==0||sample.Phase is <1 or >4||
                (i>0&&(prior==uint.MaxValue||sample.Sequence!=prior+1))||
                (sample.Phase==4?(sample.Id!=0||sample.X!=0||sample.Y!=0||i!=samples.Count-1):sample.Id is 0 or >65535||sample.X is <-1000000 or >1000000||sample.Y is <-1000000 or >1000000))
                throw new ArgumentException("Invalid Pad pointer sample.");
            sample.Encode().CopyTo(body,i*20);prior=sample.Sequence;
        }
        var (reply,b)=await Exchange(40,token,body,connected).ConfigureAwait(false);
        return DecodePadVisual(reply,b);
    }
    internal sealed record ArkPresentationGrant(Guid Token,ArkHeader Header);
    internal sealed record ArkPresentationSnapshot(ArkHeader Header,bool Enabled,bool Visible,bool Leased);
    private static ArkHeader DecodeArkHeader(byte[] b){
        int x=BinaryPrimitives.ReadInt32LittleEndian(b.AsSpan(1,4)),y=BinaryPrimitives.ReadInt32LittleEndian(b.AsSpan(5,4));
        int count=BinaryPrimitives.ReadUInt16LittleEndian(b.AsSpan(9,2));
        if(x is <-1000000 or >1000000||y is <-1000000 or >1000000||count>128)throw new IOException("Invalid Ark geometry.");
        return new(x,y,count);
    }
    internal async Task<ArkPresentationSnapshot> QueryArkPresentationAsync(Action<NamedPipeClientStream>? connected=null){
        var (token,b)=await Exchange(42,Guid.Empty,Array.Empty<byte>(),connected).ConfigureAwait(false);
        if(token!=Guid.Empty||b.Length!=11||b[0] is not (0 or 1 or 3 or 9))throw new IOException("Invalid Ark state.");
        return new(DecodeArkHeader(b),(b[0]&1)!=0,(b[0]&2)!=0,(b[0]&8)!=0);
    }
    internal async Task<ArkPresentationGrant> AcquireArkPresentationAsync(Action<NamedPipeClientStream> connected,byte[]? sharedProof=null){
        var (token,b)=await Exchange(43,Guid.Empty,sharedProof??Array.Empty<byte>(),connected).ConfigureAwait(false);
        if(token==Guid.Empty||b.Length!=11||b[0]!=9)throw new IOException("Invalid Ark grant.");
        return new(token,DecodeArkHeader(b));
    }
    private static ArkVisual DecodeArkVisual(Guid token,byte[] b){
        if(token!=Guid.Empty||b.Length<15||b[0]>7)throw new IOException("Invalid Ark visual state.");
        var header=DecodeArkHeader(b);
        int pressed=BinaryPrimitives.ReadInt16LittleEndian(b.AsSpan(11,2)),held=BinaryPrimitives.ReadInt16LittleEndian(b.AsSpan(13,2));
        if(b.Length!=15+header.Count*9||pressed< -2||pressed>=header.Count||held< -1||held>=header.Count)throw new IOException("Invalid Ark visual slots.");
        var bubbles=new ArkBubbleVisual[header.Count];
        for(int i=0;i<bubbles.Length;i++){
            int at=15+i*9,x=BinaryPrimitives.ReadInt32LittleEndian(b.AsSpan(at,4)),y=BinaryPrimitives.ReadInt32LittleEndian(b.AsSpan(at+4,4));byte flags=b[at+8];
            bool visible=(flags&2)!=0;
            if(x is <-1000000 or >1000000||y is <-1000000 or >1000000||flags>3||visible!=((b[0]&3)!=0||(flags&1)!=0)||(held==i&&!visible))
                throw new IOException("Invalid Ark bubble state.");
            bubbles[i]=new(x,y,(flags&1)!=0,visible);
        }
        return new(header,(b[0]&1)!=0,(b[0]&2)!=0,(b[0]&4)!=0,pressed,held,bubbles);
    }
    internal async Task<ArkVisual> ReadArkVisualAsync(Guid token,Action<NamedPipeClientStream>? connected=null){
        if(token==Guid.Empty)throw new ArgumentException("Presentation token required.");
        var (reply,b)=await Exchange(45,token,Array.Empty<byte>(),connected).ConfigureAwait(false);
        return DecodeArkVisual(reply,b);
    }
    internal async Task<ArkVisual> ArkPointerAsync(Guid token,int slot,uint phase,uint sequence,int x,int y,Action<NamedPipeClientStream>? connected=null){
        if(token==Guid.Empty||slot is <-1 or >=128||phase is <1 or >7||sequence==0||x is <-1000000 or >1000000||y is <-1000000 or >1000000)
            throw new ArgumentException("Invalid Ark pointer sample.");
        var body=new byte[20];BinaryPrimitives.WriteInt32LittleEndian(body.AsSpan(0,4),slot);
        BinaryPrimitives.WriteUInt32LittleEndian(body.AsSpan(4,4),phase);BinaryPrimitives.WriteUInt32LittleEndian(body.AsSpan(8,4),sequence);
        BinaryPrimitives.WriteInt32LittleEndian(body.AsSpan(12,4),x);BinaryPrimitives.WriteInt32LittleEndian(body.AsSpan(16,4),y);
        var (reply,b)=await Exchange(44,token,body,connected).ConfigureAwait(false);return DecodeArkVisual(reply,b);
    }
    internal async Task ResumeGamepadSharedAsync(Guid token,uint generation,Action<NamedPipeClientStream> connected){
        if(token==Guid.Empty||generation==0)throw new ArgumentException("Invalid Gamepad shared layout generation.");
        var body=new byte[4];BinaryPrimitives.WriteUInt32LittleEndian(body,generation);
        var (reply,b)=await Exchange(66,token,body,connected).ConfigureAwait(false);
        if(reply!=Guid.Empty||b.Length!=1||b[0]!=1)throw new IOException("Native Gamepad shared resume refused.");
    }
    internal async Task RegisterGamepadWindowsAsync(Guid token,uint generation,Action<NamedPipeClientStream> connected){
        if(token==Guid.Empty||generation==0)throw new ArgumentException("Invalid Gamepad window generation.");
        var body=new byte[4];BinaryPrimitives.WriteUInt32LittleEndian(body,generation);
        var (reply,b)=await Exchange(54,token,body,connected).ConfigureAwait(false);
        if(reply!=Guid.Empty||b.Length!=1||b[0]!=1)throw new IOException("Native Gamepad window registration failed.");
    }
    internal async Task<GamepadNodeInventory> QueryGamepadNodesAsync(Action<NamedPipeClientStream>? connected=null){
        var (token,b)=await Exchange(53,Guid.Empty,Array.Empty<byte>(),connected).ConfigureAwait(false);
        return DecodeGamepadNodeInventory(token,b);
    }
    private static GamepadNodeInventory DecodeGamepadNodeInventory(Guid token,byte[] b){
        if(token!=Guid.Empty||b.Length<30||b[0] is not (1 or 3 or 9))throw new IOException("Invalid Gamepad node inventory.");
        var header=DecodeGamepadHeader(b);
        if(b.Length!=5+header.Count*25)throw new IOException("Invalid Gamepad node count.");
        var nodes=new GamepadNodeVisual[header.Count];int controls=0,previousNative=-1,previousShield=-1;bool selector=false,shield=false;
        for(int i=0;i<nodes.Length;i++){
            int at=5+i*25,role=b[at];
            int config=BinaryPrimitives.ReadUInt16LittleEndian(b.AsSpan(at+1,2)),native=BinaryPrimitives.ReadUInt16LittleEndian(b.AsSpan(at+3,2));
            int Read(int offset)=>BinaryPrimitives.ReadInt32LittleEndian(b.AsSpan(at+5+offset,4));
            int x=Read(0),y=Read(4),w=Read(8),h=Read(12),scale=Read(16);
            if(x is <-1000000 or >1000000||y is <-1000000 or >1000000||w<1||h<1||w>(role==2?30720:4800)||h>(role==2?17280:4800)||scale is <500 or >8000||native<=previousNative)
                throw new IOException("Invalid Gamepad node geometry.");
            if(role==0){if(selector||shield||config!=controls||native!=controls)throw new IOException("Invalid control identity.");controls++;}
            else if(role==1){if(controls==0||selector||shield||config!=0||native!=controls)throw new IOException("Invalid selector identity.");selector=true;}
            else if(role==2){if(controls==0||config<=previousShield||native!=controls+(selector?1:0)+config)throw new IOException("Invalid shield identity.");shield=true;previousShield=config;}
            else throw new IOException("Invalid Gamepad node role.");
            nodes[i]=new(new((GamepadPresentationNodeRole)role,config,native),x,y,w,h,scale/1000.0);previousNative=native;
        }
        if(controls==0)throw new IOException("Missing Gamepad controls.");
        return new(header,(b[0]&2)!=0,(b[0]&8)!=0,nodes);
    }
    internal sealed record GamepadObservedWindow(ulong Hwnd,GamepadPresentationNodeRole Role,int Left,int Top,int Right,int Bottom);
    internal sealed record GamepadObservation(uint Generation,int Layout,uint HostPid,GamepadObservedWindow[] Windows);
    internal async Task<GamepadObservation> ObserveGamepadWindowsAsync(Action<NamedPipeClientStream> connected){
        var (token,b)=await Exchange(57,Guid.Empty,Array.Empty<byte>(),connected).ConfigureAwait(false);
        if(token!=Guid.Empty||b.Length<38||b[0]!=1)throw new IOException("Invalid Gamepad observation.");
        uint generation=BinaryPrimitives.ReadUInt32LittleEndian(b.AsSpan(1,4));
        int layout=BinaryPrimitives.ReadUInt16LittleEndian(b.AsSpan(5,2));
        uint pid=BinaryPrimitives.ReadUInt32LittleEndian(b.AsSpan(7,4));
        int count=BinaryPrimitives.ReadUInt16LittleEndian(b.AsSpan(11,2));
        if(generation==0||pid==0||count is <1 or >128||b.Length!=13+count*25)throw new IOException("Invalid Gamepad observation identity.");
        var seen=new System.Collections.Generic.HashSet<ulong>();var windows=new GamepadObservedWindow[count];int controls=0,selectors=0;
        for(int i=0;i<count;i++){
            int at=13+i*25;ulong hwnd=BinaryPrimitives.ReadUInt64LittleEndian(b.AsSpan(at,8));int role=b[at+8];
            int Read(int offset)=>BinaryPrimitives.ReadInt32LittleEndian(b.AsSpan(at+9+offset,4));
            int l=Read(0),t=Read(4),r=Read(8),bottom=Read(12);
            if(hwnd==0||!seen.Add(hwnd)||role>2||l is <-1000000 or >1000000||t is <-1000000 or >1000000||r is <-1000000 or >1000000||bottom is <-1000000 or >1000000||r<=l||bottom<=t)
                throw new IOException("Invalid Gamepad observed window.");
            if(role==0)controls++;else if(role==1)selectors++;
            windows[i]=new(hwnd,(GamepadPresentationNodeRole)role,l,t,r,bottom);
        }
        if(controls==0||selectors>1)throw new IOException("Invalid Gamepad observed roles.");
        return new(generation,layout,pid,windows);
    }
    internal sealed record GamepadReleaseTicket(uint Generation,int Next,ulong Deadline);
    internal sealed record GamepadTransition(uint Generation,bool SelectorPressed,GamepadReleaseTicket? Release);
    internal async Task<GamepadTransition> QueryGamepadTransitionAsync(Guid token,Action<NamedPipeClientStream> connected){
        if(token==Guid.Empty)throw new ArgumentException("Gamepad token required.");
        var (reply,b)=await Exchange(55,token,Array.Empty<byte>(),connected).ConfigureAwait(false);
        if(reply!=Guid.Empty||b.Length!=15||b[0]>2)throw new IOException("Invalid Gamepad transition.");
        uint generation=BinaryPrimitives.ReadUInt32LittleEndian(b.AsSpan(1,4));
        int next=BinaryPrimitives.ReadUInt16LittleEndian(b.AsSpan(5,2));
        ulong deadline=BinaryPrimitives.ReadUInt64LittleEndian(b.AsSpan(7,8));
        if(generation==0||(b[0]==1?deadline==0:next!=0||deadline!=0))throw new IOException("Invalid Gamepad transition fields.");
        return new(generation,b[0]==2,b[0]==1?new(generation,next,deadline):null);
    }
    internal async Task<GamepadNodeInventory> AcknowledgeGamepadReleaseAsync(Guid token,GamepadReleaseTicket ticket,Action<NamedPipeClientStream> connected){
        if(token==Guid.Empty||ticket.Generation==0||ticket.Next is <0 or >65535||ticket.Deadline==0)throw new ArgumentException("Invalid Gamepad release ticket.");
        var body=new byte[14];BinaryPrimitives.WriteUInt32LittleEndian(body.AsSpan(0,4),ticket.Generation);
        BinaryPrimitives.WriteUInt16LittleEndian(body.AsSpan(4,2),(ushort)ticket.Next);BinaryPrimitives.WriteUInt64LittleEndian(body.AsSpan(6,8),ticket.Deadline);
        var (reply,b)=await Exchange(56,token,body,connected).ConfigureAwait(false);
        var inventory=DecodeGamepadNodeInventory(reply,b);
        if(inventory.Header.Layout!=ticket.Next||inventory.Visible||!inventory.Leased)throw new IOException("Invalid prepared Gamepad layout.");
        return inventory;
    }
    internal sealed record GamepadPresentationSnapshot(GamepadHeader Header,bool Enabled,bool Visible,bool Leased);
    internal sealed record GamepadPresentationGrant(Guid Token,GamepadHeader Header);
    private static GamepadHeader DecodeGamepadHeader(byte[] b){
        int index=BinaryPrimitives.ReadUInt16LittleEndian(b.AsSpan(1,2)),count=BinaryPrimitives.ReadUInt16LittleEndian(b.AsSpan(3,2));
        if(count is <1 or >128)throw new IOException("Invalid Gamepad control count.");
        return new(index,count);
    }
    internal async Task<GamepadPresentationSnapshot> QueryGamepadPresentationAsync(Action<NamedPipeClientStream>? connected=null){
        var (token,b)=await Exchange(49,Guid.Empty,Array.Empty<byte>(),connected).ConfigureAwait(false);
        if(token!=Guid.Empty||b.Length!=5||b[0] is not (0 or 1 or 3 or 9))throw new IOException("Invalid Gamepad presentation state.");
        return new(DecodeGamepadHeader(b),(b[0]&1)!=0,(b[0]&2)!=0,(b[0]&8)!=0);
    }
    internal async Task<GamepadPresentationGrant> AcquireGamepadPresentationAsync(Action<NamedPipeClientStream> connected,byte[]? sharedProof=null){
        var (token,b)=await Exchange(50,Guid.Empty,sharedProof??Array.Empty<byte>(),connected).ConfigureAwait(false);
        if(token==Guid.Empty||b.Length!=5||b[0]!=9)throw new IOException("Invalid Gamepad presentation grant.");
        return new(token,DecodeGamepadHeader(b));
    }
    private static GamepadVisual DecodeGamepadVisual(Guid token,byte[] b){
        if(token!=Guid.Empty||b.Length<31||b[0]!=0)throw new IOException("Invalid Gamepad visual state.");
        var header=DecodeGamepadHeader(b);
        if(b.Length!=5+header.Count*26)throw new IOException("Invalid Gamepad visual count.");
        var controls=new GamepadControlVisual[header.Count];
        for(int i=0;i<controls.Length;i++){
            int at=5+i*26;
            int Read(int offset)=>BinaryPrimitives.ReadInt32LittleEndian(b.AsSpan(at+offset,4));
            int x=Read(0),y=Read(4),w=Read(8),h=Read(12),dx=Read(16),dy=Read(20);
            int dir=b[at+24]-1;byte pressed=b[at+25];
            if(x is <-1000000 or >1000000||y is <-1000000 or >1000000||w is <1 or >4800||h is <1 or >4800||
                dx is <-168000 or >168000||dy is <-168000 or >168000||dir is <-1 or >7||pressed>1||(pressed==0&&(dir!=-1||dx!=0||dy!=0)))
                throw new IOException("Invalid Gamepad control visual.");
            controls[i]=new(x,y,w,h,dir,pressed!=0,dx/1000.0,dy/1000.0);
        }
        return new(header,controls);
    }
    internal async Task<GamepadVisual> ReadGamepadVisualAsync(Guid token,Action<NamedPipeClientStream>? connected=null){
        if(token==Guid.Empty)throw new ArgumentException("Presentation token required.");
        var (reply,b)=await Exchange(52,token,Array.Empty<byte>(),connected).ConfigureAwait(false);
        return DecodeGamepadVisual(reply,b);
    }
    internal Task<GamepadVisual> GamepadPointerAsync(Guid token,PresentationSlottedContacts.Sample sample,Action<NamedPipeClientStream>? connected=null)=>
        GamepadPointerBatchAsync(token,new[]{sample},connected);
    internal async Task<GamepadVisual> GamepadPointerBatchAsync(Guid token,System.Collections.Generic.IReadOnlyList<PresentationSlottedContacts.Sample> samples,Action<NamedPipeClientStream>? connected=null){
        if(token==Guid.Empty||samples.Count is <1 or >8)throw new ArgumentException("Invalid Gamepad pointer batch.");
        var body=new byte[samples.Count*28];uint prior=0,generation=0;
        for(int i=0;i<samples.Count;i++){
            var sample=samples[i];var p=sample.Pointer;
            if(sample.Generation==0||p.Sequence==0||p.Phase is <1 or >4||(i>0&&(prior==uint.MaxValue||p.Sequence!=prior+1||sample.Generation!=generation))||
                (p.Phase==4?sample.Slot!=-1||p.Id!=0||p.X!=0||p.Y!=0||i!=samples.Count-1:sample.Slot is <0 or >=128||p.Id is 0 or >65535||p.X is <-1000000 or >1000000||p.Y is <-1000000 or >1000000))
                throw new ArgumentException("Invalid Gamepad pointer.");
            sample.Encode().CopyTo(body,i*28);prior=p.Sequence;generation=sample.Generation;
        }
        var (reply,b)=await Exchange(51,token,body,connected).ConfigureAwait(false);
        return DecodeGamepadVisual(reply,b);
    }
    internal sealed record BallPresentationSnapshot(int X,int Y,bool Enabled,bool Visible,bool WheelOpen,bool Leased);
    internal async Task<BallPresentationSnapshot> QueryBallPresentationAsync(Action<NamedPipeClientStream>? connected=null){
        var (token,body)=await Exchange(30,Guid.Empty,Array.Empty<byte>(),connected).ConfigureAwait(false);
        if(token!=Guid.Empty||body.Length!=9||body[0]>15||(body[0]&4)!=0&&(body[0]&2)==0||(body[0]&8)!=0&&(body[0]&2)!=0)
            throw new IOException("Invalid ball presentation state.");
        return new(BinaryPrimitives.ReadInt32LittleEndian(body.AsSpan(1,4)),BinaryPrimitives.ReadInt32LittleEndian(body.AsSpan(5,4)),
            (body[0]&1)!=0,(body[0]&2)!=0,(body[0]&4)!=0,(body[0]&8)!=0);
    }
#endif
    internal async Task<byte> OverlayStateAsync(){
        var (_,body)=await Exchange(7,Guid.Empty,Array.Empty<byte>()).ConfigureAwait(false);
        if(body.Length!=1||((body[0]>>4)&~(body[0]&15))!=0)throw new IOException("Invalid native overlay state.");
        return body[0];
    }
    async Task<(Guid,byte[])> Exchange(uint operation,Guid revision,byte[] body,Action<NamedPipeClientStream>? connected=null){
        if(body.Length>Max)throw new IOException("Settings exceed size limit");
        using var ownerWork=owner?.EnterExchange();if(owner!=null&&ownerWork==null)throw new IOException("Native owner is closing.");
        using var scopeWork=scope?.Enter();if(scope!=null&&scopeWork==null)throw new IOException("Native scope is closing.");
        using var deadline=CancellationTokenSource.CreateLinkedTokenSource(lifetime,owner?.Token??default);
        deadline.CancelAfter(TimeSpan.FromSeconds(5));
        deadline.Token.ThrowIfCancellationRequested();
        var ct=deadline.Token;
        using var pipe=new NamedPipeClientStream(".",name,PipeDirection.InOut,
            PipeOptions.Asynchronous|PipeOptions.CurrentUserOnly,TokenImpersonationLevel.Identification);
        await pipe.ConnectAsync(ct).ConfigureAwait(false);
        owner?.BindOrVerify(pipe);connected?.Invoke(pipe);
        var header=new byte[Header];
        BinaryPrimitives.WriteUInt32LittleEndian(header.AsSpan(0),Magic);
        BinaryPrimitives.WriteUInt32LittleEndian(header.AsSpan(4),operation);
        BinaryPrimitives.WriteUInt32LittleEndian(header.AsSpan(8),(uint)body.Length);
        revision.TryWriteBytes(header.AsSpan(12));
        await pipe.WriteAsync(header,ct).ConfigureAwait(false);
        if(body.Length!=0)await pipe.WriteAsync(body,ct).ConfigureAwait(false);
        await pipe.ReadExactlyAsync(header,ct).ConfigureAwait(false);
        if(BinaryPrimitives.ReadUInt32LittleEndian(header)!=Magic)throw new IOException("Invalid native settings reply");
        uint code=BinaryPrimitives.ReadUInt32LittleEndian(header.AsSpan(4));
        uint length=BinaryPrimitives.ReadUInt32LittleEndian(header.AsSpan(8));
        if(length>Max||(operation!=1&&operation<4&&length!=0)||(operation>=4&&code==0&&(operation==22?(length<1||length>2049):(operation==30||operation==31)?length!=9:(operation==32||operation==33)?length!=10:(operation==34||operation==35)?length!=13:(operation>=36&&operation<=39)?length!=17:(operation==40||operation==41)?length!=18:(operation==42||operation==43)?length!=11:(operation==44||operation==45)?(length<15||length>1167||(length-15)%9!=0):(operation==49||operation==50)?length!=5:(operation==51||operation==52)?(length<31||length>3333||(length-5)%26!=0):(operation==53||operation==56)?(length<30||length>3205||(length-5)%25!=0):operation==55?length!=15:operation==57?(length<38||length>3213||(length-13)%25!=0):operation==58?(length!=1&&length!=57):(operation>=59&&operation<=63)?length!=5:operation==64?(length!=1&&length!=117):(operation==65||operation==67)?length!=9:operation==68?length!=69:operation==69?length!=26:operation==75?(length<1||length>129||(length-1)%4!=0):operation==77?length!=8:operation==79?(length<1||length>262145):operation==83?length!=13:length!=1))||(code!=0&&length!=0))throw new IOException("Invalid native settings response length");
        byte[] result=new byte[(int)length];
        if(result.Length!=0)await pipe.ReadExactlyAsync(result,ct).ConfigureAwait(false);
        await pipe.WriteAsync(new byte[]{1},ct).ConfigureAwait(false);
        if(code!=0)throw new IOException(code==1?"Settings changed elsewhere; reopen settings before saving.":$"Native settings write failed ({code}).");
        return (new Guid(header.AsSpan(12,16)),result);
    }
    // Apply only fields modified by this UI. Preserve unrecognized object
    // fields from the source JSON; arrays are deliberate whole-list edits.
    // Three-way patch from the UI's remembered raw view. Only changed fields
    // are admitted; arrays are atomic, missing and null are distinct.
    // A concurrent edit to the same field is never silently overwritten.
    internal static bool TryRebase(JsonObject expected,JsonObject desired,JsonObject latest,out JsonObject result){
        result=(JsonObject)latest.DeepClone();
        foreach(var key in expected.Select(p=>p.Key).Union(desired.Select(p=>p.Key),StringComparer.Ordinal)){
            bool had=expected.TryGetPropertyValue(key,out var old);
            bool want=desired.TryGetPropertyValue(key,out var next);
            if(had==want&&JsonNode.DeepEquals(old,next))continue;
            bool exists=latest.TryGetPropertyValue(key,out var actual);
            if(exists==want&&JsonNode.DeepEquals(actual,next))continue;
            if(had&&want&&old is JsonObject a&&next is JsonObject b&&actual is JsonObject c){
                if(!TryRebase(a,b,c,out var nested))return false;
                result[key]=nested;continue;
            }
            if(had!=exists||!JsonNode.DeepEquals(old,actual))return false;
            if(want)result[key]=next?.DeepClone();else result.Remove(key);
        }
        return true;
    }
    internal static JsonObject Merge(JsonObject source,JsonObject before,JsonObject after){
        var result=(JsonObject)source.DeepClone();
        foreach(var pair in after){
            before.TryGetPropertyValue(pair.Key,out var previous);
            if(JsonNode.DeepEquals(previous,pair.Value)&&before.ContainsKey(pair.Key))continue;
            if(previous is JsonObject oldObject&&pair.Value is JsonObject newObject&&
                result[pair.Key] is JsonObject existing)result[pair.Key]=Merge(existing,oldObject,newObject);
            else result[pair.Key]=pair.Value?.DeepClone();
        }
        foreach(var pair in before)if(!after.ContainsKey(pair.Key))result.Remove(pair.Key);
        return result;
    }
}
// One retained exact pipe-server process for the lifetime of a Settings/Center
// host. A replacement process cannot inherit the old model or runtime tokens.
internal sealed class NativeOwnerLifetime : IDisposable {
    [DllImport("kernel32.dll")]private static extern bool GetNamedPipeServerProcessId(SafePipeHandle pipe,out uint pid);
    [DllImport("kernel32.dll",SetLastError=true)]private static extern SafeWaitHandle OpenProcess(uint access,bool inherit,uint pid);
    [DllImport("kernel32.dll")]private static extern uint WaitForSingleObject(SafeWaitHandle process,uint ms);
    private sealed class ProcessWait:WaitHandle {
        internal ProcessWait(SafeWaitHandle handle){SafeWaitHandle=handle;}
    }
    private readonly object gate=new();
    private readonly CancellationTokenSource lost=new();
    internal CancellationToken Token{get;}
    private ProcessWait? process;
    private uint pid;
    private Core.RegisteredOneShot? registration;
    private readonly Core.AsyncWorkLifetime callbacks=new(),exchanges=new();
    internal IDisposable? EnterExchange(){lock(gate)return disposed?null:exchanges.Enter();}
    private bool disposed;
    internal NativeOwnerLifetime(){Token=lost.Token;}
    private bool LiveLocked()=>!disposed&&process!=null&&WaitForSingleObject(process.SafeWaitHandle,0)==258;
    internal bool IsLive{get{lock(gate)return LiveLocked();}}
    internal bool Exited{get{lock(gate)return !disposed&&process!=null&&WaitForSingleObject(process.SafeWaitHandle,0)==0;}}
    internal bool Owns(uint candidate){lock(gate)return candidate==pid&&LiveLocked();}
    internal void BindOrVerify(NamedPipeClientStream pipe){
        lock(gate){
            if(disposed||!GetNamedPipeServerProcessId(pipe.SafePipeHandle,out uint candidate)||candidate==0)
                throw new IOException("Native owner unavailable.");
            if(process==null){
                var handle=OpenProcess(0x00100000,false,candidate);
                if(handle.IsInvalid||WaitForSingleObject(handle,0)!=258){handle.Dispose();throw new IOException("Native owner is not live.");}
                process=new ProcessWait(handle);pid=candidate;
            }
            if(candidate!=pid||!LiveLocked())throw new IOException("Native owner changed or exited.");
        }
    }
    internal void Arm(Action exited){
        lock(gate){
            if(disposed||process==null||registration!=null)throw new InvalidOperationException("Native owner wait unavailable.");
            registration=new Core.RegisteredOneShot(process,callbacks,()=>{
                lock(gate){if(disposed||process==null||WaitForSingleObject(process.SafeWaitHandle,0)!=0)return;}
                try{lost.Cancel();}catch(Exception error){Core.RegisteredOneShot.RecordFault();Debug.WriteLine(error);}
                // Caller only posts to the owning UI dispatcher. No GUI or pipe
                // operations on the wait callback.
                try{lock(gate){if(!disposed)exited();}}catch(Exception error){Core.RegisteredOneShot.RecordFault();Debug.WriteLine(error);}
            });
        }
    }
    public void Dispose(){
        Core.RegisteredOneShot? wait;ProcessWait? handle;
        lock(gate){
            if(disposed)return;disposed=true;
            wait=registration;registration=null;handle=process;process=null;
        }
        var drained=callbacks.Close();var ipcDrained=exchanges.Close();
        try{lost.Cancel();}catch(Exception error){Core.RegisteredOneShot.RecordFault();Debug.WriteLine(error);}
        long deadline=Environment.TickCount64+1000;
        bool waitClean=wait==null||wait.ConfirmRetirement(deadline,drained);
        if(!waitClean||!ipcDrained.Wait(Core.RegisteredOneShot.Remaining(deadline))){
            Core.RegisteredOneShot.Quarantine((this,wait,handle,lost));return;
        }
        try{handle?.Dispose();}finally{lost.Dispose();}
    }
}