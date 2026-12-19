using System;

namespace TouchAssistant.Core;

// Value-only last successful presentation. No bitmap, timer, queue, or
// retained native handle; input/action processing never passes through it.
internal enum VisualFramePlan { Paint, Move, Skip }

internal struct VisualFrameGate<T> where T : struct,IEquatable<T>
{
    private bool valid;
    private T content;
    private int x,y;
    private byte alpha;

    internal VisualFramePlan Plan(in T next,int left,int top,byte opacity,bool force=false)
    {
        if(force||!valid||alpha!=opacity||!content.Equals(next))return VisualFramePlan.Paint;
        return x==left&&y==top?VisualFramePlan.Skip:VisualFramePlan.Move;
    }

    internal void Presented(in T next,int left,int top,byte opacity)
    {
        content=next;x=left;y=top;alpha=opacity;valid=true;
    }

    internal void Invalidate()=>valid=false;
}

// Exact raster inputs; style strings are borrowed immutable references,
// never serialized or allocated per pointer event. Position and opacity are
// presentation inputs tracked separately by the gate.
internal readonly record struct GamepadRasterKey(
    int Pixels,int PixelHeight,double Width,double Height,double Scale,
    bool Editing,bool Pressed,bool Joystick,bool DPad,bool Selector,
    int Direction,double Dx,double Dy,double CornerRadius,
    string Style,string Background,string Outline,string Center,
    string Name,string Text,string Icon,string? Label,string? AppearanceIcon,
    string? IconFont,string? TextColor,double TextOpacity);

internal readonly record struct ShadowRasterKey(int Width,int Height,double Scale,double Radius);
internal readonly record struct DialRasterKey(int Side,double Scale,double Extent,double OuterScale,
    double Transform,double OuterRadius,double InnerRadius,string OuterColor,string InnerColor,
    bool Outline,bool Pointer,double Angle,int MenuTools,int Accent,string? Label,double TextReveal,double FontSize);

internal readonly record struct MouseStickRasterKey(int Size,int Grip,double Scale,double Dx,double Dy);

internal readonly record struct PadRasterKey(int Pixels,int PixelHeight,double Width,double Height,double Scale,
    string Placement,double MiddleWidth,double MiddleHeight,bool? Left,bool? Right,bool? Middle);

internal readonly record struct BallRasterKey(int Size,double Scale,double WheelProgress,int Selected,
    bool Moving,int DiskAlpha,double PressScale,double SummonProgress,bool ExternalWheel,bool WheelMask);
