using TouchAssistant.Core;
int checks=0;
void Check(bool result,string label){if(!result)throw new Exception(label);checks++;}
foreach(var (w,h) in new[]{(1920,1080),(1280,720),(2560,1600),(1080,1920),(800,600)})
foreach(double dpi in new[]{1d,1.5,2.25,3})
foreach(double zoom in new[]{.5,1,1.5,2,3})
foreach(var side in Enum.GetValues<PanelSide>()){
    var a=ControlCenterGeometry.Compute(-w/2,100,-w,0,0,h,-w,0,0,h,dpi,side,zoom);
    Check(a.TargetX>=-w&&a.TargetX+a.Width<=0&&a.TargetY>=0&&a.TargetY+a.Height<=h,"panel outside work area");
    Check(Math.Abs(a.Width-a.Height*450d/850)<1.6,"aspect ratio lost");
}
foreach(double dpi in new[]{1d,1.5,2.25,3.5}){double depth=EdgeTolerance.Pixels(dpi,2560,1600);Check(depth>=16*dpi,"normal edge tolerance");Check(depth<=64,"edge cap");}
Check(EdgeTolerance.Pixels(3.5,800,480)<=19.2,"small screen cap");
foreach(double dpi in new[]{1d,1.5,2.25,3.5}) {
    Check(EdgeTolerance.VerticalPixels(false,dpi,2560,1600)==8*dpi,"compatibility off restores original 8 DIP");
    Check(EdgeTolerance.VerticalPixels(true,dpi,2560,1600)==EdgeTolerance.Pixels(dpi,2560,1600),"compatibility on uses expanded tolerance");
}
Check(EdgeTolerance.VerticalPixels(true,3.5,800,480)<=19.2,"compatibility range respects small-screen cap");
var recovery=new RelayContactRecovery();
Check(recovery.Wait(1,10,0),"initial wait");
Check(recovery.Wait(1,10,4999),"do not expire early");
Check(!recovery.Wait(1,10,5000),"stale frame must expire");
Check(recovery.Wait(1,11,5001),"fresh frame must wait");
Check(recovery.Wait(1,12,10000),"ongoing touch must keep waiting");
Check(!recovery.Wait(1,12,15000),"new stale frame expires");
recovery.Clear();Check(recovery.Wait(1,12,15001),"new recovery resets state");
foreach(double dpi in new[]{1d,1.5,2.25,3.5})foreach(bool compatibility in new[]{false,true}) {
    double depth=EdgeTolerance.VerticalPixels(compatibility,dpi,1920,1080);
    Check(SettingsEdgePolicy.CanStart(true,true,true,-1919,0,-1920,0,0,depth),"settings top-left accepted on negative-origin monitor");
    Check(SettingsEdgePolicy.CanStart(true,true,true,-1,(int)depth,-1920,0,0,depth),"settings top-right inclusive boundary");
    Check(!SettingsEdgePolicy.CanStart(true,true,true,-1,(int)depth+1,-1920,0,0,depth),"settings below edge remains ordinary input");
    Check(!SettingsEdgePolicy.CanStart(true,true,true,-960,0,-1920,0,0,depth),"settings top middle remains ordinary input");
    Check(!SettingsEdgePolicy.CanStart(false,true,true,-1,0,-1920,0,0,depth),"disabled edge remains excluded");
    Check(!SettingsEdgePolicy.CanStart(true,false,true,-1,0,-1920,0,0,depth),"multi-touch settings input remains excluded");
    Check(!SettingsEdgePolicy.CanStart(true,true,false,-1,0,-1920,0,0,depth),"other app overlays remain excluded");
}
Console.WriteLine($"PASS {checks} geometry/recovery checks");
