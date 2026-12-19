using System;
using System.Collections.Generic;
using System.IO;
using System.IO.Compression;
using System.Linq;
using System.Security.Cryptography;
using System.Text.Json;
using TouchAssistant.Models;

namespace TouchAssistant.Services;

// Portable settings and referenced icon images only: no logs, programs or private keys.
internal static class SettingsTransfer
{
    private const long MaxFile=16*1024*1024,MaxTotal=64*1024*1024;
    private static IEnumerable<GestureAction> Actions(Settings s)
    {
        foreach(var profile in s.DialApps)foreach(var t in profile.Options.Tools)foreach(var a in new[]{t.Tap!,t.Clockwise,t.CounterClockwise})yield return a;
        yield return s.MouseJoysticks.Pointer.Tap;yield return s.MouseJoysticks.RightDrag.Tap;
        foreach(var profile in s.GestureApps)foreach(var binding in profile.Options.Bindings)yield return binding.Action;
        foreach(var profile in s.BottomApps){yield return profile.Bottom;foreach(var a in profile.Indicator.Values)yield return a;}
        yield return s.VirtualTouchpad.JoystickTap;yield return s.VirtualTouchpad.RightJoystickTap;
        foreach(var a in s.Gestures.Concat(s.BallApps.SelectMany(p=>p.Gestures)).Concat(s.EdgeGestures).Concat(s.IndicatorActions.Values).Concat(s.MultiTouch.Bindings.Select(x=>x.Action)))yield return a;
        foreach(var c in s.Gamepad.Layouts.SelectMany(l=>l.Controls)){if(c.Appearance!=null)yield return c.Appearance;yield return c.Action;yield return c.CenterTap;yield return c.CenterDoubleTap;foreach(var direction in c.Directions)yield return direction;}
        foreach(var t in s.Dial.Tools)foreach(var a in new[]{t.Tap!,t.Clockwise,t.CounterClockwise})yield return a;
        foreach(var p in s.ArkProfiles){foreach(var a in new[]{p.Tap,p.DoubleTap,p.TripleTap,p.Drag,p.Hold})yield return a;foreach(var b in p.Buttons)yield return b.Action;}
    }
    private static string Extension(string path)
    {
        var ext=Path.GetExtension(path).ToLowerInvariant();
        return ext is ".png" or ".jpg" or ".jpeg" or ".bmp" or ".ico"?ext:throw new InvalidDataException("设置中的图标不是支持的图片格式。");
    }
    public static void Export(Settings source,string destination)
    {
        var copy=JsonSerializer.Deserialize<Settings>(JsonSerializer.Serialize(source))!;copy.Normalize();
        string temporary=destination+"."+Guid.NewGuid().ToString("N")+".tmp";
        try{
            using(var zip=ZipFile.Open(temporary,ZipArchiveMode.Create)){
                var added=new HashSet<string>(StringComparer.Ordinal);long total=0;
                foreach(var action in Actions(copy).Where(x=>!string.IsNullOrEmpty(x.IconPath))){
                    if(!File.Exists(action.IconPath))throw new FileNotFoundException("图标文件缺失，请重新导入图标后再导出设置。",action.IconPath);
                    var info=new FileInfo(action.IconPath);if(info.Length>MaxFile)throw new InvalidDataException("单个图标不能超过16MB。");
                    byte[] bytes=File.ReadAllBytes(action.IconPath);string entry="icons/"+Convert.ToHexString(SHA256.HashData(bytes))+Extension(action.IconPath);
                    if(added.Add(entry)){total+=bytes.Length;if(total>MaxTotal||added.Count>512)throw new InvalidDataException("图标总量超过64MB或512个。");using var stream=zip.CreateEntry(entry).Open();stream.Write(bytes);}
                    action.IconPath=entry;
                }
                using var writer=new StreamWriter(zip.CreateEntry("settings.json").Open());writer.Write(JsonSerializer.Serialize(copy,new JsonSerializerOptions{WriteIndented=true}));
            }
            File.Move(temporary,destination,true);
        }finally{if(File.Exists(temporary))File.Delete(temporary);}
    }
    public static Settings Read(string path,string storageDirectory)
    {
        if(new FileInfo(path).Length>MaxTotal)throw new InvalidDataException("设置文件不能超过64MB。");
        using var zip=ZipFile.OpenRead(path);
        if(zip.Entries.Count>513||zip.Entries.Sum(x=>x.Length)>MaxTotal)throw new InvalidDataException("设置包解压后超出限制。");
        var entries=zip.Entries.GroupBy(x=>x.FullName,StringComparer.Ordinal).ToArray();
        if(entries.Any(x=>x.Count()!=1))throw new InvalidDataException("设置包存在重复文件。");
        var config=zip.GetEntry("settings.json")??throw new InvalidDataException("设置包缺少settings.json。");
        if(config.Length>4*1024*1024)throw new InvalidDataException("设置内容过大。");
        Settings settings;
        using(var stream=config.Open()){
            using var json=JsonDocument.Parse(stream);
            if(json.RootElement.ValueKind!=JsonValueKind.Object||!json.RootElement.TryGetProperty("SchemaVersion",out var schema)||!schema.TryGetInt32(out int version)||version>11||!json.RootElement.TryGetProperty("Dial",out _))throw new InvalidDataException("不是支持的应用设置包，或来自更新版本。");
            settings=json.RootElement.Deserialize<Settings>()??throw new InvalidDataException("设置内容为空。");settings.Normalize();
        }
        var images=new Dictionary<string,byte[]>();
        foreach(var action in Actions(settings).Where(x=>!string.IsNullOrEmpty(x.IconPath))){
            string name=action.IconPath;
            if(!name.StartsWith("icons/",StringComparison.Ordinal)||name.Contains('\\')||name.Contains("..")||name[6..].Contains('/'))throw new InvalidDataException("图标路径无效。");
            Extension(name);var entry=zip.GetEntry(name)??throw new InvalidDataException("设置包缺少图标。");
            if(entry.Length>MaxFile)throw new InvalidDataException("图标超过16MB。");
            if(!images.ContainsKey(name)){using var stream=entry.Open();using var bytes=new MemoryStream();stream.CopyTo(bytes);images[name]=bytes.ToArray();}
        }
        // Validate every reference before writing; never extract archive paths directly.
        string icons=Path.Combine(storageDirectory,"Icons");if(images.Count>0)Directory.CreateDirectory(icons);
        foreach(var action in Actions(settings).Where(x=>!string.IsNullOrEmpty(x.IconPath))){
            var bytes=images[action.IconPath];string target=Path.Combine(icons,Convert.ToHexString(SHA256.HashData(bytes))+Extension(action.IconPath));
            if(!File.Exists(target))File.WriteAllBytes(target,bytes);action.IconPath=target;
        }
        return settings;
    }
}
