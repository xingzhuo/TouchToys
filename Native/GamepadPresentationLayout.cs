using System;
using System.Collections.Generic;
using TouchAssistant.Models;

namespace TouchAssistant.Native;
internal enum GamepadPresentationNodeRole:byte { Control,Selector,Shield }
internal static class GamepadPresentationLayout {
    internal readonly record struct Node(GamepadPresentationNodeRole Role,int ConfigIndex,int NativeIndex);
    // Mirrors the native compact slot plan; never normalizes or mutates the
    // loaded settings while constructing a presentation.
    internal static Node[]? Build(GamepadSettings config,int index){
        if(index<0||index>65535||index>=config.Layouts.Count)return null;
        var layout=config.Layouts[index];
        if(!string.IsNullOrEmpty(layout.Target)||layout.Controls.Count is <1 or >128)return null;
        var nodes=new List<Node>(layout.Controls.Count);
        for(int i=0;i<layout.Controls.Count;i++)nodes.Add(new(GamepadPresentationNodeRole.Control,i,i));
        if(config.ShowLayoutSelector)nodes.Add(new(GamepadPresentationNodeRole.Selector,0,layout.Controls.Count));
        IReadOnlyList<GamepadShieldSettings> shields=layout.Shields??(layout.Shield==null?new List<GamepadShieldSettings>():new(){layout.Shield});
        for(int i=0;i<shields.Count;i++)if(shields[i].Enabled){
            if(i>65535)return null;
            nodes.Add(new(GamepadPresentationNodeRole.Shield,i,layout.Controls.Count+(config.ShowLayoutSelector?1:0)+i));
            if(nodes.Count>128)return null;
        }
        return nodes.Count<=128?nodes.ToArray():null;
    }
    internal readonly record struct Rect(int X,int Y,int Width,int Height){
        internal long Right=>(long)X+Width;
        internal long Bottom=>(long)Y+Height;
        internal bool Intersects(Rect other)=>X<other.Right&&Right>other.X&&Y<other.Bottom&&Bottom>other.Y;
    }
    // Conservative placement: do not expose a shield which can intercept
    // the test controller's close button. Reject if no candidate fits.
    internal static Rect? ControllerRect(Rect work,int width,int height,IReadOnlyList<Rect> shields){
        if(width<=0||height<=0||width>work.Width||height>work.Height)return null;
        int right=(int)(work.Right-width),bottom=(int)(work.Bottom-height);
        int[] xs={work.X,right,work.X+(work.Width-width)/2};
        int[] ys={work.Y,bottom,work.Y+(work.Height-height)/2};
        foreach(int y in ys)foreach(int x in xs){
            var candidate=new Rect(x,y,width,height);bool safe=true;
            foreach(var shield in shields)if(candidate.Intersects(shield)){safe=false;break;}
            if(safe)return candidate;
        }
        return null;
    }
    internal static bool Matches(GamepadSettings config,int layout,IReadOnlyList<Node> granted){
        var expected=Build(config,layout);
        if(expected==null||expected.Length!=granted.Count)return false;
        for(int i=0;i<expected.Length;i++)if(expected[i]!=granted[i])return false;
        return true;
    }
}
