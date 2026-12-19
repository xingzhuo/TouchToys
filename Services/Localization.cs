using System;
using System.Collections.Generic;
using System.Globalization;
using System.IO;
using System.Reflection;

namespace TouchAssistant.Services;

internal static class Localization
{
    internal static readonly string[] Codes={"system","zh-CN","zh-TW","en","ja","ko","de","fr","es"};
    internal static readonly string[] Names={"跟随系统 / System","简体中文","繁體中文","English","日本語","한국어","Deutsch","Français","Español"};
    // Keep only one locale's immutable translation map. Simplified Chinese
    // directly uses source keys and does not need to load the TSV at startup.
    private sealed record Locale(string Language,Dictionary<string,string>? Catalog);
    private static Locale current=new("zh-CN",null);
    private static readonly string[] translatedCodes={"zh-TW","en","ja","ko","de","fr","es"};
    private static readonly object useGate=new();
    private static readonly Lazy<Dictionary<string,string>> sourceKeys=new(()=>Load(-1));
    internal static string Language=>System.Threading.Volatile.Read(ref current).Language;
    internal static event Action? Changed;
    internal static int Count=>(System.Threading.Volatile.Read(ref current).Catalog??sourceKeys.Value).Count;
    internal static bool Has(string key)=>(System.Threading.Volatile.Read(ref current).Catalog??sourceKeys.Value).ContainsKey(key);
    internal static void Use(string? code)
    {
        if(string.IsNullOrEmpty(code)||code=="system")code=CultureInfo.InstalledUICulture.Name;
        code=code.Trim();
        string language;
        if(code.StartsWith("zh",StringComparison.OrdinalIgnoreCase))
        {
            bool traditional=code.Contains("TW",StringComparison.OrdinalIgnoreCase)
                ||code.Contains("HK",StringComparison.OrdinalIgnoreCase)
                ||code.Contains("MO",StringComparison.OrdinalIgnoreCase)
                ||code.Contains("Hant",StringComparison.OrdinalIgnoreCase);
            language=traditional?"zh-TW":"zh-CN";
        }
        else language=code.Split('-')[0].ToLowerInvariant();
        int column=Array.IndexOf(translatedCodes,language);
        if(column<0)language="zh-CN";
        lock(useGate){
            if(current.Language==language)return;
            System.Threading.Volatile.Write(ref current,new Locale(language,column<0?null:Load(column)));
        }
        Changed?.Invoke();
    }
    // The key is the simplified-Chinese source string. Non-Chinese locales fall
    // back to English rather than leaking Chinese when a single cell is missing.
    internal static string T(string text)
    {
        var catalog=System.Threading.Volatile.Read(ref current).Catalog;
        return catalog!=null&&catalog.TryGetValue(text,out var value)?value:text;
    }
    internal static string T(string text,params object?[] args)
    {
        string format=T(text);
        if(args.Length==0)return format;
        try{return string.Format(CultureInfo.CurrentCulture,format,args);}
        catch(FormatException){return format;}
    }

    private static Dictionary<string,string> Load(int column)
    {
        var result=new Dictionary<string,string>(StringComparer.Ordinal);
        using var input=Assembly.GetExecutingAssembly().GetManifestResourceStream("TouchToys.Localization.tsv");
        if(input==null)return result;using var reader=new StreamReader(input);
        // Nine slots distinguish an invalid extra column from eight valid cells.
        Span<Range> cells=stackalloc Range[9];
        while(reader.ReadLine() is {} line)
        {
            var span=line.AsSpan();
            if(span.Split(cells,'\t')!=8||span[cells[0]].Trim().IsEmpty)continue;
            string key=span[cells[0]].ToString();
            var value=column<0?default:span[cells[column+1]];
            if(column>=0&&value.IsEmpty)value=span[cells[2]];
            string translation=value.IsEmpty?key:value.ToString();
            if(!result.TryAdd(key,translation))
                Diagnostics.Event("Localization",$"Duplicated key ignored: {key}");
        }
        return result;
    }
}