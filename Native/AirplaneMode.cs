using System;
using System.Runtime.InteropServices;

namespace TouchAssistant.Native;

// Optional Windows RadioManagement COM compatibility adapter. This is not a public SDK
// contract; callers must handle unavailable/denied access and keep the Settings fallback.
internal static class AirplaneMode
{
    [ComImport, Guid("581333F6-28DB-41BE-BC7A-FF201F12F3F6")] private class RadioManagementApi { }
    [ComImport, Guid("DB3AFBFB-08E6-46C6-AA70-BF9A34C30AB7"), InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
    private interface IRadioManager
    {
        [PreserveSig] int IsRMSupported(out int supported);
        [PreserveSig] int GetUIRadioInstances(out nint instances);
        [PreserveSig] int GetSystemRadioState(out int radiosEnabled, out int hardwareState, out int reason);
        [PreserveSig] int SetSystemRadioState(int radiosEnabled);
    }
    private static T Use<T>(Func<IRadioManager, T> action)
    {
        var manager = (IRadioManager)new RadioManagementApi();
        try { Marshal.ThrowExceptionForHR(manager.IsRMSupported(out int supported)); if (supported == 0) throw new NotSupportedException(); return action(manager); }
        finally { Marshal.ReleaseComObject(manager); }
    }
    public static bool? Read()
    {
        try { return Use<bool?>(m => { Marshal.ThrowExceptionForHR(m.GetSystemRadioState(out int radios, out _, out _)); return radios is 0 or 1 ? radios == 0 : null; }); }
        catch { return null; }
    }
    public static bool Toggle()
    {
        try
        {
            return Use(m =>
            {
                Marshal.ThrowExceptionForHR(m.GetSystemRadioState(out int radios, out _, out _));
                if (radios is not (0 or 1)) return false;
                Marshal.ThrowExceptionForHR(m.SetSystemRadioState(radios == 0 ? 1 : 0)); return true;
            });
        }
        catch { return false; }
    }
}
