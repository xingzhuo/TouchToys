using System;
using System.Collections.ObjectModel;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;

namespace TouchAssistant.UI;

// Keep only the selected page in the visual tree. Pivot's sliding content can
// retain an old page during nested selection/rebuilds; settings need no swipe animation.
internal sealed class SettingsTab
{
    public object? Header { get; set; }
    private object? content;
    public object? Content { get=>content; set {content=value;Changed?.Invoke();} }
    internal event Action? Changed;
}
internal sealed class SettingsTabChangedEventArgs : EventArgs
{
    public object OriginalSource { get; }
    public SettingsTabChangedEventArgs(object source)=>OriginalSource=source;
}
internal sealed class SettingsTabs : Grid
{
    public ObservableCollection<SettingsTab> Items { get; }=new();
    private readonly Button previous=Ui.Button("‹",()=>{}),next=Ui.Button("›",()=>{});
    private readonly ScrollViewer headerScroll=new(){HorizontalScrollBarVisibility=ScrollBarVisibility.Hidden,VerticalScrollBarVisibility=ScrollBarVisibility.Disabled,HorizontalScrollMode=ScrollMode.Enabled};
    private readonly StackPanel headers=new(){Orientation=Orientation.Horizontal,Spacing=12};
    private readonly ContentControl page=new(){HorizontalContentAlignment=HorizontalAlignment.Stretch,VerticalContentAlignment=VerticalAlignment.Stretch};
    private Microsoft.UI.Xaml.Media.Brush? accent;
    internal void ApplyAccent(Microsoft.UI.Xaml.Media.Brush brush){if(ReferenceEquals(accent,brush)||accent is Microsoft.UI.Xaml.Media.SolidColorBrush old&&brush is Microsoft.UI.Xaml.Media.SolidColorBrush next&&old.Color==next.Color)return;accent=brush;foreach(Button button in headers.Children)button.BorderBrush=brush;}
    private int index;
    private SettingsTab? displayed;
    private readonly ContentControl rightHeader=new(){HorizontalAlignment=HorizontalAlignment.Right};
    private Grid? headingRow;
    public double HeaderRightInset {get=>headingRow?.Margin.Right??0;set{if(headingRow!=null){var margin=headingRow.Margin;headingRow.Margin=new Thickness(margin.Left,margin.Top,value,margin.Bottom);}}}
    public bool ShowHeaders {get=>headingRow?.Visibility!=Visibility.Collapsed;set{if(headingRow!=null)headingRow.Visibility=value?Visibility.Visible:Visibility.Collapsed;}}
    public object? RightHeader {get=>rightHeader.Content;set=>rightHeader.Content=value;}
    public event EventHandler<SettingsTabChangedEventArgs>? SelectionChanged;
    public int SelectedIndex {get=>Items.Count==0?-1:Math.Clamp(index,0,Items.Count-1);set{if(value==SelectedIndex)return;index=value;Render();SelectionChanged?.Invoke(this,new(this));}}
    public SettingsTab? SelectedItem=>SelectedIndex<0?null:Items[SelectedIndex];
    public SettingsTabs()
    {
        RowDefinitions.Add(new(){Height=GridLength.Auto});RowDefinitions.Add(new(){Height=new GridLength(1,GridUnitType.Star)});
        var heading=new Grid{Tag="SettingsTabHeader",Margin=new Thickness(0,0,0,12)};heading.ColumnDefinitions.Add(new());heading.ColumnDefinitions.Add(new(){Width=GridLength.Auto});
        headingRow=heading;var strip=new Grid();strip.ColumnDefinitions.Add(new(){Width=GridLength.Auto});strip.ColumnDefinitions.Add(new());strip.ColumnDefinitions.Add(new(){Width=GridLength.Auto});
        previous.MinWidth=next.MinWidth=40;previous.Click+=(_,_)=>SelectedIndex=Math.Max(0,SelectedIndex-1);next.Click+=(_,_)=>SelectedIndex=Math.Min(Items.Count-1,SelectedIndex+1);
        headerScroll.Content=headers;Grid.SetColumn(headerScroll,1);Grid.SetColumn(next,2);strip.Children.Add(previous);strip.Children.Add(headerScroll);strip.Children.Add(next);headers.SizeChanged+=(_,_)=>Navigation();headerScroll.SizeChanged+=(_,_)=>Navigation();headerScroll.ViewChanged+=(_,_)=>Navigation();heading.Children.Add(strip);Grid.SetColumn(rightHeader,1);heading.Children.Add(rightHeader);Children.Add(heading);
        Grid.SetRow(page,1);Children.Add(page);
        Items.CollectionChanged+=(_,_)=>Render(true);
    }
    private void Navigation(){bool overflow=headerScroll.ScrollableWidth>1;previous.Visibility=next.Visibility=overflow?Visibility.Visible:Visibility.Collapsed;previous.IsEnabled=SelectedIndex>0;next.IsEnabled=SelectedIndex<Items.Count-1;}
    private void RefreshPage()=>page.Content=displayed?.Content;
    private void Render(bool rebuildHeaders=false)
    {
        var nextPage=SelectedItem;
        if(!ReferenceEquals(displayed,nextPage)){if(displayed!=null)displayed.Changed-=RefreshPage;page.Content=null;displayed=nextPage;if(displayed!=null)displayed.Changed+=RefreshPage;RefreshPage();}
        if(rebuildHeaders){headers.Children.Clear();for(int i=0;i<Items.Count;i++){int target=i;var button=new Button{Content=Items[i].Header,FontSize=22,MinHeight=48,Padding=new Thickness(0,8,4,8),Background=Ui.Brush(0,0,0,0),CornerRadius=new CornerRadius(0)};button.Click+=(_,_)=>SelectedIndex=target;headers.Children.Add(button);}}
        for(int i=0;i<headers.Children.Count;i++){var button=(Button)headers.Children[i];button.BorderThickness=new Thickness(0,0,0,i==SelectedIndex?3:0);button.BorderBrush=accent??AccentTheme.Brush;button.Opacity=i==SelectedIndex?1:.65;}
        Navigation();
    }
}
