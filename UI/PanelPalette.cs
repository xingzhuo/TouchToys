using System;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Media;
using TouchAssistant.Models;
namespace TouchAssistant.UI;
internal static class PanelPalette
{
    static readonly Windows.UI.ViewManagement.UISettings system=new();
    static readonly string[] colors={"SystemAccentColor","SystemAccentColorLight1","SystemAccentColorLight2","SystemAccentColorLight3","SystemAccentColorDark1","SystemAccentColorDark2","SystemAccentColorDark3"};
    static readonly string[] brushes={"AppAccentBrush","AccentFillColorDefaultBrush","AccentFillColorSecondaryBrush","AccentFillColorTertiaryBrush","SliderTrackValueFill","ToggleSwitchFillOn"};
    static readonly System.Runtime.CompilerServices.ConditionalWeakTable<FrameworkElement,object> applied=new();
    internal static Windows.UI.Color Accent(Settings settings,string group)=>settings.MaterialFor(group)==PanelMaterial.Mica?system.GetColorValue(Windows.UI.ViewManagement.UIColorType.Accent):AccentTheme.Color;
    internal static void Apply(FrameworkElement root,Settings settings,string group){
        if(settings.MaterialFor(group)!=PanelMaterial.Mica){if(applied.Remove(root)){foreach(var key in colors)root.Resources.Remove(key);foreach(var key in brushes)root.Resources.Remove(key);}return;}
        applied.GetOrCreateValue(root);var color=Accent(settings,group);foreach(var key in colors){var name=key.Replace("SystemAccentColor","Accent");root.Resources[key]=Enum.TryParse<Windows.UI.ViewManagement.UIColorType>(name,out var type)?system.GetColorValue(type):color;}var brush=root.Resources.TryGetValue("AppAccentBrush",out var old)&&old is SolidColorBrush existing?existing:new SolidColorBrush(color);brush.Color=color;foreach(var key in brushes)root.Resources[key]=brush;
    }
}
