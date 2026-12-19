using System.IO.Compression;
using System.Text.Json;
using TouchAssistant.Models;
using TouchAssistant.Services;

internal static class V0810Checks
{
    public static void Run()
    {
        int count=0;void Check(bool ok,string name){if(!ok)throw new Exception(name);count++;}
        string directory=Path.Combine(Path.GetTempPath(),"TouchAssistant-transfer-"+Guid.NewGuid().ToString("N"));Directory.CreateDirectory(directory);
        try{
            var old=JsonSerializer.Deserialize<Settings>("{\"SchemaVersion\":10,\"MediaGesture\":{\"Enabled\":true},\"Dial\":{\"Tap\":{\"Kind\":3,\"Keys\":[17,65],\"Label\":\"旧中心\"},\"Tools\":[{\"Name\":\"甲\"},{\"Name\":\"乙\"}]}}")!;old.Normalize();
            Check(old.Dial.Tools.All(x=>x.Tap!.Keys.SequenceEqual(new[]{17,65})),"Legacy tap copied to every tool");
            Check(!ReferenceEquals(old.Dial.Tools[0].Tap,old.Dial.Tools[1].Tap),"Tool center actions independent");
            old.Dial.Tools[0].Tap!.Label="独立中心";old.Dial.Tools[0].Clockwise.Label="顺时针文字";old.Dial.Tools[0].CounterClockwise.Icon="\uE7A7";old.Normalize();
            Check(old.Dial.Tools[1].Tap!.Label=="旧中心","Edit one tool preserves other");
            string json=JsonSerializer.Serialize(old);using(var doc=JsonDocument.Parse(json))Check(!doc.RootElement.GetProperty("Dial").TryGetProperty("Tap",out _)&&!doc.RootElement.TryGetProperty("MediaGesture",out _),"Legacy root tap and removed module not serialized");
            old.Gestures[0]=GestureAction.BuiltIn("PlayerToggle");old.Normalize();Check(old.Gestures[0].Kind==ActionKind.None,"Removed player binding disabled");
            string icon=Path.Combine(directory,"fixture.png");File.WriteAllBytes(icon,Convert.FromBase64String("iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAQAAAC1HAwCAAAAC0lEQVR42mP8/x8AAwMCAO+a5WQAAAAASUVORK5CYII="));
            old.Dial.Tools[0].Clockwise.IconPath=icon;old.ArkProfiles[0].Buttons[0].Action.IconPath=icon;old.Launchers.Add(new(){Name="测试",Target="C:\\Test\\test.exe"});
            string package=Path.Combine(directory,"settings.zip");SettingsTransfer.Export(old,package);
            using(var zip=ZipFile.OpenRead(package))Check(zip.Entries.Count==2,"Shared icons deduplicated, no unrelated files exported");
            Check(old.Dial.Tools[0].Clockwise.IconPath==icon,"Export does not mutate live configuration");
            var restored=SettingsTransfer.Read(package,Path.Combine(directory,"other-machine"));
            Check(restored.Dial.Tools[0].Tap!.Label=="独立中心"&&restored.Dial.Tools[0].Clockwise.Label=="顺时针文字"&&restored.Dial.Tools[0].CounterClockwise.Icon=="\uE7A7","Behavior appearance roundtrip");
            Check(restored.Launchers.Single().Target=="C:\\Test\\test.exe","Launcher targets retained without execution");
            Check(File.ReadAllBytes(restored.Dial.Tools[0].Clockwise.IconPath).SequenceEqual(File.ReadAllBytes(icon)),"Portable icons restored");
            Check(restored.Dial.Tools[0].Clockwise.IconPath==restored.ArkProfiles[0].Buttons[0].Action.IconPath,"Shared icon mappings consistent");
            var store=new SettingsStore(Path.Combine(directory,"store"));store.Value.BallSize=80;store.Save();int replaced=0;store.Replaced+=()=>replaced++;store.Import(restored);
            Check(replaced==1&&store.Value.Dial.Tools[0].Tap!.Label=="独立中心","Import publishes replacement once");
            Check(Directory.GetFiles(store.StorageDirectory,"settings.before-import-*.json").Length==1,"Original configuration backed up");
            Check(new SettingsStore(store.StorageDirectory).Value.Dial.Tools[0].Tap!.Label=="独立中心","Imported configuration durable");
            foreach(string bad in new[]{"../escape.png","icons/../../escape.png","C:/secret.png"}){
                old.Dial.Tools[0].Clockwise.IconPath=bad;string invalid=Path.Combine(directory,Guid.NewGuid()+".zip");using(var zip=ZipFile.Open(invalid,ZipArchiveMode.Create)){using var writer=new StreamWriter(zip.CreateEntry("settings.json").Open());writer.Write(JsonSerializer.Serialize(old));}
                bool rejected=false;try{SettingsTransfer.Read(invalid,directory);}catch(InvalidDataException){rejected=true;}Check(rejected,"Unsafe icon reference rejected: "+bad);
            }
            Console.WriteLine($"PASS: {count} V0.8.10 migration, settings transfer, backup and invalid-path checks");
        }finally{Directory.Delete(directory,true);}
    }
}
