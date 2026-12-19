using TouchAssistant.Native;
internal static class ScalingChecks {
 public static int Run(){
  int count=0;
  foreach(var item in new[]{(96u,46,32),(120u,58,40),(144u,69,48),(168u,81,56),(192u,92,64),(240u,115,80),(288u,138,96),(0u,46,32)}){
   foreach(var work in new[]{new Win32.RECT{Left=0,Top=0,Right=1920,Bottom=1040},new Win32.RECT{Left=-3840,Top=-240,Right=0,Bottom=1920},new Win32.RECT{Left=2560,Top=48,Right=5120,Bottom=1440}}){
    var rect=CaptionTouchGuard.FixedBounds(work,item.Item1);
    if(rect.Width!=item.Item2||rect.Height!=item.Item3||rect.Right!=work.Right||rect.Top!=work.Top)throw new Exception($"DPI {item.Item1} / work area mismatch");count++;
   }
  }
  var tiny=CaptionTouchGuard.FixedBounds(new(){Left=10,Top=20,Right=30,Bottom=35},288);
  if(tiny.Left!=10||tiny.Top!=20||tiny.Right!=30||tiny.Bottom!=35)throw new Exception("work area clamp");count++;
  if(CaptionTouchGuard.FixedBounds(default,144).Width!=0)throw new Exception("invalid area");count++;
  foreach(double scale in new[]{1,1.25,1.5,2,3}){
   foreach(int left in new[]{0,-3840}){
    int right=left+1920,top=-240,x=right-2;
    // Current default is 16 DIP; also preserve the explicitly configured
    // former 8 DIP behavior. Test both without changing product geometry.
    foreach(double? pixels in new double?[]{null,8*scale}){
     int edge=(int)(pixels??16*scale);
     bool Allowed(bool enabled,bool first,bool guard,int y)=>TouchAssistant.Core.CloseGuardEdgePolicy.CanStart(enabled,first,guard,x,y,left,top,right,scale,pixels);
     if(!Allowed(true,true,true,top+1)||!Allowed(true,true,true,top+edge))throw new Exception("guard top edge rejected");
     if(Allowed(false,true,true,top)||Allowed(true,false,true,top)||Allowed(true,true,false,top)||Allowed(true,true,true,top-1)||Allowed(true,true,true,top+edge+1))throw new Exception("non-edge guard interaction accepted");
     count+=7;
    }
   }
  }
  Console.WriteLine($"PASS {count} DPI / resolution / multi-monitor geometry checks");return 0;
 }
}
