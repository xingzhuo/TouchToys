using System;
using System.Collections.Generic;
using System.IO;
using System.Text.Json;
using TouchAssistant.Models;

namespace TouchAssistant.Services;

// Portable joystick/button layouts. Icons referenced by absolute paths are kept
// as-is; on another machine a missing icon simply falls back to the built-in
// glyph, so the layout geometry and bindings still import.
internal static class GamepadLayoutTransfer
{
    private const int CurrentVersion=1;
    private const long MaxBytes=8*1024*1024;
    private sealed class Bundle
    {
        public int Version {get;set;}=CurrentVersion;
        public List<GamepadLayout> Layouts {get;set;}=new();
    }
    private static readonly JsonSerializerOptions Json=new(){WriteIndented=true,PropertyNameCaseInsensitive=true};
    public static void Export(IReadOnlyList<GamepadLayout> source,string destination)
    {
        var probe=new Settings();probe.Gamepad.Layouts=new();
        foreach(var layout in source)
            probe.Gamepad.Layouts.Add(JsonSerializer.Deserialize<GamepadLayout>(JsonSerializer.Serialize(layout,Json),Json)!);
        probe.Gamepad.ActiveLayout=0;probe.Gamepad.Controls=probe.Gamepad.Layouts[0].Controls;
        probe.Normalize();
        var bundle=new Bundle{Layouts=probe.Gamepad.Layouts};
        string temporary=destination+"."+Guid.NewGuid().ToString("N")+".tmp";
        try{File.WriteAllText(temporary,JsonSerializer.Serialize(bundle,Json));File.Move(temporary,destination,true);}
        finally{if(File.Exists(temporary))File.Delete(temporary);}
    }
    public static List<GamepadLayout> Read(string path)
    {
        var info=new FileInfo(path);if(info.Length>MaxBytes)throw new InvalidDataException(Localization.T("布局文件过大。"));
        Bundle? bundle;
        using(var stream=File.OpenRead(path))
        using(var json=JsonDocument.Parse(stream))
        {
            var root=json.RootElement;
            if(root.ValueKind!=JsonValueKind.Object||!root.TryGetProperty("Version",out var version)||!version.TryGetInt32(out int value)||value>CurrentVersion||!root.TryGetProperty("Layouts",out _))
                throw new InvalidDataException(Localization.T("布局文件无效或版本过新。"));
            bundle=root.Deserialize<Bundle>(Json);
        }
        if(bundle?.Layouts==null||bundle.Layouts.Count==0)throw new InvalidDataException(Localization.T("没有可导入的布局。"));
        if(bundle.Layouts.Count>64)throw new InvalidDataException(Localization.T("最多保留 64 个布局。"));
        var probe=new Settings();probe.Gamepad.Layouts=bundle.Layouts;probe.Gamepad.ActiveLayout=0;probe.Gamepad.Controls=probe.Gamepad.Layouts[0].Controls;
        probe.Normalize();
        return probe.Gamepad.Layouts;
    }
}
