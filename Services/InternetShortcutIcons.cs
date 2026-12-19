using System;
using System.Collections.Generic;
using System.IO;

namespace TouchAssistant.Services;

// Resolve URL launchers by their exact URL, never by display name or window title.
internal static class InternetShortcutIcons
{
    private static readonly object gate=new();
    private static Dictionary<string,string>? icons;
    private static long refreshed;
    internal static string Resolve(string target)
    {
        const string prefix="shell:AppsFolder\\";
        string key=target.StartsWith(prefix,StringComparison.OrdinalIgnoreCase)?target[prefix.Length..]:target;
        if(!Uri.TryCreate(key,UriKind.Absolute,out var uri)||uri.IsFile)return target;
        lock(gate){
            if(icons==null||Environment.TickCount64-refreshed>=60000){icons=ReadCatalogue();refreshed=Environment.TickCount64;}
            return icons.GetValueOrDefault(key,target);
        }
    }
    internal static (string Url,string Icon) ReadShortcut(string path)
    {
        string url="",icon="",index="0";bool section=false;
        foreach(string raw in File.ReadLines(path)){
            string line=raw.Trim();
            if(line.StartsWith('[')){section=line.Equals("[InternetShortcut]",StringComparison.OrdinalIgnoreCase);continue;}
            if(!section)continue;
            int separator=line.IndexOf('=');if(separator<0)continue;
            string key=line[..separator].Trim(),value=line[(separator+1)..].Trim();
            if(key.Equals("URL",StringComparison.OrdinalIgnoreCase))url=value;
            else if(key.Equals("IconFile",StringComparison.OrdinalIgnoreCase))icon=value;
            else if(key.Equals("IconIndex",StringComparison.OrdinalIgnoreCase))index=value;
        }
        icon=Environment.ExpandEnvironmentVariables(icon.Trim('"'));
        // Only decode standalone local icons directly. Shell handles resource indexes
        // in executables/DLLs through the original shortcut.
        if(!string.IsNullOrWhiteSpace(icon)&&!Path.IsPathRooted(icon))icon=Path.GetFullPath(Path.Combine(Path.GetDirectoryName(path)!,icon));
        bool local=!icon.StartsWith(@"\\",StringComparison.Ordinal)&&Path.IsPathFullyQualified(icon);
        return (url,local&&index=="0"&&Path.GetExtension(icon).Equals(".ico",StringComparison.OrdinalIgnoreCase)&&File.Exists(icon)?icon:path);
    }
    private static Dictionary<string,string> ReadCatalogue()
    {
        var result=new Dictionary<string,string>(StringComparer.OrdinalIgnoreCase);
        var roots=new[]{Environment.SpecialFolder.Programs,Environment.SpecialFolder.CommonPrograms,Environment.SpecialFolder.DesktopDirectory,Environment.SpecialFolder.CommonDesktopDirectory};
        foreach(var root in roots){
            string directory=Environment.GetFolderPath(root);if(!Directory.Exists(directory))continue;
            try{
                foreach(string path in Directory.EnumerateFiles(directory,"*.url",new EnumerationOptions{RecurseSubdirectories=true,IgnoreInaccessible=true,AttributesToSkip=FileAttributes.ReparsePoint})){
                    try{var item=ReadShortcut(path);if(item.Url.Length>0&&(!result.ContainsKey(item.Url)||Path.GetExtension(item.Icon).Equals(".ico",StringComparison.OrdinalIgnoreCase)))result[item.Url]=item.Icon;}catch{}
                }
            }catch{}
        }
        return result;
    }
}