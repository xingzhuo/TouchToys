using System;
namespace TouchAssistant.Core;

[Flags]
internal enum CenterState
{
    None=0, Audio=1, Brightness=2, Media=4, Wifi=8, Bluetooth=16, Energy=32,
    Flight=64, Hotspot=128, Single=256, Rotation=512, Stage=1024, Top=2048,
    Upper=4096, Bottom=8192, Guard=16384, Ark=32768, Ball=65536, Dial=131072,
    Touchpad=262144, Gamepad=524288, Global=1048576, Power=2097152,
    Network=Wifi|Bluetooth|Flight|Hotspot,
    System=Audio|Brightness|Media|Network|Energy|Power,
    Settings=Stage|Top|Upper|Bottom|Guard|Ark|Ball|Touchpad|Gamepad|Global,
    All=System|Settings|Single|Rotation|Dial
}

internal static class CenterRefreshRouting
{
    internal const int FlightRead=128, HotspotRead=256, WifiChanged=512, BluetoothChanged=1024;
    internal static int ActionReads(CenterState state) =>
        ((state&CenterState.Flight)!=0?FlightRead:0)|((state&CenterState.Hotspot)!=0?HotspotRead:0);
    internal static CenterState NativeEvents(int flags) =>
        ((flags&1)!=0?CenterState.Audio:0)|((flags&2)!=0?CenterState.Media:0)|
        ((flags&4)!=0?CenterState.Energy|CenterState.Rotation:0);
    internal static CenterState SettingsDelta(CenterState before,CenterState after)=>(before^after)&CenterState.Settings;
}
