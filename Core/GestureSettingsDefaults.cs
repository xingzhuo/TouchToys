namespace TouchAssistant.Core;

// Shared WinUI/native defaults. CMake checks these named integral definitions
// and generates their native projection; keep the setting keys and units stable.
internal static class GestureSettingsDefaults
{
    internal const int CompatibilityHeightMinDip = 1;
    internal const int CompatibilityHeightMaxDip = 128;
    internal const int CompatibilityTopDefaultDip = 3;
    internal const int CompatibilityBottomDefaultDip = 3;
    internal const int MaxTouchContacts = 5;
    internal const int BallDirectionCount = 8;
    internal const int BallActionCount = 13;
}

// The values are the existing JSON array positions (not a new serialization).
internal enum BallActionId
{
    None = -1,
    Up = 0,
    UpRight = 1,
    Right = 2,
    DownRight = 3,
    Down = 4,
    DownLeft = 5,
    Left = 6,
    UpLeft = 7,
    Tap = 8,
    DoubleTap = 9,
    TripleTap = 10,
    Drag = 11,
    Hold = 12
}

internal static class BallActions
{
    internal static BallActionId FromDirection(int direction) =>
        (uint)direction < GestureSettingsDefaults.BallDirectionCount ? (BallActionId)direction : BallActionId.None;

    internal static BallActionId FromTapCount(int count) => count switch
    {
        <= 0 => BallActionId.None,
        1 => BallActionId.Tap,
        2 => BallActionId.DoubleTap,
        _ => BallActionId.TripleTap
    };
}
