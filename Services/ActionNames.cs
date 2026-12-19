using TouchAssistant.Models;
namespace TouchAssistant.Services;
internal static class ActionNames
{
    public static string Icon(GestureAction a)=>a.Kind==ActionKind.BuiltIn?a.Command switch{
        "Gamepad"=>"\uECE9","ControlCenter"=>"\uE713","TouchKeyboard"=>"\uE765","Touchpad" or "SystemTouchpad"=>"\uEFA5",
        "VirtualDial"=>"\uE958","ArkToggle" or "ArkOn" or "ArkOff"=>"\uECA5","BallToggle"=>"\uEA3A",
        "Stage"=>"\uE90C","Overview"=>"\uE90E","AppSettings"=>"\uE713",_=>""}:"";
    public static string Describe(GestureAction a) => a.Kind==ActionKind.Launch?DescribeCore(a):Localization.T(DescribeCore(a));
    private static string DescribeCore(GestureAction a) => a.Kind switch {
        ActionKind.Keys => a.Keys.Count == 0 ? "未设置快捷键" : KeyCatalog.Format(a.Keys),
        ActionKind.None => "未绑定",
        ActionKind.Launch => InstalledApps.DisplayName(a.Command)??(System.Uri.TryCreate(a.Command,System.UriKind.Absolute,out var uri)&&!uri.IsFile?a.Command:System.IO.Path.GetFileNameWithoutExtension(a.Command)),
        _ => a.Command switch {
            "ControlCenter" => "控制中心", "TouchKeyboard" => "切换触摸键盘", "Touchpad" => "切换 TT触摸板", "SystemTouchpad" => "切换系统原生触摸板", "TaskView" => "任务视图", "Stage" => "侧边任务列表", "Overview" => "后台任务列表",
            "NextApp" => "下个应用", "PreviousApp" => "上个应用", "Gamepad" => "虚拟摇杆和按钮", "StartMenu" => "开始菜单", "Desktop" => "显示桌面", "NotificationCenter" => "通知中心",
            "Wheel" => "切换环形菜单", "Move" => "移动圆点", "AppSettings" => "应用设置", "VirtualDial" => "虚拟 Dial",
            "ArkOn" => "打开方舟", "ArkOff" => "关闭方舟", "ArkToggle" => "切换方舟", "ArkMenu" => "随行气泡", "ArkMove" => "移动方舟", "BallToggle" => "切换圆点", _ => a.Command
        }
    };
}

