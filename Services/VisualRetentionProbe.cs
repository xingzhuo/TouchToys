#if DEBUG
using System;
using System.Collections.Generic;
using System.Linq;
using System.Reflection;
using System.Runtime.CompilerServices;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Media;

namespace TouchAssistant.Services;

// The probe owns no visual elements; counts managed projections, not native allocations.
internal sealed class VisualRetentionProbe
{
    private readonly ConditionalWeakTable<DependencyObject,object> seen=new();
    private readonly List<(string Type,WeakReference<DependencyObject> Target)> refs=new();
    private readonly object marker=new();
    private readonly List<object> rows=new();
    internal void Capture(string stage,DependencyObject root)
    {
        var counts=new Dictionary<string,int>();
        void Visit(DependencyObject element){
            string name=element.GetType().Name;
            counts[name]=counts.GetValueOrDefault(name)+1;
            if(!seen.TryGetValue(element,out _)){
                seen.Add(element,marker);refs.Add((name,new(element)));
            }
            for(int i=0,n=VisualTreeHelper.GetChildrenCount(element);i<n;i++)Visit(VisualTreeHelper.GetChild(element,i));
        }
        Visit(root);
        rows.Add(new{Stage=stage,Count=counts.Values.Sum(),Types=counts,Unique=refs.Count});
    }
    internal static string[] Fields(object window)=>window.GetType().GetFields(BindingFlags.Instance|BindingFlags.NonPublic|BindingFlags.DeclaredOnly)
        .Where(f=>typeof(DependencyObject).IsAssignableFrom(f.FieldType)&&f.GetValue(window)!=null).Select(f=>f.Name).OrderBy(n=>n).ToArray();
    internal object Alive(string stage)=>new{Stage=stage,Tracked=refs.Count,Alive=refs.Count(x=>x.Target.TryGetTarget(out _)),
        Types=refs.GroupBy(x=>x.Type).Select(g=>new{Type=g.Key,Tracked=g.Count(),Alive=g.Count(x=>x.Target.TryGetTarget(out _))}).OrderByDescending(x=>x.Alive).ToArray(),
        Gen0=GC.CollectionCount(0),Gen1=GC.CollectionCount(1),Gen2=GC.CollectionCount(2)};
    internal object Rows=>rows;
}
#endif