using System;
using System.IO;
using System.IO.Pipes;
using System.Text;
using System.Threading;
using Microsoft.Win32;

namespace TouchAssistant.Services;

// Small named-pipe bridge for touchtoys:// activations. The first process owns
// the pipe; later launches forward the URI and exit without touching settings.
internal static class AppUrlBridge
{
    internal const string Scheme="touchtoys";
    private static Thread? server;
    private static CancellationTokenSource? cancel;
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

    internal static bool TryForward(string uri)
    {
        try{
            using var client=new NamedPipeClientStream(".",PipeName,PipeDirection.Out);
            client.Connect(350);
            using var writer=new StreamWriter(client,new UTF8Encoding(false));
            writer.WriteLine(uri);writer.Flush();
            return true;
        }catch{return false;}
    }

    internal static void Start(Action<string> dispatch)
    {
        if(closing||server!=null)return;
        cancel=new CancellationTokenSource();var token=cancel.Token;
        server=new Thread(()=>Run(dispatch,token)){IsBackground=true,Name="TouchToys.UrlBridge"};
        server.Start();
    }

    private static void Run(Action<string> dispatch,CancellationToken token)
    {
        while(!token.IsCancellationRequested){
            try{
                using var pipe=new NamedPipeServerStream(PipeName,PipeDirection.In,1,PipeTransmissionMode.Byte,PipeOptions.Asynchronous|PipeOptions.CurrentUserOnly);
                pipe.WaitForConnectionAsync(token).GetAwaiter().GetResult();
                using var reader=new StreamReader(pipe,Encoding.UTF8);
                string? uri=reader.ReadLineAsync(token).AsTask().GetAwaiter().GetResult();
                if(!token.IsCancellationRequested&&!string.IsNullOrWhiteSpace(uri))dispatch(uri);
            }catch(OperationCanceledException){break;}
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
        }catch(Exception error){Diagnostics.Error(error,"AppUrlBridge.Register");}
    }
    private static bool IsPackaged(){try{return Windows.ApplicationModel.Package.Current!=null;}catch{return false;}}

    internal static bool StopForHostExit(){BeginHostExit();if(server!=null&&!server.Join(500)){stopFault=true;return false;}server=null;cancel?.Dispose();cancel=null;return !stopFault;}
    internal static void Dispose()=>StopForHostExit();
}
