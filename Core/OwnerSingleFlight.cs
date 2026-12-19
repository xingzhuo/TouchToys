using System;
using System.Collections.Generic;
using System.Threading.Tasks;

namespace TouchAssistant.Core;

// Owner-dispatcher-only asynchronous operation sharing. Invalidation forgets
// the result, not the operation: existing waiters still await actual retirement.
internal sealed class OwnerSingleFlight<TKey,TStamp,TResult> where TKey:notnull where TResult:class
{
    private sealed class Entry(TStamp stamp){
        internal readonly TStamp Stamp=stamp;
        internal readonly TaskCompletionSource<TResult?> Completion=new(TaskCreationOptions.RunContinuationsAsynchronously);
    }
    private readonly Dictionary<TKey,Entry> entries=new();
    internal Task<TResult?> Join(TKey key,TStamp stamp,Func<Task<TResult?>> start,Func<TResult?,TResult?> publish){
        if(entries.TryGetValue(key,out var existing)&&EqualityComparer<TStamp>.Default.Equals(existing.Stamp,stamp))return existing.Completion.Task;
        var entry=new Entry(stamp);
        entries[key]=entry; // reserve before the synchronous part of start
        _=Complete(key,entry,start,publish);
        return entry.Completion.Task;
    }
    private async Task Complete(TKey key,Entry entry,Func<Task<TResult?>> start,Func<TResult?,TResult?> publish){
        TResult? result=null;Exception? failure=null;
        try{
            var decoded=await start();
            if(Current(key,entry))result=publish(decoded);
        }catch(Exception error){failure=error;}
        finally{if(Current(key,entry))entries.Remove(key);}
        if(failure!=null)entry.Completion.TrySetException(failure);
        else entry.Completion.TrySetResult(result);
    }
    private bool Current(TKey key,Entry entry)=>entries.TryGetValue(key,out var current)&&ReferenceEquals(current,entry);
    internal void Remove(TKey key)=>entries.Remove(key);
    internal void Clear()=>entries.Clear();
}