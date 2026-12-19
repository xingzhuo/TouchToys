using System;
using System.Collections.Generic;
using System.Threading.Tasks;
using TouchAssistant.Models;
namespace TouchAssistant.Native;
internal sealed partial class GlobalTouchGestures {
 private nint checkOriginWindow;
 internal async Task CheckGuardRoutingAsync(nint guard,nint otherOverlay,List<string> results){
  if(IsActive)throw new InvalidOperationException("Routing checks must not run with real relay capture enabled");
  var saved=options;bool enabled=store.Value.MultiTouch.EdgeEnabled;var events=new List<EdgeSwipe>();
  void Observe(EdgeSwipe swipe)=>events.Add(swipe);
  TopGesture+=Observe;
  try {
   options=new MultiTouchSettings{EdgeEnabled=true,Enabled=false};store.Value.MultiTouch.EdgeEnabled=true;
   var area=Win32.Monitor(new(400,400)).rcMonitor;double dpi=Win32.Scale(new(area.Left,area.Top));
   void Feed(uint id,uint flags,int y){Recognize(new[]{new Touch{Info=new Win32.POINTER_INFO{pointerId=id,pointerFlags=flags,ptPixelLocation=new(area.Right-2,y)}}});}
   async Task Run(nint hit,int y,bool expected,string label){
    events.Clear();checkOriginWindow=hit;Feed(1,0x10006,y);Feed(1,0x20006,y+(int)(45*dpi));Feed(1,0x40000,y+(int)(45*dpi));await Task.Delay(40);
    bool began=events.Exists(e=>e.Kind==EdgeKind.TopRight&&e.Phase==EdgePhase.Begin),ended=events.Exists(e=>e.Phase==EdgePhase.End);
    if(expected?(!began||!ended):events.Count!=0)throw new InvalidOperationException(label);results.Add("PASS "+label);
   }
   await Run(guard,area.Top+1,true,"guard top edge reaches global begin/update/end");
   await Run(guard,area.Top+(int)(20*dpi),false,"ordinary guard touch cannot invoke top gesture");
   await Run(otherOverlay,area.Top+1,false,"other app overlays remain excluded");
   options.EdgeEnabled=false;await Run(guard,area.Top+1,false,"disabled edge gestures remain disabled");options.EdgeEnabled=true;
   events.Clear();checkOriginWindow=guard;Feed(1,0x10006,area.Top+1);Feed(2,0x10006,area.Top+1);Feed(1,0x20006,area.Top+(int)(45*dpi));Feed(1,0x40000,area.Top+(int)(45*dpi));Feed(2,0x40000,area.Top+1);await Task.Delay(40);
   if(events.Count!=0)throw new InvalidOperationException("multi-contact guard gesture must cancel");results.Add("PASS multi-contact guard gesture cancelled");
  }finally{TopGesture-=Observe;checkOriginWindow=0;options=saved;store.Value.MultiTouch.EdgeEnabled=enabled;}
 }
}
