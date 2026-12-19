#nullable enable
namespace TouchAssistant.Core;

// Ordinary buttons match the settings editor: an empty display caption uses the binding.
internal static class GamepadLabelPolicy
{
    internal static string Resolve(bool selector, bool directional, string? text, string? appearanceLabel, string? name,
        System.Func<string?> describeBinding)
    {
        if(selector)return text??"";
        string? caption=appearanceLabel??text;
        if(!string.IsNullOrWhiteSpace(caption))return caption;
        if(directional)return "";
        var binding=describeBinding();
        return !string.IsNullOrWhiteSpace(binding)?binding:name??"";
    }

    internal static float FitFontSize(float initial, float measured, float available)
        => measured > available && measured > 0
            ? System.Math.Clamp(initial * available / measured * .95f, 6f, initial)
            : initial;
}
