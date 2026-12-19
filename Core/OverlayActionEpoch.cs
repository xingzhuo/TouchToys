namespace TouchAssistant.Core;

// Owner-thread generation for actions already posted to the UI dispatcher.
internal struct OverlayActionEpoch
{
    private long generation;
    private bool closed;
    internal long Current=>generation;
    internal bool Allows(long captured)=>!closed&&generation==captured;
    internal void Invalidate()=>generation++;
    internal void Close(){closed=true;Invalidate();}
}
