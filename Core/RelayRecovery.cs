namespace TouchAssistant.Core;
internal static class RelayRecovery
{
    internal static uint RetryDelay(int failures)=>(uint)System.Math.Min(30000,1500*(1<<System.Math.Clamp(failures-1,0,5)));
    internal static bool CanReset(int active,double idleMs,int error,bool onlyDown)
        => active==0 && idleMs>=60000 && onlyDown && error is 0 or 1460;
}
