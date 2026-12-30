using System;
using System.IO;
using System.IO.Pipes;
using System.Text;
using System.Threading;
using System.Runtime.InteropServices;
using Microsoft.Win32;

namespace TouchAssistant.Services;

// Small named-pipe bridge for touchtoys:// activations. The first process owns
// the pipe; later launches forward the URI and exit without touching settings.
internal static class AppUrlBridge
{
    internal const string Scheme="touchtoys";
    private static Thread? server;
    private static CancellationTokenSource? cancel;
    [DllImport("kernel32.dll",SetLastError=true)]
    private static extern bool GetNamedPipeClientSessionId(Microsoft.Win32.SafeHandles.SafePipeHandle pipe,out uint session);
    [DllImport("kernel32.dll",SetLastError=true)]
    private static extern bool GetNamedPipeServerSessionId(Microsoft.Win32.SafeHandles.SafePipeHandle pipe,out uint session);
    private static readonly uint SessionId=(uint)System.Diagnostics.Process.GetCurrentProcess().SessionId;
    private static bool closing,stopFault;
    internal static void BeginHostExit(){closing=true;try{cancel?.Cancel();}catch(Exception error){stopFault=true;Diagnostics.Error(error,"AppUrlBridge.Cancel");}}
    private static readonly string PipeName="TouchToys.Url."+Environment.UserName+"."+System.Diagnostics.Process.GetCurrentProcess().SessionId;

    internal static string? GetUriArgument(string[] args)
    {
        for(int i=0;i<args.Length;i++){
            if(string.Equals(args[i],"--uri",StringComparison.OrdinalIgnoreCase)&&i+1<args.Length)return args[i+1];
            if(args[i].StartsWith(Scheme+"://",StringComparison.OrdinalIgnoreCase))return args[i];
        }
        return null;
    }

    internal static async System.Threading.Tasks.Task<bool> ForwardWhenReadyAsync(string uri){
        if(!BuiltinCommands.TryGetWakeCommand(uri,out _))return false;var until=Environment.TickCount64+45000;
        while(Environment.TickCount64<until){
            using var client=new NamedPipeClientStream(".",PipeName,PipeDirection.InOut,PipeOptions.CurrentUserOnly);
            try{await client.ConnectAsync(350).ConfigureAwait(false);if(!GetNamedPipeServerSessionId(client.SafePipeHandle,out uint session)||session!=SessionId)return false;}
            catch(TimeoutException){await System.Threading.Tasks.Task.Delay(150).ConfigureAwait(false);continue;}
            catch(IOException){await System.Threading.Tasks.Task.Delay(150).ConfigureAwait(false);continue;}
            try{
                using var writer=new StreamWriter(client,new UTF8Encoding(false),1024,true);
                await writer.WriteLineAsync("wake:"+uri).ConfigureAwait(false);
                await writer.FlushAsync().ConfigureAwait(false);using var reply=new StreamReader(client,Encoding.UTF8);using var limit=new CancellationTokenSource(TimeSpan.FromSeconds(2));return await reply.ReadLineAsync(limit.Token).ConfigureAwait(false)=="accepted";
            }catch{return false;} // A partial delivery is never retried.
        }
        return false;
    }

    internal static bool TryForward(string uri)
    {
        if(!BuiltinCommands.CanTransport(uri))return false;
        try{
            using var client=new NamedPipeClientStream(".",PipeName,PipeDirection.Out);
            client.Connect(350);
            using var writer=new StreamWriter(client,new UTF8Encoding(false));
            writer.WriteLine(uri);writer.Flush();
            return true;
        }catch{return false;}
    }

    internal static void Start(Func<string,bool> dispatch)
    {
        if(closing||server!=null)return;
        cancel=new CancellationTokenSource();var token=cancel.Token;
        server=new Thread(()=>Run(dispatch,token)){IsBackground=true,Name="TouchToys.UrlBridge"};
        server.Start();
    }

    private static async System.Threading.Tasks.Task<string?> ReadBoundedLineAsync(StreamReader reader,CancellationToken token){
        using var limit=CancellationTokenSource.CreateLinkedTokenSource(token);limit.CancelAfter(2000);
        var result=new StringBuilder(264);char[] next=new char[1];
        while(result.Length<=261){
            if(await reader.ReadAsync(next.AsMemory(),limit.Token).ConfigureAwait(false)==0)return null;
            if(next[0]=='\n')return result.ToString();
            if(next[0]=='\r'){
                if(await reader.ReadAsync(next.AsMemory(),limit.Token).ConfigureAwait(false)==0||next[0]!='\n')return null;
                return result.ToString();
            }
            if(char.IsControl(next[0]))return null;
            result.Append(next[0]);
        }
        return null;
    }

    private static void Run(Func<string,bool> dispatch,CancellationToken token)
    {
        while(!token.IsCancellationRequested){
            try{
                using var pipe=new NamedPipeServerStream(PipeName,PipeDirection.InOut,1,PipeTransmissionMode.Byte,PipeOptions.Asynchronous|PipeOptions.CurrentUserOnly);
                pipe.WaitForConnectionAsync(token).GetAwaiter().GetResult();
                using var reader=new StreamReader(pipe,Encoding.UTF8);
                string? uri=ReadBoundedLineAsync(reader,token).GetAwaiter().GetResult();
                                if(!token.IsCancellationRequested&&!string.IsNullOrWhiteSpace(uri)){
                    if(uri.StartsWith("wake:",StringComparison.Ordinal)){
                        string raw=uri.Substring(5);
                        bool accepted=GetNamedPipeClientSessionId(pipe.SafePipeHandle,out uint session)&&session==SessionId&&BuiltinCommands.TryGetWakeCommand(raw,out _)&&dispatch(raw);
                        // Ack means the prepared Host dispatcher accepted this request.
                        using var reply=new StreamWriter(pipe,new UTF8Encoding(false),1024,true);
                        using var limit=CancellationTokenSource.CreateLinkedTokenSource(token);limit.CancelAfter(2000);
                        reply.WriteLineAsync((accepted?"accepted":"rejected").AsMemory(),limit.Token).GetAwaiter().GetResult();
                        reply.FlushAsync(limit.Token).GetAwaiter().GetResult();
                    }else dispatch(uri);
                }
            }catch(OperationCanceledException){if(token.IsCancellationRequested)break;}
            catch(IOException){if(token.IsCancellationRequested)break;}
            catch(Exception error){Diagnostics.Error(error,"AppUrlBridge");}
        }
    }

    internal static void RegisterScheme()
    {
        try{
            // Packaged MSIX apps must use the manifest's windows.protocol
            // extension. Registering the WindowsApps executable directly is
            // denied by ACL and cannot pass protocol activation args.
            if(IsPackaged()){
                try{Registry.CurrentUser.DeleteSubKeyTree(@"Software\Classes\"+Scheme,false);}catch{}
                return;
            }
            #if FORMAL_DESKTOP
            // Installed machine registration is owned and removed by Windows Installer.
            return;
#else
            string? exe=Environment.ProcessPath;
            if(string.IsNullOrWhiteSpace(exe))return;
            string path=@"Software\Classes\"+Scheme;
            string expectedCommand=$"\"{exe}\" --uri \"%1\"";
            // Core/Host switching starts a fresh process each time. Avoid
            // rewriting an already correct protocol registration on every wake.
            using(var existing=Registry.CurrentUser.OpenSubKey(path)){
                using var existingCommand=existing?.OpenSubKey(@"shell\open\command");
                if(existing?.GetValue("") is string title&&title=="URL:TouchToys"&&
                    existing.GetValue("URL Protocol") is string protocol&&protocol==""&&
                    existingCommand?.GetValue("") is string commandValue&&commandValue==expectedCommand)return;
            }
            using var key=Registry.CurrentUser.CreateSubKey(path);
            key.SetValue("","URL:TouchToys");
            key.SetValue("URL Protocol","");
            using var command=key.CreateSubKey(@"shell\open\command");
            command.SetValue("",expectedCommand);
#endif
        }catch(Exception error){Diagnostics.Error(error,"AppUrlBridge.Register");}
    }
    private static bool IsPackaged(){try{return Windows.ApplicationModel.Package.Current!=null;}catch{return false;}}

    internal static bool StopForHostExit(){BeginHostExit();if(server!=null&&!server.Join(500)){stopFault=true;return false;}server=null;cancel?.Dispose();cancel=null;return !stopFault;}
    internal static void Dispose()=>StopForHostExit();
}
