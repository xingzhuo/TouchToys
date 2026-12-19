using System;
namespace TouchAssistant.Core;
internal static class PanelSlideMotion
{
    // Windows Fluent entrance (0,0,0,1), gentle exit (1,0,1,1).
    // Invert Bezier X before evaluating Y; time is not the curve parameter.
    internal static double Duration(bool closing)=>closing?167:250;
    internal static double Ease(double time,bool closing)
    {
        double t=Math.Clamp(time,0,1);
        double u=closing?1-Math.Cbrt(1-t):Math.Cbrt(t);
        return u*u*(3-2*u);
    }
}
