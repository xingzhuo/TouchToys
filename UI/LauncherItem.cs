using System.ComponentModel;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Media;
using TouchAssistant.Models;
using TouchAssistant.Services;

namespace TouchAssistant.UI;

public sealed class LauncherItem : INotifyPropertyChanged
{
    public LauncherEntry Entry { get; }
    public string Name => Entry.Name;
    public string Target => Entry.Target;
    public string FallbackGlyph => !string.IsNullOrWhiteSpace(Entry.IconGlyph)?Entry.IconGlyph:(Entry.Keys?.Count??0)>0?"\uE765":"\uE71D";
    public ImageSource? Icon { get; private set; }
    public Visibility FallbackVisibility => Icon == null ? Visibility.Visible : Visibility.Collapsed;
    public Visibility DeleteVisibility { get; private set; } = Visibility.Collapsed;
    public Visibility SelectionVisibility { get; private set; } = Visibility.Collapsed;
    private bool selected, hover, pressed;
    private static readonly PropertyChangedEventArgs OutlineChanged=new(nameof(SelectionVisibility)),DeleteChanged=new(nameof(DeleteVisibility)),
        IconChanged=new(nameof(Icon)),FallbackChanged=new(nameof(FallbackVisibility)),GlyphChanged=new(nameof(FallbackGlyph));
    private void RefreshOutline() { var next=selected||hover||pressed?Visibility.Visible:Visibility.Collapsed;if(next==SelectionVisibility)return;SelectionVisibility=next;PropertyChanged?.Invoke(this,OutlineChanged); }
    public void SetSelected(bool value) { selected = value; RefreshOutline(); }
    public void SetHover(bool value) { hover = value; RefreshOutline(); }
    public void SetPressed(bool value) { pressed = value; RefreshOutline(); }
    public event PropertyChangedEventHandler? PropertyChanged;
    public LauncherItem(LauncherEntry entry) => Entry = entry;
    private readonly record struct IconKey(string Path,string Target,string Glyph);
    private System.Threading.Tasks.Task? iconLoad;private IconKey iconKey;
    public System.Threading.Tasks.Task LoadIconAsync(){var key=new IconKey(Entry.IconPath,Target,FallbackGlyph);if(iconLoad!=null&&iconKey==key)return iconLoad;iconKey=key;return iconLoad=LoadIconCoreAsync(key);}
    private async System.Threading.Tasks.Task LoadIconCoreAsync(IconKey key)
    {
        using var activity=Ui.EnterHostWork();if(activity==null)return;
        var loaded = !string.IsNullOrWhiteSpace(key.Path)?await LauncherIcons.LoadAsync(key.Path):!string.IsNullOrWhiteSpace(key.Target)?await LauncherIcons.LoadAsync(key.Target):null;
        if(iconKey!=key||Ui.HostExitStarted)return;
        bool fallbackChanged=(Icon==null)!=(loaded==null);
        if(!ReferenceEquals(Icon,loaded)){Icon=loaded;PropertyChanged?.Invoke(this,IconChanged);}
        if(fallbackChanged)PropertyChanged?.Invoke(this,FallbackChanged);
        PropertyChanged?.Invoke(this,GlyphChanged);
    }
    public void SetEditing(bool editing) { var next=editing?Visibility.Visible:Visibility.Collapsed;if(next==DeleteVisibility)return;DeleteVisibility=next;PropertyChanged?.Invoke(this,DeleteChanged); }
}
