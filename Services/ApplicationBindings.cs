using System;
using System.Linq;
using System.Collections.Generic;
using TouchAssistant.Models;
using TouchAssistant.Native;
namespace TouchAssistant.Services;
internal static class ApplicationBindings
{
    private static uint lastPid;private static nint last;private static HashSet<string> targets=new();
    private static void Refresh(){var h=Win32.GetForegroundWindow();Win32.GetWindowThreadProcessId(h,out uint pid);if(h==0||pid==Environment.ProcessId||(h==last&&pid==lastPid))return;last=h;lastPid=pid;targets=WindowCatalog.TargetsForWindow(h);}
    public static bool Matches(string? target){if(string.IsNullOrWhiteSpace(target))return false;Refresh();return WindowCatalog.MatchesTarget(target,targets);}
    public static BallAppProfile? BallProfile(Settings settings)=>settings.BallApps.FirstOrDefault(p=>Matches(p.Target));
    public static List<GestureAction> BallGestures(Settings settings)=>BallProfile(settings)?.Gestures??settings.Gestures;
    internal static GestureAction BallGesture(Settings settings,Core.BallActionId action)=>BallGestures(settings)[(int)action];
    public static ArkProfile Ark(Settings settings)=>settings.ArkProfiles.FirstOrDefault(p=>Matches(p.Target))??settings.ArkProfiles[0];
    public static ArkOptions ArkOptions(Settings settings)=>Ark(settings).Options!;
    public static DialSettings Dial(Settings settings)=>settings.DialApps.FirstOrDefault(p=>Matches(p.Target))?.Options??settings.Dial;
    public static BottomAppProfile? BottomProfile(Settings settings)=>settings.BottomApps.FirstOrDefault(p=>Matches(p.Target));
    public static MultiTouchSettings Gestures(Settings settings)=>settings.GestureApps.FirstOrDefault(p=>Matches(p.Target))?.Options??settings.MultiTouch;
    public static GestureAction Bottom(Settings settings)=>settings.EdgeGestures[2];
    public static Dictionary<string,GestureAction> Indicator(Settings settings)=>settings.IndicatorActions;
    public static GamepadLayout Layout(GamepadSettings settings){var bound=settings.Layouts.FirstOrDefault(p=>Matches(p.Target));if(bound!=null)return bound;var selected=settings.Layouts[settings.ActiveLayout];return string.IsNullOrEmpty(selected.Target)?selected:settings.Layouts.FirstOrDefault(p=>string.IsNullOrEmpty(p.Target))??selected;}
}
