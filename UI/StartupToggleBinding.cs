using System;
using System.Threading.Tasks;
using Microsoft.UI.Xaml.Controls;

namespace TouchAssistant.UI;

// System startup state belongs to Windows, not SettingsStore. A request may
// await OS/UI policy; keep its requested display state until verified readback.
internal sealed class StartupToggleBinding
{
    private readonly ToggleSwitch control;
    private readonly Func<bool> read, canEdit, suppress;
    private readonly Func<bool,Task> write;
    private readonly Action<string> report;
    private bool pending, requested;

    internal StartupToggleBinding(ToggleSwitch control,Func<bool> read,Func<bool,Task> write,
        Func<bool> canEdit,Action<string> report,Func<bool>? suppress=null)
    {
        this.control=control;this.read=read;this.write=write;this.canEdit=canEdit;
        this.report=report;this.suppress=suppress??(()=>false);
        control.Toggled+=async (_,_)=>await ApplyAsync(control.IsOn);
    }

    internal bool Read()=>pending?requested:read();

    private async Task ApplyAsync(bool value)
    {
        if(pending||suppress()||!canEdit()||value==read())return;
        pending=true;requested=value;control.IsEnabled=false;
        try{await write(value);}
        catch(Exception error){if(canEdit())report(error.Message);}
        finally{
            // Keep the write guard active during rollback/readback so the
            // resulting Toggled event cannot issue another registration.
            try{control.IsOn=read();}
            finally{pending=false;control.IsEnabled=canEdit();}
        }
    }

#if DEBUG
    internal static async Task CheckAsync()
    {
        var control=new ToggleSwitch{IsOn=false};
        bool actual=false;int writes=0,reports=0;bool editable=true;
        TaskCompletionSource<bool> completion=new();
        var binding=new StartupToggleBinding(control,()=>actual,async value=>{
            writes++;await completion.Task;actual=value;
        },()=>editable,_=>reports++);
        control.IsOn=true;
        if(writes!=1||!binding.Read()||control.IsEnabled)throw new InvalidOperationException("Startup enable did not enter pending state.");
        if(control.IsOn!=binding.Read())throw new InvalidOperationException("Pending readback reversed the request.");
        completion.SetResult(true);
        await Task.Yield();
        if(!actual||!control.IsOn||!control.IsEnabled||writes!=1||reports!=0)throw new InvalidOperationException("Startup enable readback failed.");
        completion=new();
        control.IsOn=false;
        if(writes!=2||binding.Read()||control.IsEnabled)throw new InvalidOperationException("Startup disable not pending.");
        completion.SetException(new InvalidOperationException("policy denied"));
        await Task.Yield();
        if(!actual||!control.IsOn||!control.IsEnabled||writes!=2||reports!=1)throw new InvalidOperationException("Denied startup request did not restore OS state.");
        completion=new();
        control.IsOn=false;
        completion.SetResult(true);
        await Task.Yield();
        if(actual||control.IsOn||!control.IsEnabled||writes!=3||reports!=1)throw new InvalidOperationException("Startup disable readback failed.");
        editable=false;
        control.IsOn=true;
        if(writes!=3)throw new InvalidOperationException("Unavailable backend issued startup request.");
    }
#endif
}
