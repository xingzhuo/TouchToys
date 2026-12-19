namespace TouchAssistant.Core;
internal static class CloseGuardEdgePolicy
{
    // Only the first contact at the physical top-right edge may cross the
    // close guard into the global edge recognizer. Other app overlays stay excluded.
    internal static bool CanStart(bool edgeEnabled,bool firstContact,bool guardHit,int x,int y,int left,int top,int right,double scale,double? triggerPixels=null)
        =>edgeEnabled&&firstContact&&guardHit&&scale>0&&x>=left+(right-left)*2/3d&&x<right&&y>=top&&y-top<=(triggerPixels??16*scale);
}
