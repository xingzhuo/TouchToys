using System;
namespace TouchAssistant.Core;
internal static class SummonCurve
{
    private static double Smooth(double value){double t=Math.Clamp(value,0,1);return t*t*(3-2*t);}
    private static double Bounce(double progress)
    {
        double t=Math.Clamp(progress,0,1);
        if(t<.72){double u=t/.72;return u*u*(3-2*u);}
        double settle=(t-.72)/.28;
        return 1+.035*Math.Sin(Math.PI*settle);
    }
    public static (double Inner,double Outer) CompactAt(double progress,double innerRatio)
    {
        // Inner and outer share one scale, with a small settle bounce after both land.
        double scale=Bounce(progress);
        return(innerRatio*scale,scale);
    }
    public static (double Inner,double Outer) At(double progress,double innerRatio)
    {
        // Dial: both rings grow, but the centre trails the ring slightly so the
        // opening has a rhythm instead of one rigid simultaneous scale.
        double t=Math.Clamp(progress,0,1);
        double outer=Smooth(t/.33);
        if(t>=.33)
        {
            // The ring snaps to its target and gives one small settling bounce.
            double ringSettle=Math.Clamp((t-.33)/.22,0,1);
            outer*=1+.15*Math.Sin(Math.PI*ringSettle);
        }
        // 0.1 s into the 0.9 s summon, the centre starts to open.
        if(t<.111)return(0,outer);
        // Inner expansion is 1.5x faster than before; it lands at 0.557 progress.
        const double innerEnd=.557;
        double inner=innerRatio*Smooth((t-.111)/(innerEnd-.111));
        if(t>=innerEnd&&t<innerEnd+.22)
        {
            // The centre lands, takes one extra 30% breath, then settles back.
            double settle=(t-innerEnd)/.22;
            inner*=1+.30*Math.Sin(Math.PI*settle);
        }
        return(inner,outer);
    }
}
