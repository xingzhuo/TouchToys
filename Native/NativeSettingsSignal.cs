using System;
using System.Diagnostics;
using System.IO;
using System.IO.Pipes;
using System.Security.Principal;
using System.Threading;
using System.Threading.Tasks;

namespace TouchAssistant.Native;

internal static class NativeSettingsSignal
{
    private static int dirty;
    private static int running;

    internal static void Notify()
    {
        Interlocked.Exchange(ref dirty, 1);
        if (Interlocked.CompareExchange(ref running, 1, 0) == 0) _ = Task.Run(Deliver);
    }

    private static void Deliver()
    {
        try {
            using var identity = WindowsIdentity.GetCurrent();
            using var process = Process.GetCurrentProcess();
            string name = $"TouchToys.Reload.v1.{process.SessionId}.{identity.User!.Value}";
            while (Interlocked.Exchange(ref dirty, 0) != 0) {
                try {
                    using var pipe = new NamedPipeClientStream(".", name, PipeDirection.Out,
                        PipeOptions.CurrentUserOnly, TokenImpersonationLevel.Identification);
                    pipe.Connect(150);
                } catch (TimeoutException) { }
                  catch (IOException) { }
                  catch (UnauthorizedAccessException) { }
            }
        } finally {
            Interlocked.Exchange(ref running, 0);
            if (Volatile.Read(ref dirty) != 0) Notify();
        }
    }
}