namespace TouchAssistant.Core;

// Owner-thread policy: a failed generation stops until an explicit user action.
// A posture pause is not a failure; resumed healthy generations may reopen.
internal sealed class TabletReaderRetryGate
{
    internal string? Failure { get; private set; }
    internal bool TryBegin(bool manual, bool paused)
    {
        if (manual) Failure = null;
        return !paused && Failure == null;
    }
    internal void Fail(string reason) => Failure = reason;
}
