using System;
using System.Collections.Generic;
namespace TouchAssistant.Core;
internal static class CursorPositionRestore
{
    internal static bool TryRelocate<T>(Func<bool> allowed,Func<T?> read,Func<T,bool> inside,Func<T,T?> target,Func<T,bool> write) where T:struct
    {
        if(!allowed()||read() is not T before)return false;
        if(!inside(before))return true;
        if(target(before) is not T destination||inside(destination)||!allowed()||read() is not T current)return false;
        if(!inside(current))return true;
        var equal=EqualityComparer<T>.Default;
        return equal.Equals(before,current)&&allowed()&&write(destination)&&allowed()&&read() is T after&&equal.Equals(after,destination)&&allowed();
    }
}
