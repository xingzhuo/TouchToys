using System.Net;
using System.Net.Http;
using System.Runtime.InteropServices;
using System.Security.Cryptography;
using System.Text.Json;
using TouchAssistant.Services;

internal static class GithubUpdateChecks
{
    internal static async Task Run(Action<bool,string> check)
    {
        var version=new Version(0,8,55,2);
        byte[] binary=new byte[2048];
        binary[0]=0x4d;binary[1]=0x5a;binary[60]=64;binary[64]=0x50;binary[65]=0x45;binary[68]=0x64;binary[69]=0x86;
        var digest=Convert.ToHexString(SHA256.HashData(binary)).ToLowerInvariant();
        string name="TouchToys-0.8.55.3-x64-Setup.exe";
        string url="https://github.com/xingzhuo/TouchToys/releases/download/v0.8.55.3/"+name;
        string json(string tag="v0.8.55.3",string assetName="",string assetUrl="",string sha="",bool draft=false,bool preview=false,long size=2048)
            =>JsonSerializer.Serialize(new {tag_name=tag, draft,prerelease=preview,assets=new[]{new{name=assetName==""?name:assetName,browser_download_url=assetUrl==""?url:assetUrl,size,digest=sha==""?"sha256:"+digest:sha,state="uploaded"}}});
        GithubUpdates.Discovery? Select(string body,string arch="x64")
        {using var doc=JsonDocument.Parse(body);return GithubUpdates.Select(doc.RootElement,version,arch);}
        var candidate=Select(json())!.Installer!;
        check(candidate.Name==name&&candidate.Size==binary.Length&&candidate.Url.AbsoluteUri==url,"official EXE selected with SHA and bytes");
        check(Select(json(tag:"v0.8.55.2"))==null&&Select(json(tag:"v0.8.55.1"))==null,"same or old versions rejected");
        check(Select(json(tag:"v0.8.55.3-beta"))==null&&Select(json(draft:true))==null&&Select(json(preview:true))==null,"prerelease and draft ignored");
        check(Select(json(),"arm64")!.Installer==null&&Select(json(),"x86")!.Installer==null,"wrong architecture never offered");
        check(Select(json(assetName:"TouchToys.zip"))!.Installer==null,"legacy zip never offered");
        check(Select(json(assetUrl:"https://evil.example/"+name))!.Installer==null,"arbitrary URL rejected");
        check(Select(json(sha:"sha1:"+digest))!.Installer==null&&Select(json(sha:"missing"))!.Installer==null,"digest required");
        check(Select(json(size:GithubUpdates.MaxAssetSize+1))!.Installer==null,"oversized asset rejected");
        check(GithubUpdates.ArchitectureName(Architecture.Arm64)=="arm64"&&GithubUpdates.ArchitectureName(Architecture.X86)==null,"architecture selection uses OS architecture");
        check(!GithubUpdates.SafeRedirect(new Uri("http://release-assets.githubusercontent.com/a"))&&!GithubUpdates.SafeRedirect(new Uri("https://release-assets.githubusercontent.com.evil.test/a"))&&!GithubUpdates.SafeRedirect(new Uri("https://evil@release-assets.githubusercontent.com/a"))&&!GithubUpdates.SafeRedirect(new Uri("https://release-assets.githubusercontent.com:444/a")),"redirect strict HTTPS and exact hostname");
        HttpResponseMessage Redirect(string to)=>new(HttpStatusCode.Found){Headers={Location=new Uri(to)}};
        HttpResponseMessage Data(byte[] bytes)=>new(HttpStatusCode.OK){Content=new ByteArrayContent(bytes)};
        var calls=0;
        using(var client=new GithubUpdates(new Handler(req=>{calls++;return Data(System.Text.Encoding.UTF8.GetBytes(json()));})))
        {var found=await client.CheckAsync(version,"x64",default);check(found?.Installer?.Name==name&&calls==1,"actual discovery entrypoint with controlled response");}
        string? path=null;
        using(var client=new GithubUpdates(new Handler(req=>req.RequestUri!.Host=="github.com"?Redirect("https://release-assets.githubusercontent.com/fake?token=x"):Data(binary))))
        {
            await client.InstallAsync(candidate,null,p=>{path=p;check(File.ReadAllBytes(p).SequenceEqual(binary),"verified executable passed only to substituted start");check(File.ReadAllText(p+":Zone.Identifier").Contains("ZoneId=3"),"Internet zone retained");},default);
        }
        if(path!=null){File.Delete(path);Directory.Delete(Path.GetDirectoryName(path)!);}
        async Task Reject(Func<HttpRequestMessage,HttpResponseMessage> reply,string description,CancellationToken cancel=default)
        {
            bool launched=false,failed=false;
            using var client=new GithubUpdates(new Handler(reply));
            try{await client.InstallAsync(candidate,null,_=>launched=true,cancel);}catch(Exception){failed=true;}
            check(failed&&!launched,description);
        }
        await Reject(_=>Redirect("https://evil.test/a"),"off-domain redirect rejected before executing");
        await Reject(_=>Data(new byte[2048]),"wrong hash rejected before executing");
        await Reject(_=>Data(new byte[2047]),"wrong length rejected before executing");
        await Reject(_=>Data(binary),"cancelled attempt rejected before executing",new CancellationToken(true));
        await Reject(_=>new(HttpStatusCode.ServiceUnavailable),"HTTP failure cannot execute");
        check(!GithubUpdates.MatchesBootstrap(new MemoryStream(binary),"arm64"),"wrong executable PE architecture rejected");
    }
    private sealed class Handler(Func<HttpRequestMessage,HttpResponseMessage> response) : HttpMessageHandler
    {
        protected override Task<HttpResponseMessage> SendAsync(HttpRequestMessage request,CancellationToken token){token.ThrowIfCancellationRequested();return Task.FromResult(response(request));}
    }
}
