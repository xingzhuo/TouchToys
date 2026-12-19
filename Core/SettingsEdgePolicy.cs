namespace TouchAssistant.Core;
internal static class SettingsEdgePolicy
{
    internal static bool CanStart(bool enabled,bool first,bool settingsHit,int x,int y,int left,int top,int right,double depth)
        =>enabled&&first&&settingsHit&&x>=left&&x<right&&y>=top&&y-top<=depth&&
          (x<left+(right-left)/3||x>=right-(right-left)/3);
}
