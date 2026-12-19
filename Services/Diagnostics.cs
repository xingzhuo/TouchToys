using System;
using System.IO;
using System.Linq;
using System.Runtime.InteropServices;
using System.Text.Json;
using TouchAssistant.Models;
namespace TouchAssistant.Services;

internal static partial class Diagnostics
{
    private static readonly object gate=new();
    private static readonly System.Collections.Generic.Dictionary<string,string> states=new();
    private static readonly System.Collections.Generic.Dictionary<string,long> errors=new();
    private const long MaxBytes=1024*1024;
    private static readonly System.Collections.Generic.Queue<string> edgeEvents=new();
    private static long edgeTotal;
    internal static void Edge(string message)
    {
        lock(gate){edgeTotal++;if(edgeEvents.Count>=2048)edgeEvents.Dequeue();edgeEvents.Enqueue($"{DateTimeOffset.Now:O} {message}");}
    }
    public static string DirectoryPath=>Path.Combine(SettingsStore.DirectoryPath,"diagnostics");
    public static void Error(Exception error,string component="Application")
    {
        string key=component+":"+error.GetType().Name+":"+error.HResult+":"+error.Message;long now=Environment.TickCount64;
        lock(gate){if(errors.TryGetValue(key,out var last)&&now-last<60000)return;if(errors.Count>256)errors.Clear();errors[key]=now;}
        Write("errors.log",$"[{component}] {error}");
    }
    public static void Event(string component,string message)=>Write("application.log",$"[{component}] {message}");
    public static void State(string component,string message){lock(gate){if(states.TryGetValue(component,out var previous)&&previous==message)return;states[component]=message;}Event(component,message);}
    public static void Relay(string message)=>Write("touch-relay.log",message);
    private static void Write(string name,string message)
    {
        try{lock(gate){Directory.CreateDirectory(DirectoryPath);var path=Path.Combine(DirectoryPath,name);if(File.Exists(path)&&new FileInfo(path).Length>MaxBytes)File.Move(path,path+".previous",true);File.AppendAllText(path,$"{DateTimeOffset.Now:O} v{typeof(Diagnostics).Assembly.GetName().Version} {RuntimeInformation.ProcessArchitecture} {message}\n");}}catch{ }
    }
    [DllImport("user32.dll")] private static extern uint GetGuiResources(nint process,uint flags);
    internal static void LogResources(string stage){
        try{
            using var p=System.Diagnostics.Process.GetCurrentProcess();
            var gc=GC.GetGCMemoryInfo();
            Event("Resources",$"Stage={stage}; WS={p.WorkingSet64}; Private={p.PrivateMemorySize64}; Managed={GC.GetTotalMemory(false)}; Heap={gc.HeapSizeBytes}; Committed={gc.TotalCommittedBytes}; Handles={p.HandleCount}; Threads={p.Threads.Count}; GDI={GetGuiResources(p.Handle,0)}; USER={GetGuiResources(p.Handle,1)}");
        }catch{}
    }
    internal static string Redact(string value)
    {
        foreach(var path in new[]{Environment.GetFolderPath(Environment.SpecialFolder.UserProfile),AppContext.BaseDirectory}.Where(p=>!string.IsNullOrEmpty(p)).OrderByDescending(p=>p.Length)){value=value.Replace(JsonSerializer.Serialize(path).Trim('"'),"[local-path]",StringComparison.OrdinalIgnoreCase);value=value.Replace(path,"[local-path]",StringComparison.OrdinalIgnoreCase);}
        return value;
    }
}
