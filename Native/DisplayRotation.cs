using System;
using System.Runtime.InteropServices;

namespace TouchAssistant.Native;

internal static class DisplayRotation
{
    [StructLayout(LayoutKind.Sequential, CharSet = CharSet.Unicode)] private struct DeviceMode
    {
        [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 32)] public string device;
        public ushort spec, driver, size, extra; public uint fields;
        public int x, y; public uint orientation, fixedOutput;
        public short color, duplex, resolution, tt, collate;
        [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 32)] public string form;
        public ushort logPixels; public uint bits, width, height, flags, frequency, icmMethod, icmIntent, media, dither, reserved1, reserved2, panWidth, panHeight;
    }
    [StructLayout(LayoutKind.Sequential, CharSet = CharSet.Unicode)] private struct MonitorInfoEx
    {
        public int size; public Win32.RECT monitor, work; public uint flags;
        [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 32)] public string device;
    }
    [DllImport("user32", CharSet = CharSet.Unicode)] private static extern bool EnumDisplaySettings(string device, int mode, ref DeviceMode value);
    [DllImport("user32", CharSet = CharSet.Unicode)] private static extern int ChangeDisplaySettingsEx(string device, ref DeviceMode value, nint hwnd, uint flags, nint param);
    [DllImport("user32", CharSet = CharSet.Unicode)] private static extern bool GetMonitorInfo(nint monitor, ref MonitorInfoEx info);
    public static void Rotate(nint hwnd, Action<string> notice)
    {
        Win32.GetWindowRect(hwnd, out var rect); var monitor = Win32.MonitorFromPoint(new(rect.Left + rect.Width / 2, rect.Top + rect.Height / 2), 2);
        var info = new MonitorInfoEx { size = Marshal.SizeOf<MonitorInfoEx>(), device = "" };
        if (!GetMonitorInfo(monitor, ref info)) return;
        var mode = new DeviceMode { size = (ushort)Marshal.SizeOf<DeviceMode>(), device = "", form = "" };
        if (!EnumDisplaySettings(info.device, -1, ref mode)) return;
        (mode.width, mode.height) = (mode.height, mode.width); mode.orientation = (mode.orientation + 1) % 4; mode.fields = 0x80 | 0x80000 | 0x100000;
        if (ChangeDisplaySettingsEx(info.device, ref mode, 0, 2, 0) != 0 || ChangeDisplaySettingsEx(info.device, ref mode, 0, 0, 0) != 0) notice("显示器不支持此旋转方向。");
    }
}
