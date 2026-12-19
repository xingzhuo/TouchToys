using TouchAssistant.Core;
using TouchAssistant.Models;
using System.Text.Json;
internal static class V087Checks
{
    public static void Run(){int count=0;void Check(bool result,string name){if(!result)throw new Exception(name);count++;}
        var defaults=new Settings();defaults.Normalize();Check(defaults.EdgeGestures[1].Command=="ControlCenter"&&defaults.EdgeGestures[2].Command=="Overview","Edge defaults");
        Check(defaults.Gestures[7].Command=="VirtualDial"&&defaults.Gestures[1].Command=="ControlCenter"&&defaults.Gestures[5].Command=="ArkToggle"&&defaults.Gestures[3].Command=="AppSettings","Diagonal defaults");
        var old=JsonSerializer.Deserialize<Settings>("{\"SchemaVersion\":10,\"EdgeGestures\":[{},{},{},{},{}]}")!;old.Normalize();Check(old.EdgeGestures[2].Kind==ActionKind.None,"Existing unbound bottom preserved");
        var tap=new List<GesturePoint>{new(0,0),new(1,1)};var line=new List<GesturePoint>{new(40,0),new(40,50),new(40,110)};
        var binding=new MultiTouchBinding{Fingers=2,Gesture="Custom",Paths=new(){tap,line},Action=GestureAction.BuiltIn("VirtualDial")};
        Check(ReferenceEquals(ShapeGesture.MatchPaths(new List<List<GesturePoint>>{line,tap},new[]{binding}),binding),"Finger identity permutation");
        var fuzzy=new List<GesturePoint>{new(90,50),new(95,105),new(94,180)};
        Check(ShapeGesture.MatchPaths(new List<List<GesturePoint>>{tap,fuzzy},new[]{binding})==binding,"Translation scale and imprecision");
        var wrong=new List<GesturePoint>{new(40,110),new(40,50),new(40,0)};
        Check(ShapeGesture.MatchPaths(new List<List<GesturePoint>>{tap,wrong},new[]{binding})==null,"Direction preserved");
        Check(ShapeGesture.MatchPaths(new List<List<GesturePoint>>{line,line},new[]{binding})==null,"Tap cannot be replaced by second swipe");
        var options=new MultiTouchSettings{Bindings=new(){binding}};var seq=new ShapeSequence();
        seq.Feed(1,0,0,true,false,false,0,options);seq.Feed(2,40,0,true,false,false,10,options);seq.Feed(1,0,0,false,true,false,70,options);seq.Feed(2,40,50,false,false,false,110,options);
        Check(seq.Feed(2,40,110,false,true,false,160,options)==binding,"One tap releases before other finger finishes");
        Check(seq.EndCenter.X==20&&seq.EndCenter.Y==55,"Summon uses all final contact points");
        binding.Action.Enabled=false;Check(ShapeGesture.MatchPaths(new List<List<GesturePoint>>{tap,line},new[]{binding})==null,"Disabled custom binding ignored");binding.Action.Enabled=true;
        var record=new ShapeRecording();record.Down(1,0,0,0,2,800);record.Down(2,40,0,10,2,800);record.Up(1);record.Move(2,40,110);record.Up(2);Check(record.Complete&&record.Paths.Count==2&&record.Paths[1].Count==1&&record.Paths[2].Count>1,"Editor preserves each stroke after early lift");
        var restored=JsonSerializer.Deserialize<MultiTouchBinding>(JsonSerializer.Serialize(binding))!;Check(restored.Paths.Count==2&&restored.Paths[0].Count==2,"Multi-stroke persistence");
        binding.Paths.Clear();binding.Points=line;Check(ShapeGesture.Match(line,2,new[]{binding})==binding,"Legacy centroid templates preserved");
        Check(BottomGesture.BlurProgress(24)==0&&BottomGesture.BlurProgress(204)==1,"Blur range independent of display height");
        foreach(double height in new[]{720d,1080,2160}){Check(BottomGesture.Release(83,height,0,height,1)==0,"Below blur threshold closes");Check(BottomGesture.Release(84,height,0,height,1)==0,"Exact third closes");Check(BottomGesture.Release(85,height,0,height,1)==1,"Short travel keeps overview");Check(BottomGesture.Release(height*2/3+1,height,0,height,1)==2,"Upper third opens Start");}
        Check(BottomGesture.Release(481,1080,-360,1440,2)==2,"Negative monitor and scaled Start threshold");
        Console.WriteLine($"PASS: {count} V0.8.7 changed-behavior checks");
    }
}
