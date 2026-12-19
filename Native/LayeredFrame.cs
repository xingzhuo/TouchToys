using System;
using System.Drawing;

namespace TouchAssistant.Native;

// Common presentation of the original UI's premultiplied pixels.
// Draw/animation/gesture state remains in the original component.
// A borrowed cached HBITMAP is never destroyed by the presenter.
internal static class LayeredFrame
{
    internal static bool Present(nint window,Bitmap bitmap,Win32.POINT position,byte opacity=255){
        if(window==0)return false;
        nint image=bitmap.GetHbitmap(Color.FromArgb(0));
        if(image==0)return false;
        try{return PresentBorrowed(window,image,bitmap.Width,bitmap.Height,position,opacity);}
        finally{Win32.DeleteObject(image);}
    }

    internal static bool PresentBorrowed(nint window,nint image,int width,int height,Win32.POINT position,byte opacity=255){
        if(window==0||image==0||width<=0||height<=0)return false;
        nint screen=Win32.GetDC(0);
        if(screen==0)return false;
        try{
            nint dc=Win32.CreateCompatibleDC(screen);
            if(dc==0)return false;
            try{
                nint old=Win32.SelectObject(dc,image);
                if(old==0||old==(nint)(-1))return false;
                try{
                    var size=new Win32.SIZE(width,height);
                    var zero=new Win32.POINT();
                    var blend=new Win32.BLENDFUNCTION{SourceConstantAlpha=opacity,AlphaFormat=1};
                    return Win32.UpdateLayeredWindow(window,screen,ref position,ref size,dc,ref zero,0,ref blend,2);
                }finally{var restored=Win32.SelectObject(dc,old);if(restored==0||restored==(nint)(-1))Win32.RecordGraphicsReleaseFailure();}
            }finally{Win32.DeleteDC(dc);}
        }finally{Win32.ReleaseDC(0,screen);}
    }
}