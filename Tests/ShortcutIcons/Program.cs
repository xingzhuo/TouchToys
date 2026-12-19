using System;
using System.IO;
using System.Drawing;
using TouchAssistant.Services;

int count=0;
void Check(bool condition,string message){if(!condition)throw new Exception(message);count++;}
string folder=Path.Combine(Path.GetTempPath(),"TouchToys-icon-check-"+Guid.NewGuid());Directory.CreateDirectory(folder);
try{
    string icon=Path.Combine(folder,"透明图标.ico"),shortcut=Path.Combine(folder,"游戏.url");
    using(var output=File.Create(icon))SystemIcons.Application.Save(output);
    File.WriteAllText(shortcut,"[Other]\nURL=wrong\n[InternetShortcut]\nURL=steam://rungameid/123\nIconIndex=0\nIconFile=\"透明图标.ico\"\n");
    var parsed=InternetShortcutIcons.ReadShortcut(shortcut);
    Check(parsed.Url=="steam://rungameid/123","URL and section parsing");Check(parsed.Icon==icon,"Relative quoted Unicode icon");
    File.WriteAllText(shortcut,"[InternetShortcut]\nURL=steam://rungameid/123\nIconFile=missing.ico\n");
    Check(InternetShortcutIcons.ReadShortcut(shortcut).Icon==shortcut,"Missing resource retains shell fallback");
    File.WriteAllText(shortcut,"[InternetShortcut]\nURL=steam://rungameid/123\nIconIndex=1\nIconFile="+icon);
    Check(InternetShortcutIcons.ReadShortcut(shortcut).Icon==shortcut,"Nonzero resource index uses shell");
    Check(InternetShortcutIcons.Resolve(@"C:\Windows\notepad.exe")==@"C:\Windows\notepad.exe","EXE unchanged");
    Check(InternetShortcutIcons.Resolve("unregistered-test://123")=="unregistered-test://123","Unmapped URI unchanged");
    int games=0;
    foreach(string path in Directory.EnumerateFiles(Environment.GetFolderPath(Environment.SpecialFolder.Programs),"*.url",SearchOption.AllDirectories)){
        var item=InternetShortcutIcons.ReadShortcut(path);if(!item.Url.StartsWith("steam://")||!item.Icon.EndsWith(".ico"))continue;
        string resolved=InternetShortcutIcons.Resolve("shell:AppsFolder\\"+item.Url);Check(resolved==item.Icon,"Steam exact URL mapping");
        using var decoded=new Icon(resolved,new Size(64,64));using var bitmap=decoded.ToBitmap();Check(bitmap.Width>0&&bitmap.Height>0,"Steam icon decodes");games++;
    }
    Console.WriteLine($"PASS {count} checks; {games} installed Steam game icons resolved and decoded.");
}finally{Directory.Delete(folder,true);}