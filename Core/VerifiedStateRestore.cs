using System;
using System.Collections.Generic;
namespace TouchAssistant.Core;

// Temporary external state: never write after target/desktop identity is lost.
// Success requires both native setter acceptance and actual readback.
internal static class VerifiedStateRestore
{
    internal static bool TryRestore<T>(T original,Func<bool> allowed,Func<T?> read,Func<T,bool> write) where T:struct
        => TryRestore(original,allowed,allowed,read,write);
    // An unchanged state can be proved by readback even after foreground
    // focus has moved. Never write unless the original write authority still
    // holds; both read and write identity are rechecked after native calls.
    internal static bool TryRestore<T>(T original,Func<bool> canRead,Func<bool> canWrite,Func<T?> read,Func<T,bool> write) where T:struct
    {
        if(!canRead()||read() is not T current)return false;
        var equal=EqualityComparer<T>.Default;
        if(equal.Equals(current,original))return canRead();
        return canRead()&&canWrite()&&write(original)&&canWrite()&&canRead()&&read() is T restored&&equal.Equals(restored,original)&&canRead()&&canWrite();
    }
}
