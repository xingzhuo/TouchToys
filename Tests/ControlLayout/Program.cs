using TouchAssistant.Core;
using R=TouchAssistant.Core.ControlLayoutGeometry.Rect;
int count=0;void Check(bool value,string name){if(!value)throw new Exception(name);count++;}
foreach(double dpi in new[]{1d,1.5,2.25,3}){
 var work=new R(-1920*dpi,0,1920*dpi,1080*dpi);var a=new R(-1800*dpi,100*dpi,180*dpi,180*dpi);
 var spot=ControlLayoutGeometry.Beside(a,work,new[]{a},12*dpi);Check(spot.HasValue&&spot.Value.X==a.Right+12*dpi&&spot.Value.Y==a.Y,"copy placed beside source");
 var blocker=new R(a.Right,0,work.Right-a.Right,work.H);spot=ControlLayoutGeometry.Beside(a,work,new[]{a,blocker},12*dpi);Check(spot.HasValue&&!new R(spot.Value.X,spot.Value.Y,a.W,a.H).Intersects(a)&&!new R(spot.Value.X,spot.Value.Y,a.W,a.H).Intersects(blocker),"occupied right side avoided");
 var snapped=ControlLayoutGeometry.Snap(new(a.X+5*dpi,400*dpi,a.W,a.H),work,new[]{a},8*dpi);Check(snapped.X==a.X,"DPI aware left edge alignment");
 snapped=ControlLayoutGeometry.Snap(new(a.X+20*dpi,400*dpi,a.W,a.H),work,new[]{a},8*dpi);Check(snapped.X==a.X+20*dpi,"outside snap range is free");
}
Check(ControlLayoutGeometry.Beside(new(0,0,100,100),new(0,0,100,100),new[]{new R(0,0,100,100)},12)==null,"full screen does not overlap");
Check(ControlLayoutGeometry.DPadDirection(90,20,180)==0,"up");Check(ControlLayoutGeometry.DPadDirection(160,90,180)==2,"right");Check(ControlLayoutGeometry.DPadDirection(90,160,180)==4,"down");Check(ControlLayoutGeometry.DPadDirection(20,90,180)==6,"left");Check(ControlLayoutGeometry.DPadDirection(90,90,180)==-1,"center releases");Check(ControlLayoutGeometry.DPadDirection(20,20,180)==-1,"corner has no diagonal");Check(ControlLayoutGeometry.DPadDirection(-1,90,180)==-1,"outside releases");
var events=new List<string>();using(var keys=new GamepadKeys((ks,down)=>events.Add((down?"D":"U")+string.Join(',',ks)))){var pad=new object();keys.Set(pad,new[]{87});keys.Set(pad,new[]{68});keys.Set(pad,Array.Empty<int>());Check(string.Join(';',events)=="D87;U87;D68;U68","direction changes release previous key");}
Check(GamepadLabelPolicy.Resolve(false,false,"","","Button 1",()=>"Space")=="Space","default button uses bound Space caption");
Check(GamepadLabelPolicy.Resolve(false,false,"","","Button 2",()=>"E")=="E","default button uses bound E caption");
Check(GamepadLabelPolicy.Resolve(false,false,"old","","Button 1",()=>"Space")=="Space","clearing custom caption switches to binding, not stale legacy text");
Check(GamepadLabelPolicy.Resolve(false,false,"","Jump","Button 1",()=>throw new Exception("custom label should not resolve binding"))=="Jump","explicit custom caption wins");
Check(GamepadLabelPolicy.Resolve(false,false,"Legacy",null,"Button 1",()=>null)=="Legacy","legacy text remains without appearance");
Check(GamepadLabelPolicy.Resolve(false,false,""," ", "My button",()=>null)=="My button","unbound button gets its name");
Check(GamepadLabelPolicy.Resolve(false,true,"","","Joystick",()=>throw new Exception("directional controls should not resolve binding"))=="","directional default remains unlabeled");
Check(GamepadLabelPolicy.Resolve(true,false,"Default  ›","Ignored","Selector",()=>null)=="Default  ›","layout selector remains labelled");
Check(GamepadLabelPolicy.FitFontSize(12,17,16)<12 && GamepadLabelPolicy.FitFontSize(12,80,16)==6 && GamepadLabelPolicy.FitFontSize(12,12,16)==12,"compact caption shrinks while a fitting caption is unchanged");
Console.WriteLine($"PASS {count} control layout and D-pad checks");
