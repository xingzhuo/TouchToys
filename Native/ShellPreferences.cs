using System;
using System.Runtime.InteropServices;

namespace TouchAssistant.Native;

internal static class ShellPreferences
{
    // SHELLSTATE is persisted as eight 32-bit fields, including its two bitfields.
    [StructLayout(LayoutKind.Sequential)]
    private struct ShellState { public uint Flags, Unused1, Unused2; public int Sort, Direction; public uint Version, Unused3, Flags2; }
    [DllImport("shell32")] private static extern void SHGetSetSettings(ref ShellState state, uint mask, [MarshalAs(UnmanagedType.Bool)] bool set);
    public static bool SingleClick
    {
        get { var state = new ShellState(); SHGetSetSettings(ref state, 0x80, false); return (state.Flags & 0x20) == 0; }
        set { var state = new ShellState(); SHGetSetSettings(ref state, 0x80, false); state.Flags = value ? state.Flags & ~0x20u : state.Flags | 0x20u; SHGetSetSettings(ref state, 0x80, true); }
    }
    [DllImport("user32")] private static extern bool GetAutoRotationState(out uint state);
    // Optional system export; never substitute per-process orientation preferences.
    [DllImport("user32", EntryPoint = "SetAutoRotation")] private static extern bool SetAutoRotation([MarshalAs(UnmanagedType.Bool)] bool enabled);
    public static (bool Supported, bool Locked) Rotation
    {
        get { try { return GetAutoRotationState(out uint state) ? ((state & 0xfc) == 0, (state & 1) != 0) : (false, false); } catch { return (false, false); } }
    }
    public static bool ToggleRotationLock()
    {
        var before = Rotation;
        if (!before.Supported) return false;
        try { return SetAutoRotation(before.Locked); }
        catch (EntryPointNotFoundException) { return false; }
    }
}
