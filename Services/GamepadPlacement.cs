using System;
using System.Collections.Generic;
using System.Linq;
using TouchAssistant.Models;
using TouchAssistant.Native;
using TouchAssistant.Core;
namespace TouchAssistant.Services;
internal static class GamepadPlacement
{
    internal static bool PlaceCopy(GamepadControl source,GamepadControl copy,IReadOnlyList<GamepadControl> controls)
    {
        Win32.GetCursorPos(out var cursor);
        var anchor=new Win32.POINT(source.X??cursor.X,source.Y??cursor.Y);var work=Win32.Monitor(anchor).rcWork;double scale=Win32.Scale(anchor);
        ControlLayoutGeometry.Rect Bounds(GamepadControl c,int index){
            double controlScale=Win32.Scale(new(c.X??anchor.X,c.Y??anchor.Y));
            double width=(c.Directional?c.Size:c.Width>0?c.Width:c.Size)*controlScale;
            double height=(c.Directional?c.Size:c.Style is "Circle" or "Square"?c.Width>0?c.Width:c.Size:c.Height>0?c.Height:c.Size)*controlScale;
            width=Math.Ceiling(width);height=Math.Ceiling(height);
            return new(c.X??(c.Joystick?work.Left+(int)((40+index%4*88)*scale):work.Right-(int)width-(int)((40+index%4*88)*scale)),c.Y??work.Bottom-(int)width-(int)((40+index/4*100)*scale),width,height);
        }
        var occupied=controls.Select(Bounds).ToArray();int at=controls.ToList().IndexOf(source);if(at<0)return false;
        var spot=ControlLayoutGeometry.Beside(occupied[at],new(work.Left,work.Top,work.Width,work.Height),occupied,12*scale);if(spot==null)return false;
        copy.X=(int)Math.Round(spot.Value.X);copy.Y=(int)Math.Round(spot.Value.Y);copy.WorkLeft=work.Left;copy.WorkTop=work.Top;copy.WorkWidth=work.Width;copy.WorkHeight=work.Height;return true;
    }
}
