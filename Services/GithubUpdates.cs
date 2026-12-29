using System;
using System.Diagnostics;
using System.IO;
using System.Linq;
using System.Net;
using System.Net.Http;
using System.Runtime.InteropServices;
using System.Security.Cryptography;
using System.Text.Json;
using System.Threading;
using System.Threading.Tasks;

namespace TouchAssistant.Services;

// The REST response and asset redirects are authenticated by HTTPS. Never
// interpret release notes, arbitrary URLs, or unsigned third-party checksums.
internal sealed class GithubUpdates : IDisposable
{
    internal const string Repository = "xingzhuo/TouchToys";
    internal static readonly Uri Latest = new("https://api.github.com/repos/"+Repository+"/releases/latest");
    internal const long MaxAssetSize = 512L*1024*1024;
    private readonly HttpClient client;
    internal GithubUpdates() : this(new HttpClientHandler { AllowAutoRedirect=false, UseCookies=false }) {}
    internal GithubUpdates(HttpMessageHandler handler)
    {
        client=new HttpClient(handler){Timeout=Timeout.InfiniteTimeSpan};
        client.DefaultRequestHeaders.UserAgent.ParseAdd("TouchToys-Updater/1");
    }
    internal record Asset(Version Version, string Name, Uri Url, long Size, string Sha256, string Arch);
    internal record Discovery(Version Version, Asset? Installer);
    internal static string? ArchitectureName(Architecture arch)=>arch switch { Architecture.X64=>"x64",Architecture.Arm64=>"arm64",_=>null };
    internal static Version? StableVersion(string? tag)
    {
        if(tag==null)return null;
        if(tag.StartsWith("v",StringComparison.Ordinal))tag=tag.Substring(1);
        var parts=tag.Split('.');
        if(parts.Length<3||parts.Length>4||parts.Any(p=>p.Length==0||p.Any(c=>c<'0'||c>'9')||(p.Length>1&&p[0]=='0')))return null;
        if(!Version.TryParse(tag,out var v))return null;
        return v.Revision<0?new Version(v.Major,v.Minor,v.Build,0):v;
    }
    internal static Discovery? Select(JsonElement item,Version current,string arch)
    {
        if(item.GetProperty("draft").GetBoolean()||item.GetProperty("prerelease").GetBoolean())return null;
        var tag=item.GetProperty("tag_name").GetString();
        var version=StableVersion(tag);
        if(version==null||version<=current)return null;
        if(arch!="x64"&&arch!="arm64")return new(version,null);
        var name="TouchToys-"+(version.Revision==0?version.ToString(3):version.ToString())+"-"+arch+"-Setup.exe";
        var canonical=new Uri("https://github.com/"+Repository+"/releases/download/"+tag+"/"+name);
        var matches=item.GetProperty("assets").EnumerateArray().Where(a=>a.GetProperty("name").GetString()==name).ToArray();
        if(matches.Length!=1)return new(version,null);
        var asset=matches[0];
        if(!asset.TryGetProperty("state",out var state)||state.GetString()!="uploaded"||
           !asset.TryGetProperty("browser_download_url",out var url)||url.GetString()!=canonical.AbsoluteUri||
           !asset.TryGetProperty("size",out var len)||!len.TryGetInt64(out var size)||size<1024||size>MaxAssetSize||
           !asset.TryGetProperty("digest",out var hash)||hash.ValueKind!=JsonValueKind.String)return new(version,null);
        var digest=hash.GetString()!;
        if(digest.Length!=71||!digest.StartsWith("sha256:",StringComparison.Ordinal)||digest.Substring(7).Any(c=>!Uri.IsHexDigit(c)))return new(version,null);
        return new(version,new(version,name,canonical,size,digest.Substring(7),arch));
    }
    internal async Task<Discovery?> CheckAsync(Version current,string arch,CancellationToken cancel)
    {
        using var timeout=CancellationTokenSource.CreateLinkedTokenSource(cancel);
        timeout.CancelAfter(TimeSpan.FromSeconds(45));
        using var request=new HttpRequestMessage(HttpMethod.Get,Latest);
        request.Headers.Accept.ParseAdd("application/vnd.github+json");
        request.Headers.Add("X-GitHub-Api-Version","2022-11-28");
        using var response=await client.SendAsync(request,HttpCompletionOption.ResponseHeadersRead,timeout.Token).ConfigureAwait(false);
        if(response.StatusCode==HttpStatusCode.NotFound)return null;
        response.EnsureSuccessStatusCode();
        using var body=await response.Content.ReadAsStreamAsync(timeout.Token).ConfigureAwait(false);
        using var bytes=new MemoryStream();
        var buffer=new byte[32768];
        int n;
        while((n=await body.ReadAsync(buffer,timeout.Token).ConfigureAwait(false))!=0)
        {
            if(bytes.Length+n>2*1024*1024)throw new InvalidDataException("Oversized release metadata.");
            bytes.Write(buffer,0,n);
        }
        bytes.Position=0;
        using var json=JsonDocument.Parse(bytes,new JsonDocumentOptions{MaxDepth=32});
        return Select(json.RootElement,current,arch);
    }
    internal static bool SafeRedirect(Uri uri)=>uri.IsAbsoluteUri&&uri.Scheme=="https"&&uri.IsDefaultPort&&
        string.IsNullOrEmpty(uri.UserInfo)&&string.IsNullOrEmpty(uri.Fragment)&&
        (uri.Host=="release-assets.githubusercontent.com"||uri.Host=="objects.githubusercontent.com");
    internal async Task InstallAsync(Asset asset,IProgress<int>? progress,Action<string> execute,CancellationToken cancel)
    {
        // An isolated, randomly named directory, never an existing path from a release.
        var directory=Directory.CreateTempSubdirectory("TouchToys-update-");
        var file=Path.Combine(directory.FullName,asset.Name);
        bool launched=false;
        try
        {
            if((directory.Attributes&FileAttributes.ReparsePoint)!=0||Path.GetFileName(file)!=asset.Name)throw new InvalidDataException("Unsafe update path.");
            using var deadline=CancellationTokenSource.CreateLinkedTokenSource(cancel);
            deadline.CancelAfter(TimeSpan.FromMinutes(30));
            var token=deadline.Token;
            Uri next=asset.Url;
            for(int hops=0;;hops++)
            {
                if(hops>4)throw new InvalidDataException("Too many redirects.");
                using var request=new HttpRequestMessage(HttpMethod.Get,next);
                using var response=await client.SendAsync(request,HttpCompletionOption.ResponseHeadersRead,token).ConfigureAwait(false);
                if((int)response.StatusCode is 301 or 302 or 303 or 307 or 308)
                {
                    var target=response.Headers.Location;
                    if(target==null||!SafeRedirect(target))throw new InvalidDataException("Untrusted release redirect.");
                    next=target;continue;
                }
                response.EnsureSuccessStatusCode();
                if(response.StatusCode!=HttpStatusCode.OK||
                   (response.Content.Headers.ContentLength is long length&&length!=asset.Size))throw new InvalidDataException("Incorrect asset length.");
                using var digest=IncrementalHash.CreateHash(HashAlgorithmName.SHA256);
                await using var body=await response.Content.ReadAsStreamAsync(token).ConfigureAwait(false);
                await using var output=new FileStream(file,FileMode.CreateNew,FileAccess.Write,FileShare.None,131072,true);
                var buffer=new byte[131072];
                long total=0;int read,last=-1;
                while((read=await body.ReadAsync(buffer,token).ConfigureAwait(false))!=0)
                {
                    total+=read;if(total>asset.Size)throw new InvalidDataException("Asset exceeds advertised size.");
                    digest.AppendData(buffer,0,read);
                    await output.WriteAsync(buffer.AsMemory(0,read),token).ConfigureAwait(false);
                    int percent=(int)(total*100/asset.Size);
                    if(percent!=last){last=percent;progress?.Report(percent);}
                }
                if(total!=asset.Size||!CryptographicOperations.FixedTimeEquals(digest.GetHashAndReset(),Convert.FromHexString(asset.Sha256)))
                    throw new InvalidDataException("Asset SHA-256 or size verification failed.");
                await output.FlushAsync(token).ConfigureAwait(false);
                break;
            }
            // Preserve ordinary Windows security prompts (including Internet zone).
            // Hold a read-only handle denying writers and deletion through launch.
            using var locked=new FileStream(file,FileMode.Open,FileAccess.Read,FileShare.Read);
            if(locked.Length!=asset.Size||!CryptographicOperations.FixedTimeEquals(SHA256.HashData(locked),Convert.FromHexString(asset.Sha256)))
                throw new InvalidDataException("Downloaded file was modified.");
            locked.Position=0;
            if(!MatchesBootstrap(locked,asset.Arch))throw new InvalidDataException("Wrong executable architecture.");
            File.WriteAllText(file+":Zone.Identifier","[ZoneTransfer]\r\nZoneId=3\r\nHostUrl="+asset.Url.AbsoluteUri+"\r\n");
            token.ThrowIfCancellationRequested();
            execute(file);launched=true;
        }
        finally
        {
            // The bootstrap needs the original path for its normal UAC relaunch.
            // Only remove our failed/cancelled attempt, never arbitrary files.
            if(!launched){try{File.Delete(file);Directory.Delete(directory.FullName);}catch(IOException){}catch(UnauthorizedAccessException){}}
        }
    }
    internal static bool MatchesBootstrap(Stream bytes,string arch)
    {
        using var reader=new BinaryReader(bytes,System.Text.Encoding.UTF8,true);
        if(bytes.Length<64||reader.ReadUInt16()!=0x5A4D)return false;
        bytes.Position=60;int offset=reader.ReadInt32();
        if(offset<64||offset>bytes.Length-6)return false;
        bytes.Position=offset;if(reader.ReadUInt32()!=0x4550)return false;
        ushort machine=reader.ReadUInt16();
        return arch=="x64"?machine==0x8664:arch=="arm64"&&(machine==0xAA64||machine==0x014C);
    }
    internal static void StartInstaller(string file)
    {
        using var process=Process.Start(new ProcessStartInfo(file){UseShellExecute=true,WorkingDirectory=Path.GetDirectoryName(file)!});
        if(process==null)throw new InvalidOperationException("Installer did not start.");
    }
    public void Dispose()=>client.Dispose();
}
