using System;
using Windows.Foundation;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;

namespace TouchAssistant.UI;

// Small wrapping panel for the extra function-key buttons. WinUI does not ship a
// standalone WrapPanel, and an ItemsControl would add another template layer just
// to arrange a fixed list of buttons.
internal sealed class WrapPanel : Panel
{
    public double HorizontalSpacing {get;set;}=4;
    public double VerticalSpacing {get;set;}=4;
    protected override Size MeasureOverride(Size availableSize)
    {
        double width=double.IsInfinity(availableSize.Width)?double.PositiveInfinity:availableSize.Width;
        double x=0,y=0,rowHeight=0,maxWidth=0;
        foreach(var child in Children)
        {
            child.Measure(new Size(double.PositiveInfinity,double.PositiveInfinity));
            var desired=child.DesiredSize;
            if(x>0&&x+desired.Width>width){maxWidth=Math.Max(maxWidth,x-HorizontalSpacing);x=0;y+=rowHeight+VerticalSpacing;rowHeight=0;}
            x+=desired.Width+HorizontalSpacing;rowHeight=Math.Max(rowHeight,desired.Height);
        }
        maxWidth=Math.Max(maxWidth,x-HorizontalSpacing);
        return new Size(Math.Min(width,maxWidth),y+rowHeight);
    }
    protected override Size ArrangeOverride(Size finalSize)
    {
        double x=0,y=0,rowHeight=0,maxWidth=0;
        foreach(var child in Children)
        {
            var desired=child.DesiredSize;
            if(x>0&&x+desired.Width>finalSize.Width){maxWidth=Math.Max(maxWidth,x-HorizontalSpacing);x=0;y+=rowHeight+VerticalSpacing;rowHeight=0;}
            child.Arrange(new Rect(x,y,desired.Width,desired.Height));
            x+=desired.Width+HorizontalSpacing;rowHeight=Math.Max(rowHeight,desired.Height);
        }
        return new Size(Math.Max(maxWidth,x-HorizontalSpacing),y+rowHeight);
    }
}
