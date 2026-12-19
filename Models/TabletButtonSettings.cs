using System.Collections.Generic;
namespace TouchAssistant.Models;
public sealed class TabletButtonSettings
{
    // Surface Pro X verified standard HID usages; paths are always discovered locally.
    public int UsagePage {get;set;}=1;
    public int Usage {get;set;}=13;
    public string InputPath {get;set;}="";
    public string VolumeDevice {get;set;}="";
    public string VolumeMode {get;set;}="None";
    public Dictionary<string,GestureAction> Actions {get;set;}=new();
    public static readonly string[] Labels={"电源键：单击","电源键：双击","电源键：三击","电源键：长按","音量+：单击","音量+：双击","音量+：三击","音量+：长按","音量-：单击","音量-：双击","音量-：三击","音量-：长按","电源键+音量+","电源键+音量-","音量+&音量-"};
    public void Normalize(){UsagePage=1;Usage=13;InputPath??="";VolumeDevice??="";if(VolumeMode is not ("None" or "Block" or "Power" or "Restore"))VolumeMode="None";Actions??=new();for(int i=0;i<15;i++)if(!Actions.TryGetValue(i.ToString(),out var action)||action==null)Actions[i.ToString()]=new();}
}
