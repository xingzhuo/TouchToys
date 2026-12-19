using System;
using System.Diagnostics;
using System.Linq;
using System.Runtime.InteropServices;
using System.Threading.Tasks;
using System.Windows.Automation;
using TouchAssistant.Native;

namespace TouchAssistant.Services;

internal static class SystemSwitches
{
    [DllImport("user32", EntryPoint = "#2507")] private static extern bool SetAutoRotationOrdinal([MarshalAs(UnmanagedType.Bool)] bool enabled);
    public static async Task<bool> SetRotationLockAsync(bool locked)
    {
        try { if (SetAutoRotationOrdinal(!locked)) { await Task.Delay(200); if (ShellPreferences.Rotation.Locked == locked) return true; } } catch (EntryPointNotFoundException) { }
        // Some Windows builds omit the native setter. Use the actual Settings toggle,
        // never the per-process orientation preference or a fabricated local state.
        return await SetSettingsToggleAsync("ms-settings:display", locked, new[] { "旋转锁定", "Rotation lock", "旋轉鎖定" });
    }
    public static Task<bool> SetEnergySaverAsync(bool enabled) => SetSettingsToggleAsync("ms-settings:batterysaver", enabled,
        new[] { "始终使用节能模式", "始终使用节电模式", "Always use energy saver", "一律使用省電模式" });

    private static async Task<bool> SetSettingsToggleAsync(string uri, bool desired, string[] labels)
    {
        SystemControl.Launch(uri);
        // UIA work stays off the WinUI thread. Only a unique, exact labelled toggle in
        // SystemSettings may be touched; localization/layout changes fail explicitly.
        return await Task.Run(async () =>
        {
            for (int attempt = 0; attempt < 24; attempt++)
            {
                await Task.Delay(250);
                try
                {
                    foreach (var process in Process.GetProcessesByName("SystemSettings"))
                    {
                        using (process)
                        {
                            var window = AutomationElement.RootElement.FindFirst(TreeScope.Children, new PropertyCondition(AutomationElement.ProcessIdProperty, process.Id));
                            if (window == null) continue;
                            var controls = window.FindAll(TreeScope.Descendants, new PropertyCondition(AutomationElement.IsTogglePatternAvailableProperty, true));
                            var matches = controls.Cast<AutomationElement>().Where(element => labels.Any(label => string.Equals(element.Current.Name.Trim(), label, StringComparison.OrdinalIgnoreCase))).ToList();
                            if (matches.Count != 1 || !matches[0].Current.IsEnabled) continue;
                            var toggle = (TogglePattern)matches[0].GetCurrentPattern(TogglePattern.Pattern);
                            var wanted = desired ? ToggleState.On : ToggleState.Off;
                            if (toggle.Current.ToggleState != wanted) toggle.Toggle();
                            await Task.Delay(150); return toggle.Current.ToggleState == wanted;
                        }
                    }
                }
                catch (ElementNotAvailableException) { }
                catch (InvalidOperationException) { }
                catch (COMException) { }
            }
            return false;
        });
    }
}
