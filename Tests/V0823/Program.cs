using TouchAssistant.Core;
var buttonFrame=new VisualFrameGate<GamepadRasterKey>();
var button=new GamepadRasterKey(72,72,72,72,1,false,true,false,false,false,-1,0,0,16,
    "Circle","#141414","#FFFFFF","#FFFFFF","A","","",null,null,null,null,.9);
void CheckFrame(bool condition,string reason){if(!condition)throw new Exception(reason);}
CheckFrame(buttonFrame.Plan(button,10,20,255)==VisualFramePlan.Paint,"new frame paints");
buttonFrame.Presented(button,10,20,255);
CheckFrame(buttonFrame.Plan(button,10,20,255)==VisualFramePlan.Skip,"identical selected button frame skipped");
CheckFrame(buttonFrame.Plan(button,11,20,255)==VisualFramePlan.Move,"position-only update moves");
buttonFrame.Presented(button,11,20,255);
CheckFrame(buttonFrame.Plan(button,11,20,255)==VisualFramePlan.Skip,"successful move updates stamp");
CheckFrame(buttonFrame.Plan(button,11,20,254)==VisualFramePlan.Paint,"opacity change paints");
CheckFrame(buttonFrame.Plan(button with {Pressed=false},11,20,255)==VisualFramePlan.Paint,"release paints");
CheckFrame(buttonFrame.Plan(button with {Background="#222222"},11,20,255)==VisualFramePlan.Paint,"style change paints");
CheckFrame(buttonFrame.Plan(button with {Label="B"},11,20,255)==VisualFramePlan.Paint,"text change paints");
CheckFrame(buttonFrame.Plan(button with {Scale=1.25,Pixels=90,PixelHeight=90},11,20,255)==VisualFramePlan.Paint,"DPI change paints");
CheckFrame(buttonFrame.Plan(button with {Editing=true},11,20,255)==VisualFramePlan.Paint,"editing change paints");
CheckFrame(buttonFrame.Plan(button,11,20,255,true)==VisualFramePlan.Paint,"explicit preview always paints");
var direction=button with {DPad=true,Direction=2};
buttonFrame.Presented(direction,11,20,255);
CheckFrame(buttonFrame.Plan(direction with {Direction=4},11,20,255)==VisualFramePlan.Paint,"direction transition paints");
var joystick=button with {Joystick=true,Dx=1,Dy=2};
buttonFrame.Presented(joystick,11,20,255);
CheckFrame(buttonFrame.Plan(joystick with {Dy=2.0001},11,20,255)==VisualFramePlan.Paint,"subpixel joystick changes retained");
buttonFrame.Invalidate();
CheckFrame(buttonFrame.Plan(joystick,11,20,255)==VisualFramePlan.Paint,"failed presentation or external invalidation repaints");
var mouseFrame=new VisualFrameGate<MouseStickRasterKey>();
var mouse=new MouseStickRasterKey(80,24,1,.4,.3);
mouseFrame.Presented(mouse,10,10,240);
CheckFrame(mouseFrame.Plan(mouse,10,10,240)==VisualFramePlan.Skip&&mouseFrame.Plan(mouse with {Dx=.5},10,10,240)==VisualFramePlan.Paint,"mouse stick exact visual update");
var padRaster=new PadRasterKey(360,260,360,260,1,"Top",36,64,null,null,null);
CheckFrame(padRaster==padRaster with {}&&padRaster!=padRaster with {Placement="Left"}&&padRaster!=padRaster with {MiddleWidth=37}
    &&padRaster!=padRaster with {Scale=1.25}&&padRaster!=padRaster with {Left=true},"pad raster compares geometry, layout and actual pressed state");
var ballFrame=new VisualFrameGate<BallRasterKey>();var ballRaster=new BallRasterKey(336,1,.5,2,false,255,1,1,false,false);
ballFrame.Presented(ballRaster,10,20,255);
CheckFrame(ballFrame.Plan(ballRaster,10,20,255)==VisualFramePlan.Skip&&ballFrame.Plan(ballRaster,11,20,255)==VisualFramePlan.Move
    &&ballFrame.Plan(ballRaster with {Selected=3},10,20,255)==VisualFramePlan.Paint&&ballFrame.Plan(ballRaster with {ExternalWheel=true},10,20,255)==VisualFramePlan.Paint,"ball duplicate, position, selection and external menu");
buttonFrame.Presented(button,10,20,255);
// Warm generated equality/JIT before measuring only the hot decision path.
for(int i=0;i<2000;i++)_ = buttonFrame.Plan(button,10,20,255);
var frameStart=System.Diagnostics.Stopwatch.GetTimestamp();
long frameAlloc=GC.GetAllocatedBytesForCurrentThread();int skipped=0;
for(int i=0;i<100000;i++)if(buttonFrame.Plan(button,10,20,255)==VisualFramePlan.Skip)skipped++;
long allocated=GC.GetAllocatedBytesForCurrentThread()-frameAlloc;
double frameMs=System.Diagnostics.Stopwatch.GetElapsedTime(frameStart).TotalMilliseconds;
CheckFrame(skipped==100000&&allocated==0,"steady identical visual requests skip with zero managed allocations");
Console.WriteLine($"PASS: exact visual frame gate, success-only move/paint tracking, invalidation, preview, style, release and DPI. Requests=100000 skipped={skipped} allocatedBytes={allocated} elapsedMs={frameMs:F3}.");


var dialFrame=new VisualFrameGate<DialRasterKey>();
var dialRaster=new DialRasterKey(188,1,94,1,1,78,78,"#222222","#444444",false,false,0,0,0,"Volume",1,12);
CheckFrame(dialFrame.Plan(dialRaster,10,20,255)==VisualFramePlan.Paint,"dial first draw");
dialFrame.Presented(dialRaster,10,20,255);
CheckFrame(dialFrame.Plan(dialRaster,10,20,255)==VisualFramePlan.Skip,"dial same frame");
CheckFrame(dialFrame.Plan(dialRaster,20,30,255)==VisualFramePlan.Move,"dial motion does not reraster");
foreach(var changed in new[]{
    dialRaster with{Side=200},dialRaster with{Scale=1.25},dialRaster with{Extent=95},dialRaster with{OuterScale=1.5},
    dialRaster with{Transform=1.035},dialRaster with{OuterRadius=70},dialRaster with{InnerRadius=70},
    dialRaster with{OuterColor="#FFFFFF"},dialRaster with{InnerColor="#000000"},
    dialRaster with{Outline=true,Accent=1},dialRaster with{Pointer=true,Angle=90},dialRaster with{MenuTools=5,Angle=90,Accent=1},
    dialRaster with{Label="Scroll"},dialRaster with{Label=null,FontSize=0,TextReveal=0},
    dialRaster with{TextReveal=.5},dialRaster with{FontSize=14}}){
    CheckFrame(dialFrame.Plan(changed,10,20,255)==VisualFramePlan.Paint,"dial changed raster must paint");
}
CheckFrame(dialFrame.Plan(dialRaster,10,20,128)==VisualFramePlan.Paint,"dial alpha must present");
dialFrame.Invalidate();
CheckFrame(dialFrame.Plan(dialRaster,10,20,255)==VisualFramePlan.Paint,"dial external invalidation or failed presentation");
dialFrame.Presented(dialRaster,10,20,255);
int dialMoves=0,dialSkips=0,dialPaints=0;
long dialStart=System.Diagnostics.Stopwatch.GetTimestamp(),dialBytes=GC.GetAllocatedBytesForCurrentThread();
for(int i=0;i<20000;i++){
    var plan=dialFrame.Plan(dialRaster,10+(i%500),20,255);
    if(plan==VisualFramePlan.Move)dialMoves++;
    else if(plan==VisualFramePlan.Skip)dialSkips++;
    else dialPaints++;
    dialFrame.Presented(dialRaster,10+(i%500),20,255);
}
long dialAllocated=GC.GetAllocatedBytesForCurrentThread()-dialBytes;
double dialMs=System.Diagnostics.Stopwatch.GetElapsedTime(dialStart).TotalMilliseconds;
CheckFrame(dialMoves==19999&&dialSkips==1&&dialPaints==0&&dialAllocated==0,"dial stable raster drag zero allocations and paints");
Console.WriteLine($"PASS: dial exact raster changes + 20000 stable drag requests moves={dialMoves}, skips={dialSkips}, paints={dialPaints}, allocatedBytes={dialAllocated}, elapsedMs={dialMs:F3}.");

var shadowRaster=new ShadowRasterKey(360,260,1,16);
var shadowFrame=new VisualFrameGate<ShadowRasterKey>();
shadowFrame.Presented(shadowRaster,20,30,255);
CheckFrame(shadowFrame.Plan(shadowRaster,20,30,255)==VisualFramePlan.Skip&&shadowFrame.Plan(shadowRaster,21,30,255)==VisualFramePlan.Move&&
    shadowFrame.Plan(shadowRaster,21,30,200)==VisualFramePlan.Paint&&shadowFrame.Plan(shadowRaster with{Radius=8},20,30,255)==VisualFramePlan.Paint&&
    shadowFrame.Plan(shadowRaster with{Scale=1.25},20,30,255)==VisualFramePlan.Paint,"shadow duplicate, move, alpha, radius and DPI");
var arrival=new CaptureFrameSignal();
arrival.Notify();arrival.Notify();
CheckFrame(await arrival.WaitAsync(),"frame notification before waiter retained");
var pendingFrame=arrival.WaitAsync();
CheckFrame(!pendingFrame.IsCompleted,"duplicate notification coalesced; no steady poll");
await Task.Run(arrival.Notify);
CheckFrame(await pendingFrame.WaitAsync(TimeSpan.FromSeconds(1)),"free-threaded event wakes waiter");
var noFrame=arrival.WaitAsync();
try{await noFrame.WaitAsync(TimeSpan.FromMilliseconds(20));throw new Exception("unexpected frame");}catch(TimeoutException){}
arrival.Close();arrival.Notify();
CheckFrame(!await noFrame&&!await arrival.WaitAsync(),"close wakes pending wait and refuses late frames");
var canceledArrival=new CaptureFrameSignal();using(var cts=new CancellationTokenSource()){
    var blockedFrame=canceledArrival.WaitAsync();cts.Cancel();
    try{await blockedFrame.WaitAsync(cts.Token);throw new Exception("cancellation failed");}catch(OperationCanceledException){}
    canceledArrival.Close();CheckFrame(!await blockedFrame,"canceled wait closes without false frame");
}
Console.WriteLine("PASS: shadow frame policy and capture event early signal, coalescing, cross-thread wake, timeout, cancellation and terminal close.");

var launcherWriteFixture=new OrderedWriteGate();
var firstEntry=new object();var secondEntry=new object();
var originalOrder=new[]{firstEntry,secondEntry};
var identicalOrder=new[]{firstEntry,secondEntry};
CheckFrame(!launcherWriteFixture.NeedsWrite(identicalOrder,originalOrder,static item=>item),"unchanged launcher list skips save");
CheckFrame(launcherWriteFixture.NeedsWrite(new[]{secondEntry,firstEntry},originalOrder,static item=>item),"reorder writes");
CheckFrame(launcherWriteFixture.NeedsWrite(new[]{firstEntry},originalOrder,static item=>item),"delete writes");
CheckFrame(launcherWriteFixture.NeedsWrite(new[]{firstEntry,secondEntry,new object()},originalOrder,static item=>item),"add writes");
CheckFrame(launcherWriteFixture.NeedsWrite(identicalOrder,originalOrder,static item=>item,true),"hint change forces save");
launcherWriteFixture.Begin();CheckFrame(launcherWriteFixture.NeedsWrite(identicalOrder,originalOrder,static item=>item),"failed save remains pending after in-memory assignment");
launcherWriteFixture.Committed();CheckFrame(!launcherWriteFixture.NeedsWrite(identicalOrder,originalOrder,static item=>item),"successful persistence clears pending");
Func<object,object> writeEntry=static item=>item;
for(int i=0;i<2000;i++)_=launcherWriteFixture.NeedsWrite(identicalOrder,originalOrder,writeEntry);
long writeAlloc=GC.GetAllocatedBytesForCurrentThread();int writeCount=0;
for(int i=0;i<100000;i++)if(launcherWriteFixture.NeedsWrite(identicalOrder,originalOrder,writeEntry))writeCount++;
long writeBytes=GC.GetAllocatedBytesForCurrentThread()-writeAlloc;
CheckFrame(writeCount==0&&writeBytes==0,"100000 unchanged requests require zero writes and zero allocation");
Console.WriteLine($"PASS: launcher add/delete/reorder/force/failure, unchanged requests=100000 writes={writeCount} allocatedBytes={writeBytes}.");

var flights=new OwnerSingleFlight<int,object,object>();
var stampA=new object();var stampB=new object();
var decodeA=new TaskCompletionSource<object?>();
var decodeB=new TaskCompletionSource<object?>();
int starts=0,publishes=0;
Task<object?> StartA(){starts++;return decodeA.Task;}
Task<object?> StartB(){starts++;return decodeB.Task;}
object? Publish(object? item){publishes++;return item;}
var sharedDecode=flights.Join(1,stampA,StartA,Publish);
var waiters=Enumerable.Range(0,100).Select(_=>flights.Join(1,stampA,StartA,Publish)).ToArray();
CheckFrame(starts==1&&waiters.All(task=>ReferenceEquals(task,sharedDecode)),"100 concurrent requests share actual decode");
flights.Remove(1);
var replacementDecode=flights.Join(1,stampB,StartB,Publish);
decodeA.SetResult(new object());
CheckFrame(await sharedDecode==null&&publishes==0&&starts==2,"invalidated decode retires without publishing");
var currentImage=new object();decodeB.SetResult(currentImage);
CheckFrame(ReferenceEquals(await replacementDecode,currentImage)&&publishes==1,"new decode remains current");
var retiredDecode=new TaskCompletionSource<object?>();
var retired=flights.Join(2,stampA,()=>retiredDecode.Task,Publish);flights.Clear();
CheckFrame(!retired.IsCompleted,"clear does not falsely retire actual decode");
retiredDecode.SetResult(new object());CheckFrame(await retired==null&&publishes==1,"idle/exit clear cannot resurrect image");
try{await flights.Join(3,stampA,()=>Task.FromException<object?>(new InvalidOperationException("decode fault")),Publish);throw new Exception("fault swallowed");}catch(InvalidOperationException){}
CheckFrame(ReferenceEquals(await flights.Join(3,stampA,()=>Task.FromResult<object?>(currentImage),Publish),currentImage),"fault permits fresh retry");
Console.WriteLine("PASS: 100 concurrent requests share one decode, replacement and idle invalidation, actual retirement, fault retry.");

void CheckDeadline(bool condition,string reason){if(!condition)throw new Exception(reason);}
var deadlineHold=new GamepadTriggerState();
CheckDeadline(deadlineHold.NextDeadline("LongPress",600)==null&&!deadlineHold.Feed(true,"LongPress",100),"neutral and initial held state");
CheckDeadline(deadlineHold.NextDeadline("LongPress",600)==700&&deadlineHold.NextDeadline("Press",600)==null,"only long press has exact deadline");
CheckDeadline(!deadlineHold.Feed(true,"LongPress",699)&&deadlineHold.Feed(true,"LongPress",700)&&deadlineHold.NextDeadline("LongPress",600)==null,"held deadline consumed exactly once");
deadlineHold.Feed(false,"LongPress",800);deadlineHold.Feed(true,"LongPress",1000);
CheckDeadline(deadlineHold.NextDeadline("LongPress",600)==1600,"new hold gets new deadline");
deadlineHold.Feed(false,"LongPress",1100);CheckDeadline(deadlineHold.NextDeadline("LongPress",600)==null,"release cancels deadline");
var deadlineNav=new GamepadNavigationState();
CheckDeadline(deadlineNav.NextDeadline()==null&&deadlineNav.Move(2,10)&&deadlineNav.NextDeadline()==360,"navigation initial delay");
CheckDeadline(deadlineNav.RepeatTriggers(0x10000,20)==0x10000&&deadlineNav.NextDeadline()==360,"earliest direction/trigger deadline");
CheckDeadline(deadlineNav.Move(2,360)&&deadlineNav.NextDeadline()==370,"trigger deadline remains independent");
CheckDeadline(deadlineNav.RepeatTriggers(0x10000,370)==0x10000&&deadlineNav.NextDeadline()==470,"repeat deadline advances");
deadlineNav.Move(-1,400);deadlineNav.RepeatTriggers(0,400);CheckDeadline(deadlineNav.NextDeadline()==null,"navigation neutral has no deadline");
Console.WriteLine("PASS: exact event-driven Xbox long-press and navigation deadlines.");

var readerRetry=new TabletReaderRetryGate();
void CheckRetry(bool condition,string message){if(!condition)throw new Exception(message);}
CheckRetry(readerRetry.TryBegin(false,false),"initial reader starts");
readerRetry.Fail("missing");
for(int i=0;i<20;i++)CheckRetry(!readerRetry.TryBegin(false,i%2==0),"failure survives automatic posture changes");
CheckRetry(readerRetry.Failure=="missing","failure reason retained");
CheckRetry(readerRetry.TryBegin(true,false)&&readerRetry.Failure==null,"manual reconnect clears failure");
CheckRetry(!readerRetry.TryBegin(false,true)&&readerRetry.TryBegin(false,false),"healthy posture pause/resume");
readerRetry.Fail("denied");
CheckRetry(!readerRetry.TryBegin(true,true)&&readerRetry.Failure==null&&readerRetry.TryBegin(false,false),"manual request while paused arms next active posture");
Console.WriteLine("PASS: manual-only reader retry, sticky failure, posture, and explicit reconnect.");
var idleFlush=new TabletButtonGestures();idleFlush.Update(0,0);
void CheckTabletTimer(bool condition,string message){if(!condition)throw new Exception(message);}
CheckTabletTimer(!idleFlush.HasPendingFlush&&!TabletButtonGestures.NeedsTimer(true,false,false,false,false),"idle connected chassis reader has no timer");
idleFlush.Update(1,10);CheckTabletTimer(!idleFlush.HasPendingFlush,"held key does not require click timer");
idleFlush.Update(0,30);CheckTabletTimer(idleFlush.HasPendingFlush&&TabletButtonGestures.NeedsTimer(true,false,true,false,false),"released click starts timer");
CheckTabletTimer(idleFlush.Flush(379).Count==0&&idleFlush.HasPendingFlush,"pending click survives early timer");
CheckTabletTimer(idleFlush.Flush(380).SequenceEqual(new[]{0})&&!idleFlush.HasPendingFlush,"click timer retires after dispatch");
idleFlush.Update(1,400);idleFlush.Update(0,420);idleFlush.Update(1,450);CheckTabletTimer(!idleFlush.HasPendingFlush,"second held click waits for report");
idleFlush.Update(0,470);CheckTabletTimer(idleFlush.HasPendingFlush,"second release rearms timer");
idleFlush.Reset();CheckTabletTimer(!idleFlush.HasPendingFlush,"reader reset cancels timer");
CheckTabletTimer(TabletButtonGestures.NeedsTimer(true,false,false,false,true)&&TabletButtonGestures.NeedsTimer(false,true,false,true,false),"preserve audio sampling and suppression lease even while paused");
CheckTabletTimer(!TabletButtonGestures.NeedsTimer(false,false,true,false,true)&&!TabletButtonGestures.NeedsTimer(true,true,true,false,true),"no disconnected or paused timer without a lease");
Console.WriteLine("PASS: demand-driven chassis timer idle, click, held, reset, lease and audio policy.");
var faults=new List<Exception>();var events=new List<string>();using var entered=new ManualResetEventSlim();using var release=new ManualResetEventSlim();var queue=new InputDispatch(faults.Add);
queue.Post(()=>{entered.Set();release.Wait();events.Add("down");});if(!entered.Wait(2000))throw new Exception("worker did not start");int repeats=0;var watch=System.Diagnostics.Stopwatch.StartNew();for(int i=0;i<10000;i++)if(queue.Post(()=>events.Add("repeat"),true))repeats++;queue.Post(()=>events.Add("up"));if(watch.ElapsedMilliseconds>1000||repeats!=1)throw new Exception("producer blocked or repeat backlog");release.Set();await queue.Drain().WaitAsync(TimeSpan.FromSeconds(3));if(string.Join(",",events)!="down,repeat,up")throw new Exception("release order");queue.Post(()=>throw new Exception("test"));queue.Post(()=>events.Add("recovered"));await queue.Drain();if(faults.Count!=1||events.Last()!="recovered")throw new Exception("queue fault recovery");
if(await queue.Complete(()=>events.Add("terminal")))throw new Exception("earlier fault lost at terminal");
if(queue.Post(()=>throw new Exception("late"))||events.Last()!="terminal")throw new Exception("terminal admission not closed");
await queue.Drain().WaitAsync(TimeSpan.FromSeconds(1));
if(await queue.Complete(()=>events.Add("duplicate"))||events.Last()!="terminal")throw new Exception("duplicate terminal");
var ordered=new List<int>();var cleanQueue=new InputDispatch(_=>throw new Exception("unexpected failure"));
using(var blocked=new ManualResetEventSlim())using(var started=new ManualResetEventSlim()){
    cleanQueue.Post(()=>{started.Set();blocked.Wait();ordered.Add(1);});
    if(!started.Wait(2000))throw new Exception("terminal fixture did not start");
    cleanQueue.Post(()=>ordered.Add(2));
    var complete=cleanQueue.Complete(()=>ordered.Add(3));
    try{
        if(complete.IsCompleted||cleanQueue.Post(()=>ordered.Add(4))||cleanQueue.Post(()=>ordered.Add(5),true))throw new Exception("late work accepted or premature completion");
        if(!ReferenceEquals(complete,cleanQueue.Complete(()=>ordered.Add(6))))throw new Exception("terminal task not shared");
    }finally{blocked.Set();}
    if(!await complete.WaitAsync(TimeSpan.FromSeconds(3))||!ordered.SequenceEqual(new[]{1,2,3}))throw new Exception("terminal FIFO failure");
}
var faultQueue=new InputDispatch(_=>throw new Exception("logging fault"));
faultQueue.Post(()=>throw new Exception("delivery fault"));
bool finalRan=false;if(await faultQueue.Complete(()=>finalRan=true)||!finalRan)throw new Exception("reporter fault abandoned cleanup");
var terminalFault=new InputDispatch(_=>{});
if(await terminalFault.Complete(()=>throw new Exception("cleanup fault")))throw new Exception("terminal fault accepted");
var raced=new InputDispatch(_=>{});int accepted=0,delivered=0,afterFinal=0,finalCount=0;
var producers=Enumerable.Range(0,4).Select(_=>Task.Run(()=>{for(int i=0;i<2000;i++)if(raced.Post(()=>{if(finalCount!=0)afterFinal++;delivered++;}))Interlocked.Increment(ref accepted);})).ToArray();
var stop=Task.Run(async()=>await raced.Complete(()=>finalCount++));
await Task.WhenAll(producers);if(!await stop.WaitAsync(TimeSpan.FromSeconds(3))||accepted!=delivered||afterFinal!=0||finalCount!=1)throw new Exception("racing admission crossed terminal boundary");
Console.WriteLine("PASS: terminal FIFO, late post refusal, repeated completion, fault stickiness, reporter fault, final cleanup fault, concurrent producers.");
var lifetime=new AsyncWorkLifetime();
var lease=lifetime.Enter()??throw new Exception("initial admission refused");
var second=lifetime.Enter()??throw new Exception("second admission refused");
var retirement=lifetime.Close();
if(retirement.IsCompleted||lifetime.Enter()!=null||!ReferenceEquals(retirement,lifetime.Close()))throw new Exception("lifetime close boundary");
try{await retirement.WaitAsync(TimeSpan.FromMilliseconds(20));throw new Exception("false completion");}catch(TimeoutException){}
lease.Dispose();lease.Dispose();if(retirement.IsCompleted)throw new Exception("duplicate release underflow");
second.Dispose();await retirement.WaitAsync(TimeSpan.FromSeconds(2));
if(lifetime.Enter()!=null||!lifetime.Closed)throw new Exception("reopened terminal lifetime");
var emptyLifetime=new AsyncWorkLifetime();if(!emptyLifetime.Close().IsCompletedSuccessfully)throw new Exception("empty lifetime did not finish");
Console.WriteLine("PASS: asynchronous work close, timeout preserves evidence, idempotent lease, actual final completion.");
var actionDispatch=new ActionDispatchLifetime();
var posted=new List<Action>();int actionCalls=0;
if(!actionDispatch.TryDispatch(a=>{posted.Add(a);return true;},()=>{actionCalls++;return Task.CompletedTask;}))throw new Exception("action post refused");
var actionRetirement=actionDispatch.Close();
if(actionRetirement.IsCompleted||actionDispatch.TryDispatch(null,()=>Task.CompletedTask))throw new Exception("queued action falsely retired or late admission");
posted[0]();await actionRetirement.WaitAsync(TimeSpan.FromSeconds(1));
if(actionCalls!=0||actionDispatch.Faulted)throw new Exception("retired queued action executed");
var runningAction=new ActionDispatchLifetime();
var heldAction=new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
if(!runningAction.TryDispatch(null,async()=>{actionCalls++;await heldAction.Task;actionCalls++;}))throw new Exception("inline action refused");
var activeAction=runningAction.Close();
try{await activeAction.WaitAsync(TimeSpan.FromMilliseconds(10));throw new Exception("async action falsely retired");}catch(TimeoutException){}
heldAction.SetResult();await activeAction.WaitAsync(TimeSpan.FromSeconds(1));
if(actionCalls!=2||runningAction.Faulted)throw new Exception("actual async action completion missing");
var failedPost=new ActionDispatchLifetime();
if(failedPost.TryDispatch(_=>false,()=>Task.CompletedTask)||!failedPost.Faulted||!failedPost.Close().IsCompletedSuccessfully)throw new Exception("rejected action post lost evidence");
var failedCallback=new ActionDispatchLifetime();
if(!failedCallback.TryDispatch(null,()=>throw new InvalidOperationException("action failure"),_=>throw new Exception("reporter failure"))||!failedCallback.Faulted||!failedCallback.Close().IsCompletedSuccessfully)throw new Exception("action or reporter failure abandoned lease");
Console.WriteLine("PASS: host action queue close, pending callback acknowledgement, actual async continuation drain, rejected dispatch and reporter failure.");

var modal=new UiExitLifetime();
var cancelOrder=new List<int>();
var parentModal=modal.Enter(()=>cancelOrder.Add(1))!;
var childModal=modal.Enter(()=>cancelOrder.Add(2))!;
var uncancellable=modal.Enter()!;
var modalDrain=modal.Close();
if(!cancelOrder.SequenceEqual(new[]{2,1})||modal.Enter()!=null||modalDrain.IsCompleted||!ReferenceEquals(modalDrain,modal.Close()))throw new Exception("modal close admission/order");
childModal.Dispose();parentModal.Dispose();
if(modalDrain.IsCompleted)throw new Exception("uncancellable operation falsely retired");
uncancellable.Dispose();await modalDrain.WaitAsync(TimeSpan.FromSeconds(2));
if(modal.Faulted||cancelOrder.Count!=2)throw new Exception("modal cancellation repeated");
var badModal=new UiExitLifetime();var badLease=badModal.Enter(()=>throw new InvalidOperationException("cancel failed"))!;
var badDrain=badModal.Close();badLease.Dispose();await badDrain;
if(!badModal.Faulted)throw new Exception("failed cancellation lost");
var failedWork=new UiExitLifetime();failedWork.RecordFailure();if(!failedWork.Close().IsCompletedSuccessfully||!failedWork.Faulted)throw new Exception("completed work failure lost");
var reentrantModal=new UiExitLifetime();IDisposable? reentrantLease=null;
reentrantLease=reentrantModal.Enter(()=>reentrantLease!.Dispose());
if(!reentrantModal.Close().IsCompletedSuccessfully)throw new Exception("reentrant modal retirement did not finish");
Console.WriteLine("PASS: modal admission, nested cancellation order, actual retirement, uncancellable operation and sticky cancellation failure.");
// A previously closed scanner still owns its cleanup lease while a new window exists.
var scannerWork=new UiExitLifetime();
var previousScanner=scannerWork.Enter()!;
var currentScanner=scannerWork.Enter()!;
var readerStopped=new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
var previousCleanup=Task.Run(async()=>{await readerStopped.Task;previousScanner.Dispose();});
var scannerDrain=scannerWork.Close();
currentScanner.Dispose();
if(scannerDrain.IsCompleted||scannerWork.Enter()!=null)throw new Exception("prior scanner cleanup was ignored");
try{await scannerDrain.WaitAsync(TimeSpan.FromMilliseconds(10));throw new Exception("pending reader falsely confirmed");}catch(TimeoutException){}
readerStopped.SetResult();await previousCleanup;await scannerDrain;
if(scannerWork.Faulted)throw new Exception("successful scanner retirement failed");
var consentWork=new UiExitLifetime();using var pendingConsent=consentWork.Enter()!;
var consentDrain=consentWork.Close();
if(consentWork.Enter()!=null||consentDrain.IsCompleted)throw new Exception("late OS consent continuation admitted");
consentWork.RecordFailure();pendingConsent.Dispose();await consentDrain;
if(!consentWork.Faulted)throw new Exception("failed cleanup lost after OS consent");
Console.WriteLine("PASS: prior-window async cleanup, bounded wait, late consent admission refusal and sticky retirement failure.");
var evidence=new HostExitEvidence("Input","Capture","External");
evidence.Record("Input",true);evidence.Record("Capture",true);
if(evidence.Confirmed||!evidence.Describe().Contains("External=Missing"))throw new Exception("missing evidence accepted");
evidence.Record("External",false);evidence.Record("External",true);
if(evidence.Confirmed||!evidence.Describe().Contains("External=Unconfirmed"))throw new Exception("failure overwritten");
var completeEvidence=new HostExitEvidence("Input","Capture");completeEvidence.Record("Input",true);completeEvidence.Record("Capture",true);
if(!completeEvidence.Confirmed)throw new Exception("complete evidence rejected");
try{completeEvidence.Record("Unknown",true);throw new Exception("unknown evidence accepted");}catch(ArgumentException){}
Console.WriteLine("PASS: exit evidence missing, sticky failure, complete success, unknown rejection.");
var flag=OriginalHostArguments.Flag;
foreach(var (suffix,kind) in new[]{("settings",NativeUiAcceptanceKind.Settings),("center",NativeUiAcceptanceKind.Center),("stage",NativeUiAcceptanceKind.Stage)}){
    var acceptanceArgs=new[]{"--native-ui-"+suffix+"-test"};
    foreach(bool hybrid in new[]{false,true})
        if(OriginalHostArguments.NativeUiAcceptance(acceptanceArgs,hybrid,out bool shared)!=kind||shared)
            throw new Exception("retained panel acceptance rejected");
}
foreach(var (suffix,kind) in new[]{("ball",NativeUiAcceptanceKind.Ball),("dial",NativeUiAcceptanceKind.Dial),("pad",NativeUiAcceptanceKind.Touchpad),("ark",NativeUiAcceptanceKind.Ark),("gamepad",NativeUiAcceptanceKind.Gamepad)}){
    foreach(bool sharedRequest in new[]{false,true}){
        var acceptanceArgs=new[]{"--native-ui-"+suffix+(sharedRequest?"-shared-test":"-test")};
        if(OriginalHostArguments.NativeUiAcceptance(acceptanceArgs,false,out bool deniedShared)!=NativeUiAcceptanceKind.Rejected||deniedShared||
           OriginalHostArguments.NativeUiAcceptance(acceptanceArgs,true,out bool shared)!=kind||shared!=sharedRequest)
            throw new Exception("deprecated role escaped hybrid-only admission");
    }
}
foreach(var bad in new[]{new[]{"--native-ui-unknown-test"},new[]{"--NATIVE-UI-BALL-TEST"},new[]{"--native-ui-stage-shared-test"},new[]{"--native-ui-center-test","--settings"}})
    foreach(bool hybrid in new[]{false,true})
        if(OriginalHostArguments.NativeUiAcceptance(bad,hybrid,out bool shared)!=NativeUiAcceptanceKind.Rejected||shared)
            throw new Exception("reserved invalid activation must not fall through");
if(OriginalHostArguments.NativeUiAcceptance(Array.Empty<string>(),false,out _)!=NativeUiAcceptanceKind.None||
   OriginalHostArguments.NativeUiAcceptance(Array.Empty<string>(),true,out _)!=NativeUiAcceptanceKind.Rejected)
    throw new Exception("ordinary/hybrid activation fallback mismatch");
if(!OriginalHostArguments.IsOrdinaryActivation(Array.Empty<string>(),null,null)||!OriginalHostArguments.IsOrdinaryActivation(Array.Empty<string>(),null,"")||
    !OriginalHostArguments.IsOrdinaryActivation(new[]{"--settings"},null,"--settings")||
    !OriginalHostArguments.IsOrdinaryActivation(new[]{"--uri","touchtoys://builtin/Wheel"},"touchtoys://builtin/Wheel","")||
    OriginalHostArguments.IsOrdinaryActivation(new[]{"--manual"},null,"")||
    OriginalHostArguments.IsOrdinaryActivation(new[]{"--settings","--manual"},null,"")||
    OriginalHostArguments.IsOrdinaryActivation(new[]{"--uri","https://example.com"},"https://example.com","")||
    OriginalHostArguments.IsOrdinaryActivation(new[]{flag,"1","2","3","4","5"},null,"")||
    OriginalHostArguments.IsOrdinaryActivation(Array.Empty<string>(),null,"--smoke-test"))throw new Exception("ordinary activation scope mismatch");
if(!OriginalHostArguments.TryParse(new[]{flag,"11","22","33","44","55"},out var handles)||!handles.SequenceEqual(new nint[]{11,22,33,44,55}))throw new Exception("valid lifecycle syntax rejected");
var detachedFlag=OriginalHostArguments.DetachedFlag;
if(!OriginalHostArguments.TryParseDetached(new[]{detachedFlag,"11","22","33","44"},out var detached,out var settingsRequested)||settingsRequested||!detached.SequenceEqual(new nint[]{11,22,33,44}))throw new Exception("detached lifecycle syntax rejected");
if(!OriginalHostArguments.TryParseDetached(new[]{detachedFlag,"11","22","33","44","--settings"},out detached,out settingsRequested)||!settingsRequested)throw new Exception("detached settings activation rejected");
if(!OriginalHostArguments.TryParseDetached(new[]{detachedFlag,"11","22","33","44","--manual-wake","--settings"},out detached,out settingsRequested,out bool manualWake)||!settingsRequested||!manualWake)throw new Exception("manual detached wake rejected");
if(OriginalHostArguments.TryParseDetached(new[]{detachedFlag,"11","22","33","44","--manual-wake","--manual-wake"},out _,out _,out _))throw new Exception("duplicate manual wake accepted");
if(!TabletModePolicy.Paused(true,0,1)||!TabletModePolicy.ShouldEnterCore(true,true,false)||TabletModePolicy.ShouldEnterCore(true,true,true)||TabletModePolicy.ShouldEnterCore(false,false,false)||TabletModePolicy.ShouldEnterCore(true,false,false))throw new Exception("desktop settings-close policy failed");
if(!TabletModePolicy.Paused(true,193,0,1)||!TabletModePolicy.Paused(true,193,0,3)||TabletModePolicy.Paused(true,193,0,2)||TabletModePolicy.Paused(true,193,0,8)||!TabletModePolicy.Paused(true,193,1,8)||TabletModePolicy.Paused(false,193,0,1))throw new Exception("fixed desktop role classification failed");
Console.WriteLine("PASS: real desktop metrics 193/0/1 pause; workstation pauses; mobile/slate remain posture-sensitive; settings close controls transfer.");
int laptopPosture=TabletModePolicy.PostureKey(0x81,1),slatePosture=TabletModePolicy.PostureKey(0x81,0);
if(laptopPosture==slatePosture||!TabletModePolicy.RetainManualWake(true,laptopPosture,TabletModePolicy.PostureKey(0x83,1))||
   TabletModePolicy.RetainManualWake(true,laptopPosture,slatePosture)||TabletModePolicy.RetainManualWake(false,laptopPosture,laptopPosture))throw new Exception("manual wake posture policy failed");
foreach(var invalid in new[]{new[]{detachedFlag,"0","2","3","4"},new[]{detachedFlag,"1","01","3","4"},new[]{detachedFlag,"1","2","3","4","--manual"},new[]{detachedFlag,"1","2","3","4","5"},new[]{detachedFlag,"1","2","3"},new[]{flag,"1","2","3","4"}}){if(OriginalHostArguments.TryParseDetached(invalid,out _,out _))throw new Exception("invalid detached lifecycle syntax accepted");}
foreach(var invalid in new[]{new[]{flag,"0","2","3","4","5"},new[]{flag,"1","01","3","4","5"},new[]{flag,"-1","2","3","4","5"},new[]{flag," 1","2","3","4","5"},new[]{flag,"18446744073709551615","2","3","4","5"},new[]{flag,"18446744073709551616","2","3","4","5"},new[]{flag,"1","2","3","4","--manual"},new[]{flag,"1","2","3","4"},new[]{flag,"1","2","3","4","4"},new[]{flag,"1","2","3","4","5","6"},new[]{"--manual","1","2","3","4","5"}}){if(OriginalHostArguments.TryParse(invalid,out _))throw new Exception("invalid lifecycle syntax accepted");}
Console.WriteLine("PASS: original supervisor argument syntax, zero, duplicate, signed, overflow, extra and missing argument rejection; syntax is not authorization.");
if(evidence.ConfirmedExcept("Input","Capture"))throw new Exception("failed external proof ignored");
if(!completeEvidence.ConfirmedExcept("Capture"))throw new Exception("confirmed proof rejected");
var pendingEvidence=new HostExitEvidence("Input","Guard","External");pendingEvidence.Record("Input",true);
if(pendingEvidence.ConfirmedExcept("Guard"))throw new Exception("missing external proof ignored");
int external=0,writes=0;
if(!OwnedStateRestore.TryRestore(1,0,external,v=>{writes++;external=v;},()=>external)||external!=1||writes!=1)throw new Exception("owned state not restored");
external=2;
if(!OwnedStateRestore.TryRestore(1,0,external,v=>writes++,()=>external)||writes!=1)throw new Exception("external change overwritten");
external=0;
if(OwnedStateRestore.TryRestore(1,0,external,v=>writes++,()=>external))throw new Exception("failed readback accepted");
object? registry=0;
if(!OwnedStateRestore.TryRestore<object?>(null,0,registry,v=>registry=v,()=>registry)||registry!=null)throw new Exception("absent registry value not restored");
Console.WriteLine("PASS: owned state readback, later external change, failed readback, absent registry value, guard retention evidence.");
int languageValue=2, languageWrites=0;bool languageAllowed=true;
bool RestoreLanguage()=>VerifiedStateRestore.TryRestore<int>(1,()=>languageAllowed,()=>languageValue,v=>{languageWrites++;languageValue=v;return true;});
if(!RestoreLanguage()||languageValue!=1||languageWrites!=1)throw new Exception("language restoration unverified");
if(!RestoreLanguage()||languageWrites!=1)throw new Exception("unchanged language rewritten");
languageAllowed=false;languageValue=2;
if(RestoreLanguage()||languageWrites!=1)throw new Exception("unsafe target written");
languageAllowed=true;
if(VerifiedStateRestore.TryRestore<int>(1,()=>true,()=>null,_=>throw new Exception("unreadable state written")))throw new Exception("unreadable state certified");
if(VerifiedStateRestore.TryRestore<int>(1,()=>true,()=>2,_=>false))throw new Exception("rejected setter certified");
if(VerifiedStateRestore.TryRestore<int>(1,()=>true,()=>2,_=>true))throw new Exception("mismatched readback certified");
if(VerifiedStateRestore.TryRestore<int>(1,()=>languageAllowed,()=>{languageAllowed=false;return 2;},_=>throw new Exception("changed target written")))throw new Exception("changed target certified");
languageAllowed=true;
if(VerifiedStateRestore.TryRestore<int>(1,()=>languageAllowed,()=>2,_=>{languageAllowed=false;return true;}))throw new Exception("lost target after write certified");
// A focus change does not itself prove an outstanding external mutation.
// Exact-target readback may prove no restoration is needed, but must never
// authorize a write to a no-longer-foreground window.
if(!VerifiedStateRestore.TryRestore<int>(1,()=>true,()=>false,()=>1,_=>throw new Exception("background write")))throw new Exception("unchanged background state not confirmed");
if(VerifiedStateRestore.TryRestore<int>(1,()=>true,()=>false,()=>2,_=>throw new Exception("background write")))throw new Exception("changed background state certified");
bool stableTarget=true;
if(VerifiedStateRestore.TryRestore<int>(1,()=>stableTarget,()=>false,()=>{stableTarget=false;return 1;},_=>throw new Exception("lost target written")))throw new Exception("lost read identity certified");
if(VerifiedStateRestore.TryRestore<int>(1,()=>false,()=>true,()=>throw new Exception("invalid target read"),_=>throw new Exception("invalid target written")))throw new Exception("unreadable target certified");
Console.WriteLine("PASS: handoff language readback confirms unchanged background state only; no background writes.");
Console.WriteLine("PASS: language restoration verified, unchanged no-write, unsafe or changed target refusal, unreadable state, rejected setter and mismatched readback.");
int cursor=2,cursorWrites=0;bool cursorSafe=true;
bool CursorInside(int v)=>v<10;
bool MoveCursor()=>CursorPositionRestore.TryRelocate<int>(()=>cursorSafe,()=>cursor,CursorInside,_=>20,v=>{cursorWrites++;cursor=v;return true;});
if(!MoveCursor()||cursor!=20||cursorWrites!=1)throw new Exception("cursor relocation unverified");
if(!MoveCursor()||cursorWrites!=1)throw new Exception("outside cursor overwritten");
cursor=2;cursorSafe=false;
if(MoveCursor()||cursorWrites!=1)throw new Exception("unsafe cursor write");
cursorSafe=true;
if(CursorPositionRestore.TryRelocate<int>(()=>true,()=>2,CursorInside,_=>3,_=>throw new Exception("inside target written")))throw new Exception("inside target accepted");
int cursorReads=0;
if(!CursorPositionRestore.TryRelocate<int>(()=>true,()=>++cursorReads==1?2:30,CursorInside,_=>20,_=>throw new Exception("external cursor overwritten")))throw new Exception("external movement not preserved");
if(CursorPositionRestore.TryRelocate<int>(()=>true,()=>2,CursorInside,_=>20,_=>true))throw new Exception("cursor mismatch certified");
if(CursorPositionRestore.TryRelocate<int>(()=>true,()=>2,CursorInside,_=>20,_=>false))throw new Exception("failed cursor setter certified");
Console.WriteLine("PASS: cursor relocation, outside no write, unsafe refusal, inside target refusal, external movement preserved, rejected setter/readback.");
long style=0x80;int styleWrites=0;
var styleLease=new TemporaryStyleBit(0x20);
long? ReadStyle()=>style;
bool WriteStyle(long v){styleWrites++;style=v;return true;}
if(!styleLease.Apply(ReadStyle,WriteStyle)||!styleLease.Owned||style!=0xa0)throw new Exception("style apply");
style|=0x100;
if(!styleLease.Restore(ReadStyle,WriteStyle)||styleLease.Owned||style!=0x180)throw new Exception("unrelated style bits overwritten");
style|=0x20;int priorStyleWrites=styleWrites;
if(!styleLease.Apply(ReadStyle,WriteStyle)||styleLease.Owned||!styleLease.Restore(ReadStyle,WriteStyle)||styleWrites!=priorStyleWrites)throw new Exception("borrowed transparent bit cleared");
style=0;
if(styleLease.Apply(ReadStyle,_=>false)||styleLease.Owned)throw new Exception("rejected style write accepted");
int styleReads=0;
if(styleLease.Apply(()=>++styleReads==1?0:null,WriteStyle)||!styleLease.Owned)throw new Exception("missing readback lost ownership");
if(styleLease.Restore(ReadStyle,_=>false)||!styleLease.Owned)throw new Exception("failed style restore erased lease");
if(!styleLease.Restore(ReadStyle,WriteStyle)||styleLease.Owned)throw new Exception("retry style restore failed");
Console.WriteLine("PASS: temporary style bit owned-only, borrowed bit, unrelated bits, failed apply/readback and retained restore.");
var shake=new ShakeDetector();shake.Reset(0,0,0);foreach(int x in new[]{1,-1,2,-2})if(shake.Add(x,0,20))throw new Exception("jitter closes");shake.Reset(0,0,0);bool closed=false;foreach(int x in new[]{40,-40,40,-40})closed=shake.Add(x,0,100);if(!closed)throw new Exception("shake ignored");
Console.WriteLine("PASS: slow sender never blocks producer; 10000 repeats coalesce to one; ordered release; error recovery; jitter ignored; deliberate shake closes.");

var timerGate=new OverlayTimerGate();
if(!timerGate.Start(100,20,false)||!timerGate.Running)throw new Exception("timer arm");
timerGate.Stop();
if(timerGate.Enter(200,false,out _))throw new Exception("stopped timer delivered");
timerGate.Start(210,50,false);
if(timerGate.Enter(220,false,out long remaining)||remaining!=40)throw new Exception("stale one-shot delivered");
if(!timerGate.Enter(260,false,out _)||timerGate.Running||timerGate.Enter(261,false,out _))throw new Exception("one-shot not consumed");
timerGate.Start(300,16,true);long timerGeneration=timerGate.Generation;
if(timerGate.Start(305,16,true)||timerGate.Generation!=timerGeneration||timerGate.Enter(310,true,out _))throw new Exception("repeat rearm changed cadence");
if(!timerGate.Enter(316,true,out _)||!timerGate.Enter(332,true,out _))throw new Exception("repeat timer lost ticks");
timerGate.Stop();timerGate.Start(333,16,true);
if(timerGate.Generation==timerGeneration||timerGate.Enter(334,true,out _))throw new Exception("restart generation/deadline not isolated");
timerGate.Close();
if(timerGate.Start(400,16,true)||timerGate.Enter(500,true,out _)||timerGate.Running)throw new Exception("closed timer resurrected");
Console.WriteLine("PASS: overlay timer stopped, stale one-shot, consume once, repeating cadence, restart generation and terminal close.");


using(var untriggered=new System.Threading.ManualResetEvent(false)){
    var work=new AsyncWorkLifetime();int called=0;
    var wait=new RegisteredOneShot(untriggered,work,()=>System.Threading.Interlocked.Increment(ref called));
    if(!wait.Retire(Environment.TickCount64+2000,work.Close())||called!=0)throw new Exception("untriggered wait retirement");
}
using(var triggered=new System.Threading.ManualResetEvent(false))
using(var waitEntered=new System.Threading.ManualResetEvent(false))
using(var waitRelease=new System.Threading.ManualResetEvent(false)){
    var work=new AsyncWorkLifetime();var wait=new RegisteredOneShot(triggered,work,()=>{waitEntered.Set();waitRelease.WaitOne();});
    triggered.Set();if(!waitEntered.WaitOne(2000))throw new Exception("registered callback did not enter");
    var drain=work.Close();
    try{
        if(drain.IsCompleted||wait.Completed||wait.Retire(Environment.TickCount64+10,drain))throw new Exception("active callback falsely retired");
    }finally{waitRelease.Set();}
    if(!drain.Wait(2000)||!wait.Completed)throw new Exception("callback did not complete");
}
using(var signal=new System.Threading.ManualResetEvent(false))
using(var done=new System.Threading.ManualResetEvent(false)){
    var work=new AsyncWorkLifetime();var wait=new RegisteredOneShot(signal,work,()=>done.Set());
    signal.Set();if(!done.WaitOne(2000))throw new Exception("one-shot signal not delivered");
    var drained=work.Close();
    if(!drained.Wait(2000)||!wait.Completed||!wait.Retire(Environment.TickCount64+2000,drained))throw new Exception("completed one-shot retirement");
}
using(var waitSignal=new System.Threading.AutoResetEvent(false)){
    var pendingSignal=RegisteredOneShot.WaitAsync(waitSignal,System.Threading.CancellationToken.None);
    waitSignal.Set();await pendingSignal.WaitAsync(TimeSpan.FromSeconds(2));
    using var cancelSignal=new System.Threading.CancellationTokenSource();
    var cancelledSignal=RegisteredOneShot.WaitAsync(waitSignal,cancelSignal.Token);cancelSignal.Cancel();
    try{await cancelledSignal.WaitAsync(TimeSpan.FromSeconds(2));throw new Exception("registered signal cancellation missing");}catch(OperationCanceledException){}
    var reusedSignal=RegisteredOneShot.WaitAsync(waitSignal,System.Threading.CancellationToken.None);waitSignal.Set();await reusedSignal.WaitAsync(TimeSpan.FromSeconds(2));
    if(RegisteredOneShot.RetirementFault)throw new Exception("confirmed registration reported fault");
}
Console.WriteLine("PASS: registered waits cancel without signal, active callback cannot confirm early, actual callback drain, completed one-shot and signal reuse after cancellation.");

var actionEpoch=new OverlayActionEpoch();
long oldAction=actionEpoch.Current;
if(!actionEpoch.Allows(oldAction))throw new Exception("current overlay action denied");
actionEpoch.Invalidate();
if(actionEpoch.Allows(oldAction)||!actionEpoch.Allows(actionEpoch.Current))throw new Exception("overlay cancellation did not expire queued action");
long nextAction=actionEpoch.Current;
actionEpoch.Invalidate();
if(actionEpoch.Allows(nextAction))throw new Exception("overlay reactivation revived old action");
actionEpoch.Close();
actionEpoch.Invalidate();
if(actionEpoch.Allows(actionEpoch.Current))throw new Exception("terminal overlay revived");
Console.WriteLine("PASS: queued overlay actions expire across cancel, reactivation and terminal close.");

{
    var sampleEpoch=new OverlayActionEpoch();var sampleWork=new AsyncWorkLifetime();
    long startedSample=sampleEpoch.Current;
    using(var sampleLease=sampleWork.Enter()??throw new Exception("edge sample admission missing")){
        sampleEpoch.Invalidate();
        if(sampleEpoch.Allows(startedSample)||!sampleEpoch.Allows(sampleEpoch.Current))throw new Exception("previous indicator result can paint new generation");
        sampleEpoch.Close();
        var sampleRetirement=sampleWork.Close();
        if(sampleRetirement.IsCompleted||sampleWork.Enter()!=null||sampleEpoch.Allows(sampleEpoch.Current))throw new Exception("edge appearance drain confirmed prematurely or late admission allowed");
    }
    if(!sampleWork.Close().IsCompleted)throw new Exception("edge appearance lease did not actually retire");
    Console.WriteLine("PASS: edge appearance stale publish refusal and actual terminal sample retirement.");
}

{
    var refresh=new CoalescedRefresh();
    var refresh_entered=new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
    var firstRelease=new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
    var trailingEntered=new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
    var trailingRelease=new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
    int passes=0,mask=0;
    async Task Run(int flags){
        int pass=Interlocked.Increment(ref passes);
        if(pass==1){refresh_entered.SetResult();await firstRelease.Task;}
        else if(pass==2){mask=flags;trailingEntered.SetResult();await trailingRelease.Task;}
        else throw new Exception("unexpected extra refresh pass");
    }
    var first=refresh.Request(1,Run);
    await refresh_entered.Task.WaitAsync(TimeSpan.FromSeconds(2));
    var join=refresh.Request(1,Run,false);
    if(!ReferenceEquals(first,join))throw new Exception("join opened a second batch");
    await Task.WhenAll(Enumerable.Range(0,1000).Select(i=>Task.Run(()=>{
        if(!ReferenceEquals(first,refresh.Request(i%2==0?2:4,Run)))throw new Exception("event opened a second batch");
    }))).WaitAsync(TimeSpan.FromSeconds(5));
    if(passes!=1||first.IsCompleted)throw new Exception("refresh overlapped or completed before real work");
    firstRelease.SetResult();await trailingEntered.Task.WaitAsync(TimeSpan.FromSeconds(2));
    if(mask!=6||first.IsCompleted||join.IsCompleted)throw new Exception("event mask lost or premature retirement");
    trailingRelease.SetResult();await first.WaitAsync(TimeSpan.FromSeconds(2));
    if(passes!=2)throw new Exception("coalescing did not bound the event burst");
    try{await refresh.Request(1,_=>Task.FromException(new InvalidOperationException("fixture failure")));throw new Exception("refresh failure lost");}
    catch(InvalidOperationException e)when(e.Message=="fixture failure"){}
    int retried=0;await refresh.Request(1,_=>{retried++;return Task.CompletedTask;});
    if(retried!=1)throw new Exception("fault did not release refresh gate");
    // Actual work lease prevents exit evidence until the running read returns;
    // a queued follow-up after closure must not touch the provider.
    var refresh_lifetime=new AsyncWorkLifetime();
    var refresh_release=new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
    int reads=0;
    async Task Read(int flags){using var work=refresh_lifetime.Enter();if(work==null)return;reads++;await refresh_release.Task;}
    var pending=refresh.Request(1,Read);
    _=refresh.Request(2,Read);
    var refresh_retired=refresh_lifetime.Close();
    if(refresh_retired.IsCompleted||pending.IsCompleted)throw new Exception("active provider falsely retired");
    refresh_release.SetResult();await Task.WhenAll(refresh_retired,pending).WaitAsync(TimeSpan.FromSeconds(2));
    if(reads!=1)throw new Exception("queued provider resurrected after exit");
    Console.WriteLine("PASS: 1000 concurrent refresh notifications -> two serialized passes, union mask=6, actual retirement, fault retry and closed provider admission.");
}

{
    var sliderGate=new LatestSliderWrite();
    sliderGate.Queue(10);
    if(!sliderGate.TryBegin(100,50,out int firstLevel,out long delay)||firstLevel!=10||delay!=0||!sliderGate.Busy)throw new Exception("first slider input not immediate");
    long sliderAllocated=GC.GetAllocatedBytesForCurrentThread();
    for(int i=0;i<100000;i++)sliderGate.Queue(i%101);
    sliderGate.Queue(92);
    sliderAllocated=GC.GetAllocatedBytesForCurrentThread()-sliderAllocated;
    if(sliderAllocated!=0||sliderGate.TryBegin(120,50,out _,out _)||!sliderGate.Pending)throw new Exception("slider burst queued objects or overlapped a provider");
    sliderGate.Complete();
    if(sliderGate.TryBegin(120,50,out _,out delay)||delay!=30)throw new Exception("slider cadence incorrect");
    sliderGate.Flush();
    if(!sliderGate.TryBegin(120,50,out int finalLevel,out _)||finalLevel!=92)throw new Exception("release did not immediately commit latest value");
    sliderGate.Queue(70);sliderGate.Queue(92);
    if(sliderGate.Pending)throw new Exception("same in-flight target was queued twice");
    sliderGate.Complete();
    if(sliderGate.TryBegin(160,50,out _,out delay)||delay!=0)throw new Exception("idle slider created a timer");
    sliderGate.Queue(30);
    if(!sliderGate.TryBegin(200,50,out _,out _))throw new Exception("next independent gesture denied");
    sliderGate.Queue(85);sliderGate.CancelPending();
    if(!sliderGate.Busy||sliderGate.Pending)throw new Exception("cancel falsely retired active provider");
    sliderGate.Complete();
    if(sliderGate.TryBegin(300,50,out _,out _))throw new Exception("cancel resurrected an old level");
    sliderGate.Queue(40);
    if(!sliderGate.TryBegin(350,50,out _,out _))throw new Exception("new gesture missing");
    sliderGate.CancelPending();sliderGate.Queue(40);
    if(!sliderGate.Pending||sliderGate.TryBegin(360,50,out _,out _))throw new Exception("new gesture dropped against old cancelled lane");
    sliderGate.Complete();
    if(!sliderGate.TryBegin(360,50,out int reopenedLevel,out _)||reopenedLevel!=40)throw new Exception("new epoch same target not delivered");
    sliderGate.Complete();
    int sliderPasses=0;
    for(long now=1000;now<2000;now++){
        sliderGate.Queue((int)(now%101));
        if(sliderGate.TryBegin(now,50,out _,out _)){sliderPasses++;sliderGate.Complete();}
    }
    if(sliderPasses!=20)throw new Exception("continuous input not throttled at 50ms");
    sliderGate.Flush();
    if(!sliderGate.TryBegin(1999,50,out int tailLevel,out _)||tailLevel!=1999%101)throw new Exception("continuous input lost final level");
    sliderGate.Complete();
    Console.WriteLine($"PASS: slider first immediate, 100000 input changes allocatedBytes={sliderAllocated}, one pending latest value, release flush, cancellation and 20 writes per simulated second at 50ms cadence.");
}

{
    static void AudioCheck(bool condition,string reason){if(!condition)throw new Exception(reason);}
    AudioCheck(System.Runtime.InteropServices.Marshal.SizeOf<AudioNotificationHeader>()==24,"audio notification ABI size");
    AudioCheck(System.Runtime.InteropServices.Marshal.OffsetOf<AudioNotificationHeader>("Muted").ToInt32()==16&&System.Runtime.InteropServices.Marshal.OffsetOf<AudioNotificationHeader>("Scalar").ToInt32()==20,"audio notification ABI offsets");
    nint buffer=System.Runtime.InteropServices.Marshal.AllocHGlobal(24);
    try{
        var context=Guid.NewGuid();
        System.Runtime.InteropServices.Marshal.StructureToPtr(new AudioNotificationHeader(context,1,.625f),buffer,false);
        AudioCheck(AudioNotificationHeader.TryDecode(buffer,out var header)&&header.Context==context&&header.Muted==1&&header.Scalar==.625f,"actual prefix decode");
        AudioCheck(!AudioNotificationHeader.TryDecode(0,out _),"null payload accepted");
        System.Runtime.InteropServices.Marshal.StructureToPtr(new AudioNotificationHeader(context,0,float.NaN),buffer,false);
        AudioCheck(!AudioNotificationHeader.TryDecode(buffer,out _),"invalid scalar accepted");
        System.Runtime.InteropServices.Marshal.StructureToPtr(new AudioNotificationHeader(context,0,1.5f),buffer,false);
        AudioCheck(!AudioNotificationHeader.TryDecode(buffer,out _),"out of range scalar accepted");
        System.Runtime.InteropServices.Marshal.StructureToPtr(new AudioNotificationHeader(context,0,.625f),buffer,false);
        var audioMailbox=new AudioNoticeMailbox();long binding=audioMailbox.BeginBinding();
        AudioCheck(audioMailbox.Publish(binding,new(.25f,false,2,true)),"active bind rejected");
        AudioCheck(audioMailbox.TryTake(out var firstAudio,out long oldStamp)&&firstAudio.EffectiveLevel==25&&firstAudio.CanUse(2)&&!firstAudio.CanUse(3)&&!firstAudio.CanUse(4),"audio write collision not fenced");
        AudioCheck(!audioMailbox.TryTake(out _,out _),"sample reused");
        AudioNotificationHeader.TryDecode(buffer,out _);audioMailbox.Publish(binding,new(.625f,false,2,true));
        long audioAlloc=GC.GetAllocatedBytesForCurrentThread();
        for(int i=0;i<100000;i++){AudioNotificationHeader.TryDecode(buffer,out var sample);audioMailbox.Publish(binding,new(sample.Scalar,sample.Muted!=0,2,true));}
        audioAlloc=GC.GetAllocatedBytesForCurrentThread()-audioAlloc;
        AudioCheck(audioAlloc==0&&!audioMailbox.Current(oldStamp),"payload burst allocated or old snapshot still current");
        audioMailbox.Publish(binding,new(.8f,true,2,true));
        AudioCheck(audioMailbox.TryTake(out var mutedNotice,out long currentStamp)&&mutedNotice.EffectiveLevel==0&&mutedNotice.Muted&&audioMailbox.Current(currentStamp),"mute state or latest coalescing lost");
        audioMailbox.Publish(binding,new(.9f,false,2,true));long snapshotStamp=audioMailbox.DiscardAndStamp();
        AudioCheck(!audioMailbox.TryTake(out _,out _)&&audioMailbox.Current(snapshotStamp),"full snapshot did not consume earlier notice");
        audioMailbox.Publish(binding,new(.7f,false,2,true));
        AudioCheck(!audioMailbox.Current(snapshotStamp),"in-flight snapshot not invalidated");
        audioMailbox.Invalidate();
        AudioCheck(!audioMailbox.Publish(binding,new(.5f,false,2,true))&&!audioMailbox.TryTake(out _,out _),"late old-device payload accepted");
        long newBinding=audioMailbox.BeginBinding();
        audioMailbox.Invalidate(binding);
        AudioCheck(audioMailbox.Publish(newBinding,new(.3f,false,4,false)),"failed old bind invalidated new bind");
        AudioCheck(audioMailbox.TryTake(out var bad,out _)&&!bad.CanUse(4),"malformed payload did not require read");
        audioMailbox.Close();
        AudioCheck(audioMailbox.BeginBinding()==0&&!audioMailbox.Publish(newBinding,new(.4f,false,4,true))&&!audioMailbox.TryTake(out _,out _),"disposed mailbox revived");
        Console.WriteLine($"PASS: audio ABI 24 bytes, 100000 decoded/published samples allocatedBytes={audioAlloc}, latest-only mute/scalar, full snapshot fence, write collision, invalid payload, old endpoint and terminal close.");
    }finally{System.Runtime.InteropServices.Marshal.FreeHGlobal(buffer);}
}

{
    static void CheckCenter(bool ok,string detail){if(!ok)throw new Exception("Center routing: "+detail);}
    var areas=TouchAssistant.Core.CenterState.All;
    for(int bit=0;bit<22;bit++){
        var area=(TouchAssistant.Core.CenterState)(1<<bit);
        int expected=area==TouchAssistant.Core.CenterState.Flight?128:area==TouchAssistant.Core.CenterState.Hotspot?256:0;
        CheckCenter(TouchAssistant.Core.CenterRefreshRouting.ActionReads(area)==expected,"unrelated system query "+area);
    }
    CheckCenter(TouchAssistant.Core.CenterRefreshRouting.NativeEvents(1)==TouchAssistant.Core.CenterState.Audio,"audio event");
    CheckCenter(TouchAssistant.Core.CenterRefreshRouting.NativeEvents(2)==TouchAssistant.Core.CenterState.Media,"media event");
    CheckCenter(TouchAssistant.Core.CenterRefreshRouting.NativeEvents(4)==(TouchAssistant.Core.CenterState.Energy|TouchAssistant.Core.CenterState.Rotation),"native switches");
    CheckCenter(TouchAssistant.Core.CenterRefreshRouting.NativeEvents(3)==(TouchAssistant.Core.CenterState.Audio|TouchAssistant.Core.CenterState.Media),"combined events");
    CheckCenter(TouchAssistant.Core.CenterRefreshRouting.NativeEvents(8)==0,"unknown event");
    CheckCenter(TouchAssistant.Core.CenterRefreshRouting.SettingsDelta(areas,areas)==0,"unchanged settings");
    CheckCenter(TouchAssistant.Core.CenterRefreshRouting.SettingsDelta(areas,areas^TouchAssistant.Core.CenterState.Guard)==TouchAssistant.Core.CenterState.Guard,"guard toggle");
    CheckCenter(TouchAssistant.Core.CenterRefreshRouting.SettingsDelta(areas,areas^TouchAssistant.Core.CenterState.Audio)==0,"non-setting change");
    Console.WriteLine("PASS: 22 center state domains, feature-only action reads, native event mapping, settings delta isolation.");
}
