namespace TouchAssistant.Native;

// Resume only after the original wheel/visibility animations and physical
// contacts settle. A clean bridge refusal disables further attempts for the
// lease; an uncertain release must close the host, not re-enter.
internal static class BallGlassReentry {
    internal static bool CanResume(bool reserved,bool live,bool disabled,bool failed,bool changing,bool hidden,
        bool pressed,bool moving,bool wheel,double wheelProgress,double visibility,double summonProgress,bool contactsIdle,bool geometryReady)
        =>reserved&&live&&!disabled&&!failed&&!changing&&!hidden&&!pressed&&!moving&&!wheel&&
          wheelProgress==0&&visibility==1&&summonProgress==1&&contactsIdle&&geometryReady;
}
