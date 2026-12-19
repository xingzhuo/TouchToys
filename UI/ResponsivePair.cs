using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;
namespace TouchAssistant.UI;
internal sealed class ResponsivePair : Grid
{
    public FrameworkElement Selector { get; }
    public ResponsivePair(FrameworkElement selector,FrameworkElement editor)
    {
        Selector=selector;ColumnSpacing=20;RowSpacing=12;
        ColumnDefinitions.Add(new(){Width=GridLength.Auto});ColumnDefinitions.Add(new());
        RowDefinitions.Add(new(){Height=GridLength.Auto});RowDefinitions.Add(new(){Height=GridLength.Auto});
        Children.Add(selector);Children.Add(editor);selector.VerticalAlignment=VerticalAlignment.Top;
        void Arrange(){bool wide=ActualWidth>=660;Grid.SetColumn(editor,wide?1:0);Grid.SetRow(editor,wide?0:1);Grid.SetColumnSpan(selector,wide?1:2);Grid.SetColumnSpan(editor,wide?1:2);}
        SizeChanged+=(_,_)=>Arrange();Arrange();
    }
}
