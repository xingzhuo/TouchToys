using System;
using System.Collections.Generic;
using System.Linq;
using System.Runtime.InteropServices;
using System.Threading;
using System.Threading.Tasks;
using TouchAssistant.Models;

namespace TouchAssistant.Services;

internal static class InstalledApps
{
    // Publish complete snapshots; foreground matching never calls Shell COM.
    private static Dictionary<string,string> aliases = new(StringComparer.OrdinalIgnoreCase);
    private static Dictionary<string,string> names = new(StringComparer.OrdinalIgnoreCase);
    internal static string? DisplayName(string target)=>Volatile.Read(ref names).GetValueOrDefault(WindowCatalog.NormalizeTarget(target));
    private static readonly Lazy<Task<List<LauncherEntry>>> initialCatalogue = new(LoadAsync);
    internal static Task<List<LauncherEntry>> EnsureAliasesAsync() => initialCatalogue.Value;
    internal static string ResolveMatchTarget(string target) =>
        Volatile.Read(ref aliases).GetValueOrDefault(WindowCatalog.NormalizeTarget(target),target);
    public static async Task<List<LauncherEntry>> LoadAsync()
    {
        Task<List<LauncherEntry>> work;
        lock(catalogueGate){
            if(hostWork.Closed)return new();
            if(catalogue==null||catalogue.IsFaulted||catalogue.IsCanceled||(catalogue.IsCompleted&&Environment.TickCount64-catalogueStarted>=60000)){
                catalogue=LoadCoreAsync();catalogueStarted=Environment.TickCount64;
            }
            work=catalogue;
        }
        var snapshot=await work;
        if(hostWork.Closed)return new();
        return snapshot.Select(app=>new LauncherEntry{Name=app.Name,Target=app.Target,MatchTarget=app.MatchTarget,IconGlyph=app.IconGlyph,IconPath=app.IconPath,Keys=new(app.Keys)}).ToList();
    }
    private static readonly Core.AsyncWorkLifetime hostWork=new();
    private static int releaseFault;
    internal static void BeginHostExit()=>hostWork.Close();
    internal static async Task<bool> ConfirmHostExitAsync(){
        try{await hostWork.Close().WaitAsync(TimeSpan.FromSeconds(3));return Volatile.Read(ref releaseFault)==0;}
        catch(TimeoutException){return false;}
    }
    private static void Release(object? value){
        if(value==null)return;
        try{Marshal.ReleaseComObject(value);}
        catch(Exception error){Interlocked.Exchange(ref releaseFault,1);try{Diagnostics.Error(error,"InstalledApps.Release");}catch{}}
    }
    private static readonly object catalogueGate=new();
    private static Task<List<LauncherEntry>>? catalogue;
    private static long catalogueStarted;
    private static Task<List<LauncherEntry>> LoadCoreAsync()
    {
        var activity=hostWork.Enter();if(activity==null)return Task.FromResult(new List<LauncherEntry>());
        var result = new TaskCompletionSource<List<LauncherEntry>>(TaskCreationOptions.RunContinuationsAsynchronously);
        var thread = new Thread(() =>
        {
            using var owned=activity;
            object? shell = null, folder = null, items = null;
            List<LauncherEntry>? snapshot=null;Exception? failure=null;
            try
            {
                shell = Activator.CreateInstance(Type.GetTypeFromProgID("Shell.Application")!);
                folder = ((dynamic)shell!).NameSpace("shell:AppsFolder");
                items = ((dynamic)folder!).Items();
                var apps = new List<LauncherEntry>();
                int count = ((dynamic)items).Count;
                for (int i = 0; i < count&&!hostWork.Closed; i++)
                {
                    object? item = null;
                    try
                    {
                        item = ((dynamic)items).Item(i);
                        string name = ((dynamic)item!).Name;
                        string id = Convert.ToString(((dynamic)item).ExtendedProperty("System.AppUserModel.ID")) ?? "";
                        string path = ((dynamic)item).Path;
                        string target = string.IsNullOrEmpty(id) ? path : "shell:AppsFolder\\" + id;
                        string match="";
                        try { string candidate=Convert.ToString(((dynamic)item).ExtendedProperty("System.Link.TargetParsingPath"))??"";if(candidate.EndsWith(".exe",StringComparison.OrdinalIgnoreCase))match=candidate; } catch { }
                        if (!string.IsNullOrWhiteSpace(target)) apps.Add(new() { Name = name, Target = target, MatchTarget=match });
                    }
                    finally { Release(item); }
                }
                if(hostWork.Closed){snapshot=new();return;}
                var resolved = new Dictionary<string,string>(StringComparer.OrdinalIgnoreCase);
                foreach(var app in apps) if(app.MatchTarget.Length>0)
                    resolved[WindowCatalog.NormalizeTarget(app.Target)]=app.MatchTarget;
                Volatile.Write(ref aliases,resolved);
                var displayNames=new Dictionary<string,string>(StringComparer.OrdinalIgnoreCase);
                foreach(var app in apps){displayNames[WindowCatalog.NormalizeTarget(app.Target)]=app.Name;if(app.MatchTarget.Length>0)displayNames[WindowCatalog.NormalizeTarget(app.MatchTarget)]=app.Name;}
                Volatile.Write(ref names,displayNames);
                snapshot=apps.DistinctBy(x => x.Target, StringComparer.OrdinalIgnoreCase).OrderBy(x => x.Name, StringComparer.CurrentCultureIgnoreCase).ToList();
            }
            catch (Exception e) { failure=e; }
            finally {
                Release(items);Release(folder);Release(shell);
                // Publish only after the last COM release attempt, never before.
                if(failure!=null)result.TrySetException(failure);
                else result.TrySetResult(snapshot??new());
            }
        }) { IsBackground = true, Name = "Installed application catalogue" };
        try{thread.SetApartmentState(ApartmentState.STA);thread.Start();}
        catch(Exception error){activity.Dispose();result.TrySetException(error);}
        return result.Task;
    }
}
