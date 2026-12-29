using System.Text.Json;
using TouchAssistant.Core;
using TouchAssistant.Models;
using TouchAssistant.Services;

if(args.Contains("--v0810")){V0810Checks.Run();return;}
if(args.Contains("--v087")){V087Checks.Run();return;}
int count = 0;
void Check(bool condition, string description) { if (!condition) throw new Exception(description); count++; }

await GithubUpdateChecks.Run(Check);

{
    var frame=new PassiveTouchFrames();
    var events=new List<(uint Id,int Y,bool Down,bool Up)>();
    int canceled=0;
    void Record(PassiveTouchContact p,bool d,bool u)=>events.Add((p.Id,p.Y,d,u));
    void Cancel()=>canceled++;
    PassiveTouchContact P(uint id,int y,uint tip=1)=>new(id,80,y,tip);
    frame.Feed(7,new[]{P(0,10),P(2,12)},100,Record,Cancel);
    frame.Feed(8,new[]{P(0,999,0)},110,Record,Cancel);
    frame.Feed(7,new[]{P(0,100),P(2,112)},200,Record,Cancel);
    frame.Feed(7,new[]{P(0,0,0),P(2,125)},220,Record,Cancel);
    frame.Feed(7,new[]{P(2,0,0)},240,Record,Cancel);
    Check(canceled==0&&frame.Idle&&events.Count==7&&events[0]==(0u,10,true,false),"passive supports contact ID zero, source isolation and two fingers");
    Check(events[^2]==(0u,100,false,true)&&events[^1]==(2u,125,false,true),"passive lift retains last physical point and allows slot changes");
    events.Clear();
    frame.Feed(7,new[]{P(1,20),P(2,30)},300,Record,Cancel);
    frame.Feed(7,new[]{P(1,50)},350,Record,Cancel);
    Check(canceled==1&&events.Count==2&&!frame.Idle,"missing contact cancels, never invents an up");
    frame.Feed(7,new[]{P(1,70)},370,Record,Cancel);
    frame.Feed(7,new[]{P(1,0,0)},390,Record,Cancel);
    Check(events.Count==2&&frame.Idle,"bad sequence remains disarmed until a verified release");
    frame.Feed(7,new[]{P(1,30),P(2,32)},500,Record,Cancel);
    frame.Feed(7,new[]{P(1,0,0),P(2,0,0)},1300,Record,Cancel);
    Check(canceled==2&&frame.Idle&&events.Count==4,"a stale frame cannot finish a gesture");
    var defaults=JsonSerializer.Deserialize<Settings>("{}")!;defaults.Normalize();
    Check(defaults.MultiTouch.GlobalCompatibilityMode&&defaults.MultiTouch.TransparentEdgeMode&&defaults.IsEdgeGroupEnabled(1,4),"new profile defaults to compatibility and top edge");
    var retired=JsonSerializer.Deserialize<Settings>("{\"SchemaVersion\":11,\"MultiTouch\":{\"Enabled\":true,\"EdgeEnabled\":false,\"GlobalCompatibilityMode\":false,\"TransparentEdgeMode\":false}}")!;retired.Normalize();
    Check(retired.MultiTouch.Enabled&&retired.MultiTouch.GlobalCompatibilityMode&&retired.MultiTouch.TransparentEdgeMode&&!retired.IsEdgeGroupEnabled(1,4),"legacy explicitly disabled top retained; retired modes forced compatible");
    var explicitCurrent=JsonSerializer.Deserialize<Settings>("{\"SchemaVersion\":11,\"MultiTouch\":{\"GestureSchema\":1,\"Enabled\":true,\"EdgeEnabled\":false}}")!;explicitCurrent.Normalize();
    Check(!explicitCurrent.IsEdgeGroupEnabled(1,4),"current schema explicitly disabled top retained");
    retired.MultiTouch.GlobalCompatibilityMode=false;retired.MultiTouch.TransparentEdgeMode=false;
    Check(retired.MultiTouch.GlobalCompatibilityMode&&retired.MultiTouch.TransparentEdgeMode,"old mode assignments cannot reactivate privileged relay");
}

var compatibilityExit=HostExitEvidence.ForCompatibilityHost();
Check(compatibilityExit.Describe().Contains("EdgeAppearance=Missing")&&!compatibilityExit.Describe().Contains("Relay="),"compatibility host requires actual raw-edge release, not retired privileged relay");
foreach(var url in TouchAssistant.Services.BuiltinCommands.All)Check(TouchAssistant.Services.BuiltinCommands.TryGetWakeCommand("touchtoys://builtin/"+url.Command,out var parsed)&&parsed==url.Command,"allowlisted URL wake");
foreach(var invalid in new[]{"touchtoys://builtin/Unknown","touchtoys://builtin/ControlCenter?x=1","touchtoys://other/ControlCenter","touchtoys://builtin/ControlCenter/","touchtoys://builtin@evil/ControlCenter","https://builtin/ControlCenter","touchtoys://builtin/ControlCenter#junk"})Check(!TouchAssistant.Services.BuiltinCommands.TryGetWakeCommand(invalid,out _),"malformed or unknown URL never wakes");
Check(OriginalHostArguments.TryParseDetached(new[]{"--native-after-core","1","2","3","4","--url-wake"},out var uriWakeHandles,out bool uriWakeSettings,out bool uriWakeManual)&&uriWakeHandles.Length==4&&!uriWakeSettings&&uriWakeManual,"URL wake marker uses authenticated detached parser");
Check(!TabletModePolicy.EndUrlDemand(true,true,false,true,false)&&!TabletModePolicy.EndUrlDemand(true,true,true,false,false),"URL lease holds while delivery or execution pending");
Check(!TabletModePolicy.EndUrlDemand(true,true,false,false,true)&&TabletModePolicy.EndUrlDemand(true,true,false,false,false),"URL lease holds only while feature visible");
Check(TabletModePolicy.EndUrlDemand(true,false,false,true,true)&&TabletModePolicy.EndUrlDemand(false,true,false,true,true),"URL lease ends on lock or posture change");
Check(!TouchAssistant.Services.BuiltinCommands.CanTransport("touchtoys://builtin/Stage\r\n")&&!TouchAssistant.Services.BuiltinCommands.CanTransport(new string('x',257)),"URL transport rejects control chars and oversize");
Check(new Settings().ShowModeSwitchNotifications,"default mode switch reminders enabled");
Check(JsonSerializer.Deserialize<Settings>("{}")!.ShowModeSwitchNotifications,"old settings inherit enabled mode reminders");
Check(!JsonSerializer.Deserialize<Settings>("{\"ShowModeSwitchNotifications\":false}")!.ShowModeSwitchNotifications,"explicitly disabled mode reminders persist");
Check(TabletModePolicy.OnDetachedHostReady(true,true,false,true)==ModeSwitchNotice.Tablet&&TabletModePolicy.OnDetachedHostReady(true,true,false,false)==ModeSwitchNotice.MainHost,"confirmed detached host switch describes tablet or manual wake");
Check(TabletModePolicy.OnDetachedHostReady(false,true,false,true)==ModeSwitchNotice.None&&TabletModePolicy.OnDetachedHostReady(true,false,false,true)==ModeSwitchNotice.None&&TabletModePolicy.OnDetachedHostReady(true,true,true,true)==ModeSwitchNotice.None,"disabled, ordinary or paused tablet start does not announce handoff");
Check(TabletModePolicy.OnDetachedHostReady(true,true,false,true,true)==ModeSwitchNotice.None&&TabletModePolicy.OnDetachedHostReady(true,true,true,false)==ModeSwitchNotice.MainHost,"cold Core startup does not notify; confirmed manual MainHost switch still notifies when tablet features paused");
Check(TabletModePolicy.OnInPlaceModeChanged(true,false,false,true)==ModeSwitchNotice.TouchPaused&&TabletModePolicy.OnInPlaceModeChanged(true,false,true,false)==ModeSwitchNotice.TouchResumed,"in-place notification truthfully covers pause and resume");
Check(TabletModePolicy.OnInPlaceModeChanged(true,false,null,false)==ModeSwitchNotice.None&&TabletModePolicy.OnInPlaceModeChanged(true,false,true,true)==ModeSwitchNotice.None&&TabletModePolicy.OnInPlaceModeChanged(false,false,true,false)==ModeSwitchNotice.None&&TabletModePolicy.OnInPlaceModeChanged(true,true,false,true)==ModeSwitchNotice.None,"in-place notification excludes initial state, duplicates, disabled and actual process handoff");

var sideEdgeJournalDir=Path.Combine(Path.GetTempPath(),"TouchToys-SideEdgeJournal-"+Guid.NewGuid().ToString("N"));
Directory.CreateDirectory(sideEdgeJournalDir);
try
{
    var journal=Path.Combine(sideEdgeJournalDir,SideEdgeRecoveryJournal.FileName);
    Check(SideEdgeRecoveryJournal.StandalonePath(false,false,true),"Only standalone side-edge restoration is eligible");
    Check(!SideEdgeRecoveryJournal.StandalonePath(true,false,true),"Supervisor exit journal keeps its own recovery route");
    Check(!SideEdgeRecoveryJournal.StandalonePath(false,true,true),"Other pending resources are not eligible for standalone side recovery");
    Check(!SideEdgeRecoveryJournal.StandalonePath(false,false,false),"No standalone recovery required without side-edge work");
    Check(!SideEdgeRecoveryJournal.NeedsRecovery(sideEdgeJournalDir),"Missing side-edge ledger should not block startup");
    File.WriteAllText(journal,"{}");
    Check(!SideEdgeRecoveryJournal.NeedsRecovery(sideEdgeJournalDir),"Exact legacy empty side-edge ledger is not pending work");
    Check(File.ReadAllText(journal)=="{}","Startup probe must not mutate empty ledger");
    using (var locked=File.Open(journal,FileMode.Open,FileAccess.ReadWrite,FileShare.None))
        Check(SideEdgeRecoveryJournal.NeedsRecovery(sideEdgeJournalDir),"Locked side-edge ledger must fail closed");
    SideEdgeRecoveryJournal.ClearRestored(sideEdgeJournalDir);
    Check(!File.Exists(journal),"Clearing restored state must not leave an empty ledger");
    File.WriteAllText(journal,"{\"Left_Edgy_Enabled\":null}");
    Check(SideEdgeRecoveryJournal.NeedsRecovery(sideEdgeJournalDir),"Ledger holding actual state still requires recovery");
    Check(File.ReadAllText(journal).Contains("Left_Edgy_Enabled"),"Startup probe preserves actual recovery data");
    File.WriteAllText(journal,"[]");
    Check(SideEdgeRecoveryJournal.NeedsRecovery(sideEdgeJournalDir),"Unexpected two-byte ledger must not be ignored");
    File.Delete(journal);
    Directory.CreateDirectory(journal);
    Check(SideEdgeRecoveryJournal.NeedsRecovery(sideEdgeJournalDir),"Directory posing as ledger must not be ignored");
}
finally { Directory.Delete(sideEdgeJournalDir,true); }


if(args.Contains("--gamepad-hotpath")){
    var a=new PhysicalKeyBinding{Source="Xbox",GamepadButtons=0x1000};
    var ab=new PhysicalKeyBinding{Source="Xbox",GamepadButtons=0x3000};
    var duplicate=new PhysicalKeyBinding{Source="Xbox",GamepadButtons=0x1000};
    var other=new PhysicalKeyBinding{Source="Keyboard",GamepadButtons=0x7000};
    var source=new List<PhysicalKeyBinding>{a,other,ab,duplicate};
    var cache=new GamepadBindingSnapshot<PhysicalKeyBinding>(static b=>b.Source=="Xbox",static b=>b.GamepadButtons);
    var original=cache.Capture(source);
    Check(original.SequenceEqual(new[]{a,ab,duplicate}),"exact ordered Xbox membership");
    Check(ReferenceEquals(original,cache.Capture(source)),"stable membership reuses array");
    Check(cache.Chord(original,a,0x3000)==(true,true)&&cache.Chord(original,a,0x1000)==(true,false),"strict superset and completed chord");
    Check(cache.Chord(original,ab,0x7000)==(false,false),"non-Xbox candidate excluded");
    source.Remove(ab);source.Insert(0,ab);
    var reordered=cache.Capture(source);
    Check(!ReferenceEquals(original,reordered)&&reordered.SequenceEqual(new[]{ab,a,duplicate})&&original.SequenceEqual(new[]{a,ab,duplicate}),"reorder replaces membership but preserves in-flight array");
    other.Source="Xbox";var expanded=cache.Capture(source);
    Check(expanded.SequenceEqual(new[]{ab,a,other,duplicate}),"in-place source change observed");
    other.GamepadButtons=0x5000;
    Check(ReferenceEquals(expanded,cache.Capture(source))&&cache.Chord(expanded,a,0x5000)==(true,true),"live mask mutation not cached");
    source[1]=new PhysicalKeyBinding{Source="Xbox",GamepadButtons=a.GamepadButtons};
    var replaced=cache.Capture(source);
    Check(!ReferenceEquals(expanded,replaced)&&ReferenceEquals(expanded[1],a)&&ReferenceEquals(replaced[1],source[1]),"equal values with new identity replace snapshot");
    cache.Clear();Check(!ReferenceEquals(replaced,cache.Capture(source)),"release cache on reset");
    source.Clear();Check(cache.Capture(source).Length==0&&ReferenceEquals(cache.Capture(source),Array.Empty<PhysicalKeyBinding>()),"empty snapshot shares array");
    var samples=new List<PhysicalKeyBinding>();
    var random=new Random(241205);
    for(int i=0;i<28;i++)samples.Add(new(){Source=i%7==0?"Keyboard":"Xbox",GamepadButtons=(uint)(i%6==0?0:random.Next(1,256)),XboxTrigger=i%3==0?"DoubleClick":i%2==0?"Press":"LongPress"});
    samples.Add(samples[3]); // same reference and identical masks remain legal
    var stable=cache.Capture(samples);
    (bool Prefix,bool SupersetDown) Legacy(PhysicalKeyBinding[] bindings,PhysicalKeyBinding binding,uint buttons){
        bool prefix=(binding.XboxTrigger=="Press"||binding.XboxTrigger=="LongPress")&&bindings.Any(other=>other!=binding&&(other.GamepadButtons&binding.GamepadButtons)==binding.GamepadButtons&&other.GamepadButtons!=binding.GamepadButtons);
        bool supersetDown=prefix&&bindings.Any(other=>other!=binding&&(other.GamepadButtons&binding.GamepadButtons)==binding.GamepadButtons&&other.GamepadButtons!=binding.GamepadButtons&&PhysicalGamepadGesture.Matches(other.GamepadButtons,buttons));
        return(prefix,supersetDown);
    }
    int equivalence=0;
    for(uint buttons=0;buttons<256;buttons++)foreach(var binding in stable){
        var expected=Legacy(stable,binding,buttons);
        var actual=binding.XboxTrigger is "Press" or "LongPress"?cache.Chord(stable,binding,buttons):(false,false);
        if(expected!=actual)throw new Exception("live chord mismatch "+buttons);
        equivalence++;
    }
    Check(equivalence==256*stable.Length,"exhaustive chord parity for fixture including zero masks and duplicate identity");
    // Same state predicates as production. The old prefix query produced no
    // side effects when already held or neutral without a pending chord.
    int OldSample(uint buttons){
        var bindings=samples.Where(b=>b.Source=="Xbox").ToArray();int result=0;
        foreach(var binding in bindings){
            var value=Legacy(bindings,binding,buttons);
            bool down=PhysicalGamepadGesture.Matches(binding.GamepadButtons,buttons);
            bool pending=(binding.GamepadButtons&3)==1;
            bool alreadyDown=(buttons&128)!=0;
            if((down||pending)&&!alreadyDown&&value.Prefix)result+=value.SupersetDown?2:1;
        }
        return result;
    }
    int NewSample(uint buttons){
        var bindings=cache.Capture(samples);int result=0;
        foreach(var binding in bindings){
            bool down=PhysicalGamepadGesture.Matches(binding.GamepadButtons,buttons);
            bool pending=(binding.GamepadButtons&3)==1;
            bool alreadyDown=(buttons&128)!=0;
            if((binding.XboxTrigger=="Press"||binding.XboxTrigger=="LongPress")&&(down||pending)&&!alreadyDown){
                var value=cache.Chord(bindings,binding,buttons);
                if(value.Prefix)result+=value.SupersetDown?2:1;
            }
        }
        return result;
    }
    for(uint buttons=0;buttons<256;buttons++)Check(OldSample(buttons)==NewSample(buttons),"query admission parity");
    OldSample(0);NewSample(0);
    const int iterations=20000;
    var watch=System.Diagnostics.Stopwatch.StartNew();
    long oldStart=GC.GetAllocatedBytesForCurrentThread();int oldSum=0;
    for(int i=0;i<iterations;i++)oldSum+=OldSample((uint)(i&255));
    watch.Stop();double oldMs=watch.Elapsed.TotalMilliseconds;long oldBytes=GC.GetAllocatedBytesForCurrentThread()-oldStart;
    watch.Restart();long newStart=GC.GetAllocatedBytesForCurrentThread();int newSum=0;
    for(int i=0;i<iterations;i++)newSum+=NewSample((uint)(i&255));
    watch.Stop();double newMs=watch.Elapsed.TotalMilliseconds;long newBytes=GC.GetAllocatedBytesForCurrentThread()-newStart;
    Check(oldSum==newSum,"benchmark checksums equal");
    Check(newBytes==0,"stable membership/chord query allocates nothing");
    Console.WriteLine($"PASS: {count} controller hotpath checks, {equivalence} exhaustive chord comparisons; {iterations} slot binding/query samples old={oldMs:F3}ms/{oldBytes} bytes new={newMs:F3}ms/{newBytes} bytes checksum={newSum}");
    return;
}
if(args.Contains("--settings-scope")){
    var dir=Path.Combine(Path.GetTempPath(),"TouchToys-settings-scope-"+Guid.NewGuid().ToString("N"));
    try{
        using var store=new SettingsStore(dir,false,true);
        var notices=new List<SettingsChangeScope>();
        store.Changed+=()=>notices.Add(store.ChangeScope);
        void Expect(SettingsChangeScope scope,string reason){Check(notices.Last()==scope,reason+": "+notices.Last());Check(store.ChangeScope==SettingsChangeScope.All,"scope escaped notification");}
        store.Save();Expect(SettingsChangeScope.All,"initial commit");
        var prior=File.ReadAllBytes(Path.Combine(dir,"settings.json"));
        var priorModel=store.Value;
        var oldSerializer=JsonSerializer.Serialize(priorModel,new JsonSerializerOptions{WriteIndented=true});
        Check(prior.AsSpan().SequenceEqual(System.Text.Encoding.UTF8.GetBytes(oldSerializer)),"legacy serialization bytes preserved");
        store.Value.CloseGuardEnabled=!store.Value.CloseGuardEnabled;store.Save();Expect(SettingsChangeScope.Other,"guard isolated");
        var guard=File.ReadAllBytes(Path.Combine(dir,"settings.json"));
        store.Value.BallEnabled=!store.Value.BallEnabled;store.Save();Expect(SettingsChangeScope.Ball,"ball isolated");
        store.Value.MultiTouch.Enabled=!store.Value.MultiTouch.Enabled;store.Save();Expect(SettingsChangeScope.GestureRelay,"gestures isolated");
        store.Value.EdgeGestures[0].Enabled=!store.Value.EdgeGestures[0].Enabled;store.Save();Expect(SettingsChangeScope.GestureRelay,"edge isolated");
        store.Value.ArkProfiles[0].Options!.ArkEnabled=!store.Value.ArkProfiles[0].Options!.ArkEnabled;store.Save();Expect(SettingsChangeScope.Ark,"ark isolated");
        store.Value.GestureApps.Add(new(){Target="fixture.exe"});store.Save();Expect(SettingsChangeScope.GestureRelay,"foreground gesture profile isolated");
        store.Value.Gestures[0].Label="fixture ball";store.Save();Expect(SettingsChangeScope.Ball,"ball action mutation");
        store.Value.BallApps.Add(new(){Target="fixture.exe"});store.Save();Expect(SettingsChangeScope.Ball,"foreground ball profile isolated");
        store.Value.Dial.Sensitivity+=.1;store.Save();Expect(SettingsChangeScope.Dial,"dial isolated");
        store.Value.DialApps.Add(new(){Target="fixture.exe"});store.Save();Expect(SettingsChangeScope.Dial,"foreground dial profile isolated");
        store.Value.PhysicalKeys.Add(new(){Name="fixture pen",Source="PenTail",PenGesture="Click",Action=GestureAction.BuiltIn("ControlCenter")});
        store.Save();Expect(SettingsChangeScope.PhysicalInput,"physical binding isolated");
        store.Value.TabletButtons.Actions["0"]=GestureAction.BuiltIn("ControlCenter");store.Save();Expect(SettingsChangeScope.Chassis,"chassis binding isolated");
        var actualConsumers=SettingsChangeScope.None;
        var routedConsumers=new[]{SettingsChangeScope.Gamepad,SettingsChangeScope.Touchpad,SettingsChangeScope.Badge,SettingsChangeScope.GestureRelay,SettingsChangeScope.PhysicalInput,SettingsChangeScope.Ball,SettingsChangeScope.Ark,SettingsChangeScope.Dial};
        Action route=()=>{foreach(var consumer in routedConsumers)if(store.ChangesInclude(consumer))actualConsumers|=consumer;};
        store.Changed+=route;
        store.Value.CloseGuardEnabled=!store.Value.CloseGuardEnabled;store.Save();
        Check(actualConsumers==SettingsChangeScope.None,"guard change skips all eight independent consumers");
        actualConsumers=SettingsChangeScope.None;
        store.Value.MultiTouch.Enabled=!store.Value.MultiTouch.Enabled;store.Value.Dial.Sensitivity+=.1;store.Save();
        Check(actualConsumers==(SettingsChangeScope.GestureRelay|SettingsChangeScope.Dial),"union delivers only both modified consumer domains");
        actualConsumers=SettingsChangeScope.None;
        store.Value.PhysicalKeys[^1].Action.Label="fixture changed";store.Save();
        Check(actualConsumers==SettingsChangeScope.PhysicalInput,"in-place physical action mutation still reconciles");
        actualConsumers=SettingsChangeScope.None;
        store.Value.AppearanceColorMode=store.Value.AppearanceColorMode==1?2:1;store.Save();
        Check(actualConsumers==routedConsumers.Aggregate(SettingsChangeScope.None,(a,b)=>a|b),"shared appearance remains conservative");
        store.Changed-=route;
        store.Value.Gamepad.FastRepeat=!store.Value.Gamepad.FastRepeat;store.Save();Expect(SettingsChangeScope.Gamepad,"gamepad nested change");
        store.Value.VirtualTouchpad.Width+=8;store.Save();Expect(SettingsChangeScope.Touchpad,"touchpad nested change");
        store.Value.Gamepad.Enabled=!store.Value.Gamepad.Enabled;
        store.Value.VirtualTouchpad.Enabled=!store.Value.VirtualTouchpad.Enabled;
        store.Value.ShowSystemStatusBadge=!store.Value.ShowSystemStatusBadge;
        store.Save();Expect(SettingsChangeScope.Gamepad|SettingsChangeScope.Touchpad|SettingsChangeScope.Badge,"combined persisted changes");
        store.Value.ShowSystemStatusBadge=!store.Value.ShowSystemStatusBadge;store.Save();Expect(SettingsChangeScope.Badge,"badge isolated");
        store.Value.RunOnlyInTabletMode=!store.Value.RunOnlyInTabletMode;store.Save();Expect(SettingsChangeScope.All,"unclassified safety change");
        store.Save();Expect(SettingsChangeScope.All,"unchanged external notification preserved");
        store.Value.CloseGuardEnabled=!store.Value.CloseGuardEnabled;store.SaveForExternalChange();Expect(SettingsChangeScope.All,"explicit entitlement refresh");
        bool nested=false;
        Action nestedSave=()=>{if(nested)return;nested=true;Check(store.ChangeScope==SettingsChangeScope.Other,"outer scoped notification");store.Value.Gamepad.Enabled=!store.Value.Gamepad.Enabled;store.Save();Check(store.ChangeScope==SettingsChangeScope.Other,"nested scope restores outer");};
        store.Changed+=nestedSave;store.Value.CloseGuardEnabled=!store.Value.CloseGuardEnabled;store.Save();store.Changed-=nestedSave;
        Check(notices[^2]==SettingsChangeScope.Other&&notices[^1]==SettingsChangeScope.Gamepad,"nested commit actual scope");
        Action fault=()=>throw new InvalidOperationException("fixture callback");
        store.Changed+=fault;store.Value.CloseGuardEnabled=!store.Value.CloseGuardEnabled;
        try{store.Save();throw new Exception("fault swallowed");}catch(InvalidOperationException e)when(e.Message=="fixture callback"){}
        store.Changed-=fault;Check(store.ChangeScope==SettingsChangeScope.All,"fault restores scope");
        store.Value.Gamepad.FastRepeat=!store.Value.Gamepad.FastRepeat;store.Save();Expect(SettingsChangeScope.All,"fault forces complete next reconciliation");
        store.Import(new Settings());Expect(SettingsChangeScope.All,"import full reconciliation");
        store.RestoreDefaults();Expect(SettingsChangeScope.All,"defaults full reconciliation");
        Check(SettingsChangeDetection.Compare(null,guard)==SettingsChangeScope.All,"no baseline");
        Check(SettingsChangeDetection.Compare("{}"u8.ToArray(),guard)==SettingsChangeScope.All,"schema mismatch");
        Check(SettingsChangeDetection.Compare("{\"CloseGuardEnabled\":false"u8.ToArray(),guard)==SettingsChangeScope.All,"malformed baseline");
        Check(SettingsChangeDetection.Compare(new byte[SettingsChangeDetection.BaselineLimit+1],guard)==SettingsChangeScope.All,"bounded retained baseline");
        SettingsChangeDetection.Compare(prior,guard);
        long allocated=GC.GetAllocatedBytesForCurrentThread();
        var watch=System.Diagnostics.Stopwatch.StartNew();
        for(int i=0;i<1000;i++)if(SettingsChangeDetection.Compare(prior,guard)!=SettingsChangeScope.Other)throw new Exception("scope changed during benchmark");
        watch.Stop();long bytes=GC.GetAllocatedBytesForCurrentThread()-allocated;
        Console.WriteLine($"PASS: {count} settings-scope checks; 1000 exact comparisons, elapsedMs={watch.Elapsed.TotalMilliseconds:F3}, allocatedBytes={bytes} (includes Stopwatch), snapshotBytes={prior.Length}");
        var model=JsonSerializer.Deserialize<Settings>(guard)!;model.Normalize();
        var options=new JsonSerializerOptions{WriteIndented=true};
        var baseline=JsonSerializer.SerializeToUtf8Bytes(model,options);
        model.CloseGuardEnabled=!model.CloseGuardEnabled;
        void OldPath(){
            _=JsonSerializer.Serialize(model,options);
            _=JsonSerializer.Serialize(new{model.Gamepad,Active=model.Gamepad.ActiveLayout});
            _=JsonSerializer.Serialize(new{Gestures=model.MultiTouch,model.MultiTouch.Enabled,model.MultiTouch.EdgeEnabled,model.MultiTouch.EdgeCompatibilityMode,model.MultiTouch.TransparentEdgeMode,Edges=model.EdgeGestures,Bottom=model.EdgeGestures[2]});
            _=JsonSerializer.Serialize(model.PhysicalKeys);
            var ark=model.ArkProfiles[0].Options!;
            _=JsonSerializer.Serialize(new{Material=model.MaterialFor("Ark"),model.AppearanceColorMode,ark.ArkEnabled,ark.ArkSize,ark.ArkOpacity,ark.ArkIdleSeconds,ark.ArkIdleOpacity,ark.ArkHoldSeconds,ark.ArkMouseEnabled,ark.ArkMoveOutline,ark.ArkFollow,ark.ArkX,ark.ArkY,model.ArkProfiles});
        }
        void NewPath(){var current=JsonSerializer.SerializeToUtf8Bytes(model,options);if(SettingsChangeDetection.Compare(baseline,current)!=SettingsChangeScope.Other)throw new Exception("benchmark scope");}
        OldPath();NewPath();
        const int iterations=200;
        long oldStart=GC.GetAllocatedBytesForCurrentThread();watch.Restart();for(int i=0;i<iterations;i++)OldPath();watch.Stop();double oldMs=watch.Elapsed.TotalMilliseconds;long oldBytes=GC.GetAllocatedBytesForCurrentThread()-oldStart;
        long newStart=GC.GetAllocatedBytesForCurrentThread();watch.Restart();for(int i=0;i<iterations;i++)NewPath();watch.Stop();double newMs=watch.Elapsed.TotalMilliseconds;long newBytes=GC.GetAllocatedBytesForCurrentThread()-newStart;
        Console.WriteLine($"BENCH: {iterations} guard-change serialization/routing operations (no disk/UI), old ms={oldMs:F3}, allocated={oldBytes}; new ms={newMs:F3}, allocated={newBytes}");
    }finally{if(Directory.Exists(dir))Directory.Delete(dir,true);}
    return;
}
if (args.Contains("--hold-defaults")) {
    var fresh = new Settings(); fresh.Normalize();
    Check(fresh.HoldSeconds == .2 && fresh.ArkHoldSeconds == .2 && fresh.Dial.HoldSeconds == .2 && fresh.MultiTouch.HoldSeconds == .2, "All new hold defaults are 200 ms");
    var savedHoldSettings = JsonSerializer.Deserialize<Settings>("{\"SchemaVersion\":10,\"HoldSeconds\":0.1,\"ArkHoldSeconds\":0.5,\"Dial\":{\"HoldSeconds\":0.8},\"MultiTouch\":{\"HoldSeconds\":0.7}}")!;
    savedHoldSettings.Normalize();
    Check(savedHoldSettings.HoldSeconds == .1 && savedHoldSettings.ArkHoldSeconds == .5 && savedHoldSettings.Dial.HoldSeconds == .8 && savedHoldSettings.MultiTouch.HoldSeconds == .7, "Existing hold choices preserved");
    for (int fingers = 1; fingers <= 5; fingers++) {
        foreach (long duration in new long[] { 199, 200, 201, 500, 10001 }) {
            var detector = new MultiTouchRecognizer();
            for (uint id = 1; id <= fingers; id++) detector.Feed(id, id * 20, 0, true, false, false, 0, 800, 200);
            MultiTouchRecognizer.Match? match = null;
            for (uint id = 1; id <= fingers; id++) match = detector.Feed(id, id * 20, 0, false, true, false, duration, 800, 200);
            string? expected = duration > 10000 ? null : duration >= 200 ? "Hold" : fingers == 1 ? null : "Tap";
            Check(match?.Gesture == expected, $"{fingers} fingers, {duration} ms boundary");
        }
    }
Console.WriteLine($"PASS: {count} focused hold checks"); return;
}
var directions = new[] { (0d, -100d), (100d, -100d), (100d, 0d), (100d, 100d), (0d, 100d), (-100d, 100d), (-100d, 0d), (-100d, -100d) };
for (int i = 0; i < directions.Length; i++) Check(GestureGeometry.Direction(directions[i].Item1, directions[i].Item2) == i, "clockwise direction " + i);
Check(GestureGeometry.Direction(38, -100) == 0, "inside upper sector");
Check(GestureGeometry.Direction(43, -100) == 1, "past upper sector boundary");
var keyEvents = new List<(int Key, bool Down)>();
using (var keys = new GamepadKeys((values, down) => { foreach (var key in values) keyEvents.Add((key, down)); }))
{
    keys.Set("stick", new[] { 0x57 });
    keys.Set("stick", Array.Empty<int>());
    keys.Set("stick", new[] { 0x57 });
    keys.Set("stick", Array.Empty<int>());
}
Check(keyEvents.SequenceEqual(new[] { (0x57, true), (0x57, false), (0x57, true), (0x57, false) }), "double-tap emits down/up/down/up in order");
Check(GestureGeometry.Constrain(4000, -500, 0, 0, 1920, 1080, 1.5) == (1755, 165), "150% DPI edge bounds");
Check(GestureGeometry.Constrain(-3000, 0, -1920, -200, 1920, 1080, 2) == (-1700, 20), "negative-coordinate monitor");
Check(GestureGeometry.Constrain(2000, 1000, 0, 0, 100, 80, 2) == (50, 40), "small monitor avoids invalid clamp range");
var portrait = GestureGeometry.Remap(1810, 540, 0, 0, 1920, 1080, 1, 0, 0, 1080, 1920, 1);
Check(portrait == (970, 960), "rotation keeps right-edge / vertical-middle anchor");
var landscape = GestureGeometry.Remap(portrait.X, portrait.Y, 0, 0, 1080, 1920, 1, 0, 0, 1920, 1080, 1);
Check(landscape == (1810, 540), "rotation round trip does not drift");
Check(GestureGeometry.Remap(110, 540, 0, 0, 1920, 1080, 1, -2160, 0, 2160, 3840, 2) == (-1940, 1920), "rotation and DPI change preserve left-side anchor on negative monitor");
Check(GestureGeometry.Remap(50, 40, 0, 0, 100, 80, 2, 0, 0, 1920, 1080, 1) == (960, 540), "tiny display remaps without division by zero");
var settings = new Settings();
Check(settings.Gestures.Count == 13, "eight directions, three taps, drag and hold");
Check(settings.Gestures[0].Command == "TaskView" && settings.Gestures[2].Command == "NextApp" && settings.Gestures[4].Command == "Desktop" && settings.Gestures[6].Command == "PreviousApp" && settings.Gestures[8].Command == "ControlCenter", "default mappings");
settings.Gestures[9] = new() { Kind = ActionKind.Keys, Keys = new() { 0x11, 0x10, 0x41 } };
settings.Launchers.Add(new() { Name = "测试", Target = "Package!App" });
var roundTrip = JsonSerializer.Deserialize<Settings>(JsonSerializer.Serialize(settings))!;
Check(roundTrip.Gestures[9].Keys.SequenceEqual(new[] { 0x11, 0x10, 0x41 }), "shortcut persistence");
Check(roundTrip.Launchers[0].Target == "Package!App", "launcher persistence");
roundTrip.Opacity = 999; roundTrip.IdleSeconds = double.NaN; roundTrip.HoldSeconds = -3; roundTrip.Gestures.Clear(); roundTrip.Normalize();
Check(roundTrip.Opacity == 1 && roundTrip.IdleSeconds == 2 && roundTrip.HoldSeconds == 0, "invalid settings repaired");
Check(roundTrip.Gestures.Count == 13 && roundTrip.Gestures[8].Command == "ControlCenter", "old / incomplete settings repaired");
var testDirectory = Path.Combine(Environment.CurrentDirectory, "artifacts", "core-checks", Guid.NewGuid().ToString("N"));
var saved = new SettingsStore(testDirectory);
saved.Value.Gestures[1] = new() { Kind = ActionKind.Keys, Keys = new() { 0x11, 0x41 } };
saved.Value.Gestures[2] = new() { Kind = ActionKind.Launch, Command = "custom.exe" };
saved.Value.Launchers.Add(new() { Name = "keep", Target = "keep.exe" }); saved.Save();
saved.Value.Gestures[1] = new(); saved.Save();
var reloaded = new SettingsStore(testDirectory);
Check(reloaded.Value.Gestures[1].Kind == ActionKind.None, "per-gesture reset persists");
Check(reloaded.Value.Gestures[2].Command == "custom.exe" && reloaded.Value.Launchers[0].Target == "keep.exe", "per-gesture reset preserves other gestures and launchers");
reloaded.Value.Launchers.Add(new() { Name = "second", Target = "second.exe" }); reloaded.Save();
reloaded.Value.Launchers.RemoveAt(0); reloaded.Save();
Check(new SettingsStore(testDirectory).Value.Launchers.Single().Target == "second.exe", "deleting one launcher persists without clearing its neighbor");
var legacy = JsonSerializer.Deserialize<Settings>("{\"Opacity\":0.8}")!;
Check(legacy.BallSize == 58 && legacy.EdgeSwitcherEnabled, "V0.2 defaults migrate older settings");
reloaded.Value.BallSize = 74; reloaded.Value.EdgeSwitcherEnabled = false; reloaded.Save();
var v02 = new SettingsStore(testDirectory);
Check(v02.Value.BallSize == 74 && !v02.Value.EdgeSwitcherEnabled, "ball size and edge switch preference persist");
v02.Value.BallSize = double.NaN; v02.Value.Normalize(); Check(v02.Value.BallSize == 58, "invalid ball size repaired");
var large = GestureGeometry.Constrain(5000, 600, 0, 0, 1920, 1080, 88d / 58);
Check(large.X + 110 * 88d / 58 <= 1920, "scaled wheel edge stays on screen");
Check(GestureGeometry.SpringStep(3, 0) == 0 && GestureGeometry.SpringStep(-3, 0) == 0, "spring finishes for subpixel integer steps");
int spring = -100; for (int frame = 0; frame < 60; frame++) spring = GestureGeometry.SpringStep(spring, 29);
Check(spring == 29, "overshoot returns exactly to the visible ball edge");
var maximum = new Settings { BallSize = 200 }; maximum.Normalize(); Check(maximum.BallSize == 128, "V0.3 maximum size is 128");
Check(GestureGeometry.Constrain(1910, 20, 0, 0, 1920, 1080, 1, 110) == (1810, 110), "expanded wheel temporarily fits inside display");
double eased = 1; bool monotonic = true;
for (int i = 0; i < 80; i++) { double next = GestureGeometry.Ease(eased, .2, .13, .002); monotonic &= next <= eased && next >= .2; eased = next; }
Check(monotonic, "idle fade is monotonic");
Check(eased == .2, "idle fade settles without endless repaint");
var resting = GestureGeometry.Constrain(1919, 20, 0, 0, 1920, 1080, 1);
Check(resting == GestureGeometry.Constrain(resting.X, resting.Y, 0, 0, 1920, 1080, 1, 110), "wheel reveal does not relocate resting circle");
Check(GestureGeometry.Reveal(-20, 450) == 0 && GestureGeometry.Reveal(900, 450) == 1, "edge reveal clamps reverse and overshoot");
Check(Math.Abs(GestureGeometry.Reveal(90, 450) - GestureGeometry.Reveal(180, 900)) < .001, "reveal is DPI independent");
Check(GestureGeometry.CommitReveal(.1, .8), "short fast swipe opens");
Check(!GestureGeometry.CommitReveal(.9, -.8), "reverse flick dismisses");
Check(!GestureGeometry.CommitReveal(.2, 0) && GestureGeometry.CommitReveal(.5, 0), "slow release settles at progress threshold");
saved.Value.TopEdgeEnabled = false; saved.Value.BottomGesturesEnabled = false; saved.Value.Gestures[0].Icon = "\uE7F4"; saved.Save();
var v05 = new SettingsStore(testDirectory);
Check(!v05.Value.TopEdgeEnabled && !v05.Value.BottomGesturesEnabled && v05.Value.Gestures[0].Icon == "\uE7F4", "V0.5 toggles and sector icon survive restart");
Check(legacy.TopEdgeEnabled && !legacy.BottomGesturesEnabled && legacy.Gestures[0].Icon == "", "missing bottom preference defaults off");
v05.Value.Gestures[0].Icon = new string('x', 500); v05.Value.Normalize(); Check(v05.Value.Gestures[0].Icon == "", "oversized icon payload discarded");
Check(settings.Gestures[11].Command == "Move" && settings.Gestures[12].Command == "Wheel" && settings.HoldSeconds == .2, "Current drag and hold defaults");
var old = JsonSerializer.Deserialize<Settings>("{\"HoldSeconds\":1.5,\"Gestures\":[{\"Kind\":2,\"Command\":\"keep.exe\"},{},{},{},{},{},{},{},{},{},{}]}")!;
old.Normalize(); Check(old.Gestures.Count == 13 && old.HoldSeconds == .1 && old.Gestures[0].Command == "keep.exe", "V0.5 migration preserves custom actions and updates old default hold");
old.HoldSeconds = .7; old.Normalize(); Check(old.HoldSeconds == .7, "V0.6 normalization preserves chosen hold delay");
saved.Value.Gestures[0].Label = "复制"; saved.Value.Gestures[0].IconPath = "custom.png"; saved.Value.Gestures[0].IconFont = "Segoe MDL2 Assets"; saved.Value.MoveOutline = false; saved.Value.LauncherHintDismissed = true; saved.Value.Opacity = .37; saved.Save();
var v06 = new SettingsStore(testDirectory).Value;
Check(v06.Gestures[0].Label == "复制" && v06.Gestures[0].IconPath == "custom.png" && v06.Gestures[0].IconFont == "Segoe MDL2 Assets", "sector image, font and caption persist");
Check(!v06.MoveOutline && v06.LauncherHintDismissed && v06.Opacity == .37, "outline, dismissed hint and 0.01 opacity persist");
v06.Gestures[0].IconFont = "bad font"; v06.Gestures[0].Label = new string('a',100); v06.Normalize();
Check(v06.Gestures[0].IconFont == "Segoe Fluent Icons" && v06.Gestures[0].Label.Length == 20, "invalid icon font and oversized caption normalized");
Check(GestureGeometry.BarTop(0, 1080, 10) == 1040, "bottom bar keeps 30 physical pixels from screen");
Check(GestureGeometry.BarTop(0, 1000, 10) == 960, "bottom bar follows visible taskbar top");
Check(GestureGeometry.BarTop(-1920, 0, 5) == -35, "bottom bar spacing supports negative monitor coordinates");
Check(!GestureGeometry.CancelWheel(220,true)&&GestureGeometry.CancelWheel(221,true),"wheel cancel threshold is twice the 110 DIP radius");
Check(!GestureGeometry.CancelWheel(5000,false),"disabled wheel cancellation permits long drags");
foreach(double ratio in new[]{.5,1d,16d/9,3d}){var size=GestureGeometry.CardSize(ratio,300,180);Check(size.Width<=300&&size.Height<=180&&Math.Abs(size.Width/size.Height-ratio)<.0001,"task card fits without distorting aspect");}
Check(GestureGeometry.EdgeDistance(0,80,2)==80&&GestureGeometry.EdgeDistance(3,-80,2)==80&&GestureGeometry.EdgeDistance(2,2,-80)==80&&GestureGeometry.EdgeDistance(1,2,80)==80&&GestureGeometry.EdgeDistance(4,2,80)==80,"all five edges share signed inward projection");
var v08=new Settings();v08.Normalize();Check(v08.ArkProfiles.Count==1&&v08.ArkProfiles[0].Buttons.Count==6,"new ark has six editing bubbles");
Check(v08.ArkProfiles[0].Buttons[0].Action.TextOpacity==.8&&v08.ArkProfiles[0].Buttons[0].Action.TextColor=="#FFFFFF","captions default to 80 percent white");
v08.ArkProfiles.Add(new(){Name="阅读",Target="reader.exe",Color="#112233"});v08.ArkProfiles[1].Buttons.RemoveAt(0);v08.ArkProfiles[1].Buttons[0].FixedX=-800;v08.ArkProfiles[1].Buttons[0].Action.TextColor="#abcdef";v08.ArkProfiles[1].Buttons[0].Action.TextOpacity=.27;v08.WheelCancelOutside=false;
var roundtrip=JsonSerializer.Deserialize<Settings>(JsonSerializer.Serialize(v08))!;roundtrip.Normalize();Check(roundtrip.ArkProfiles[1].Buttons.Count==5&&roundtrip.ArkProfiles[1].Buttons[0].FixedX==-800&&roundtrip.ArkProfiles[1].Buttons[0].Action.TextOpacity==.27&&!roundtrip.WheelCancelOutside,"app profile geometry colors and custom count survive reload");
roundtrip.ArkSize=double.NaN;roundtrip.ArkOpacity=-2;roundtrip.ArkProfiles[1].Buttons[0].Action.TextColor="bad";roundtrip.Normalize();Check(roundtrip.ArkSize==58&&roundtrip.ArkOpacity==0&&roundtrip.ArkProfiles[1].Buttons[0].Action.TextColor=="#FFFFFF","corrupt ark visual values normalize safely");
Check(!v08.EdgeGestures[2].Enabled&&v08.EdgeGestures[2].Command=="Overview","new fullscreen gesture is opt-in");
var upgrade = new Settings { SchemaVersion=8 }; upgrade.EdgeGestures[2]=GestureAction.BuiltIn("Overview");upgrade.ArkProfiles[0].Buttons.Clear();upgrade.Normalize();
Check(upgrade.EdgeGestures[2].Command=="Overview"&&upgrade.ArkProfiles[0].Buttons.Count==0,"upgrade preserves enabled edges and removed bubbles");
Check(v08.ArkProfiles[0].Buttons[0].Action.Keys.SequenceEqual(new[]{0x11,0x43})&&v08.ArkProfiles[0].Buttons[5].Action.Keys.SequenceEqual(new[]{0x0D}),"editing defaults copy and enter");
v08.ArkProfiles[0].Buttons[0].Pinned=true;v08.ArkProfiles[0].DoubleTap=GestureAction.BuiltIn("VirtualDial");v08.ArkProfiles[0].BubbleOpacity=.35;v08.WheelCancelRadius=3.5;
var saved081=JsonSerializer.Deserialize<Settings>(JsonSerializer.Serialize(v08))!;saved081.Normalize();
Check(saved081.ArkProfiles[0].Buttons[0].Pinned&&saved081.ArkProfiles[0].DoubleTap.Command=="VirtualDial"&&saved081.ArkProfiles[0].BubbleOpacity==.35&&saved081.WheelCancelRadius==3.5,"pinned state gestures alpha and cancel distance persist");
Check(!GestureGeometry.CancelWheel(385,true,3.5)&&GestureGeometry.CancelWheel(386,true,3.5),"custom wheel radius boundary");
foreach(var tuple in new[]{(0,1080,1000,1d),(-1920,0,-80,2d),(0,2160,2000,2d)}){
    int barHeight=(int)(5*tuple.Item4),height=(int)(60*tuple.Item4);int y=GestureGeometry.BarTop(tuple.Item1,tuple.Item3,barHeight);int input=GestureGeometry.BottomInputTop(y,barHeight,height,tuple.Item1,tuple.Item2);
    Check(input<=y&&input+height>=y+barHeight,"bottom hit area contains the indicator at each DPI and taskbar anchor");
}
Check(!GestureGeometry.StartMenuPull(649,1000)&&GestureGeometry.StartMenuPull(650,1000),"upper-screen pull threshold avoids short task switcher swipes");
saved081.WheelCancelRadius=double.NaN;saved081.ArkProfiles[0].Opacity=2;saved081.Normalize();Check(saved081.WheelCancelRadius==2&&saved081.ArkProfiles[0].Opacity==1,"invalid new settings normalize");
saved081.WheelCenterHint=false;saved081.ArkMoveOutline=false;saved081.Gestures[0].AppearanceDestination=2;
var saved082=JsonSerializer.Deserialize<Settings>(JsonSerializer.Serialize(saved081))!;saved082.Normalize();
Check(!saved082.WheelCenterHint&&!saved082.ArkMoveOutline&&saved082.Gestures[0].AppearanceDestination==2,"center hint destination and ark outline survive reload");
saved082.Gestures[0].AppearanceDestination=99;saved082.Normalize();Check(saved082.Gestures[0].AppearanceDestination==3,"invalid appearance destination cannot remove all content unexpectedly");
var dialConfig=new Settings();dialConfig.Dial.Tools.Clear();for(int i=0;i<365;i++)dialConfig.Dial.Tools.Add(new(){Name="工具"+i});dialConfig.Dial.Size=double.NaN;dialConfig.Dial.Opacity=-2;dialConfig.Normalize();
Check(dialConfig.Dial.Tools.Count==360&&dialConfig.Dial.Size==164&&dialConfig.Dial.Opacity==0,"Dial limits and corrupt appearance normalize");
dialConfig.Dial.Tools.Reverse();dialConfig.Dial.DoubleTap=GestureAction.BuiltIn("Desktop");dialConfig.Dial.CenterToolHint=false;dialConfig.BallShakeToClose=true;
var dialReload=JsonSerializer.Deserialize<Settings>(JsonSerializer.Serialize(dialConfig))!;dialReload.Normalize();
Check(dialReload.Dial.Tools[0].Name=="工具359"&&dialReload.Dial.DoubleTap.Command=="Desktop"&&!dialReload.Dial.CenterToolHint&&dialReload.BallShakeToClose,"Dial order, bindings and flags persist");
Check(GestureGeometry.DialIndex(-90,360)==0&&GestureGeometry.DialIndex(269.9,360)==359&&GestureGeometry.DialIndex(270,360)==0&&GestureGeometry.DialIndex(90,4)==2&&GestureGeometry.DialIndex(0,0)==0,"Dial angular sectors wrap without overflow");
var shake=new TouchAssistant.Core.ShakeDetector();shake.Reset(0,0,0);bool detected=false;for(int i=1;i<100;i++)detected|=shake.Add(i%3,0,i*5);Check(!detected,"small pointer jitter is not a shake");
shake.Reset(0,0,0);shake.Add(40,0,100);shake.Add(0,0,200);shake.Add(40,0,300);Check(shake.Add(0,0,400),"three quick reversals close a dragged control");
shake.Reset(0,0,0);shake.Add(40,0,100);Check(!shake.Add(0,0,1000),"slow return is not a shake");
Check(GestureGeometry.EdgeResistance(0)==0&&GestureGeometry.EdgeResistance(100)>0&&GestureGeometry.EdgeResistance(100)<30&&GestureGeometry.EdgeResistance(-100)==-GestureGeometry.EdgeResistance(100),"edge resistance is bounded and symmetric");
var work=new TouchAssistant.Core.TileRect(0,0,1000,800);
Check(TouchAssistant.Core.TileGrouping.Find(new[]{new TouchAssistant.Core.TileRect(0,0,500,800),new TouchAssistant.Core.TileRect(500,0,500,800)},work,10).Count==2,"two side-by-side windows form a task");
Check(TouchAssistant.Core.TileGrouping.Find(new[]{new TouchAssistant.Core.TileRect(0,0,600,800),new TouchAssistant.Core.TileRect(400,0,600,800)},work,10).Count==0,"overlapping windows remain separate tasks");
Check(TouchAssistant.Core.TileGrouping.Find(new[]{new TouchAssistant.Core.TileRect(0,0,300,300),new TouchAssistant.Core.TileRect(700,500,300,300)},work,10).Count==0,"unrelated small windows are not grouped");
var edgeSettings=JsonSerializer.Deserialize<Settings>("{}")!;edgeSettings.Normalize();Check(edgeSettings.TopEdgeInset==24,"new settings use tested inset placement");
Check(edgeSettings.CompatibilityTopHeight==3&&edgeSettings.CompatibilityBottomHeight==3,"compatibility top and bottom default to 3 DIP");
Check(edgeSettings.CompatibilityOpacity==0&&edgeSettings.RegionOpacity(1)==0&&edgeSettings.RegionOpacity(4)==0,"new compatibility strips default to zero opacity");
var compatOpacitySaved=JsonSerializer.Deserialize<Settings>("{\"TopEdgeOpacity\":0.4,\"CompatibilityTopHeight\":12}")!;compatOpacitySaved.Normalize();Check(compatOpacitySaved.RegionOpacity(1)==0.4&&compatOpacitySaved.CompatibilityTopHeight==12,"existing appearance values survive upgrade");
Check(GestureGeometry.IsTrackedPointer(true,41,41),"top pointer capture loss cancels its own gesture");
Check(!GestureGeometry.IsTrackedPointer(true,41,42)&&!GestureGeometry.IsTrackedPointer(false,41,41),"unrelated pointer or idle capture loss is ignored");
Check(GestureGeometry.TopContactStartsInside(200,0,100,0,300,6)&&GestureGeometry.TopContactStartsInside(299,5,100,0,300,6),"top contact begins anywhere inside unchanged strip");
Check(!GestureGeometry.TopContactStartsInside(200,6,100,0,300,6)&&!GestureGeometry.TopContactStartsInside(300,0,100,0,300,6),"top contact does not expand the strip");
var topCal=new RawTopCalibration();
Check(!topCal.Observe(true,6,640,1000,1200,800)&&!topCal.Observe(false,240,4,1006,1200,800)&&!topCal.Confirmed,"a single calibration point cannot change mapping");
Check(!topCal.Observe(false,900,4,1900,1200,800)&&topCal.Observe(true,6,199,1910,1200,800)&&topCal.Orientation==1,"two separated Windows touches confirm the same quarter rotation");
var mappedTop=RawTopCalibration.Map(6,199,1200,800,1);
Check(Math.Abs(mappedTop.X-900)<=3&&Math.Abs(mappedTop.Y-4)<=2,"rotation maps touch to expected non-square viewport");
topCal.Reset();
Check(!topCal.Observe(true,900,4,1000,1200,800)&&!topCal.Observe(false,900,4,1200,1200,800)&&!topCal.Confirmed&&topCal.Orientation==0,"stale pair does not alter baseline mapping");
Check(GestureGeometry.RawTopDiagnosticBand(15,1920)==0&&GestureGeometry.RawTopDiagnosticBand(16,1920)==1&&GestureGeometry.RawTopDiagnosticBand(64,1920)==2&&GestureGeometry.RawTopDiagnosticBand(480,1920)==3&&GestureGeometry.RawTopDiagnosticBand(-1,1920)==4&&GestureGeometry.RawTopDiagnosticBand(1920,1920)==4,"raw touch calibration logs only bounded broad bands");
Check(GestureGeometry.TopSwipeNear(200,12,100,0,300,6)&&!GestureGeometry.TopContactStartsInside(200,12,100,0,300,6),"near-only touch is a swipe candidate, never a tap");
Check(GestureGeometry.TopSwipeContinuesDown(190,200,12,203,28,100,300,6),"downward movement from just below strip opens without window hit");
Check(!GestureGeometry.TopSwipeContinuesDown(90,200,12,200,12,100,300,6)&&!GestureGeometry.TopSwipeContinuesDown(90,200,12,230,28,100,300,6)&&!GestureGeometry.TopSwipeContinuesDown(301,200,12,201,28,100,300,6)&&!GestureGeometry.TopSwipeContinuesDown(40,200,12,200,120,100,300,6),"near-only tap, horizontal, stale, overshoot do not open");
Check(!GestureGeometry.TopSwipeNear(200,16,100,0,300,6)&&!GestureGeometry.TopSwipeNear(301,5,100,0,300,6),"candidate does not extend the horizontal range or admit inside-screen starts");
Check(GestureGeometry.IsCompatibilityRelayTopDown(true,true,1,1,0x16004,0,20)&&!GestureGeometry.IsCompatibilityRelayTopDown(false,true,1,1,0x16004,0,20)&&!GestureGeometry.IsCompatibilityRelayTopDown(true,false,1,1,0x16004,0,20),"physical relay is reserved for compatibility mode");
Check(!GestureGeometry.IsCompatibilityRelayTopDown(true,true,1,1,0x6004,0,20)&&!GestureGeometry.IsCompatibilityRelayTopDown(true,true,1,1,0x1e004,0,20)&&!GestureGeometry.IsCompatibilityRelayTopDown(true,true,2,2,0x16004,0,20)&&!GestureGeometry.IsCompatibilityRelayTopDown(true,true,1,1,0x16004,20,20),"relay rejects non-down, canceled, multi-touch, and out-of-strip samples");
Check(GestureGeometry.HardwareTopTouchDown(4,1,0x6004)&&!GestureGeometry.HardwareTopTouchDown(4,2,0x6004)&&!GestureGeometry.HardwareTopTouchDown(1,1,0x6004)&&!GestureGeometry.HardwareTopTouchDown(4,1,0xe004)&&!GestureGeometry.HardwareTopTouchDown(4,1,0x4004),"pointer fallback accepts only uncanceled primary confident physical touch");
Check(GestureGeometry.DuplicateTopContact(6,true,false)&&GestureGeometry.DuplicateTopContact(-5,false,true)&&!GestureGeometry.DuplicateTopContact(151,true,false)&&!GestureGeometry.DuplicateTopContact(6,true,true),"duplicate raw and pointer paths are coalesced without suppressing successive raw touches");
var compatEdgeMin=JsonSerializer.Deserialize<Settings>("{\"CompatibilityTopHeight\":0}")!;compatEdgeMin.Normalize();Check(compatEdgeMin.CompatibilityTopHeight==1,"compatibility top trigger clamps to 1 DIP");
var compatEdgeSaved=JsonSerializer.Deserialize<Settings>("{\"CompatibilityTopHeight\":40}")!;compatEdgeSaved.Normalize();Check(compatEdgeSaved.CompatibilityTopHeight==40,"upgrades preserve saved compatibility top trigger height");
var existingEdge=JsonSerializer.Deserialize<Settings>("{\"TopEdgeInset\":0}")!;existingEdge.Normalize();Check(existingEdge.TopEdgeInset==0,"explicit existing placement is preserved");
edgeSettings.TopEdgeInset=24;edgeSettings.TopEdgeWidthPercent=40;edgeSettings.TopEdgeHeight=8;edgeSettings.TopEdgeOpacity=.2;var edgeReload=JsonSerializer.Deserialize<Settings>(JsonSerializer.Serialize(edgeSettings))!;edgeReload.Normalize();Check(edgeReload.TopEdgeInset==24&&edgeReload.TopEdgeWidthPercent==40&&edgeReload.TopEdgeHeight==8&&edgeReload.TopEdgeOpacity==.2,"top strip appearance survives settings reload");
edgeSettings.TopEdgeInset=double.NaN;edgeSettings.Normalize();Check(edgeSettings.TopEdgeInset==0,"invalid edge inset resets safely");
edgeSettings.TopEdgeInset=1000;edgeSettings.Normalize();Check(edgeSettings.TopEdgeInset==64,"edge inset stays within supported range");
var oldDialDefaults=new Settings{SchemaVersion=9};oldDialDefaults.Dial.OuterColor="#5A5A5E";oldDialDefaults.Dial.InnerColor="#19191C";oldDialDefaults.Normalize();
Check(oldDialDefaults.Dial.OuterColor=="#000000"&&oldDialDefaults.Dial.InnerColor=="#3A3A3A"&&oldDialDefaults.SchemaVersion==11,"V083 migrates old default Dial palette");
var customDial=new Settings{SchemaVersion=9};customDial.Dial.OuterColor="#123456";customDial.Dial.InnerColor="#654321";customDial.Normalize();
Check(customDial.Dial.OuterColor=="#123456"&&customDial.Dial.InnerColor=="#654321","V083 preserves custom Dial palette");
Check(!GestureGeometry.StageDismiss(2,false,-90,240,90),"vertical scroll cannot dismiss left stage");
Check(!GestureGeometry.StageDismiss(1,false,-55,5,55),"short sideways drift cannot dismiss");
Check(GestureGeometry.StageDismiss(1,false,-100,20,100),"intentional outward swipe dismisses");
Check(!GestureGeometry.StageDismiss(1,true,200,-90,90),"horizontal top-stage scroll cannot dismiss");
Check(GestureGeometry.NearestEdge(-1800,500,-1920,0,1920,1080)==0,"negative monitor source left");
Check(GestureGeometry.NearestEdge(1500,70,0,0,1920,1080)==1,"Dial near top right enters there");
Check(GestureGeometry.NearestEdge(1000,1020,0,0,1920,1080)==2,"source near bottom enters there");
for(int fingers=2;fingers<=4;fingers++){
    foreach(string kind in new[]{"Tap","Hold","Up","Down","Left","Right"}){
        var detector=new MultiTouchRecognizer();MultiTouchRecognizer.Match? result=null;
        for(uint id=1;id<=fingers;id++)detector.Feed(id,id*30,100,true,false,false,id*20,800,700);
        double dx=kind=="Right"?100:kind=="Left"?-100:0,dy=kind=="Down"?100:kind=="Up"?-100:0;
        for(uint id=1;id<=fingers;id++)result=detector.Feed(id,id*30+dx,100+dy,false,true,false,kind=="Hold"?900:300,800,700);
        Check(result?.Fingers==fingers&&result?.Gesture==kind,$"{fingers} finger {kind}");
        Check(result?.X==30*(fingers+1)/2d+dx&&result?.Y==100+dy,$"{fingers} finger {kind} ends at contact centroid");
    }
}
MultiTouchRecognizer.Match? Pair(double spacing,long second,long end,bool cancel=false){var r=new MultiTouchRecognizer();r.Feed(1,0,0,true,false,false,0,80,700);r.Feed(2,spacing,0,true,false,false,second,80,700);r.Feed(1,0,0,false,true,cancel,end,80,700);return r.Feed(2,spacing,0,false,true,false,end,80,700);}
Check(Pair(80,220,500)?.Gesture=="Tap","exact spacing/time boundary");
Check(Pair(81,20,300)==null,"spacing beyond bound rejected");
Check(Pair(40,221,300)==null,"late finger rejected");
Check(Pair(40,20,300,true)==null,"cancel suppresses action");
Check(Pair(40,20,600)==null,"gap between tap and hold rejected");
var pinch=new MultiTouchRecognizer();pinch.Feed(1,0,0,true,false,false,0,800,700);pinch.Feed(2,100,0,true,false,false,20,800,700);pinch.Feed(1,-100,0,false,true,false,200,800,700);
Check(pinch.Feed(2,200,0,false,true,false,210,800,700)==null,"pinch is not swipe");
var mt=new Settings();mt.MultiTouch.Bindings.Add(new(){Fingers=4,Gesture="Left",Action=GestureAction.BuiltIn("Stage")});var mtCopy=JsonSerializer.Deserialize<Settings>(JsonSerializer.Serialize(mt))!;mtCopy.Normalize();
Check(mtCopy.MultiTouch.Bindings[0].Action.Command=="Stage","multi-finger binding persists");
Check(GestureGeometry.CenteredOverlay(1000,800,164,164,0,0,1920,1080)==(918,718),"overlay centered on contacts");
Check(GestureGeometry.CenteredOverlay(2,500,164,164,0,0,1920,1080)==(0,418),"overlay stays on initiating monitor at seam");
Check(GestureGeometry.CenteredOverlay(-1000,-300,200,200,-1920,-1080,1920,1080)==(-1100,-400),"negative monitor centroid");

var one=new MultiTouchRecognizer();one.Feed(1,0,0,true,false,false,0,800,700);Check(one.Feed(1,0,0,false,true,false,100,800,700)==null,"single tap rejected");
one.Feed(1,0,0,true,false,false,0,800,700);Check(one.Feed(1,0,0,false,true,false,800,800,700)?.Gesture=="Hold","single hold");
var five=new MultiTouchRecognizer();for(uint n=1;n<=5;n++)five.Feed(n,n*20,0,true,false,false,n*10,800,700);
MultiTouchRecognizer.Match? fiveMatch=null;for(uint n=1;n<=5;n++)fiveMatch=five.Feed(n,n*20,0,false,true,false,200+n,800,700);Check(fiveMatch?.Fingers==5,"five finger tap");
var shape=new MultiTouchBinding{Fingers=1,Gesture="Custom",Points=new(){new(0,0),new(0,100),new(100,100)}};
var scaled=new List<GesturePoint>{new(80,30),new(80,230),new(280,230)};
Check(ShapeGesture.Match(scaled,1,new[]{shape})==shape,"shape scale translation");
Check(ShapeGesture.Match(scaled,2,new[]{shape})==null,"shape finger isolation");
Check(ShapeGesture.Match(scaled.AsEnumerable().Reverse().ToList(),1,new[]{shape})==null,"reverse shape rejected");
Check(ShapeGesture.Match(new List<GesturePoint>{new(0,0),new(100,0)},1,new[]{shape})==null,"ordinary swipe not custom L");
Check(ShapeGesture.Match(scaled,1,new[]{shape,shape})==null,"ambiguous shapes rejected");
Check(ShapeGesture.Normalize(new List<GesturePoint>{new(1,1),new(1,1)}).Count==0,"degenerate template rejected");
for(int fingers=1;fingers<=5;fingers++){
 var options=new MultiTouchSettings();var template=new MultiTouchBinding{Fingers=fingers,Gesture="Custom",Points=shape.Points};options.Bindings.Add(template);var sequence=new ShapeSequence();
 for(uint n=1;n<=fingers;n++)sequence.Feed(n,n*20,0,true,false,false,n*10,options);
 for(int step=1;step<=20;step++)for(uint n=1;n<=fingers;n++)sequence.Feed(n,n*20+(step>10?(step-10)*10:0),Math.Min(step*10,100),false,false,false,100+step*10,options);
 MultiTouchBinding? matched=null;for(uint n=1;n<=fingers;n++)matched=sequence.Feed(n,n*20+100,100,false,true,false,500+n,options);
 Check(matched==template,"custom centroid sequence "+fingers);
}
var normalize=new Settings();normalize.MultiTouch.Bindings.Add(new(){Fingers=1,Gesture="Tap"});normalize.MultiTouch.Bindings.Add(shape);normalize.MultiTouch.Bindings.Add(new(){Fingers=5,Gesture="Hold"});normalize.Normalize();Check(normalize.MultiTouch.Bindings.Count==2,"single disallowed gestures normalized");
var clone=JsonSerializer.Deserialize<Settings>(JsonSerializer.Serialize(normalize))!;Check(clone.MultiTouch.Bindings[0].Points.Count==3,"custom template persists");
Check(SummonCurve.At(0,25d/29)==(0,0),"summon start");var sync=SummonCurve.At(.36,25d/29);Check(sync.Outer>0&&sync.Inner>0&&sync.Inner/sync.Outer<25d/29,"centre trails ring with rhythm");var late=SummonCurve.At(.5,25d/29);Check(late.Outer>0&&late.Inner<25d/29,"centre is still catching up near landing");var breath=SummonCurve.At(.6,25d/29);Check(breath.Inner>25d/29*1.1,"centre takes an extra 30% breath");var settled=SummonCurve.At(1,25d/29);Check(Math.Abs(settled.Inner-25d/29)<1e-9&&Math.Abs(settled.Outer-1)<1e-9,"summon settles");

var migration=new Settings();migration.MultiTouch.Enabled=true;migration.Normalize();Check(migration.MultiTouch.EdgeEnabled,"old combined switch migration");migration.MultiTouch.EdgeEnabled=false;migration.Normalize();Check(!migration.MultiTouch.EdgeEnabled&&migration.MultiTouch.Enabled,"split switches remain independent");
var cancelledShape=new ShapeSequence();var shapeOptions=new MultiTouchSettings();shapeOptions.Bindings.Add(shape);cancelledShape.Feed(1,0,0,true,false,false,0,shapeOptions);cancelledShape.Feed(1,0,100,false,false,false,100,shapeOptions);Check(cancelledShape.Feed(1,100,100,false,true,true,200,shapeOptions)==null,"cancelled shape not executed");
var liveDrag=new MultiTouchRecognizer();liveDrag.Feed(1,0,0,true,false,false,0,800,700);liveDrag.Feed(2,30,0,true,false,false,10,800,700);liveDrag.Feed(1,0,180,false,false,false,100,800,700);liveDrag.Feed(2,30,180,false,false,false,100,800,700);Check(liveDrag.CurrentDrag()?.Gesture=="Down","live control panel direction");liveDrag.Feed(1,0,10,false,false,false,110,800,700);liveDrag.Feed(2,30,10,false,false,false,110,800,700);Check(liveDrag.DragDistance("Down")==10,"reverse drag tracks below start threshold");

string diagnosticZip=Path.Combine(Path.GetTempPath(),"touch-diagnostic-check-"+Guid.NewGuid()+".zip");
try{
 var diagnosticOptions=new MultiTouchSettings();diagnosticOptions.Bindings.Add(new(){Fingers=3,Gesture="Custom",Action=new(){Kind=ActionKind.Launch,Command="PRIVATE-TARGET"},Points=new(){new(123.456,987.654),new(999,999)}});
 TouchAssistant.Services.Diagnostics.Export(diagnosticZip,new Settings{MultiTouch=diagnosticOptions},"test","reproduction",false);
 using var zip=System.IO.Compression.ZipFile.OpenRead(diagnosticZip);Check(zip.GetEntry("application.json")!=null&&zip.GetEntry("summary.json")!=null&&zip.GetEntry("README.txt")!=null,"diagnostic zip entries");
 using var reader=new StreamReader(zip.GetEntry("summary.json")!.Open());string summary=reader.ReadToEnd();Check(!summary.Contains("PRIVATE-TARGET")&&!summary.Contains("123.456"),"diagnostics excludes actions and coordinates");
 Check(!TouchAssistant.Services.Diagnostics.Redact(Environment.GetFolderPath(Environment.SpecialFolder.UserProfile)+"/test").Contains(Environment.GetFolderPath(Environment.SpecialFolder.UserProfile)),"diagnostic user path redaction");
}finally{if(File.Exists(diagnosticZip))File.Delete(diagnosticZip);}
{
    var preset=PhysicalKeyBinding.CreateXboxWheelPreset();
    Check(preset.IsXboxWheelPreset&&!preset.Action.Enabled,"default Xbox wheel has a stable ID and remains opt-in");
    var presetFixtureSettings=new Settings{XboxDefaultsAdded=true,XboxPresetOptInMigrated=true,PhysicalKeys=new(){preset}};
    preset.Name="My ring menu";preset.Action.Enabled=true;presetFixtureSettings.Normalize();
    var recovered=System.Text.Json.JsonSerializer.Deserialize<Settings>(System.Text.Json.JsonSerializer.Serialize(presetFixtureSettings))!;
    recovered.Normalize();
    var restored=recovered.PhysicalKeys.Single();
    Check(restored.IsXboxWheelPreset&&restored.Name=="My ring menu"&&restored.Action.Enabled,"renaming the preset preserves identity and enabled state across reload");
    var legacyWheelFixture=PhysicalKeyBinding.CreateXboxWheelPreset();
    legacyWheelFixture.PresetId=null;legacyWheelFixture.Name="Xbox 环形菜单";legacyWheelFixture.Action.Enabled=true;
    var prior=new Settings{XboxDefaultsAdded=true,PhysicalKeys=new(){legacyWheelFixture}};prior.Normalize();
    Check(legacyWheelFixture.IsXboxWheelPreset&&!legacyWheelFixture.Action.Enabled&&prior.PhysicalKeys.Count==1,"legacyWheelFixture Xbox preset keeps prior one-time opt-in migration without a duplicate binding");
    var custom=PhysicalKeyBinding.CreateXboxWheelPreset();
    custom.PresetId=null;custom.Name="My custom ring";custom.Action.Enabled=true;
    var userSettings=new Settings{XboxDefaultsAdded=true,PhysicalKeys=new(){custom}};userSettings.Normalize();
    Check(!custom.IsXboxWheelPreset&&custom.Action.Enabled,"unidentified custom binding is neither relabeled nor disabled");
    var timing=new TapSequence();
    var sample=new MultiTouchRecognizer.Match(2,"Tap",100,100);
    Check(timing.PendingDeadline==null&&timing.Feed(sample,100,3)==null&&timing.PendingDeadline==100+TapSequence.WindowMilliseconds,"observer can schedule using recognizer deadline");
    Check(timing.Flush(100+TapSequence.WindowMilliseconds-1)==null&&timing.Flush(100+TapSequence.WindowMilliseconds)?.Gesture=="Tap"&&timing.PendingDeadline==null,"flush consumes the same deadline published to the observer");
    timing.Feed(sample,1000,2);timing.Reset();
    Check(timing.PendingDeadline==null&&timing.Flush(10000)==null,"reset does not leave a schedulable deadline");
}
foreach(var reportName in new[]{"v086-targeted-test.json","v087-targeted-test.json","smoke-test.json"}){
    using var report=JsonDocument.Parse(TouchAssistant.Services.SmokeReportMetadata.Serialize(reportName,"0.8.55.0",new{Result="PASS",Version="old-fixture-version"}));
    Check(report.RootElement.GetProperty("Result").GetString()=="PASS"&&report.RootElement.GetProperty("Version").GetString()=="0.8.55.0"&&
          report.RootElement.GetProperty("TestCase").GetString()==Path.GetFileNameWithoutExtension(reportName),
          "smoke report separates running build version and case ID");
}
var taps=new TapSequence();
var tap=new MultiTouchRecognizer.Match(2,"Tap",100,100);
Check(taps.Feed(tap,0,2)==null&&taps.Flush(399)==null,"tap waits for second when bound");
Check(taps.Feed(tap,200,2)?.Gesture=="DoubleTap"&&taps.Flush(1000)==null,"double fires once without single");
Check(taps.Feed(tap,1100,3)==null&&taps.Feed(tap,1250,3)==null&&taps.Feed(tap,1400,3)?.Gesture=="TripleTap","triple tap binding");
taps.Feed(tap,2000,3);taps.Feed(tap,2200,3);Check(taps.Flush(2600)?.Gesture=="DoubleTap","unfinished triple resolves double");
taps.Feed(tap,3000,2);Check(taps.Displaced(tap with{X=300},3100)?.Gesture=="Tap","distant taps never join");
Check(taps.Feed(tap,4000,1)?.Gesture=="Tap","single remains immediate without higher binding");
taps.Feed(tap,5000,2);taps.Reset();Check(taps.Flush(6000)==null,"disabled or cancelled clears delayed tap");
var recording=new ShapeRecording();recording.Down(1,0,0,0,2,800);recording.Down(2,30,0,30,2,800);recording.Move(1,0,100);recording.Move(2,30,100);recording.Move(1,100,100);recording.Move(2,130,100);recording.Up(1);recording.Up(2);Check(recording.Complete&&recording.Path.Count>2,"two finger template records centroid");
recording.Down(1,0,0,1000,2,800);recording.Move(1,100,100);recording.Up(1);Check(!recording.Complete,"wrong finger count cannot save template");
recording.Down(1,0,0,2000,2,800);recording.Down(2,30,0,2300,2,800);recording.Move(1,100,100);recording.Move(2,130,100);recording.Up(1);recording.Up(2);Check(!recording.Complete,"late finger join cannot save invalid template");
var undoNames=new Settings();undoNames.Dial.Tools[3].Name="撤销 / 重做";undoNames.Normalize();Check(undoNames.Dial.Tools[3].Name=="撤销","legacy undo default label migrates");
var fuzzy=shape.Points.Select(p=>new GesturePoint(p.X*.92-p.Y*.32,p.X*.32+p.Y*.92)).ToList();Check(ShapeGesture.Match(fuzzy,1,new[]{shape})==shape,"slightly rotated freehand shape accepted");
for(int fingers=1;fingers<=5;fingers++){
 recording.Reset();for(uint n=1;n<=fingers;n++)recording.Down(n,n*20,0,n*10,fingers,800);
 for(int step=1;step<=20;step++)for(uint n=1;n<=fingers;n++)recording.Move(n,n*20+(step>10?(step-10)*10:0),Math.Min(step*10,100));
 for(uint n=1;n<=fingers;n++)recording.Up(n);
 var recorded=new MultiTouchBinding{Fingers=fingers,Gesture="Custom",Points=new(recording.Path)};
 Check(recording.Complete&&ShapeGesture.Match(shape.Points,fingers,new[]{recorded})==recorded,"recorded multi-finger template usable "+fingers);
}
var rightLayout = ControlCenterGeometry.Compute(1800, 500, 0, 0, 1920, 1080, 0, 0, 1920, 1080, 1.5, PanelSide.Right);
var leftLayout = ControlCenterGeometry.Compute(100, 500, 0, 0, 1920, 1080, 0, 0, 1920, 1080, 1.5, PanelSide.Left);
var topLayout = ControlCenterGeometry.Compute(1800, 1, 0, 0, 1920, 1080, 0, 0, 1920, 1080, 1.5, PanelSide.Top);
var bottomLayout = ControlCenterGeometry.Compute(1800, 1079, 0, 0, 1920, 1080, 0, 0, 1920, 1080, 1.5, PanelSide.Bottom);
Check(new[] { rightLayout, leftLayout, topLayout, bottomLayout }.All(l => l.Width == 552 && l.Height == 1044 && l.TargetY == 18), "all reveal sides share one host size and work-area anchor");
Check(rightLayout is { LeftSide: false, Vertical: false, TargetX: 1350, OffX: 1920 } && leftLayout is { LeftSide: true, TargetX: 18, OffX: -552 }, "horizontal reveal anchors outside the monitor edge");
Check(topLayout is { Vertical: true, OffY: -1044 } && bottomLayout is { Vertical: true, OffY: 1080 }, "vertical reveal starts fully outside the screen");
Check(rightLayout.X(0) == 1920 && rightLayout.X(1) == 1350 && rightLayout.X(.5) == 1635 && leftLayout.X(0) == -552 && leftLayout.X(1) == 18, "horizontal reveal interpolation does not drift");
Check(topLayout.X(.5) == topLayout.TargetX && topLayout.Y(0) == -1044 && topLayout.Y(1) == 18 && bottomLayout.Y(1) == 18, "vertical reveal keeps the horizontal anchor fixed");
var smallLayout = ControlCenterGeometry.Compute(960, 400, -1920, -100, -1200, 700, -1920, -100, 0, 1100, 2, PanelSide.Right);
Check(smallLayout.Width == 398 && smallLayout.Height == 752 && smallLayout.TargetX == -1622 && smallLayout.TargetY == -76, "small work area and negative monitor clamp the same host");
Check(ControlCenterGeometry.Compute(0, 0, 0, 0, 1, 1, 0, 0, 1, 1, 1, PanelSide.Right).Width >= 1, "tiny work area never produces a zero-width panel");

// Fit the original 450:850 panel uniformly rather than clamping axes separately.
foreach(var area in new[]{(1920,1080),(1280,720),(800,1280),(3840,2160)})
foreach(double dpi in new[]{1d,1.25,1.5,2,3})
foreach(double zoom in new[]{.5,1,3}){
    var fit=ControlCenterGeometry.Compute(0,0,0,0,area.Item1,area.Item2,0,0,area.Item1,area.Item2,dpi,PanelSide.Right,zoom);
    Check(fit.Width>0&&fit.Height>0&&fit.TargetX>=0&&fit.TargetY>=0&&fit.TargetX+fit.Width<=area.Item1&&fit.TargetY+fit.Height<=area.Item2,"panel stays within work area across DPI and zoom");
    Check(Math.Abs(fit.Width-fit.Height*450d/850)<1,"uniform fit preserves panel aspect ratio within pixel rounding");
}
var padEvents = new List<PadEvent>(); var padGesture = new TouchpadGesture(padEvents.Add);
padGesture.Feed(0x246, 1, 0, 0, 0);
padGesture.Feed(0x246, 2, 100, 0, 20);
for (int step = 1; step <= 5; step++) padGesture.Feed(0x245, 2, 100 + step * 10, 0, 200 + step * 10);
Check(padEvents.Count(e => e.Kind == "Down" && e.Button == 0x201) == 1, "two-finger hold starts a left drag");
padGesture.Feed(0x247, 2, 150, 0, 300);
Check(padEvents.Any(e => e.Kind == "Up" && e.Button == 0x201), "lifting the drag finger ends the drag");
padEvents.Clear();
padGesture.Feed(0x246, 3, 100, 0, 500);
for (int step = 1; step <= 5; step++) padGesture.Feed(0x245, 3, 100 + step * 10, 0, 700 + step * 10);
Check(padEvents.Count(e => e.Kind == "Down" && e.Button == 0x201) == 1, "second drag works while the anchor stays down");
Check(padEvents.Count(e => e.Kind == "Move") >= 4, "second drag emits continuous pointer moves");

string layoutFile = Path.Combine(Path.GetTempPath(), "touchtoys-layout-" + Guid.NewGuid().ToString("N") + ".json");
try
{
    var layouts = new List<GamepadLayout> { new() { Name = "测试布局", Controls = new() { new() { Joystick = true, Name = "摇杆", CenterColor = "#123456", Size = 180 } } } };
    GamepadLayoutTransfer.Export(layouts, layoutFile);
    var importedLayouts = GamepadLayoutTransfer.Read(layoutFile);
    Check(importedLayouts.Count == 1 && importedLayouts[0].Name == "测试布局" && importedLayouts[0].Controls[0].CenterColor == "#123456", "joystick layout export/import round trip");
}
finally { if (File.Exists(layoutFile)) File.Delete(layoutFile); }

Check(new Settings().ShowSystemStatusBadge, "system status badge is enabled by default");

var centerColor = new Settings(); centerColor.Gamepad.Controls.Clear(); centerColor.Gamepad.Controls.Add(new() { Joystick = true, CenterColor = "not-a-color" }); centerColor.Normalize();
Check(centerColor.Gamepad.Controls[0].CenterColor == "#FFFFFF", "joystick centre color normalizes to the default");
centerColor.Gamepad.Controls[0].CenterColor = "#12AB34"; var centerRoundTrip = JsonSerializer.Deserialize<Settings>(JsonSerializer.Serialize(centerColor))!; centerRoundTrip.Normalize();
Check(centerRoundTrip.Gamepad.Controls[0].CenterColor == "#12AB34", "joystick centre color persists");

Localization.Use("en");
Check(Localization.Count >= 560 && Localization.Has("基础设置"), "localization catalog loads the expanded key set");
Check(Localization.T("基础设置") == "General" && Localization.T("工具 {0}", 3) == "Tool 3", "formatted English fallback and placeholders");
Check(Localization.T("this-key-does-not-exist") == "this-key-does-not-exist", "unknown keys pass through unchanged");
Localization.Use("zh-Hant-TW");
Check(Localization.T("基础设置") == "基礎設定" && Localization.T("设置已导入，原设置已备份。").Contains("設定"), "traditional Chinese locale mapping");
Localization.Use("ko");
Check(Localization.T("按键滑动输入") == "버튼 사이를 밀어 입력", "Korean catalog lookup");
Localization.Use("fr");
Check(Localization.T("鼠标左键") == "Bouton gauche", "French key-name lookup");
Localization.Use("zh-CN");

Check(PhysicalGamepadGesture.Pressed(0x1100,0x100,0x1100),"controller chord triggers when final button is pressed");
Check(!PhysicalGamepadGesture.Pressed(0x1100,0x1100,0x1100)&&!PhysicalGamepadGesture.Pressed(0x1100,0x1100,0x3100),"held chord and unrelated press do not repeat action");
Check(!PhysicalGamepadGesture.Pressed(0,0,0x1000)&&!PhysicalGamepadGesture.Pressed(0x1100,0,0x1000),"empty and incomplete chords do not fire");
Check(PhysicalGamepadGesture.Pressed(0x1100,0x100,0x1100),"released chord can rearm");
Check(PhysicalGamepadGesture.Buttons(0x1000,29,30)==0x21000,"trigger threshold and digital buttons remain independent");
var physicalSettings=System.Text.Json.JsonSerializer.Deserialize<Settings>("{\"PhysicalKeys\":[{\"Name\":\"old\",\"Keys\":[65]}]}")!;physicalSettings.Normalize();
Check(physicalSettings.PhysicalKeys[0].Source=="Keyboard"&&physicalSettings.PhysicalKeys[0].Keys.SequenceEqual(new[]{65}),"legacy physical keyboard binding migrates unchanged");
physicalSettings.PhysicalKeys.Add(new(){Source="Xbox",GamepadButtons=0x1100});physicalSettings.PhysicalKeys.Add(new(){Source="PenTail",PenGesture="DoubleClick"});
var physicalRestored=System.Text.Json.JsonSerializer.Deserialize<Settings>(System.Text.Json.JsonSerializer.Serialize(physicalSettings))!;physicalRestored.Normalize();
Check(physicalRestored.PhysicalKeys.Any(b=>b.GamepadButtons==0x1100)&&physicalRestored.PhysicalKeys.Any(b=>b.Source=="PenTail"&&b.PenGesture=="DoubleClick"),"controller and pen bindings roundtrip");
var holdTrigger=new GamepadTriggerState();Check(!holdTrigger.Feed(true,"LongPress",0)&&!holdTrigger.Feed(true,"LongPress",599)&&holdTrigger.Feed(true,"LongPress",600)&&!holdTrigger.Feed(true,"LongPress",900),"hold fires once at threshold");
holdTrigger.Feed(false,"LongPress",1000);Check(!holdTrigger.Feed(true,"LongPress",1100)&&holdTrigger.Feed(true,"LongPress",1700),"hold rearms after release");
var doubleTrigger=new GamepadTriggerState();Check(!doubleTrigger.Feed(true,"DoubleClick",0)&&!doubleTrigger.Feed(false,"DoubleClick",40)&&doubleTrigger.Feed(true,"DoubleClick",250)&&!doubleTrigger.Feed(true,"DoubleClick",300),"double click requires release and only fires once");
doubleTrigger.Feed(false,"DoubleClick",320);Check(!doubleTrigger.Feed(true,"DoubleClick",400),"third click does not overlap a completed double click");
var expiredDouble=new GamepadTriggerState();expiredDouble.Feed(true,"DoubleClick",0);expiredDouble.Feed(false,"DoubleClick",50);Check(!expiredDouble.Feed(true,"DoubleClick",500),"slow pair does not double click");
Check(GamepadNavigationState.Direction(0,0,0)==-1&&GamepadNavigationState.Direction(0,5000,5000)==-1,"stick drift stays within dead zone");
Check(GamepadNavigationState.Direction(0,0,20000)==0&&GamepadNavigationState.Direction(0,20000,0)==2&&GamepadNavigationState.Direction(0,0,-20000)==4&&GamepadNavigationState.Direction(4,0,20000)==6,"stick coordinates and dpad priority");
var navigationRepeat=new GamepadNavigationState();Check(navigationRepeat.Move(2,0)&&!navigationRepeat.Move(2,349)&&navigationRepeat.Move(2,350)&&!navigationRepeat.Move(2,400)&&navigationRepeat.Move(2,480),"navigation repeat has initial delay and bounded interval");
Check(!navigationRepeat.Move(-1,500)&&navigationRepeat.Move(2,510),"neutral rearms immediate navigation");
Check(navigationRepeat.RepeatTriggers(0x30000,0)==0x30000&&navigationRepeat.RepeatTriggers(0x30000,100)==0&&navigationRepeat.RepeatTriggers(0,150)==0&&navigationRepeat.RepeatTriggers(0x10000,160)==0x10000,"analogue value repeats independently of navigation");
physicalSettings.PhysicalKeys[1].XboxTrigger="DoubleClick";physicalSettings.GlassSampleRate=90;physicalSettings.GlassCustomSampleRate=true;physicalSettings.Normalize();
var updatedPhysical=System.Text.Json.JsonSerializer.Deserialize<Settings>(System.Text.Json.JsonSerializer.Serialize(physicalSettings))!;Check(updatedPhysical.PhysicalKeys[1].XboxTrigger=="DoubleClick"&&updatedPhysical.GlassSampleRate==60&&updatedPhysical.GlassCustomSampleRate,"new trigger and sampling settings persist with bounded frequency");
var freshDevices=new Settings();freshDevices.Normalize();var defaultXbox=freshDevices.PhysicalKeys.Single(b=>b.Source=="Xbox");Check(defaultXbox.GamepadButtons==0x30300&&defaultXbox.XboxTrigger=="Press"&&!defaultXbox.CancelOnRelease&&!defaultXbox.Action.Enabled&&!defaultXbox.HasActiveXboxAction,"preset is off and provides no polling demand");freshDevices.PhysicalKeys.Remove(defaultXbox);freshDevices.Normalize();Check(!freshDevices.PhysicalKeys.Any(b=>b.Source=="Xbox"),"deleted default binding is not recreated");
var customHold=new GamepadTriggerState();Check(!customHold.Feed(true,"LongPress",100,1200)&&!customHold.Feed(true,"LongPress",1299,1200)&&customHold.Feed(true,"LongPress",1300,1200)&&!customHold.Feed(true,"LongPress",1800,1200),"custom hold time fires once at selected threshold");customHold.Feed(false,"LongPress",1900,1200);Check(!customHold.Feed(true,"LongPress",2000,1200)&&customHold.Feed(true,"LongPress",3200,1200),"same hold binding can fire again while a panel is open");
freshDevices.PanelMaterial=(PanelMaterial)6;freshDevices.PanelMaterials["Stage"]=(PanelMaterial)4;freshDevices.Normalize();Check(freshDevices.PanelMaterial==PanelMaterial.LiquidGlass&&freshDevices.PanelMaterials["Stage"]==PanelMaterial.FrostedGlass,"old glass ordinals survive normalization");Check(freshDevices.NativeMaterialFor("ControlCenter")==PanelMaterial.LiquidGlass&&freshDevices.MaterialFor("ControlCenter")==PanelMaterial.Acrylic&&Settings.MigratePanelMaterial((PanelMaterial)4)==PanelMaterial.FrostedGlass&&Settings.MigratePanelMaterial((PanelMaterial)9)==PanelMaterial.CustomGlass,"legacy glass maps to Atrium presets, managed UI uses acrylic");
freshDevices.PanelTransition="Slide";freshDevices.PanelTransitions.Clear();freshDevices.PanelTransitions["Stage"]="Fade";Check(freshDevices.TransitionFor("ControlCenter")=="Slide"&&freshDevices.TransitionFor("Stage")=="Fade","panel transitions support shared choice and per-panel override");    
var oldPhysicalProfile=System.Text.Json.JsonSerializer.Deserialize<Settings>("""{"XboxDefaultsAdded":true,"PhysicalKeys":[{"Name":"Xbox 环形菜单","Source":"Xbox","GamepadButtons":197376,"Action":{"Kind":1,"Command":"Wheel"}},{"Name":"Custom Xbox","Source":"Xbox","GamepadButtons":4096,"Action":{"Kind":1,"Command":"Desktop"}},{"Name":"Keyboard","Source":"Other","Keys":[65],"Action":{"Kind":1,"Command":"Desktop"}},{"Name":"Pen","Source":"PenTail","Action":{"Kind":1,"Command":"Desktop"}}]}""")!;
oldPhysicalProfile.Normalize();
var oldPreset=oldPhysicalProfile.PhysicalKeys[0];
var userXbox=oldPhysicalProfile.PhysicalKeys[1];
Check(!oldPreset.HasActiveXboxAction&&userXbox.HasActiveXboxAction&&oldPhysicalProfile.PhysicalKeys.Skip(2).All(x=>x.HasActiveAction),"untouched old preset switches off and existing custom binds stay enabled");
userXbox.Action.Enabled=false;
var activeXbox=new GamepadBindingSnapshot<PhysicalKeyBinding>(x=>x.HasActiveXboxAction,x=>x.GamepadButtons);
Check(activeXbox.Capture(oldPhysicalProfile.PhysicalKeys).Length==0,"disabled Xbox binds add neither poll demand nor chord candidates");
oldPreset.Action.Enabled=true;
var optedIn=System.Text.Json.JsonSerializer.Deserialize<Settings>(System.Text.Json.JsonSerializer.Serialize(oldPhysicalProfile))!;
optedIn.Normalize();
Check(optedIn.PhysicalKeys[0].HasActiveXboxAction&&!optedIn.PhysicalKeys[1].HasActiveXboxAction,"explicit enable and disable survive reload without repeating migration");
var revisedDefaults=new Settings();revisedDefaults.Normalize();Check(revisedDefaults.PanelMaterial==PanelMaterial.Mica&&!revisedDefaults.EdgeGestures[2].Enabled,"new defaults use mica and disable bottom edge");
var ballProfile=new BallAppProfile{Name="Fixture",Target="fixture.exe",Gestures=new(){GestureAction.BuiltIn("TaskView")}};revisedDefaults.BallApps.Add(ballProfile);revisedDefaults.Normalize();Check(ballProfile.Gestures.Count==13&&ballProfile.Gestures[0].Command=="TaskView"&&revisedDefaults.Gestures[0]!=ballProfile.Gestures[0],"ball app profile normalizes without sharing global actions");
revisedDefaults.PhysicalKeys.First(b=>b.Source=="Xbox").WheelConfirmWithA=true;var persistedDefaults=System.Text.Json.JsonSerializer.Deserialize<Settings>(System.Text.Json.JsonSerializer.Serialize(revisedDefaults))!;persistedDefaults.Normalize();Check(persistedDefaults.BallApps[0].Target=="fixture.exe"&&persistedDefaults.PhysicalKeys.First(b=>b.Source=="Xbox").WheelConfirmWithA==true,"ball app binding and per-binding confirmation persist");
Check(BallActions.FromDirection(0)==BallActionId.Up&&BallActions.FromDirection(7)==BallActionId.UpLeft&&
      BallActions.FromDirection(8)==BallActionId.None&&BallActions.FromDirection(-1)==BallActionId.None,"wheel direction admission excludes center and sentinels");
Check((int)BallActionId.Tap==8&&(int)BallActionId.DoubleTap==9&&(int)BallActionId.TripleTap==10&&
      (int)BallActionId.Drag==11&&(int)BallActionId.Hold==12&&Settings.Defaults().Count==GestureSettingsDefaults.BallActionCount,
      "built-in ball action IDs preserve old serialized positions");
Check(BallActions.FromTapCount(0)==BallActionId.None&&BallActions.FromTapCount(3)==BallActionId.TripleTap&&
      BallActions.FromTapCount(2)==BallActionId.DoubleTap,"touch and Xbox use the same named tap mapping");
var centerTaps=new GamepadCenterTaps();
Check(GamepadCenterTaps.MapsToCenter(true,-1,-1,0x1000),"unselected Xbox wheel accepts A as a dot gesture");
Check(!GamepadCenterTaps.MapsToCenter(false,-1,-1,0x1000)&&!GamepadCenterTaps.MapsToCenter(true,2,-1,0x1000)&&!GamepadCenterTaps.MapsToCenter(true,-1,2,0x1000),"touch-open and direction selection retain ordinary confirmation");
Check(!GamepadCenterTaps.MapsToCenter(true,-1,-1,0x3000)&&!GamepadCenterTaps.MapsToCenter(true,-1,-1,0),"B wins and holding A cannot start a second gesture");
Check(centerTaps.Press(10,600)==BallActionId.None&&centerTaps.IsHeld&&centerTaps.TakeDue(309)==BallActionId.None,"A down starts visual press without firing a click");
Check(centerTaps.Release(70,500)==BallActionId.None&&!centerTaps.IsHeld&&centerTaps.TakeDue(569)==BallActionId.None&&centerTaps.TakeDue(570)==BallActionId.Tap&&centerTaps.TakeDue(900)==BallActionId.None,"single click waits after release and fires only once");
Check(centerTaps.Press(1000,600)==BallActionId.None&&centerTaps.Release(1050,500)==BallActionId.None&&centerTaps.Press(1300,600)==BallActionId.None&&centerTaps.Release(1360,500)==BallActionId.None&&centerTaps.TakeDue(1550)==BallActionId.None&&centerTaps.TakeDue(1860)==BallActionId.DoubleTap,"double click extends from second release");
Check(centerTaps.Press(2000,600)==BallActionId.None&&centerTaps.Release(2050,500)==BallActionId.None&&centerTaps.Press(2300,600)==BallActionId.None&&centerTaps.Release(2340,500)==BallActionId.None&&centerTaps.Press(2350,600)==BallActionId.None&&centerTaps.Release(2400,500)==BallActionId.TripleTap&&centerTaps.TakeDue(3000)==BallActionId.None,"third release fires triple immediately with no timer duplicate");
Check(centerTaps.Press(3100,600)==BallActionId.None&&centerTaps.TakeDue(3699)==BallActionId.None&&centerTaps.TakeDue(3700)==BallActionId.Hold&&!centerTaps.IsHeld&&centerTaps.Release(4000,500)==BallActionId.None,"hold fires at the dot threshold and release cannot add a click");
Check(centerTaps.Press(4200,450)==BallActionId.None&&centerTaps.Release(4700,500)==BallActionId.Hold&&centerTaps.TakeDue(5300)==BallActionId.None,"release after threshold handles a late hold timer");
Check(centerTaps.Press(5400,600)==BallActionId.None&&centerTaps.Release(5450,500)==BallActionId.None&&centerTaps.Press(5650,600)==BallActionId.None&&centerTaps.TakeDue(5950)==BallActionId.None&&centerTaps.TakeDue(6250)==BallActionId.Hold,"a second press held long supersedes the pending short click");
Check(centerTaps.Press(6400,500)==BallActionId.None&&centerTaps.Press(6499,500)==BallActionId.None&&centerTaps.Deadline==6900&&centerTaps.TakeDue(6900)==BallActionId.Hold,"repeated down sample does not extend or restart hold");
centerTaps.Press(7000,400);centerTaps.Reset();Check(!centerTaps.IsHeld&&centerTaps.Deadline==null&&centerTaps.Release(7200,500)==BallActionId.None&&centerTaps.TakeDue(8000)==BallActionId.None,"cancellation or disconnect clears visual press and timers");
Check(centerTaps.Press(8100,600)==BallActionId.None&&centerTaps.Release(8150,450)==BallActionId.None&&centerTaps.TakeDue(8600)==BallActionId.Tap,"reopened wheel starts a fresh click sequence");
var menuCycle=new GamepadMenuSelection();var longCycle=new GamepadTriggerState();
for(int cycle=0;cycle<100;cycle++){long t=cycle*2000;Check(!longCycle.Feed(true,"LongPress",t)&&longCycle.Feed(true,"LongPress",t+600),"long press can reopen repeatedly");Check(menuCycle.Feed(2,0,false)==-1&&menuCycle.Feed(-1,0,false)==2,"direction-release confirms immediately while opener is held");Check(!longCycle.Feed(true,"LongPress",t+900),"held opener cannot retrigger selected action");longCycle.Feed(false,"LongPress",t+1000);menuCycle.Reset();Check(menuCycle.Feed(-1,0,false)==-1,"cancelled session cannot invoke stale direction");}
Check(menuCycle.Feed(4,0,true)==-1&&menuCycle.Feed(-1,0,true)==-1&&menuCycle.Feed(-1,0x1000,true)==4,"A mode does not confirm on direction release");menuCycle.Feed(6,0,false);Check(menuCycle.Feed(-1,0x3000,false)==-2&&menuCycle.Feed(-1,0,false)==-1,"cancel wins simultaneous A/B and discards selection");
var materialPolicy=new Settings{PanelMaterial=PanelMaterial.Mica,AppearanceColorMode=1};Check(materialPolicy.ColorModeFor("Settings")==1&&materialPolicy.ColorModeFor("ControlCenter")==1,"mica respects explicit dark independent of panel material");materialPolicy.PanelMaterials["Stage"]=PanelMaterial.Acrylic;Check(materialPolicy.ColorModeFor("Stage")==1,"non-mica panel keeps selected colour mode");materialPolicy.PanelMaterials["ControlCenter"]=PanelMaterial.Solid;materialPolicy.PanelSolidColor="#bad";materialPolicy.Normalize();Check(materialPolicy.MaterialFor("ControlCenter")==PanelMaterial.Solid&&materialPolicy.PanelSolidColor=="#202020","solid material remains solid and invalid colour is normalized");
foreach(var appearanceMaterial in new[]{PanelMaterial.Mica,PanelMaterial.Solid,PanelMaterial.Acrylic})
foreach(int mode in new[]{0,1,2}){
    materialPolicy.PanelMaterials["ControlCenter"]=appearanceMaterial;materialPolicy.AppearanceColorMode=mode;
    Check(materialPolicy.ColorModeFor("ControlCenter")==mode,"system/dark/light choice is independent of material");
}
Check(GestureGeometry.OverviewTopCoverage(0,1080,0,1080)==(0,0),"fullscreen already flush does not move or grow");
Check(GestureGeometry.OverviewTopCoverage(0,1080,1,1079)==(-1,1),"one physical pixel top frame is covered");
Check(GestureGeometry.OverviewTopCoverage(-1440,1440,-1438,1438)==(-2,2),"two physical pixels covered on negative-origin monitor");
Check(GestureGeometry.OverviewTopCoverage(0,1080,2,1080)==(-2,0),"top coverage preserves bottom edge");
Check(GestureGeometry.OverviewTopCoverage(0,1080,36,1044)==(0,0),"ignore non-edge/fullscreen layout mismatch");
var edgeButtons=new Settings();edgeButtons.Normalize();Check(edgeButtons.IsEdgeGroupEnabled(1,4),"top edge button enabled by default");
var boundLeft=new GestureAction{Enabled=true,Kind=ActionKind.Keys,Keys=new(){0x11,0x41},Label="custom"};edgeButtons.EdgeGestures[0]=boundLeft;
edgeButtons.SetEdgeGroupEnabled(false,0);Check(!edgeButtons.IsEdgeGroupEnabled(0)&&ReferenceEquals(boundLeft,edgeButtons.EdgeGestures[0])&&boundLeft.Keys.Count==2,"edge off preserves custom binding");
edgeButtons.SetEdgeGroupEnabled(true,0);Check(edgeButtons.IsEdgeGroupEnabled(0)&&boundLeft.Label=="custom","edge on restores existing binding");
edgeButtons.MultiTouch.EdgeEnabled=false;edgeButtons.EdgeGestures[2].Enabled=true;edgeButtons.SetEdgeGroupEnabled(true,1,4);Check(edgeButtons.IsEdgeGroupEnabled(1,4)&&!edgeButtons.IsEdgeGroupEnabled(2),"top on does not enable bottom behind master");
edgeButtons.SetEdgeGroupEnabled(false,1,4);Check(!edgeButtons.IsEdgeGroupEnabled(1,4)&&edgeButtons.IsEdgeGroupEnabled(0),"top off leaves left unchanged");
foreach(bool closingSlide in new[]{false,true}){
Check(PanelSlideMotion.Ease(0,closingSlide)==0&&PanelSlideMotion.Ease(1,closingSlide)==1,"slide exact endpoints");
double previousSlide=0;for(int frame=1;frame<=100;frame++){double nextSlide=PanelSlideMotion.Ease(frame/100d,closingSlide);Check(nextSlide>=previousSlide&&nextSlide<=1,"slide monotonic without overshoot");previousSlide=nextSlide;}}
Check(PanelSlideMotion.Ease(.5,false)>.5&&PanelSlideMotion.Ease(.5,true)<.5,"Fluent entrance decelerates and exit accelerates");
// Chassis gestures are recognized regardless of the independent volume policy.
foreach(string volumePolicy in new[]{"None","Block","Power","Restore"}){
 for(int key=0;key<3;key++)for(int chassisTapCount=1;chassisTapCount<=3;chassisTapCount++){
  var recognition=new TabletButtonGestures();var actionsSeen=new List<int>();recognition.Update(0,0);
  for(int chassisTapIndex=0;chassisTapIndex<chassisTapCount;chassisTapIndex++){actionsSeen.AddRange(recognition.Update(1<<key,10+chassisTapIndex*120));actionsSeen.AddRange(recognition.Update(0,40+chassisTapIndex*120));}
  actionsSeen.AddRange(recognition.Flush(1000));Check(actionsSeen.SequenceEqual(new[]{key*4+chassisTapCount-1}),"chassis clicks remain active in "+volumePolicy);
 }
}
for(int key=0;key<3;key++){
 var recognition=new TabletButtonGestures();recognition.Update(0,0);recognition.Update(1<<key,10);Check(recognition.Update(0,610).SequenceEqual(new[]{key*4+3}),"chassis long press releases once");Check(recognition.Flush(2000).Count==0,"long press has no trailing click");
}
foreach(var pair in new[]{(1,3,12),(1,5,13),(2,6,14)}){
 var recognition=new TabletButtonGestures();recognition.Update(0,0);recognition.Update(pair.Item1,10);Check(recognition.Update(pair.Item2,30).SequenceEqual(new[]{pair.Item3}),"chassis chord once");Check(recognition.Update(pair.Item2,40).Count==0,"chassis repeated report no duplicate");Check(recognition.Update(0,100).Count==0&&recognition.Flush(1000).Count==0,"chassis chord suppresses member clicks");
}
var reverseChord=new TabletButtonGestures();reverseChord.Update(0,0);reverseChord.Update(2,10);Check(reverseChord.Update(3,20).Count==0&&reverseChord.Update(3,30).Count==0,"power must precede volume");
var sameChord=new TabletButtonGestures();sameChord.Update(0,0);Check(sameChord.Update(3,10).Count==0&&sameChord.Update(3,20).Count==0,"simultaneous power chord not inferred");
var unplugged=new TabletButtonGestures();unplugged.Update(0,0);unplugged.Update(2,10);unplugged.Update(0,30);unplugged.Reset();Check(unplugged.Flush(1000).Count==0,"disconnect cancels queued clicks");
var oldTablet=new Settings();oldTablet.PhysicalKeys.Add(new(){Keys=new(){PhysicalKeyBinding.PowerKey,0xAF},Action=GestureAction.BuiltIn("ControlCenter")});oldTablet.Normalize();Check(oldTablet.TabletButtons.Actions["12"].Command=="ControlCenter","legacy power chord migration");oldTablet.TabletButtons.Actions["12"]=new();oldTablet.Normalize();Check(oldTablet.TabletButtons.Actions["12"].Kind==ActionKind.None,"migration does not resurrect deleted binding");
string[] HandoffArgs(params string[] flags)=>new[]{OriginalHostArguments.DetachedFlag,"101","102","103","104"}.Concat(flags).ToArray();
Check(OriginalHostArguments.TryParseDetached(HandoffArgs("--entered-tablet-mode"),out var autoHandles,out var autoSettings,out var autoManual)&&autoHandles.Length==4&&!autoSettings&&!autoManual,"automatic tablet handoff must accept Core notification flag");
Check(OriginalHostArguments.TryParseDetached(HandoffArgs("--entered-tablet-mode","--settings"),out _,out var autoWithSettings,out var autoWithManual)&&autoWithSettings&&!autoWithManual,"automatic handoff may retain settings request");
Check(OriginalHostArguments.TryParseDetached(HandoffArgs("--manual-wake","--settings"),out _,out var manualSettings,out var isManualWake)&&manualSettings&&isManualWake,"manual wake and settings preserved");
Check(!OriginalHostArguments.TryParseDetached(HandoffArgs("--entered-tablet-mode","--manual-wake"),out _,out _,out _)&&!OriginalHostArguments.TryParseDetached(HandoffArgs("--manual-wake","--entered-tablet-mode"),out _,out _,out _),"conflicting handoff flags rejected");
Check(!OriginalHostArguments.TryParseDetached(HandoffArgs("--entered-tablet-mode","--entered-tablet-mode"),out _,out _)&&!OriginalHostArguments.TryParseDetached(HandoffArgs("--unknown"),out _,out _),"duplicate and unknown handoff flags rejected");
Check(!OriginalHostArguments.IsOrdinaryActivation(new[]{"--entered-tablet-mode"},null,null),"tablet handoff flag never authorizes ordinary activation");
Check(!OriginalHostArguments.TryParseDetached(new[]{OriginalHostArguments.DetachedFlag,"101","101","103","104","--entered-tablet-mode"},out _,out _),"notification flag does not waive handle validation");
Check(OriginalHostArguments.IsStartup(new[]{"--startup"})&&OriginalHostArguments.IsOrdinaryActivation(new[]{"--startup"},null,"--startup"),"explicit unattended startup");
Check(!OriginalHostArguments.IsStartup(Array.Empty<string>())&&!OriginalHostArguments.IsStartup(new[]{"--settings"}),"interactive activation is not startup");
Check(!OriginalHostArguments.IsOrdinaryActivation(new[]{"--startup","--settings"},null,null)&&!OriginalHostArguments.IsOrdinaryActivation(new[]{"--startup"},"touchtoys://native-settings",null),"startup cannot combine with wake or URI");
Check(OriginalHostArguments.IsOrdinaryActivation(Array.Empty<string>(),null,null)&&OriginalHostArguments.IsOrdinaryActivation(new[]{"--settings"},null,null),"existing interactive activation preserved");
Check(!OriginalHostArguments.ShouldOpenSettingsWhenCoreDormant(false,false,null),"ordinary cold launch stays silent while Core is dormant");
Check(OriginalHostArguments.ShouldOpenSettingsWhenCoreDormant(false,true,null),"explicit --settings opens settings while Core is dormant");
Check(OriginalHostArguments.ShouldOpenSettingsWhenCoreDormant(false,true,"touchtoys://native-settings"),"native-settings protocol opens settings while Core is dormant");
Check(!OriginalHostArguments.ShouldOpenSettingsWhenCoreDormant(false,false,"touchtoys://other"),"non-settings protocol is not misrouted to Settings while Core is dormant");
Check(!OriginalHostArguments.ShouldOpenSettingsWhenCoreDormant(true,false,null)&&!OriginalHostArguments.ShouldOpenSettingsWhenCoreDormant(true,true,"touchtoys://native-settings"),"StartupTask and --startup remain silent while Core is dormant");
Check(!OriginalHostArguments.CanShowStartupAvailability(Array.Empty<string>(),null,null,false),"Plain cold launch never presents input-free settings");
Check(OriginalHostArguments.PlainInteractiveLaunch(Array.Empty<string>(),null,null,false)&&!OriginalHostArguments.PlainInteractiveLaunch(Array.Empty<string>(),null,null,true),"Only genuine ordinary interactive entry may request existing settings");
Check(!OriginalHostArguments.InitialSettingsRequested(false,false,false)&&OriginalHostArguments.InitialSettingsRequested(false,true,false)&&OriginalHostArguments.InitialSettingsRequested(false,false,true)&&!OriginalHostArguments.InitialSettingsRequested(true,true,true),"Only explicit settings or verified settings handoff opens cold Settings, never StartupTask");
Check(OriginalHostArguments.ForwardSettingsToExisting(false,true,false)&&OriginalHostArguments.ForwardSettingsToExisting(false,false,true)&&!OriginalHostArguments.ForwardSettingsToExisting(true,true,true),"Existing resident accepts explicit or ordinary repeat click but not StartupTask");
Check(GestureGeometry.ShowStartupTopHint(true,true,false)&&!GestureGeometry.ShowStartupTopHint(true,false,false)&&!GestureGeometry.ShowStartupTopHint(true,true,true)&&!GestureGeometry.ShowStartupTopHint(false,true,false),"Startup top hint limited to normal production background launch");
Check(OriginalHostArguments.IsSettingsOnly(new[]{"--settings-only"},false),"Settings-only route is available explicitly");
Check(!OriginalHostArguments.IsSettingsOnly(new[]{"--settings-only"},true),"Background startup may not display settings-only UI");
Check(!OriginalHostArguments.IsSettingsOnly(new[]{"--settings-only","--startup"},false),"Settings-only route rejects mixed arguments");
Check(!OriginalHostArguments.IsOrdinaryActivation(new[]{"--settings-only"},null,null),"Settings-only cannot request resident input admission");
var busySnapshotPath=Path.Combine(Path.GetTempPath(),"TouchToys-readonly-"+Guid.NewGuid().ToString("N"));
try{
    using var writer=new SettingsStore(busySnapshotPath,false,true);
    writer.Value.ControlCenterScale=1.2;writer.Save();
    using var reader=SettingsStore.OpenStartupSnapshot(busySnapshotPath);
    Check(!reader.OwnsExclusiveLegacyWriter&&reader.Value.ControlCenterScale==1.2,"Settings opens a snapshot alongside the real writer");
    reader.Value.ControlCenterScale=0.7;
    bool denied=false;try{reader.Save();}catch(InvalidOperationException){denied=true;}
    Check(denied,"Snapshot cannot write to the settings store");
    using var again=SettingsStore.OpenStartupSnapshot(busySnapshotPath);
    Check(again.Value.ControlCenterScale==1.2,"Blocked snapshot writes leave the live config unchanged");
}finally{if(Directory.Exists(busySnapshotPath))Directory.Delete(busySnapshotPath,true);}
Check(OriginalHostArguments.CanShowStartupAvailability(new[]{"--settings"},null,null,false),"Explicit settings launch may present input-free settings");
Check(OriginalHostArguments.CanShowStartupAvailability(Array.Empty<string>(),"touchtoys://native-settings","touchtoys://native-settings",false),"Verified settings URI is a visible request");
Check(!OriginalHostArguments.CanShowStartupAvailability(new[]{"--startup"},null,null,true),"Windows background startup never presents a fallback window");
Check(!OriginalHostArguments.CanShowStartupAvailability(Array.Empty<string>(),null,null,true),"StartupTask cannot display interactive fallback even with no CLI args");
Check(!OriginalHostArguments.CanShowStartupAvailability(new[]{"--unknown"},null,null,false),"Invalid activation does not gain a fallback");
Check(!OriginalHostArguments.CanShowStartupAvailability(new[]{"--settings"},"touchtoys://other",null,false),"Conflicting settings flags do not gain a fallback");
Check(!OriginalHostArguments.CanShowStartupAvailability(HandoffArgs(),null,null,false),"Detached child is never an ordinary UI launch");
Check(!OriginalHostArguments.CanShowStartupAvailability(Array.Empty<string>(),"touchtoys://other","touchtoys://other",false),"Other protocol actions do not unexpectedly show settings");
foreach(double dpi in new[]{1d,1.25d,1.5d,2d,2.5d,3d}){
    const int left=-1920,top=-120,width=1920,height=1080;
    int barWidth=(int)(144*dpi),barHeight=(int)(5*dpi),barTop=GestureGeometry.BarTop(top,top+height-48,barHeight);
    var t=GestureGeometry.CompatibilityBottomTarget(left,top,width,height,barTop,barWidth,barHeight,dpi);
    var shifted=GestureGeometry.CompatibilityBottomTarget(left,top,width,height,barTop+20,barWidth,barHeight,dpi);
    Check(t.Width==barWidth+(int)Math.Round(24*dpi)&&t.X==left+(width-t.Width)/2&&t.Y<=barTop&&t.Y+t.Height>=barTop+barHeight,"Compatibility bottom stays around the centered taskbar-aware indicator");
    Check(shifted.Y==t.Y+20&&shifted.X==t.X,"Bottom target follows a moved indicator anchor");
}
Check(GestureGeometry.CompatibilityBottomTarget(5,7,21,3,7,144,5,4,128)==(5,7,21,3),"Bottom target clamps inside a tiny monitor");
Check(GestureGeometry.CompatibilityBottomTarget(0,0,1000,500,400,288,10,2,1).Height==66&&
    GestureGeometry.CompatibilityBottomTarget(0,0,1000,500,400,288,10,2,20).Height==104,"Saved bottom height adjusts the touch halo");
Check(GestureGeometry.BottomIndicatorOwnsUp(true,true,true)&&GestureGeometry.BottomIndicatorOwnsUp(false,true,false)&&
    !GestureGeometry.BottomIndicatorOwnsUp(true,true,false)&&!GestureGeometry.BottomIndicatorOwnsUp(true,false,true),
    "Indicator Up and surrounding bottom edge Up have independent bindings");
var savedBottom=JsonSerializer.Deserialize<Settings>("{\"CompatibilityTopHeight\":1,\"CompatibilityBottomHeight\":12}")!;
savedBottom.Normalize();
Check(savedBottom.CompatibilityTopHeight==1&&savedBottom.CompatibilityBottomHeight==12,"Explicit saved height is not replaced by a new default");
Check(GestureGeometry.EdgeHintInward(4,14,0)==(0,0)&&GestureGeometry.EdgeHintInward(4,14,1)==(0,14),"Top hint enters down");
Check(GestureGeometry.EdgeHintInward(2,14,1)==(0,-14),"Bottom hint enters up");
Check(GestureGeometry.EdgeHintInward(0,14,1)==(0,0)&&GestureGeometry.EdgeHintInward(3,14,1)==(0,0),"Side regions have no inward hints");
Check(GestureGeometry.EdgeHintMask(false,true,false)==(1<<1)&&GestureGeometry.EdgeHintMask(true,false,true)==((1<<4)|(1<<2))&&GestureGeometry.EdgeHintMask(false,false,false)==0,"Only the enabled top/bottom regions are selected");
double pulseCycle=PanelSlideMotion.Duration(false)+PanelSlideMotion.Duration(true)+70;
Check(GestureGeometry.EdgeHintPulse(0)==(0d,1d,false)&&GestureGeometry.EdgeHintPulse(pulseCycle)==(0d,1d,false)&&
    GestureGeometry.EdgeHintPulse(pulseCycle*2)==(1d,0d,true),"Exactly two inward pulses start at the edge");
Check(GestureGeometry.EdgeHintPulse(pulseCycle-1).Opacity==0&&GestureGeometry.EdgeHintPulse(100).Motion>0,
    "The pulse fades before restarting without visible backwards motion");
Check(GestureGeometry.EdgeHintInward(4,14,.5).Y>7,"Hint uses the shared decelerating UIAccess entrance");
{
    var topTap=new TopPanelPull(290,24,2,true);
    Check(topTap.End(false)==new TopPanelPull.Finish(true,false,false,0),"stationary inside tap still opens on release");
    var near=new TopPanelPull(290,24,2,false);
    Check(!near.End(false).Tap,"outside-strip candidate cannot open on a tap");
    Check(near.Move(290,34,qualified:true).Began&&near.End(false).Commit,"previously verified short raw edge swipe retains its qualifying physical distance");
    var pull=new TopPanelPull(290,24,2,true);
    Check(!pull.Move(290,30).Tracking&&pull.Move(291,36).Began,"top preview waits for a genuine downward pull");
    Check(pull.Move(293,52).Distance==14&&pull.End(false).Commit,"short physical fast swipe can complete");
    Check(pull.Move(291,30).Distance==3&&!pull.End(false).Commit,"reversing reduces progress and cancels on release");
    Check(pull.Move(290,84).Tracking&&!pull.End(true).Commit,"capture loss or input cancellation never opens a panel");
    var horizontal=new TopPanelPull(290,24,2,true);
    Check(!horizontal.Move(330,29).Tracking&&!horizontal.End(false).Tap,"horizontal edge contact is not a top panel tap");
    Check(TopPanelPull.Progress(60,2,800)==.15&&TopPanelPull.Progress(20,2,800)==.05,"panel tracks physical travel without accelerated opening");
    Check(TopPanelPull.SettleEase(.1)<.05&&TopPanelPull.SettleEase(1)==1&&TopPanelPull.SettleDuration(false,1)>320,"release has a gentler deterministic settle");
}
Console.WriteLine($"PASS: {count} checks (geometry, DPI, reveal, defaults, persistence, corrupt settings, profiles, pinning, opt-in edges, V0.8.3 migration, unified control-centre host, translations).");

