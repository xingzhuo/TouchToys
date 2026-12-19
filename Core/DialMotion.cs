using System;
namespace TouchAssistant.Core;
internal static class DialMotion
{
    public static double Units(double degrees,double sensitivity)=>degrees/15*Math.Clamp(sensitivity,.05,4);
    public static double VolumeDelta(double degrees,double sensitivity)=>Units(degrees,sensitivity)*2;
    public static double WheelDelta(double degrees,double sensitivity)=>-Units(degrees,sensitivity)*120;
}
