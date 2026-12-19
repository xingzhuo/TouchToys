using System;
namespace TouchAssistant.Core;
internal static class BottomGesture
{
    public static bool QuickDesktop(double distance,double velocity,long duration)=>duration>0&&duration<=300&&distance>=48&&velocity>=.5;
    public const double IndicatorDistance=12;
    public const double TaskbarDistance=48;
    public const double CardStart=140;
    public static double CardThreshold(double height,double dpi)=>Math.Min(CardStart,height/Math.Max(1,dpi)/2*.65);
    public static double BlurProgress(double distance)=>Math.Clamp((distance-CardStart)/180,0,1);
    // Reach the upper half of the screen.
    public static bool StartMenuReached(double distance,double screenHeight,double dpi)=>distance>=screenHeight/Math.Max(1,dpi)/2;
    public static int Release(double distance,double originY,double screenTop,double screenHeight,double dpi)
        =>StartMenuReached(distance+(screenTop+screenHeight-originY)/dpi,screenHeight,dpi)?2:distance>=CardThreshold(screenHeight,dpi)?1:0;
}

