namespace TouchAssistant.Core;
internal enum ModeSwitchNotice { None, Tablet, MainHost, TouchPaused, TouchResumed }
internal static class TabletModePolicy
{
    internal const int IntegratedReadyTouch=0x81;
    internal static ModeSwitchNotice OnDetachedHostReady(bool enabled,bool detached,bool paused,bool tabletEntry)=>
        !enabled||!detached||paused?ModeSwitchNotice.None:tabletEntry?ModeSwitchNotice.Tablet:ModeSwitchNotice.MainHost;
    internal static ModeSwitchNotice OnInPlaceModeChanged(bool enabled,bool processHandoff,bool? before,bool paused)=>
        !enabled||processHandoff||before==null||before==paused?ModeSwitchNotice.None:
        paused?ModeSwitchNotice.TouchPaused:ModeSwitchNotice.TouchResumed;
    internal static int PostureKey(int digitizer,int convertibleSlateMode,int platformRole=0)=>
        platformRole is 1 or 3||(digitizer&IntegratedReadyTouch)!=IntegratedReadyTouch?0:convertibleSlateMode==0?2:1;
    internal static bool RetainManualWake(bool tabletOnly,int initialPosture,int currentPosture)=>tabletOnly&&initialPosture==currentPosture;
    internal static bool ShouldEnterCore(bool tabletOnly,bool paused,bool settingsOpen)=>tabletOnly&&paused&&!settingsOpen;
    internal static bool Paused(bool tabletOnly,int digitizer,int convertibleSlateMode,int platformRole=0)=>
        tabletOnly&&PostureKey(digitizer,convertibleSlateMode,platformRole)!=2;
}