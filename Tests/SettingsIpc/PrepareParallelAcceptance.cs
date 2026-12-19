using System.Diagnostics;
using System.IO.Pipes;
using System.Text.Json;
using TouchAssistant.Native;
using static BallAcceptanceObserver;

internal static class PrepareParallelAcceptance {
    // Explicit, narrow test-only command. Uses the existing native writer and
    // revision protocol; never edits a configuration file directly.
    internal static async Task<int> RunAsync(string[] args){
        if(args.Length!=4||!int.TryParse(args[1],out int pid)||pid<=0||
            !Path.IsPathFullyQualified(args[2])||args[3] is not ("Ball" or "Dial" or "DialHide" or "Glass")){
            Console.Error.WriteLine("--prepare-parallel <native-pid> <exact-installed-exe> Ball|Dial|DialHide|Glass");return 2;
        }
        try{
            var owner=ProcessIdentity(pid);string expected=Path.GetFullPath(args[2]);
            var root=Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.ProgramFiles),"WindowsApps")+Path.DirectorySeparatorChar;
            var folder=Path.GetFileName(Path.GetDirectoryName(expected))!;
            if(!expected.StartsWith(root,StringComparison.OrdinalIgnoreCase)||
                !(folder.StartsWith("8CA9F71E.TouchToys.NativeAcceptance_0.8.54.82_",StringComparison.OrdinalIgnoreCase)||folder.StartsWith("8CA9F71E.TouchToys.NativeAcceptance_0.8.54.83_",StringComparison.OrdinalIgnoreCase)||folder.StartsWith("8CA9F71E.TouchToys.NativeAcceptance_0.8.54.84_",StringComparison.OrdinalIgnoreCase)||folder.StartsWith("8CA9F71E.TouchToys.NativeAcceptance_0.8.54.85_",StringComparison.OrdinalIgnoreCase))||
                !folder.EndsWith("__pjecw6hemym0y",StringComparison.OrdinalIgnoreCase)||
                !string.Equals(Path.GetFileName(expected),"TouchToysNativeManual.exe",StringComparison.OrdinalIgnoreCase)||
                !string.Equals(owner.Image,expected,StringComparison.OrdinalIgnoreCase))throw new IOException("Unexpected R82/R83/R84/R85 isolated owner image.");
            var local=Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData);
            var original=Path.Combine(local,"TouchAssistant","settings.json");
            var isolated=Path.Combine(local,"TouchToysNativeDev","ManualTest","settings.json");
            string originalHash=HashFile(original),beforeHash=HashFile(isolated);
            if(originalHash=="MISSING"||beforeHash=="MISSING")throw new IOException("Configuration missing.");
            var client=new NativeSettingsClient(".ManualNativeTest");
            void RequireIdle(){
                if(GuardExists()||!Same(owner,ProcessIdentity(pid)))throw new IOException("Guard or owner changed.");
                foreach(var name in new[]{"TouchToys","TouchToysNative","TouchToysNativeManual","TouchToysCore","TouchToysTabletVolumeHelper"})
                    foreach(var process in Process.GetProcessesByName(name)){
                        using(process)if(process.Id!=pid&&process.SessionId==Process.GetCurrentProcess().SessionId)
                            throw new IOException("Another TouchToys process is still running.");
                    }
                if(HashFile(original)!=originalHash)throw new IOException("Original configuration changed.");
            }
            void Verify(NamedPipeClientStream pipe){VerifyPipeOwner(pipe,pid);RequireIdle();}
            RequireIdle();
            var inventory=await client.ObserveCaptureInventoryAsync(Verify);
            if(inventory.Channels!=0||inventory.Demands!=0||inventory.ExternalOwner!=0)throw new IOException("Presentation resources retained.");
            var snapshot=await client.ReadAsync(Verify);
            if(args[3]=="DialHide"){
                var before=await client.QueryDialPresentationAsync(Verify);
                if(before.Leased||before.MenuOpen||!before.Enabled||!before.Visible)throw new IOException("Dial is not visible and idle.");
                var ack=await client.DialStateAsync(false,Verify);
                var after=await client.QueryDialPresentationAsync(Verify);
                Console.WriteLine(JsonSerializer.Serialize(new{Role=args[3],Ack=ack,Before=before,After=after,OriginalUnchanged=HashFile(original)==originalHash,IsolatedUnchanged=HashFile(isolated)==beforeHash}));
                return ack==1&&!after.Enabled&&!after.Visible&&!after.Leased&&!after.MenuOpen&&HashFile(original)==originalHash&&HashFile(isolated)==beforeHash?0:1;
            }
            if(args[3]=="Dial"){
                var before=await client.QueryDialPresentationAsync(Verify);
                if(before.Leased||before.MenuOpen||before.Enabled||before.Visible)throw new IOException("Dial not disabled and idle.");
                var ack=await client.DialStateAsync(true,Verify);
                var after=await client.QueryDialPresentationAsync(Verify);
                Console.WriteLine(JsonSerializer.Serialize(new{Role=args[3],Ack=ack,Before=before,After=after,OriginalUnchanged=HashFile(original)==originalHash,IsolatedUnchanged=HashFile(isolated)==beforeHash}));
                return ack==3&&after.Enabled&&after.Visible&&!after.Leased&&!after.MenuOpen&&HashFile(original)==originalHash&&HashFile(isolated)==beforeHash?0:1;
            }
            if(args[3]=="Glass"){
                if(snapshot.Document["PanelMaterials"] is not System.Text.Json.Nodes.JsonObject materials)
                    throw new IOException("Invalid material map.");
                materials["Touch"]=8;materials["Dial"]=8;
                client.Write(snapshot.Revision,snapshot.Document,connected:Verify);
                var confirmed=await client.ReadAsync(Verify);
                bool exactMaterials=System.Text.Json.Nodes.JsonNode.DeepEquals(snapshot.Document,confirmed.Document);
                Console.WriteLine(JsonSerializer.Serialize(new{Role="Glass",OnlyRequestedFields=exactMaterials,OriginalUnchanged=HashFile(original)==originalHash,IsolatedHash=HashFile(isolated)}));
                return exactMaterials&&HashFile(original)==originalHash?0:1;
            }
            string key="BallEnabled";
            if(snapshot.Document[key]?.GetValue<bool>()!=false)throw new IOException("Expected disabled setting: "+key);
            await client.SetOverlayEnabledAsync(0,true,snapshot.Revision,Verify);
            var afterSnapshot=await client.ReadAsync(Verify);
            bool enabled=afterSnapshot.Document[key]?.GetValue<bool>()==true;
            // Verify that the sole intended JSON field changed, including unknown fields.
            snapshot.Document[key]=true;
            bool exact=System.Text.Json.Nodes.JsonNode.DeepEquals(snapshot.Document,afterSnapshot.Document);
            Console.WriteLine(JsonSerializer.Serialize(new{Role=args[3],Enabled=enabled,OnlyRequestedField=exact,OriginalUnchanged=HashFile(original)==originalHash,IsolatedHash=HashFile(isolated)}));
            return enabled&&exact&&HashFile(original)==originalHash?0:1;
        }catch(Exception e){Console.Error.WriteLine(e.Message);return 2;}
    }
}
