using System;
using System.Linq;
using System.Collections.Generic;
using System.IO;
using System.Text.Json;
using System.Text.Json.Nodes;
using System.Threading;
using TouchAssistant.Core;

namespace TouchAssistant.Models;

internal static class SystemIconFont
{
    internal const string Fluent = "Segoe Fluent Icons";
    internal const string Mdl2 = "Segoe MDL2 Assets";
    internal static readonly string Default = OperatingSystem.IsWindows() && !OperatingSystem.IsWindowsVersionAtLeast(10,0,22000) ? Mdl2 : Fluent;
    internal static readonly string[] Choices = Default == Mdl2 ? new[]{Mdl2,"Segoe UI Symbol"} : new[]{Fluent,Mdl2,"Segoe UI Symbol"};
    internal static string Resolve(string? font) => font is null or Fluent ? Default : font;
}

public enum PanelMaterial { Acrylic=0, Mica=1, Solid=5, LiquidGlass=7, FrostedGlass=8, CustomGlass=9 }
public enum ActionKind { None, BuiltIn, Launch, Keys }
public sealed class GestureAction
{
    public bool Enabled { get; set; } = true;
    public ActionKind Kind { get; set; }
    public string Command { get; set; } = "";
    public List<int> Keys { get; set; } = new();
    public string Icon { get; set; } = "";
    public string IconPath { get; set; } = "";
    public string IconFont { get; set; } = SystemIconFont.Fluent;
    public int AppearanceDestination { get; set; } = 3; // 1: sector, 2: center, 3: both, 0: neither
    public string Label { get; set; } = "";
    public string TextColor { get; set; } = "#FFFFFF";
    public double TextOpacity { get; set; } = .8;
    public static GestureAction BuiltIn(string command) => new() { Kind = ActionKind.BuiltIn, Command = command };
}
public sealed class LauncherEntry
{
    public string MatchTarget { get; set; } = "";
    public string Name { get; set; } = "应用";
    public string Target { get; set; } = "";
    public List<int> Keys { get; set; } = new();
    public string IconGlyph { get; set; } = "";
    public string IconPath { get; set; } = "";
}
public sealed class NativeGlassSettings
{
    public double BlurLod { get; set; } = 3;
    public double BlurMix { get; set; } = .35;
    public double RefractionDip { get; set; } = 18;
    public double Dispersion { get; set; } = .1;
    public double Transparency { get; set; } = .9;
    public string Tint { get; set; } = "#FFFFFF";
    public double Highlight { get; set; } = .35;
    public double Shadow { get; set; } = .2;
}

public sealed class Settings
{
    public string Language {get;set;}="system";
    public bool RunOnlyInTabletMode {get;set;}
    public bool ShowModeSwitchNotifications {get;set;}=true;
    public string PanelSolidColor {get;set;}="#202020";
    public int AppearanceColorMode {get;set;}
    public bool XboxDefaultsAdded {get;set;}
    public bool XboxPresetOptInMigrated {get;set;}
    public bool WheelConfirmWithA {get;set;}
    public string PanelTransition {get;set;}="Fade";
    public Dictionary<string,string> PanelTransitions {get;set;}=new(){{"Stage","Slide"}};
    public string TransitionFor(string group)=>PanelTransitions.TryGetValue(group,out var value)?value:PanelTransition;
    public int? NativeControlCenterMaterial { get; set; }
    public NativeGlassSettings CustomGlass { get; set; } = new();
    // Obsolete serialization fields: no runtime sampling loop consumes these.
    public bool GlassCustomSampleRate {get;set;}
    public int GlassSampleRate {get;set;}=10;
    public Dictionary<string,PanelMaterial> PanelMaterials {get;set;}=new();
    // Numeric legacy values migrate to Atrium presets. WinUI does not render
    // them: the managed compatibility UI uses the system acrylic fallback.
    public static PanelMaterial MigratePanelMaterial(PanelMaterial value)=>(int)value switch {0=>PanelMaterial.Acrylic,1=>PanelMaterial.Mica,5=>PanelMaterial.Solid,2 or 3 or 4 or 8=>PanelMaterial.FrostedGlass,6 or 7=>PanelMaterial.LiquidGlass,9=>PanelMaterial.CustomGlass,_=>PanelMaterial.Acrylic};
    public PanelMaterial NativeMaterialFor(string group)=>MigratePanelMaterial(PanelMaterials!=null&&PanelMaterials.TryGetValue(group,out var value)?value:PanelMaterial);
    // Atrium is a per-panel choice, never an inherited global capture request.
    // Preserve historical glass ordinals and expose one Atrium option using
    // LiquidGlass (7) for new selections once the actual backdrop is ready.
    public static bool SupportsAtrium(string group)=>group is "ControlCenter" or "Stage";
    public PanelMaterial? AtriumFor(string group){
        if(!SupportsAtrium(group)||PanelMaterials==null||!PanelMaterials.TryGetValue(group,out var value))return null;
        var material=MigratePanelMaterial(value);
        return material is PanelMaterial.LiquidGlass or PanelMaterial.FrostedGlass or PanelMaterial.CustomGlass?material:null;
    }
    internal PanelMaterial MaterialChoiceFor(string group,bool atriumAvailable)=>
        atriumAvailable&&AtriumFor(group) is {} selected?selected:MaterialFor(group);
    public PanelMaterial MaterialFor(string group)=>NativeMaterialFor(group) switch {PanelMaterial.LiquidGlass or PanelMaterial.FrostedGlass or PanelMaterial.CustomGlass=>PanelMaterial.Acrylic,var selected=>selected};
    public double ControlCenterCornerRadius {get;set;}=8;
    public int ColorModeFor(string group)=>AppearanceColorMode;
    public PanelMaterial PanelMaterial {get;set;}=PanelMaterial.Mica;
    public GamepadSettings Gamepad {get;set;}=new();
    public VirtualTouchpadSettings VirtualTouchpad {get;set;}=new();
    public MouseJoystickSettings MouseJoysticks {get;set;}=new();
    public int TouchKeyboardOpacity {get;set;}=100;
    public int TouchpadOpacity {get;set;}=100;
    public bool AutoTouchpadOpacity {get;set;}=true;
    public bool AutoNativeInputOpacity {get;set;}=true;
    public string NativeInputOpacityTarget {get;set;}="";
    public string TouchpadOpacityTarget {get;set;}="";
    public MultiTouchSettings MultiTouch {get;set;}=new(){EdgeEnabled=true};
    public TabletButtonSettings TabletButtons {get;set;}=new();
    public bool TabletBindingsMigrated {get;set;}
    public List<PhysicalKeyBinding> PhysicalKeys {get;set;}=new();
    public DialSettings Dial { get; set; } = new();
    public List<BallAppProfile> BallApps {get;set;}=new();
    public BallAppearance AppearanceForBall(BallAppProfile? profile) => profile?.Appearance ??
        new(BallSize,BallColor,Opacity,IdleSeconds,IdleOpacity,HoldSeconds,MoveOutline,MouseEnabled,BallShakeToClose);
    public void SetBallAppearance(BallAppProfile? profile,BallAppearance appearance)
    {
        appearance=appearance.Normalized();
        if(profile!=null){profile.Appearance=appearance;return;}
        (BallSize,BallColor,Opacity,IdleSeconds,IdleOpacity,HoldSeconds,MoveOutline,MouseEnabled,BallShakeToClose)=
            (appearance.Size,appearance.Color,appearance.Opacity,appearance.IdleSeconds,appearance.IdleOpacity,
             appearance.HoldSeconds,appearance.MoveOutline,appearance.MouseEnabled,appearance.ShakeToClose);
    }
    public List<DialAppProfile> DialApps {get;set;}=new();
    public List<BottomAppProfile> BottomApps {get;set;}=new(); // Retained for lossless migration, no longer used by edge gestures.
    public List<GestureAppProfile> GestureApps {get;set;}=new();
    public bool BallShakeToClose { get; set; } = true;
    public bool ArkShakeToClose { get; set; } = true;
    public bool BallEnabled { get; set; } = true;
    public bool WheelCenterHint { get; set; } = true;
    public bool WheelCancelOutside { get; set; }
    public double WheelCancelRadius { get; set; } = 2;
    public bool UseSystemAccent { get; set; } = true;
    public string AccentColor { get; set; } = "#0078D4";
    public bool ArkEnabled { get; set; }
    public double ArkSize { get; set; } = 58;
    public double ArkOpacity { get; set; } = 1;
    public double ArkIdleOpacity { get; set; } = .2;
    public double ArkIdleSeconds { get; set; } = 2;
    public double ArkHoldSeconds { get; set; } = .2;
    public bool ArkMoveOutline { get; set; } = true;
    public bool ArkMouseEnabled { get; set; } = true;
    public bool ArkFollow { get; set; } = true;
    public int? ArkX { get; set; }
    public int? ArkY { get; set; }
    public List<ArkProfile> ArkProfiles { get; set; } = new() { new() };
    public int SchemaVersion { get; set; }
    public double Opacity { get; set; } = 1;
    public double IdleSeconds { get; set; } = 2;
    public double IdleOpacity { get; set; } = .2;
    public double HoldSeconds { get; set; } = .2;
    public bool MoveOutline { get; set; } = true;
    public double LauncherSpacing {get;set;}=4;
    public double ControlCenterScale {get;set;} = 1;
    public int ControlCenterOpenCount {get;set;}
    public bool LauncherHintDismissed { get; set; }
    public bool MouseEnabled { get; set; } = true;
    public bool SingleTapMode { get; set; }
    public double BallSize { get; set; } = 58;
    public string BallColor { get; set; } = "#2A2F38";
    public bool EdgeSwitcherEnabled { get; set; } = true;
    public bool TopEdgeEnabled { get; set; } = true;
    public bool TopEdgeHintShown { get; set; }
    public bool ShowSystemStatusBadge { get; set; } = true;
    public double TopEdgeInset { get; set; } = 24;
    public double TopEdgeWidthPercent { get; set; } = 100d/3;
    public double TopEdgeHeight { get; set; } = 2;
    public double TopEdgeOpacity { get; set; } = 0;
    public double CompatibilityOpacity { get; set; } = 0;
    public double[]? CompatibilityRegionOpacity { get; set; }
    public double CompatibilityLeftWidth { get; set; } = 100d/3;
    public double CompatibilityRightWidth { get; set; } = 100d/3;
    public double CompatibilityTopHeight { get; set; } = GestureSettingsDefaults.CompatibilityTopDefaultDip;
    public double CompatibilityBottomHeight { get; set; } = GestureSettingsDefaults.CompatibilityBottomDefaultDip;
    public double RegionOpacity(int index) => CompatibilityRegionOpacity is {Length:5} a ? a[index] : index is 1 or 4 ? TopEdgeOpacity : 0;
    public void SetRegionOpacity(int index,double value) { CompatibilityRegionOpacity ??= Enumerable.Range(0,5).Select(RegionOpacity).ToArray(); CompatibilityRegionOpacity[index]=value; }
    public void SetAllRegionOpacity(double value) { CompatibilityOpacity=value; CompatibilityRegionOpacity=Enumerable.Repeat(value,5).ToArray(); }
    public bool BottomGesturesEnabled { get; set; }
    public bool ShowBottomIndicator { get; set; } = true;
    public bool CloseGuardEnabled { get; set; }
    public bool OverviewHintDismissed { get; set; }
    public int? BallX { get; set; }
    public int? BallY { get; set; }
    public List<GestureAction> Gestures { get; set; } = Defaults();
    public bool WheelMask {get;set;}
    public bool WheelMaskClock {get;set;}=true;
    public List<GestureAction> EdgeGestures { get; set; } = EdgeDefaults();
    public Dictionary<string,GestureAction> IndicatorActions {get;set;}=IndicatorDefaults();
    public static Dictionary<string,GestureAction> IndicatorDefaults()=>new(){["Up"]=GestureAction.BuiltIn("Overview"),["Left"]=GestureAction.BuiltIn("NextApp"),["Right"]=GestureAction.BuiltIn("PreviousApp"),["Tap"]=GestureAction.BuiltIn("StartMenu"),["DoubleTap"]=GestureAction.BuiltIn("Desktop"),["Down"]=new()};
    public List<LauncherEntry> Launchers { get; set; } = new();
    public static List<GestureAction> Defaults() => new()
    {
        GestureAction.BuiltIn("TaskView"), GestureAction.BuiltIn("ControlCenter"), GestureAction.BuiltIn("NextApp"), GestureAction.BuiltIn("AppSettings"),
        GestureAction.BuiltIn("Desktop"), GestureAction.BuiltIn("ArkToggle"), GestureAction.BuiltIn("PreviousApp"), GestureAction.BuiltIn("VirtualDial"),
        GestureAction.BuiltIn("ControlCenter"), new(), new(), GestureAction.BuiltIn("Move"), GestureAction.BuiltIn("Wheel")
    };
    // Left, top-right, bottom, right, top-left. Kept independent from the
    // recognizer so every edge can use the same action editor as the ball.
    public bool IsEdgeGroupEnabled(params int[] indices)=>indices.Any(i=>EdgeGestures[i].Enabled&&EdgeGestures[i].Kind!=ActionKind.None&&(i is 0 or 3||MultiTouch.EdgeEnabled));
    public void SetEdgeGroupEnabled(bool enable,params int[] indices)
    {
        // Enabling one edge must not revive other edges disabled by the shared master switch.
        if(enable&&indices.Any(i=>i is 1 or 2 or 4)&&!MultiTouch.EdgeEnabled){
            foreach(int i in new[]{1,2,4})if(!indices.Contains(i))EdgeGestures[i].Enabled=false;
            MultiTouch.EdgeEnabled=true;
        }
        foreach(int i in indices)EdgeGestures[i].Enabled=enable;
    }
    public static List<GestureAction> EdgeDefaults() => new()
    {
        new GestureAction{Kind=ActionKind.BuiltIn,Command="Stage",Enabled=false}, GestureAction.BuiltIn("ControlCenter"),
        new GestureAction{Kind=ActionKind.BuiltIn,Command="Overview",Enabled=false}, new GestureAction{Kind=ActionKind.BuiltIn,Command="NotificationCenter",Enabled=false}, new()
    };
    public void Normalize()
    {
        CustomGlass ??= new();
        PanelTransitions??=new();if(PanelTransition is not ("Fade" or "Slide"))PanelTransition="Fade";GlassSampleRate=Math.Clamp(GlassSampleRate,1,60);PanelMaterials??=new();AppearanceColorMode=Math.Clamp(AppearanceColorMode,0,2);ControlCenterCornerRadius=double.IsFinite(ControlCenterCornerRadius)?Math.Clamp(ControlCenterCornerRadius,0,64):8;
        PanelMaterial=MigratePanelMaterial(PanelMaterial);foreach(var group in PanelMaterials.Keys.ToArray())PanelMaterials[group]=MigratePanelMaterial(PanelMaterials[group]);
        ControlCenterScale=double.IsFinite(ControlCenterScale)?Math.Clamp(ControlCenterScale,.5,3):1;
        VirtualTouchpad??=new();VirtualTouchpad.MiddleActions??=VirtualTouchpadSettings.DefaultMiddleActions();foreach(var entry in VirtualTouchpadSettings.DefaultMiddleActions()){if(!VirtualTouchpad.MiddleActions.TryGetValue(entry.Key,out var action)||action==null)VirtualTouchpad.MiddleActions[entry.Key]=action=entry.Value;NormalizeAction(action);}VirtualTouchpad.GestureHoldSeconds=Clamp(VirtualTouchpad.GestureHoldSeconds,.1,3,.5);VirtualTouchpad.Gestures??=VirtualTouchpadSettings.DefaultGestures();foreach(var zoom in VirtualTouchpadSettings.DefaultGestures())if(!VirtualTouchpad.Gestures.Any(b=>b!=null&&b.Fingers==2&&b.Gesture==zoom.Gesture))VirtualTouchpad.Gestures.Add(zoom);VirtualTouchpad.Gestures.RemoveAll(b=>b==null||b.Fingers<2||b.Fingers>5||b.Gesture=="Custom"||!(MultiTouchSettings.Allowed(b.Fingers,b.Gesture)||(b.Fingers==2&&b.Gesture is "PinchIn" or "PinchOut")));var padUnique=new HashSet<string>();VirtualTouchpad.Gestures.RemoveAll(b=>!padUnique.Add($"{b.Fingers}:{b.Gesture}"));foreach(var binding in VirtualTouchpad.Gestures){binding.Action??=new();NormalizeAction(binding.Action);}VirtualTouchpad.IdleOpacity=Clamp(VirtualTouchpad.IdleOpacity,0,1,.4);VirtualTouchpad.RightJoystickSize=Clamp(VirtualTouchpad.RightJoystickSize,32,160,80);VirtualTouchpad.RightJoystickX=Clamp(VirtualTouchpad.RightJoystickX,0,900,90);VirtualTouchpad.RightJoystickY=Clamp(VirtualTouchpad.RightJoystickY,0,700,110);VirtualTouchpad.RightJoystickTap??=new();NormalizeAction(VirtualTouchpad.RightJoystickTap);VirtualTouchpad.JoystickSize=Clamp(VirtualTouchpad.JoystickSize,32,160,80);VirtualTouchpad.JoystickX=Clamp(VirtualTouchpad.JoystickX,0,900,270);VirtualTouchpad.JoystickY=Clamp(VirtualTouchpad.JoystickY,0,700,110);VirtualTouchpad.JoystickTap??=new();NormalizeAction(VirtualTouchpad.JoystickTap);VirtualTouchpad.MiddleWidth=Clamp(VirtualTouchpad.MiddleWidth,20,160,36);VirtualTouchpad.MiddleHeight=Clamp(VirtualTouchpad.MiddleHeight,24,120,64);VirtualTouchpad.Width=Clamp(VirtualTouchpad.Width,180,900,360);VirtualTouchpad.Height=Clamp(VirtualTouchpad.Height,140,700,260);VirtualTouchpad.Opacity=Clamp(VirtualTouchpad.Opacity,0,1,.75);
        Gamepad??=new();Gamepad.LayoutSelector??=new(){Name="选择布局",Style="Rounded",Width=160,Height=48};Gamepad.EnsureLayouts();Gamepad.Controls??=new();Gamepad.Controls.RemoveAll(c=>c==null);if(Gamepad.Controls.Count>64)Gamepad.Controls.RemoveRange(64,Gamepad.Controls.Count-64);
        foreach(var control in Gamepad.Layouts.SelectMany(l=>l.Controls).Append(Gamepad.LayoutSelector)){if(control.DPad)control.Joystick=false;control.Opacity=Clamp(control.Opacity,0,1,1);control.IdleOpacity=Clamp(control.IdleOpacity,0,1,.45);if(string.IsNullOrWhiteSpace(control.BackgroundColor)||!System.Text.RegularExpressions.Regex.IsMatch(control.BackgroundColor,"^#[0-9a-fA-F]{6}$"))control.BackgroundColor="#141414";if(string.IsNullOrWhiteSpace(control.OutlineColor)||!System.Text.RegularExpressions.Regex.IsMatch(control.OutlineColor,"^#[0-9a-fA-F]{6}$"))control.OutlineColor="#FFFFFF";if(string.IsNullOrWhiteSpace(control.CenterColor)||!System.Text.RegularExpressions.Regex.IsMatch(control.CenterColor,"^#[0-9a-fA-F]{6}$"))control.CenterColor="#FFFFFF";control.Name??=control.DPad?"十字键":control.Joystick?"摇杆":"按钮";control.Size=Clamp(control.Size,control.Directional?48:20,400,control.Directional?180:72);control.Width=Clamp(control.Width<=0?control.Size:control.Width,control.Joystick?48:20,600,72);control.Height=Clamp(control.Height<=0?control.Size:control.Height,control.Joystick?48:20,400,72);control.CornerRadius=Clamp(control.CornerRadius,0,200,16);control.Icon??="";control.Text??="";control.Style=control.Style is "Circle" or "Square" or "Rounded"?control.Style:"Circle";control.Appearance??=new(){Label=control.Text,Icon=control.Icon,TextOpacity=.9};NormalizeAction(control.Appearance);control.Action??=new();NormalizeAction(control.Action);control.CenterTap??=new();control.CenterDoubleTap??=new();NormalizeAction(control.CenterTap);NormalizeAction(control.CenterDoubleTap);control.Directions??=GamepadControl.DefaultDirections();while(control.Directions.Count<8)control.Directions.Add(new());if(control.Directions.Count>8)control.Directions.RemoveRange(8,control.Directions.Count-8);for(int i=0;i<8;i++){control.Directions[i]??=new();NormalizeAction(control.Directions[i]);}}
        MultiTouch??=new(){EdgeEnabled=true};NormalizeMultiTouch(MultiTouch);
        TabletButtons??=new();TabletButtons.Normalize();foreach(var binding in TabletButtons.Actions.Values)NormalizeAction(binding);
        PhysicalKeys??=new();PhysicalKeys.RemoveAll(x=>x==null);if(PhysicalKeys.Count==0){PhysicalKeys.Add(new(){Name="双击电源按键",Keys=new(){PhysicalKeyBinding.PowerKey,PhysicalKeyBinding.PowerKey}});PhysicalKeys.Add(new(){Name="三击电源按键",Keys=new(){PhysicalKeyBinding.PowerKey,PhysicalKeyBinding.PowerKey,PhysicalKeyBinding.PowerKey}});PhysicalKeys.Add(new(){Name="电源按键 + 音量+",Keys=new(){PhysicalKeyBinding.PowerKey,0xAF}});PhysicalKeys.Add(new(){Name="电源按键 + 音量-",Keys=new(){PhysicalKeyBinding.PowerKey,0xAE}});}if(!XboxDefaultsAdded){XboxDefaultsAdded=true;PhysicalKeys.Add(PhysicalKeyBinding.CreateXboxWheelPreset());}foreach(var key in PhysicalKeys){key.HoldSeconds=Clamp(key.HoldSeconds,.2,5,.6);if(key.Source is not ("Keyboard" or "Other" or "Xbox" or "PenTail"))key.Source="Keyboard";if(key.PenGesture is not ("Click" or "DoubleClick" or "LongPress"))key.PenGesture="Click";if(key.XboxTrigger is not ("Press" or "LongPress" or "DoubleClick"))key.XboxTrigger="Press";key.GamepadButtons&=0x3F3FF;key.Name??="实体按键";key.Keys??=new();key.Action??=new();NormalizeAction(key.Action);}
        if(!PhysicalKeys.Any(b=>b.IsXboxWheelPreset)){
            // Existing localized names are used only to identify legacy data.
            // Ambiguous duplicates and renamed custom bindings are left alone.
            var legacy=PhysicalKeys.Where(b=>b.IsLegacyXboxWheelPreset).Take(2).ToArray();
            if(legacy.Length==1)legacy[0].PresetId=PhysicalKeyBinding.XboxWheelPresetId;
        }
        if(!XboxPresetOptInMigrated){
            foreach(var binding in PhysicalKeys.Where(b=>b.IsUntouchedXboxWheelPreset))binding.Action.Enabled=false;
            XboxPresetOptInMigrated=true;
        }
        if(!TabletBindingsMigrated){foreach(var old in PhysicalKeys.Where(b=>b.Action.Enabled&&b.Keys.Contains(PhysicalKeyBinding.PowerKey))){int slot=old.Keys.Contains(0xAF)?12:old.Keys.Contains(0xAE)?13:old.Keys.Count(k=>k==PhysicalKeyBinding.PowerKey)==3?2:1;if(old.Action.Kind!=ActionKind.None&&TabletButtons.Actions[slot.ToString()].Kind==ActionKind.None)TabletButtons.Actions[slot.ToString()]=old.Action;}TabletBindingsMigrated=true;}
        GestureApps??=new();GestureApps.RemoveAll(p=>p==null);foreach(var p in GestureApps){p.Name??="应用";p.Target??="";p.Options??=new();NormalizeMultiTouch(p.Options);}
        MouseJoysticks??=new();MouseJoysticks.Pointer??=new();MouseJoysticks.RightDrag??=new();
        if(!MouseJoysticks.Migrated){MouseJoysticks.Pointer.Enabled=VirtualTouchpad.Enabled&&VirtualTouchpad.JoystickEnabled;MouseJoysticks.RightDrag.Enabled=VirtualTouchpad.Enabled&&VirtualTouchpad.RightJoystickEnabled;MouseJoysticks.Pointer.Size=VirtualTouchpad.JoystickSize;MouseJoysticks.RightDrag.Size=VirtualTouchpad.RightJoystickSize;MouseJoysticks.Pointer.Tap=VirtualTouchpad.JoystickTap;MouseJoysticks.RightDrag.Tap=VirtualTouchpad.RightJoystickTap;MouseJoysticks.Migrated=true;}
        foreach(var j in new[]{MouseJoysticks.Pointer,MouseJoysticks.RightDrag}){j.Size=Clamp(j.Size,32,160,80);j.Opacity=Clamp(j.Opacity,0,1,.75);j.Tap??=new();NormalizeAction(j.Tap);}
        Dial??=new();if(SchemaVersion<10&&Dial.OuterColor=="#5A5A5E"&&Dial.InnerColor=="#19191C"){Dial.OuterColor="#000000";Dial.InnerColor="#3A3A3A";}NormalizeDial(Dial);
        DialApps??=new();DialApps.RemoveAll(x=>x==null);foreach(var p in DialApps){p.Name??="应用";p.Target??="";p.Options??=new();NormalizeDial(p.Options);}
        BottomApps??=new();BottomApps.RemoveAll(x=>x==null);foreach(var p in BottomApps){p.Name??="应用";p.Target??="";p.Bottom??=GestureAction.BuiltIn("Overview");NormalizeAction(p.Bottom);p.Indicator??=IndicatorDefaults();foreach(var pair in IndicatorDefaults()){if(!p.Indicator.TryGetValue(pair.Key,out var a)||a==null)p.Indicator[pair.Key]=a=pair.Value;NormalizeAction(a);}}
        bool upgradeArkColors = SchemaVersion < 9;
        Opacity = Clamp(Opacity, 0, 1, 1); IdleOpacity = Clamp(IdleOpacity, 0, 1, .2);
        BallSize = Clamp(BallSize, 40, 128, 58);
        BallColor = NormalizeColor(BallColor, "#2A2F38");
        if (SchemaVersion < 6 && Gestures?.Count == 11 && HoldSeconds == 1.5) HoldSeconds = .1;
        if (SchemaVersion < 7)
        {
            EdgeGestures = EdgeDefaults();
            if (!EdgeSwitcherEnabled) EdgeGestures[0] = new();
            if (!TopEdgeEnabled) EdgeGestures[1] = new();
            if (BottomGesturesEnabled) EdgeGestures[2] = GestureAction.BuiltIn("Overview");
        }
        SchemaVersion = 11;
        LauncherSpacing=Clamp(LauncherSpacing,0,20,4);
        WheelCancelRadius = Clamp(WheelCancelRadius, 1, 6, 2);
        TopEdgeInset = Clamp(TopEdgeInset, 0, 64, 0);
        TopEdgeWidthPercent = Clamp(TopEdgeWidthPercent,1,50,100d/3);
        TopEdgeHeight = Clamp(TopEdgeHeight,1,64,2);
        TopEdgeOpacity = Clamp(TopEdgeOpacity,0,1,0);
        CompatibilityOpacity=Clamp(CompatibilityOpacity,0,1,0);
        if(CompatibilityRegionOpacity is not {Length:5}) { CompatibilityOpacity=TopEdgeOpacity; CompatibilityRegionOpacity=new[]{0d,TopEdgeOpacity,0d,0d,TopEdgeOpacity}; }
        for(int i=0;i<5;i++) CompatibilityRegionOpacity[i]=Clamp(CompatibilityRegionOpacity[i],0,1,0);
        CompatibilityLeftWidth=Clamp(CompatibilityLeftWidth,5,50,100d/3);
        CompatibilityRightWidth=Clamp(CompatibilityRightWidth,5,50,100d/3);
        CompatibilityTopHeight=Clamp(CompatibilityTopHeight,GestureSettingsDefaults.CompatibilityHeightMinDip,GestureSettingsDefaults.CompatibilityHeightMaxDip,GestureSettingsDefaults.CompatibilityTopDefaultDip);
        CompatibilityBottomHeight=Clamp(CompatibilityBottomHeight,GestureSettingsDefaults.CompatibilityHeightMinDip,GestureSettingsDefaults.CompatibilityHeightMaxDip,GestureSettingsDefaults.CompatibilityBottomDefaultDip);
        PanelSolidColor=NormalizeColor(PanelSolidColor,"#202020");
        AccentColor = NormalizeColor(AccentColor, "#0078D4");
        ArkSize = Clamp(ArkSize, 40, 128, 58); ArkOpacity = Clamp(ArkOpacity, 0, 1, 1); ArkIdleOpacity = Clamp(ArkIdleOpacity, 0, 1, .2);
        ArkIdleSeconds = Clamp(ArkIdleSeconds, 0, 10, 2); ArkHoldSeconds = Clamp(ArkHoldSeconds, 0, 3, .2);
        ArkProfiles ??= new(); ArkProfiles.RemoveAll(x => x == null); if (ArkProfiles.Count == 0) ArkProfiles.Add(new());
        ArkProfiles[0].Target = "";
        foreach (var profile in ArkProfiles) {
            profile.Options??=new(){ArkEnabled=ArkEnabled,ArkSize=ArkSize,ArkOpacity=ArkOpacity,ArkIdleOpacity=ArkIdleOpacity,ArkIdleSeconds=ArkIdleSeconds,ArkHoldSeconds=ArkHoldSeconds,ArkMoveOutline=ArkMoveOutline,ArkMouseEnabled=ArkMouseEnabled,ArkFollow=ArkFollow,ArkX=ArkX,ArkY=ArkY,ArkShakeToClose=ArkShakeToClose};
            var o=profile.Options;o.ArkSize=Clamp(o.ArkSize,40,128,58);o.ArkOpacity=Clamp(o.ArkOpacity,0,1,1);o.ArkIdleOpacity=Clamp(o.ArkIdleOpacity,0,1,.2);o.ArkIdleSeconds=Clamp(o.ArkIdleSeconds,0,10,2);o.ArkHoldSeconds=Clamp(o.ArkHoldSeconds,0,3,.2);

            profile.Follow ??= ArkFollow;
            profile.Name ??= "配置"; profile.Target ??= ""; profile.Color = NormalizeColor(profile.Color, "#30343B");
            if (upgradeArkColors) profile.BubbleColor = profile.Color;
            profile.BubbleColor = NormalizeColor(profile.BubbleColor, profile.Color);
            profile.Opacity = Clamp(profile.Opacity, 0, 1, 1); profile.BubbleOpacity = Clamp(profile.BubbleOpacity, 0, 1, 1);
            profile.Buttons ??= new(); profile.Buttons.RemoveAll(x => x == null);
            profile.Tap ??= GestureAction.BuiltIn("ArkMenu"); profile.Hold ??= GestureAction.BuiltIn("ArkMove");
            profile.DoubleTap ??= new(); profile.TripleTap ??= new(); profile.Drag ??= GestureAction.BuiltIn("ArkMove");
            foreach (var action in new[] { profile.Tap, profile.DoubleTap, profile.TripleTap, profile.Drag, profile.Hold }) NormalizeAction(action);
            foreach (var bubble in profile.Buttons) { bubble.Action ??= new(); NormalizeAction(bubble.Action); bubble.X = Clamp(bubble.X, -10000, 10000, 0); bubble.Y = Clamp(bubble.Y, -10000, 10000, 0); }
        }
        IdleSeconds = Clamp(IdleSeconds, 0, 3, 2); HoldSeconds = Clamp(HoldSeconds, 0, 3, .2);
        Gestures ??= Defaults(); Launchers ??= new();
        BallApps??=new();BallApps.RemoveAll(p=>p==null);foreach(var profile in BallApps){profile.Name??="应用";profile.Target??="";profile.Appearance=profile.Appearance?.Normalized();profile.Gestures??=Defaults();while(profile.Gestures.Count<GestureSettingsDefaults.BallActionCount)profile.Gestures.Add(Defaults()[profile.Gestures.Count]);if(profile.Gestures.Count>GestureSettingsDefaults.BallActionCount)profile.Gestures.RemoveRange(GestureSettingsDefaults.BallActionCount,profile.Gestures.Count-GestureSettingsDefaults.BallActionCount);for(int i=0;i<GestureSettingsDefaults.BallActionCount;i++){profile.Gestures[i]??=new();NormalizeAction(profile.Gestures[i]);}}
        EdgeGestures ??= EdgeDefaults();
        IndicatorActions??=IndicatorDefaults();
        foreach(var pair in IndicatorDefaults()){if(!IndicatorActions.TryGetValue(pair.Key,out var binding)||binding==null)IndicatorActions[pair.Key]=binding=pair.Value;NormalizeAction(binding);}
        while (Gestures.Count < GestureSettingsDefaults.BallActionCount) Gestures.Add(Defaults()[Gestures.Count]);
        if (Gestures.Count > GestureSettingsDefaults.BallActionCount) Gestures.RemoveRange(GestureSettingsDefaults.BallActionCount, Gestures.Count - GestureSettingsDefaults.BallActionCount);
        while (EdgeGestures.Count < 5) EdgeGestures.Add(EdgeDefaults()[EdgeGestures.Count]);
        if (EdgeGestures.Count > 5) EdgeGestures.RemoveRange(5, EdgeGestures.Count - 5);
        for (int i = 0; i < Gestures.Count; i++) { Gestures[i] ??= new(); Gestures[i].Keys ??= new(); Gestures[i].Command ??= ""; if (!Enum.IsDefined(Gestures[i].Kind)) Gestures[i].Kind = ActionKind.None; }
        foreach (var gesture in Gestures) {
            NormalizeAction(gesture);
            gesture.Icon ??= ""; if (gesture.Icon.Length > 2) gesture.Icon = "";
            gesture.IconPath ??= ""; gesture.Label ??= "";
            if (gesture.Label.Length > 20) gesture.Label = gesture.Label[..20];
            if (gesture.IconFont is not ("Segoe Fluent Icons" or "Segoe MDL2 Assets" or "Segoe UI Symbol")) gesture.IconFont = "Segoe Fluent Icons";
        }
        for (int i = 0; i < EdgeGestures.Count; i++) EdgeGestures[i] ??= new();
        foreach (var gesture in EdgeGestures) {
            NormalizeAction(gesture);
            gesture.Keys ??= new(); gesture.Command ??= ""; gesture.Icon ??= ""; gesture.IconPath ??= ""; gesture.Label ??= "";
            if (!Enum.IsDefined(gesture.Kind)) gesture.Kind = ActionKind.None;
        }
        Launchers.RemoveAll(x => x == null || (string.IsNullOrWhiteSpace(x.Target) && (x.Keys == null || x.Keys.Count == 0)));
    }
    public static string NormalizeColor(string? value, string fallback) => value?.Length == 7 && value[0] == '#' && int.TryParse(value.AsSpan(1), System.Globalization.NumberStyles.HexNumber, null, out _) ? value.ToUpperInvariant() : fallback;
    private static void NormalizeMultiTouch(MultiTouchSettings options)
    {
        options.MatchStrictness=Clamp(options.MatchStrictness,30,90,60);if(options.GestureSchema<1){if(!options.EdgeEnabledWasSet)options.EdgeEnabled=options.EdgeEnabled||options.Enabled;options.GestureSchema=1;}options.MaxSpacing=Clamp(options.MaxSpacing,40,3000,800);options.HoldSeconds=Clamp(options.HoldSeconds,.1,3,.2);
        options.Bindings??=new();options.Bindings.RemoveAll(b=>b==null||b.Fingers<1||b.Fingers>GestureSettingsDefaults.MaxTouchContacts||!MultiTouchSettings.Allowed(b.Fingers,b.Gesture));
        var unique=new HashSet<string>();options.Bindings.RemoveAll(b=>b.Gesture!="Custom"&&!unique.Add($"{b.Fingers}:{b.Gesture}"));
        foreach(var binding in options.Bindings){binding.Points??=new();binding.Points=binding.Points.FindAll(p=>double.IsFinite(p.X)&&double.IsFinite(p.Y));if(binding.Points.Count>512)binding.Points=binding.Points.GetRange(0,512);binding.Paths??=new();binding.Paths=binding.Paths.FindAll(p=>p!=null&&p.Count>0).GetRange(0,Math.Min(5,binding.Paths.FindAll(p=>p!=null&&p.Count>0).Count));foreach(var stroke in binding.Paths){stroke.RemoveAll(p=>p==null||!double.IsFinite(p.X)||!double.IsFinite(p.Y));if(stroke.Count>512)stroke.RemoveRange(512,stroke.Count-512);}binding.Action??=new();NormalizeAction(binding.Action);}
    }
    private static void NormalizeDial(DialSettings Dial)
    {
        Dial.Size=Clamp(Dial.Size,80,320,164);Dial.Opacity=Clamp(Dial.Opacity,0,1,1);Dial.IdleOpacity=Clamp(Dial.IdleOpacity,0,1,.35);Dial.IdleSeconds=Clamp(Dial.IdleSeconds,0,10,3);Dial.HoldSeconds=Clamp(Dial.HoldSeconds,.1,3,.2);
        Dial.OuterColor=NormalizeColor(Dial.OuterColor,"#000000");Dial.InnerColor=NormalizeColor(Dial.InnerColor,"#3A3A3A");
        Dial.Sensitivity=Clamp(Dial.Sensitivity,.05,4,1);Dial.Tap??=new(){Kind=ActionKind.Keys,Keys=new(){0xAD}};Dial.DoubleTap??=new();NormalizeAction(Dial.Tap);NormalizeAction(Dial.DoubleTap);
        Dial.Tools??=DialTool.Defaults();Dial.Tools.RemoveAll(x=>x==null);if(Dial.Tools.Count>360)Dial.Tools.RemoveRange(360,Dial.Tools.Count-360);
        foreach(var tool in Dial.Tools){tool.Tap??=System.Text.Json.JsonSerializer.Deserialize(System.Text.Json.JsonSerializer.SerializeToUtf8Bytes(Dial.Tap,SettingsJsonContext.Default.GestureAction),SettingsJsonContext.Default.GestureAction)!;NormalizeAction(tool.Tap);tool.Name??="";if(tool.Preset=="Undo"&&tool.Name=="撤销 / 重做")tool.Name="撤销";tool.Preset??="Custom";tool.Clockwise??=new();tool.CounterClockwise??=new();NormalizeAction(tool.Clockwise);NormalizeAction(tool.CounterClockwise);}
        Dial.Tap=null; // Legacy global tap is read only for migration to per-tool bindings.
    }
    private static void NormalizeAction(GestureAction action) { if(action.Kind==ActionKind.BuiltIn&&action.Command is "PlayerToggle" or "PlayerBack" or "PlayerForward"){action.Kind=ActionKind.None;action.Command="";} action.AppearanceDestination=Math.Clamp(action.AppearanceDestination,0,3); action.TextColor = NormalizeColor(action.TextColor, "#FFFFFF"); action.TextOpacity = Clamp(action.TextOpacity, 0, 1, .8); action.Label ??= ""; action.Keys ??= new(); action.Command ??= ""; action.Icon ??= ""; action.IconPath ??= ""; }
    private static double Clamp(double n, double min, double max, double fallback) => double.IsFinite(n) ? Math.Clamp(n, min, max) : fallback;
}
public sealed class ArkBubble
{
    public bool Pinned { get; set; }
    public double X { get; set; }
    public double Y { get; set; }
    public int? FixedX { get; set; }
    public int? FixedY { get; set; }
    public GestureAction Action { get; set; } = new();
}
public sealed class ArkProfile
{
    public ArkOptions? Options {get;set;}
    public bool? Follow { get; set; }
    public bool AllPinned { get; set; }
    public string Name { get; set; } = "全局设置";
    public string Target { get; set; } = "";
    public string Color { get; set; } = "#30343B";
    public string BubbleColor { get; set; } = "#30343B";
    public double Opacity { get; set; } = 1;
    public double BubbleOpacity { get; set; } = 1;
    public GestureAction Tap { get; set; } = GestureAction.BuiltIn("ArkMenu");
    public GestureAction DoubleTap { get; set; } = new();
    public GestureAction TripleTap { get; set; } = new();
    public GestureAction Drag { get; set; } = GestureAction.BuiltIn("ArkMove");
    public GestureAction Hold { get; set; } = GestureAction.BuiltIn("ArkMove");
    public List<ArkBubble> Buttons { get; set; } = DefaultButtons();
    public static List<ArkBubble> DefaultButtons() {
        var result = new List<ArkBubble>(); int[] keys = { 0x43, 0x56, 0x41, 0x5A, 0x59, 0x0D };
        for (int i = 0; i < keys.Length; i++) result.Add(new() { X = i % 2 == 0 ? -145 : 70, Y = (i / 2 - 1) * 58, Action = new() { Kind = ActionKind.Keys, Keys = i == 5 ? new() { keys[i] } : new() { 0x11, keys[i] } } });
        return result;
    }
}
[Flags]
internal enum SettingsChangeScope
{
    None=0,Gamepad=1,Touchpad=2,Badge=4,Other=8,
    GestureRelay=16,PhysicalInput=32,Chassis=64,Ball=128,Ark=256,Dial=512,
    All=Gamepad|Touchpad|Badge|Other|GestureRelay|PhysicalInput|Chassis|Ball|Ark|Dial
}

// Compare the actual persisted UTF-8 property values, not caller guesses,
// mutable object identities or hashes. Unclassified/schema/order changes
// always take the old broad path; no extra serialization per subscriber.
internal static class SettingsChangeDetection
{
    internal const int BaselineLimit=1024*1024;
    internal static SettingsChangeScope Compare(byte[]? previous,byte[] current)
    {
        if(previous==null||previous.Length>BaselineLimit||current.Length>BaselineLimit)return SettingsChangeScope.All;
        try{
            var a=new Utf8JsonReader(previous);var b=new Utf8JsonReader(current);
            if(!a.Read()||!b.Read()||a.TokenType!=JsonTokenType.StartObject||b.TokenType!=JsonTokenType.StartObject)return SettingsChangeScope.All;
            SettingsChangeScope changed=SettingsChangeScope.None;
            while(a.Read()&&b.Read()){
                if(a.TokenType==JsonTokenType.EndObject&&b.TokenType==JsonTokenType.EndObject)
                    return a.Read()||b.Read()||changed==SettingsChangeScope.None?SettingsChangeScope.All:changed;
                if(a.TokenType!=JsonTokenType.PropertyName||b.TokenType!=JsonTokenType.PropertyName||!a.ValueSpan.SequenceEqual(b.ValueSpan))return SettingsChangeScope.All;
                var scope=ScopeOf(b);
                if(!a.Read()||!b.Read())return SettingsChangeScope.All;
                int startA=(int)a.TokenStartIndex,startB=(int)b.TokenStartIndex;
                a.Skip();b.Skip();
                var oldValue=previous.AsSpan(startA,(int)a.BytesConsumed-startA);
                var newValue=current.AsSpan(startB,(int)b.BytesConsumed-startB);
                if(!oldValue.SequenceEqual(newValue)){
                    changed|=scope;
                    if(changed==SettingsChangeScope.All)return changed;
                }
            }
        }catch(JsonException){}
        return SettingsChangeScope.All;
    }
    private static SettingsChangeScope ScopeOf(Utf8JsonReader property)
    {
        if(property.ValueTextEquals("Gamepad"u8))return SettingsChangeScope.Gamepad;
        if(property.ValueTextEquals("VirtualTouchpad"u8))return SettingsChangeScope.Touchpad;
        if(property.ValueTextEquals("ShowSystemStatusBadge"u8))return SettingsChangeScope.Badge;
        if(property.ValueTextEquals("MultiTouch"u8)||property.ValueTextEquals("GestureApps"u8)||property.ValueTextEquals("EdgeGestures"u8))return SettingsChangeScope.GestureRelay;
        if(property.ValueTextEquals("PhysicalKeys"u8))return SettingsChangeScope.PhysicalInput;
        if(property.ValueTextEquals("TabletButtons"u8))return SettingsChangeScope.Chassis;
        if(property.ValueTextEquals("BallEnabled"u8)||property.ValueTextEquals("BallX"u8)||property.ValueTextEquals("BallY"u8)||
           property.ValueTextEquals("Gestures"u8)||property.ValueTextEquals("BallApps"u8))return SettingsChangeScope.Ball;
        if(property.ValueTextEquals("ArkProfiles"u8))return SettingsChangeScope.Ark;
        if(property.ValueTextEquals("Dial"u8)||property.ValueTextEquals("DialApps"u8))return SettingsChangeScope.Dial;
        // Unknown fields (including shared appearance and safety policy)
        // intentionally force reconciliation of every consumer.
        if(property.ValueTextEquals("CloseGuardEnabled"u8)||property.ValueTextEquals("Launchers"u8)||
           property.ValueTextEquals("LauncherHintDismissed"u8)||property.ValueTextEquals("ControlCenterOpenCount"u8)||
           property.ValueTextEquals("LauncherSpacing"u8))return SettingsChangeScope.Other;
        return SettingsChangeScope.All;
    }
}

public sealed class SettingsStore : IDisposable
{
    private static readonly JsonSerializerOptions JsonOptions=SettingsJsonContext.Default.Options;
    public static string DirectoryPath => Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData), "TouchAssistant");
    public static string FilePath => Path.Combine(DirectoryPath, "settings.json");
    public Settings Value { get; private set; } = null!;
    public event Action? Changed;
    public event Action? Replaced;
#if DEBUG
    internal int DebugChangedSubscribers=>Changed?.GetInvocationList().Length??0;
    internal int DebugReplacedSubscribers=>Replaced?.GetInvocationList().Length??0;
    internal string[] DebugChangedTargets=>Changed?.GetInvocationList().Select(d=>d.Method.DeclaringType?.Name+"."+d.Method.Name).ToArray()??Array.Empty<string>();
#endif
    private byte[]? committedBytes;
    // Only meaningful during synchronous Changed delivery under writeGate.
    // Outside delivery, or on an unclassified change, preserve the broad path.
    internal SettingsChangeScope ChangeScope {get;private set;}=SettingsChangeScope.All;
    internal bool ChangesInclude(SettingsChangeScope scope)=>(ChangeScope&scope)!=0;
    private void PublishChanged(SettingsChangeScope scope)
    {
        var prior=ChangeScope;ChangeScope=scope;
        try{Changed?.Invoke();}
        catch{committedBytes=null;throw;} // next successful save must reconcile all subscribers
        finally{ChangeScope=prior;}
    }
    private void RememberCommit(byte[] bytes)=>committedBytes=bytes.Length<=SettingsChangeDetection.BaselineLimit?bytes:null;
    private readonly string directory;
    private FileStream? legacyOwner;
    internal bool OwnsExclusiveLegacyWriter=>legacyOwner!=null&&!legacyOwner.SafeFileHandle.IsClosed&&!legacyOwner.SafeFileHandle.IsInvalid;
    private readonly object writeGate=new();
    private int writeClosing;
    private readonly bool readOnlyPresentation;
    private readonly TouchAssistant.Native.NativeSettingsClient? native;
    private TouchAssistant.Native.NativeSettingsClient.Snapshot? snapshot;
    internal Guid NativeRevision=>snapshot?.Revision??Guid.Empty;
    internal bool HasUnsavedNativeChanges=>native!=null&&baseline!=null&&!JsonNode.DeepEquals(baseline,Model(Value));
    private JsonObject? baseline;
    private JsonObject Model(Settings settings)=>JsonSerializer.SerializeToNode(settings,JsonOptions)!.AsObject();
    private FileStream AcquireWriter(){
        Directory.CreateDirectory(directory);
        return new FileStream(DataFile+".writer.lock",FileMode.OpenOrCreate,FileAccess.ReadWrite,FileShare.None);
    }
    private void RequireWritable(){
        if(readOnlyPresentation)throw new InvalidOperationException("Overlay presentation settings are read-only.");
    }
    private void SaveNative(Settings settings,bool import=false,bool replaceAll=false){
        if(native==null||snapshot==null||baseline==null)throw new IOException("Native settings connection unavailable");
        var current=Model(settings);
        var merged=TouchAssistant.Native.NativeSettingsClient.Merge(snapshot.Document,baseline,current);
        if(!import&&JsonNode.DeepEquals(merged,snapshot.Document))return;
        var latest=native.Read();
        Guid revision;
        if(import||replaceAll){
            // Whole-model operations require the exact original view.
            if(latest.Revision!=snapshot.Revision||!JsonNode.DeepEquals(latest.Document,snapshot.Document))
                throw new IOException("Settings changed elsewhere; reopen settings before replacing them.");
            revision=native.Write(latest.Revision,merged,import);
        }else{
            if(!TouchAssistant.Native.NativeSettingsClient.TryRebase(snapshot.Document,merged,latest.Document,out var rebased))
                throw new IOException("The same settings changed elsewhere; reopen settings before saving.");
            revision=JsonNode.DeepEquals(rebased,latest.Document)?latest.Revision:native.Write(latest.Revision,rebased);
        }
        // Keep the raw view corresponding to the displayed model, not unseen
        // concurrent edits. A later edit to an unseen changed field must
        // still conflict, even after a disjoint edit succeeds.
        snapshot=new(revision,merged);baseline=current;
    }
    private string DataFile => Path.Combine(directory, "settings.json");
    public SettingsStore(string? storageDirectory = null, bool nativeWriter=false)
        :this(storageDirectory,nativeWriter,storageDirectory==null){}
    internal SettingsStore(TouchAssistant.Native.NativeSettingsClient client,bool isolatedManual=false,bool readOnlyPresentation=false){
        if(readOnlyPresentation&&!isolatedManual)throw new ArgumentException("Presentation requires isolated settings scope.");
        this.readOnlyPresentation=readOnlyPresentation;
        directory=isolatedManual?Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData),"TouchToysNativeDev","ManualTest"):DirectoryPath;
        native=client;InitializeNative(allowInitialize:!isolatedManual);
    }
    private void InitializeNative(bool allowInitialize=true){
        snapshot=native!.Read();
        Value=snapshot.Document.Deserialize(SettingsJsonContext.Default.Settings)??throw new IOException("Native settings snapshot is empty");
        Value.Normalize();
        if(snapshot.Document.Count==0){
            if(!allowInitialize)throw new IOException("Isolated native settings are not initialized.");
            var defaults=Model(Value);
            var revision=native.Write(snapshot.Revision,defaults);
            snapshot=new(revision,defaults);
        }
        baseline=Model(Value);
    }
    internal SettingsStore(string? storageDirectory, bool nativeWriter,bool exclusiveLegacy)
    {
        directory = storageDirectory ?? DirectoryPath;
        if(nativeWriter){
            if(storageDirectory!=null)throw new ArgumentException("Native settings requires the shared user store");
            native=new TouchAssistant.Native.NativeSettingsClient();InitializeNative();return;
        }
        // Retain production legacy ownership for the model lifetime.
        if(exclusiveLegacy)legacyOwner=AcquireWriter();
        try{
        if(storageDirectory==null&&!File.Exists(Path.Combine(directory,"settings.json"))){
            string legacy=Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData),"TouchAssistant");
            if(File.Exists(Path.Combine(legacy,"settings.json"))){try{TouchAssistant.Native.SystemInputControl.RestoreSaved(legacy);}catch(Exception e){TouchAssistant.Services.Diagnostics.Error(e,"Migration.NativeInputRestore");}Directory.CreateDirectory(directory);
                string icons=Path.Combine(legacy,"Icons"),newIcons=Path.Combine(directory,"Icons");
                if(Directory.Exists(icons)){Directory.CreateDirectory(newIcons);foreach(string file in Directory.EnumerateFiles(icons)){string dest=Path.Combine(newIcons,Path.GetFileName(file));if(!File.Exists(dest))File.Copy(file,dest,false);}}
                string json=File.ReadAllText(Path.Combine(legacy,"settings.json"));
                json=json.Replace(JsonSerializer.Serialize(legacy+Path.DirectorySeparatorChar).Trim('"'),JsonSerializer.Serialize(directory+Path.DirectorySeparatorChar).Trim('"'),StringComparison.OrdinalIgnoreCase);
                File.WriteAllText(Path.Combine(directory,"settings.migration.tmp"),json);File.Move(Path.Combine(directory,"settings.migration.tmp"),Path.Combine(directory,"settings.json"));}
        }
        try { LoadLocalSettings(); }
        catch (Exception e) when (e is IOException or JsonException or UnauthorizedAccessException) {
            Value = new();
            if(e is JsonException){
                try{
                    var attributes=File.GetAttributes(DataFile);
                    if((attributes&(FileAttributes.Directory|FileAttributes.ReparsePoint))==0){
                        var backup=DataFile+".corrupt-"+DateTime.UtcNow.ToString("yyyyMMddTHHmmssfffZ")+".json";
                        File.Copy(DataFile,backup,false);
                        TouchAssistant.Services.Diagnostics.State("Settings.Load","Corrupt settings preserved at "+backup);
                    }
                }catch(Exception backupError){TouchAssistant.Services.Diagnostics.Error(backupError,"Settings.CorruptBackup");}
            }
            if(e is not FileNotFoundException and not DirectoryNotFoundException)TouchAssistant.Services.Diagnostics.Error(e,"Settings.Load");
        }
        Value.Normalize();
        }catch{legacyOwner?.Dispose();legacyOwner=null;throw;}
    }
    private enum StartupSnapshot { ReadOnly }
    // Inspect a point-in-time copy without ever acquiring the live writer.
    internal static SettingsStore OpenStartupSnapshot(string storageDirectory)=>new(storageDirectory,StartupSnapshot.ReadOnly);
    private SettingsStore(string snapshotDirectory,StartupSnapshot mode)
    {
        directory=snapshotDirectory;
        readOnlyPresentation=mode==StartupSnapshot.ReadOnly;
        try{LoadLocalSettings();}
        catch(Exception error) when(error is IOException or JsonException or UnauthorizedAccessException or System.Security.SecurityException){Value=new();}
        Value.Normalize();
    }
    private static readonly System.Text.UTF8Encoding StrictUtf8=new(false,true);
    private void LoadLocalSettings(){
        var bytes=File.ReadAllBytes(DataFile);
        var json=bytes.AsSpan();
        // Preserve the old File.ReadAllText BOM detection and replacement
        // decoding for legacy/non-UTF8 files. Normal UTF8 needs no UTF16 copy.
        bool legacyBom=json.StartsWith(new byte[]{0xff,0xfe})||json.StartsWith(new byte[]{0xfe,0xff})||
                       json.StartsWith(new byte[]{0,0,0xfe,0xff});
        if(!legacyBom){
            if(json.StartsWith(new byte[]{0xef,0xbb,0xbf}))json=json[3..];
            bool valid=true;
            try{_ = StrictUtf8.GetCharCount(json);}
            catch(System.Text.DecoderFallbackException){valid=false;}
            if(valid){
                Value=JsonSerializer.Deserialize(json,SettingsJsonContext.Default.Settings)??new();
                if(json.Length<=SettingsChangeDetection.BaselineLimit)
                    RememberCommit(json.Length==bytes.Length?bytes:json.ToArray());
                return;
            }
        }
        using var stream=new MemoryStream(bytes,false);
        using var reader=new StreamReader(stream,System.Text.Encoding.UTF8,true);
        var text=reader.ReadToEnd();
        Value=JsonSerializer.Deserialize(text,SettingsJsonContext.Default.Settings)??new();
        if(text.Length<=SettingsChangeDetection.BaselineLimit)RememberCommit(System.Text.Encoding.UTF8.GetBytes(text));
    }
    // Transactions include their synchronous notifications. Closing
    // rejects new admissions before waiting for the current transaction.
    // Never release the lifetime writer from inside its own notification.
    private void Write(Action action){
        if(Volatile.Read(ref writeClosing)!=0)throw new ObjectDisposedException(nameof(SettingsStore));
        lock(writeGate){
            if(Volatile.Read(ref writeClosing)!=0)throw new ObjectDisposedException(nameof(SettingsStore));
            RequireWritable();action();
        }
    }
    private bool RetireWrites(bool releaseOwner,bool requireOwner,int milliseconds){
        Interlocked.Exchange(ref writeClosing,1);
        if(Monitor.IsEntered(writeGate)||!Monitor.TryEnter(writeGate,milliseconds))return false;
        try{
            var owner=legacyOwner;
            if(owner==null)return !requireOwner;
            var handle=owner.SafeFileHandle;
            if(handle.IsClosed||handle.IsInvalid)return false;
            if(!releaseOwner)return true;
            owner.Dispose();
            if(!handle.IsClosed)return false;
            legacyOwner=null;return true;
        }finally{Monitor.Exit(writeGate);}
    }
    internal bool CloseWrites(int milliseconds=2000)=>RetireWrites(false,true,milliseconds);
    internal bool StopForHostExit(bool requireOwner=false,int milliseconds=2000)=>RetireWrites(true,requireOwner,milliseconds);
    public void Dispose(){
        if(!StopForHostExit())TouchAssistant.Services.Diagnostics.Error(new TimeoutException("Settings writer retirement unconfirmed; owner retained."),"Settings.WriterExit");
    }
    public void Save()=>Write(()=>SaveCore(false));
    internal void SaveForExternalChange()=>Write(()=>SaveCore(true));
    private void SaveCore(bool forceAll)
    {
        Value.Normalize();
        if(native!=null){SaveNative(Value);PublishChanged(SettingsChangeScope.All);return;}
        using var writer=legacyOwner==null?AcquireWriter():null;
        string temporary = DataFile + ".tmp";
        var bytes=JsonSerializer.SerializeToUtf8Bytes(Value,JsonOptions);
        var scope=forceAll?SettingsChangeScope.All:SettingsChangeDetection.Compare(committedBytes,bytes);
        File.WriteAllBytes(temporary,bytes);
        File.Move(temporary, DataFile, true);
        RememberCommit(bytes);
        NotifyNative();
        PublishChanged(scope);
    }
    public void RestoreDefaults(bool preserveLaunchers=false)=>Write(()=>{
        var launchers=preserveLaunchers?Value.Launchers:new List<LauncherEntry>();var defaults=new Settings{Launchers=launchers};defaults.Normalize();
        if(native!=null){SaveNative(defaults,replaceAll:true);Value=defaults;Replaced?.Invoke();PublishChanged(SettingsChangeScope.All);return;}
        committedBytes=null;Value=defaults;Replaced?.Invoke();SaveCore(true);
    });
    private void NotifyNative()
    {
        if (string.Equals(directory, DirectoryPath, StringComparison.OrdinalIgnoreCase))
            TouchAssistant.Native.NativeSettingsSignal.Notify();
    }
    public string StorageDirectory=>directory;
    public void Import(Settings settings)=>Write(()=>
    {
        settings.Normalize();
        if(native!=null){SaveNative(settings,true);Value=settings;Replaced?.Invoke();PublishChanged(SettingsChangeScope.All);return;}
        using var writer=legacyOwner==null?AcquireWriter():null;
        if(File.Exists(DataFile))File.Copy(DataFile,Path.Combine(directory,"settings.before-import-"+DateTime.Now.ToString("yyyyMMdd-HHmmss-fff")+".json"),false);
        string temporary=DataFile+".tmp";
        var bytes=JsonSerializer.SerializeToUtf8Bytes(settings,JsonOptions);File.WriteAllBytes(temporary,bytes);
        File.Move(temporary,DataFile,true);RememberCommit(bytes);NotifyNative();Value=settings;try{Replaced?.Invoke();}catch{committedBytes=null;throw;}PublishChanged(SettingsChangeScope.All);
    });
}

public sealed class DialSettings
{
    public double Sensitivity {get;set;}=1;
    public bool RotationSound {get;set;}
    public bool MouseEnabled { get; set; } = true;
    public double Size { get; set; }=164;
    public double Opacity { get; set; }=1;
    public double IdleOpacity { get; set; }=.35;
    public double IdleSeconds { get; set; }=3;
    public double HoldSeconds { get; set; }=.2;
    public string OuterColor { get; set; }="#000000";
    public string InnerColor { get; set; }="#3A3A3A";
    public bool MoveOutline { get; set; }=true;
    public bool CenterToolHint { get; set; }=true;
    public bool ShakeToClose { get; set; }=true;
    public int? X { get; set; }
    public int? Y { get; set; }
    [System.Text.Json.Serialization.JsonIgnore(Condition=System.Text.Json.Serialization.JsonIgnoreCondition.WhenWritingNull)]
    public GestureAction? Tap { get; set; }
    public GestureAction DoubleTap { get; set; }=new();
    public List<DialTool> Tools { get; set; }=DialTool.Defaults();
}
public sealed class DialTool
{
    public string Name { get; set; }="新工具";
    public string Preset { get; set; }="Custom";
    public GestureAction? Tap { get; set; }
    public GestureAction Clockwise { get; set; }=new();
    public GestureAction CounterClockwise { get; set; }=new();
    public string RotationHint(int direction,string? boundName=null)
    {
        var action=direction>0?Clockwise:CounterClockwise;
        if(!string.IsNullOrWhiteSpace(action.Label))return action.Label;
        return Preset switch {"Volume"=>direction>0?"音量+":"音量-","Scroll"=>direction>0?"向下滚动":"向上滚动","Zoom"=>direction>0?"放大":"缩小","Undo"=>direction>0?"重做":"撤销",_=>boundName??Name};
    }
    public static List<DialTool> Defaults()=>new(){new(){Name="音量",Preset="Volume"},new(){Name="滚动",Preset="Scroll"},new(){Name="缩放",Preset="Zoom"},new(){Name="撤销",Preset="Undo"}};
}


public sealed class MultiTouchSettings
{
    public static readonly string[] Gestures={"Tap","DoubleTap","TripleTap","Hold","Up","Down","Left","Right","Custom"};
    public bool Enabled {get;set;}
    public bool HoldOnRelease {get;set;}=true;
    public int GestureSchema {get;set;}
    private bool edgeEnabled;
    internal bool EdgeEnabledWasSet {get;private set;}
    public bool EdgeEnabled {get=>edgeEnabled;set{edgeEnabled=value;EdgeEnabledWasSet=true;}}
    public bool EdgeCompatibilityMode {get;set;}=true;
    // Legacy JSON keys remain readable/writable for migration. This release
    // has only the compatibility recognizer and transparent edge-strip path.
    // An imported false value must not select the removed privileged relay.
    public bool TransparentEdgeMode {get=>true;set{}}
    public bool GlobalCompatibilityMode {get=>true;set{}}
    public static bool Allowed(int fingers,string kind)=>Array.Exists(Gestures,g=>g==kind)&&(fingers!=1||kind is "Hold" or "Custom");
    public double MatchStrictness {get;set;}=60;
    public double MaxSpacing {get;set;}=800;
    public double HoldSeconds {get;set;}=.2;
    public List<MultiTouchBinding> Bindings {get;set;}=new();
}
public sealed class GesturePoint {public double X {get;set;} public double Y {get;set;} public GesturePoint(){} public GesturePoint(double x,double y){X=x;Y=y;}}
public sealed class MultiTouchBinding
{
    public string Name {get;set;}="自定义形状";
    public List<GesturePoint> Points {get;set;}=new();
    public List<List<GesturePoint>> Paths {get;set;}=new();
    public int Fingers {get;set;}=2;
    public string Gesture {get;set;}="Tap";
    public GestureAction Action {get;set;}=new();
}

public sealed class PhysicalKeyBinding
{
    internal bool HasActiveAction=>Action.Enabled&&Action.Kind!=ActionKind.None;
    internal bool HasActiveXboxAction=>Source=="Xbox"&&GamepadButtons!=0&&HasActiveAction;
    internal const string XboxWheelPresetId="xbox-wheel";
    private const string XboxWheelPresetLabel="XBOX手柄环形菜单";
    private const uint XboxWheelDefaultChord=0x30300;
    [System.Text.Json.Serialization.JsonIgnore(Condition=System.Text.Json.Serialization.JsonIgnoreCondition.WhenWritingNull)] public string? PresetId {get;set;}
    internal bool IsXboxWheelPreset=>Source=="Xbox"&&PresetId==XboxWheelPresetId;
    internal bool IsLegacyXboxWheelPreset=>string.IsNullOrEmpty(PresetId)&&Source=="Xbox"&&
        (Name==XboxWheelPresetLabel||Name=="Xbox 环形菜单")&&Action.Kind==ActionKind.BuiltIn&&Action.Command=="Wheel";
    internal bool IsUntouchedXboxWheelPreset=>(IsXboxWheelPreset||IsLegacyXboxWheelPreset)&&
        GamepadButtons==XboxWheelDefaultChord&&XboxTrigger=="Press"&&HoldSeconds==.6&&!CancelOnRelease&&WheelConfirmWithA==null&&
        Action.Kind==ActionKind.BuiltIn&&Action.Command=="Wheel";
    internal static PhysicalKeyBinding CreateXboxWheelPreset()=>new(){PresetId=XboxWheelPresetId,Name=XboxWheelPresetLabel,
        Source="Xbox",GamepadButtons=XboxWheelDefaultChord,Action=new(){Kind=ActionKind.BuiltIn,Command="Wheel",Enabled=false}};
    public string Source {get;set;}="Keyboard";
    public uint GamepadButtons {get;set;}
    public string PenGesture {get;set;}="Click";
    public string XboxTrigger {get;set;}="Press";
    public double HoldSeconds {get;set;}=.6;
    public bool CancelOnRelease {get;set;}
    public bool? WheelConfirmWithA {get;set;}
    public const int PowerKey = 0x10000;
    public string Name {get;set;}="实体按键";
    public List<int> Keys {get;set;}=new();
    public GestureAction Action {get;set;}=new();
}

public sealed class GamepadShieldSettings
{
    public string Name {get;set;}="防误触区域";
    public bool Enabled {get;set;}
    public double Width {get;set;}=900;
    public double Height {get;set;}=360;
    public int? X {get;set;}
    public int? Y {get;set;}
}
public sealed class GamepadLayout
{
    public string Target {get;set;}="";
    [System.Text.Json.Serialization.JsonIgnore(Condition=System.Text.Json.Serialization.JsonIgnoreCondition.WhenWritingNull)]
    public GamepadShieldSettings? Shield {get;set;}=new();
    public List<GamepadShieldSettings>? Shields {get;set;}
    public bool ScanCodeInput {get;set;}
    public void NormalizeShields(){if(Shields==null)Shields=Shield==null?new():new(){Shield};Shield=null;Shields.RemoveAll(x=>x==null);if(Shields.Count>32)Shields.RemoveRange(32,Shields.Count-32);foreach(var area in Shields){area.Name??="防误触区域";area.Width=double.IsFinite(area.Width)?Math.Clamp(area.Width,100,3840):900;area.Height=double.IsFinite(area.Height)?Math.Clamp(area.Height,80,2160):360;}}
    public string Name {get;set;}="布局";
    public List<GamepadControl> Controls {get;set;}=new();
}
public sealed class GamepadSettings
{
    public bool AutoSwitchEnglish {get;set;}=true;
    public bool SlideInput {get;set;}=true;
    public bool FastRepeat {get;set;}=true;
    public bool ShowLayoutSelector {get;set;}
    public GamepadControl LayoutSelector {get;set;}=new(){Name="选择布局",Style="Rounded",Width=160,Height=48};
    public List<GamepadLayout> Layouts {get;set;}=new();
    public int ActiveLayout {get;set;}
    public void EnsureLayouts(){Layouts??=new();Layouts.RemoveAll(x=>x==null);if(Layouts.Count==0)Layouts.Add(new(){Name="默认布局",Controls=Controls??new()});ActiveLayout=Math.Clamp(ActiveLayout,0,Layouts.Count-1);foreach(var l in Layouts){l.Target??="";l.NormalizeShields();l.Name??="布局";l.Controls??=new();l.Controls.RemoveAll(c=>c==null);if(l.Controls.Count>64)l.Controls.RemoveRange(64,l.Controls.Count-64);}Controls??=new();Layouts[ActiveLayout].Controls=Controls;}
    public void SelectLayout(int index){EnsureLayouts();if(index<0||index>=Layouts.Count)return;ActiveLayout=index;Controls=Layouts[index].Controls;}
    public void AddLayout(string name,bool empty=false){EnsureLayouts();var original=Layouts[ActiveLayout];var layout=empty?new GamepadLayout{Shields=new(),Shield=null}:System.Text.Json.JsonSerializer.Deserialize<GamepadLayout>(System.Text.Json.JsonSerializer.Serialize(original))!;layout.Name=name;layout.Target="";Layouts.Add(layout);SelectLayout(Layouts.Count-1);}


    public bool Enabled {get;set;}
    public List<GamepadControl> Controls {get;set;}=new(){new(){Joystick=true,Name="摇杆",Size=180},new(){Name="按钮 1",Action=new(){Kind=ActionKind.Keys,Keys=new(){32}}},new(){Name="按钮 2",Action=new(){Kind=ActionKind.Keys,Keys=new(){69}}}};
}
public sealed class GamepadControl
{
    public string BackgroundColor {get;set;}="#141414";
    public string OutlineColor {get;set;}="#FFFFFF";
    public string CenterColor {get;set;}="#FFFFFF";
    public double Opacity {get;set;}=1;
    public double IdleOpacity {get;set;}=.45;
    public int WorkLeft {get;set;}
    public int WorkTop {get;set;}
    public int WorkWidth {get;set;}
    public int WorkHeight {get;set;}
    public GestureAction? Appearance {get;set;}
    [System.Text.Json.Serialization.JsonIgnore] public bool IsLayoutSelector {get;set;}
    public bool Joystick {get;set;}
    public bool DPad {get;set;}
    [System.Text.Json.Serialization.JsonIgnore] public bool Directional=>Joystick||DPad;
    public string Name {get;set;}="按钮";
    public double Size {get;set;}=72;
    public string Style {get;set;}="Circle";
    public double Width {get;set;}
    public double Height {get;set;}
    public double CornerRadius {get;set;}=16;
    public string Text {get;set;}="";
    public string Icon {get;set;}="";
    public int? X {get;set;}
    public int? Y {get;set;}
    public GestureAction Action {get;set;}=new();
    public GestureAction CenterTap {get;set;}=new();
    public GestureAction CenterDoubleTap {get;set;}=new();
    public List<GestureAction> Directions {get;set;}=DefaultDirections();
    public static List<GestureAction> DefaultDirections()=>new(){Keys(87),Keys(87,68),Keys(68),Keys(68,83),Keys(83),Keys(83,65),Keys(65),Keys(65,87)};
    private static GestureAction Keys(params int[] values)=>new(){Kind=ActionKind.Keys,Keys=new(values)};
}

public sealed class VirtualTouchpadSettings
{
    public Dictionary<string,GestureAction> MiddleActions {get;set;}=DefaultMiddleActions();
    public List<MultiTouchBinding> Gestures {get;set;}=DefaultGestures();
    public static List<MultiTouchBinding> DefaultGestures()=>new(){new(){Fingers=2,Gesture="PinchOut",Action=new(){Kind=ActionKind.Keys,Keys=new(){0x11,0x204}}},new(){Fingers=2,Gesture="PinchIn",Action=new(){Kind=ActionKind.Keys,Keys=new(){0x11,0x205}}}};
    public double GestureHoldSeconds {get;set;}=.5;
    public static Dictionary<string,GestureAction> DefaultMiddleActions()=>new(){
        ["Up"]=new(){Kind=ActionKind.Keys,Keys=new(){0x204}},["Down"]=new(){Kind=ActionKind.Keys,Keys=new(){0x205}},
        ["Tap"]=new(){Kind=ActionKind.Keys,Keys=new(){0x203}},["DoubleTap"]=new(),["TripleTap"]=new(),["Hold"]=new()};
    public double IdleOpacity {get;set;}=.4;
    public bool JoystickEnabled {get;set;}=true;
    public bool RightJoystickEnabled {get;set;}=true;
    public double RightJoystickSize {get;set;}=80;
    public double RightJoystickX {get;set;}=90;
    public double RightJoystickY {get;set;}=110;
    public GestureAction RightJoystickTap {get;set;}=new(){Kind=ActionKind.Keys,Keys=new(){0x202}};
    public bool ButtonsOnTop {get;set;} // Legacy setting retained for existing configurations.
    public string? ButtonPlacement {get;set;}
    public double MiddleWidth {get;set;}=36;
    public double MiddleHeight {get;set;}=64;
    [System.Text.Json.Serialization.JsonIgnore] public string EffectiveButtonPlacement=>ButtonPlacement is "Top" or "Bottom" or "Left" or "Right"?ButtonPlacement:ButtonsOnTop?"Top":"Bottom";
    public double JoystickSize {get;set;}=80;
    public double JoystickX {get;set;}=270;
    public double JoystickY {get;set;}=110;
    public GestureAction JoystickTap {get;set;}=new(){Kind=ActionKind.Keys,Keys=new(){0x201}};
    public bool ShakeToClose {get;set;}=true;
    public bool Enabled {get;set;}
    public double Width {get;set;}=360;
    public double Height {get;set;}=260;
    public double Opacity {get;set;}=.75;
    public int? X {get;set;}
    public int? Y {get;set;}
}

public sealed record BallAppearance(double Size=58,string Color="#2A2F38",double Opacity=1,double IdleSeconds=2,
    double IdleOpacity=.2,double HoldSeconds=.2,bool MoveOutline=true,bool MouseEnabled=true,bool ShakeToClose=true)
{
    internal BallAppearance Normalized()=>this with {
        Size=Bound(Size,40,128,58),Color=Settings.NormalizeColor(Color,"#2A2F38"),Opacity=Bound(Opacity,0,1,1),
        IdleSeconds=Bound(IdleSeconds,0,3,2),IdleOpacity=Bound(IdleOpacity,0,1,.2),HoldSeconds=Bound(HoldSeconds,0,3,.2)
    };
    private static double Bound(double n,double min,double max,double fallback)=>double.IsFinite(n)?Math.Clamp(n,min,max):fallback;
}
public sealed class BallAppProfile
{
    public string Name {get;set;}="应用";
    public string Target {get;set;}="";
    public List<GestureAction> Gestures {get;set;}=Settings.Defaults();
    // Legacy app bindings had gestures only. Keep their existing inherited style until edited.
    [System.Text.Json.Serialization.JsonIgnore(Condition=System.Text.Json.Serialization.JsonIgnoreCondition.WhenWritingNull)]
    public BallAppearance? Appearance {get;set;}
}
public sealed class DialAppProfile{public string Name {get;set;}="应用";public string Target {get;set;}="";public DialSettings Options {get;set;}=new();}
public sealed class BottomAppProfile{public string Name {get;set;}="应用";public string Target {get;set;}="";public GestureAction Bottom {get;set;}=GestureAction.BuiltIn("Overview");public Dictionary<string,GestureAction> Indicator {get;set;}=Settings.IndicatorDefaults();}

public sealed class GestureAppProfile {public string Name {get;set;}="应用";public string Target {get;set;}="";public MultiTouchSettings Options {get;set;}=new();}
public sealed class MouseJoystickSettings {public bool Migrated {get;set;} public MouseJoystickOptions Pointer {get;set;}=new();public MouseJoystickOptions RightDrag {get;set;}=new(){Tap=new(){Kind=ActionKind.Keys,Keys=new(){0x202}}};}
public sealed class MouseJoystickOptions {public bool Enabled {get;set;} public bool ShakeToClose {get;set;}=true; public int? X {get;set;} public int? Y {get;set;} public double Size {get;set;}=80;public double Opacity {get;set;}=.75;public GestureAction Tap {get;set;}=new(){Kind=ActionKind.Keys,Keys=new(){0x201}};}

public sealed class ArkOptions
{
    public bool ArkEnabled { get; set; }
    public double ArkSize { get; set; } = 58;
    public double ArkOpacity { get; set; } = 1;
    public double ArkIdleOpacity { get; set; } = .2;
    public double ArkIdleSeconds { get; set; } = 2;
    public double ArkHoldSeconds { get; set; } = .2;
    public bool ArkMoveOutline { get; set; } = true;
    public bool ArkMouseEnabled { get; set; } = true;
    public bool ArkFollow { get; set; } = true;
    public int? ArkX { get; set; }
    public int? ArkY { get; set; }
    public bool ArkShakeToClose {get;set;}=true;
}


[System.Text.Json.Serialization.JsonSourceGenerationOptions(WriteIndented=true,GenerationMode=System.Text.Json.Serialization.JsonSourceGenerationMode.Metadata)]
[System.Text.Json.Serialization.JsonSerializable(typeof(Settings))]
[System.Text.Json.Serialization.JsonSerializable(typeof(GestureAction))]
internal partial class SettingsJsonContext:System.Text.Json.Serialization.JsonSerializerContext {}
