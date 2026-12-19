namespace TouchAssistant.Native;

// Core checks link Settings.cs, whose legacy migration path asks the native
// input controller to restore its saved journal. The UI/native project is not
// part of this harness, so the migration call is a no-op here.
internal static class SystemInputControl
{
    public static void RestoreSaved(string directory) { }
}

// Diagnostics.Export.cs is shared with the app and references two native-only types.
// The core harness does not link the full native project, so provide the small
// surface needed for diagnostics serialization.
internal enum EdgeKind { Left, TopRight, Top, TopLeft, Right, BottomRight, Bottom, BottomLeft }

internal static class Win32
{
    internal readonly struct POINT
    {
        public POINT(int x, int y) { X = x; Y = y; }
        public int X { get; }
        public int Y { get; }
    }
    public static double Scale(POINT point) => 1;
}
