using System;

namespace TouchAssistant.Core;

// Pure geometry for the control centre. Keeping the placement here means every
// reveal direction uses one host size, one anchor rule and one clamp policy;
// the window layer must not add per-edge padding of its own.
public enum PanelSide { Auto, Left, Right, Top, Bottom }

public readonly record struct ControlCenterLayout(
    int TargetX, int TargetY, int Width, int Height,
    int OffX, int OffY, bool Vertical, bool LeftSide)
{
    public int X(double progress) => Vertical
        ? TargetX
        : (int)Math.Round(OffX + (TargetX - OffX) * Math.Clamp(progress, 0, 1));

    public int Y(double progress) => Vertical
        ? (int)Math.Round(OffY + (TargetY - OffY) * Math.Clamp(progress, 0, 1))
        : TargetY;
}

public static class ControlCenterGeometry
{
    public const double WidthDip = 450;
    public const double HeightDip = 850;
    public const double GapDip = 12;

    public static ControlCenterLayout Compute(
        int ballX, int ballY,
        int workLeft, int workTop, int workRight, int workBottom,
        int monitorLeft, int monitorTop, int monitorRight, int monitorBottom,
        double scale, PanelSide side = PanelSide.Auto, double userScale = 1)
    {
        if (!double.IsFinite(scale) || scale <= 0) scale = 1;
        int gap = (int)Math.Round(GapDip * scale);
        int workWidth = Math.Max(1, workRight - workLeft);
        int workHeight = Math.Max(1, workBottom - workTop);
        gap = Math.Min(gap, Math.Max(0,(Math.Min(workWidth,workHeight)-1)/2));
        if(!double.IsFinite(userScale))userScale=1;
        double factor=Math.Min(Math.Clamp(userScale,.5,3),Math.Min((workWidth-2d*gap)/(WidthDip*scale),(workHeight-2d*gap)/(HeightDip*scale)));
        int width=Math.Max(1,(int)Math.Floor(WidthDip*scale*factor));
        int height=Math.Max(1,(int)Math.Floor(HeightDip*scale*factor));

        bool vertical = side is PanelSide.Top or PanelSide.Bottom;
        bool leftSide = side switch
        {
            PanelSide.Left => true,
            PanelSide.Right => false,
            _ => ballX < (workLeft + workRight) / 2
        };

        int targetX = leftSide ? workLeft + gap : workRight - width - gap;
        int targetY = workTop + gap;
        int offX = leftSide ? monitorLeft - width : monitorRight;
        int offY = side switch
        {
            PanelSide.Bottom => monitorBottom,
            PanelSide.Top => monitorTop - height,
            _ => targetY
        };
        return new ControlCenterLayout(targetX, targetY, width, height, offX, offY, vertical, leftSide);
    }

    public static int RevealX(ControlCenterLayout layout, double progress) => layout.X(progress);
    public static int RevealY(ControlCenterLayout layout, double progress) => layout.Y(progress);
}
