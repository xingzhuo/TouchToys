using System;
using System.Text.Json;

namespace TouchAssistant.Services;

internal static class FormalPackageIdentity
{
    // Each build embeds the release identity in the assembly. Never consult an adjacent
    // manifest/JSON file or use caller-supplied metadata to authorize process operations.
    private static readonly string? Family = ReadFamily();
    internal static bool Matches(string? installedFamily) =>
        Family != null && string.Equals(installedFamily, Family, StringComparison.Ordinal);

    private static string? ReadFamily()
    {
        try
        {
            using var stream = typeof(FormalPackageIdentity).Assembly.GetManifestResourceStream("TouchToys.StoreIdentity.json");
            if (stream == null) return null;
            using var json = JsonDocument.Parse(stream);
            return json.RootElement.TryGetProperty("PackageFamilyName", out var value) &&
                value.ValueKind == JsonValueKind.String && !string.IsNullOrWhiteSpace(value.GetString())
                ? value.GetString() : null;
        }
        catch (JsonException)
        {
            return null;
        }
    }
}
