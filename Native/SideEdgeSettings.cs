using System;
using System.Collections.Generic;
using System.IO;
using System.Text.Json;
using Microsoft.Win32;
using TouchAssistant.Models;
using TouchAssistant.Services;
namespace TouchAssistant.Native;
internal sealed class SideEdgeSettings:IDisposable
{
    private const string Key=@"Software\Microsoft\Wisp\Touch";
    private readonly SettingsStore store;
    private readonly string journal;
    private Dictionary<string,int?> saved=new();
    private bool disposed,restorationFault;
    internal SideEdgeSettings(SettingsStore store,bool restoreOnly=false){this.store=store;journal=Path.Combine(store.StorageDirectory,Core.SideEdgeRecoveryJournal.FileName);
        if(File.Exists(journal)){
            saved=JsonSerializer.Deserialize<Dictionary<string,int?>>(File.ReadAllText(journal))??throw new InvalidDataException("Null side-edge ledger");
            foreach(var name in saved.Keys)if(name!="Left_Edgy_Enabled"&&name!="Right_Edgy_Enabled")throw new InvalidDataException("Unknown side-edge ledger entry");
        }
        disposed=restoreOnly;
        if(!restoreOnly)store.Changed+=Update;
        if(!restoreOnly||saved.Count!=0)Update();
        else if(File.Exists(journal))Save(); // Normalize a valid empty historical ledger.
    }
    internal static bool TryRecoverStandalone(SettingsStore store){
        if(!store.OwnsExclusiveLegacyWriter)return false;
        Core.SideEdgeRecoveryJournal.RequireRegularFile(store.StorageDirectory);
        using var settings=new SideEdgeSettings(store,restoreOnly:true);
        return settings.StopForHostExit()&&!Core.SideEdgeRecoveryJournal.NeedsRecovery(store.StorageDirectory);
    }
    private void Save(){if(saved.Count==0){Core.SideEdgeRecoveryJournal.ClearRestored(store.StorageDirectory);return;}Directory.CreateDirectory(store.StorageDirectory);string temp=journal+".tmp";File.WriteAllText(temp,JsonSerializer.Serialize(saved));File.Move(temp,journal,true);}
    private void Update(){
        try{
            using var key=Registry.CurrentUser.CreateSubKey(Key);
            foreach(var (index,name) in new[]{(0,"Left_Edgy_Enabled"),(3,"Right_Edgy_Enabled")}){
                bool enabled=!disposed&&store.Value.EdgeGestures[index].Enabled&&store.Value.EdgeGestures[index].Kind!=ActionKind.None;
                if(enabled){
                    if(!saved.ContainsKey(name)){object? old=key.GetValue(name);if(old!=null&&old is not int){Diagnostics.Event("SideEdge",name+": 非 DWORD 原值，跳过");continue;}saved[name]=old as int?;Save();key.SetValue(name,0,RegistryValueKind.DWord);Diagnostics.Event("SideEdge",name+": 已禁用系统对应侧；可能需重新登录生效");}
                }else if(saved.TryGetValue(name,out var old)){
                    // Respect a later change made by the user or another program.
                    if(!Core.OwnedStateRestore.TryRestore<object?>(old,0,key.GetValue(name),value=>{if(value is int number)key.SetValue(name,number,RegistryValueKind.DWord);else key.DeleteValue(name,false);},()=>key.GetValue(name))){restorationFault=true;continue;}
                    saved.Remove(name);try{Save();}catch{saved[name]=old;throw;}Diagnostics.Event("SideEdge",name+": 已释放并恢复原设置");
                }
            }
        }catch(Exception e){restorationFault=true;Diagnostics.Error(e,"SideEdge");}
    }
    internal bool StopForHostExit(){if(!disposed){disposed=true;store.Changed-=Update;Update();}return !restorationFault&&saved.Count==0;}
    public void Dispose()=>StopForHostExit();
}
