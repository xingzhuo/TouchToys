using System;
using System.Runtime.InteropServices;
using Microsoft.UI.Xaml;
using TouchAssistant.Models;
namespace TouchAssistant.Native;
internal sealed class SettingsResizeSurface{
 delegate nint Subclass(nint h,uint m,nuint w,nint l,nuint id,nuint data);
 readonly Subclass callback;readonly SettingsStore store;readonly Window window;
 [DllImport("comctl32.dll")]static extern bool SetWindowSubclass(nint h,Subclass callback,nuint id,nuint data);
 [DllImport("comctl32.dll")]static extern bool RemoveWindowSubclass(nint h,Subclass callback,nuint id);
 [DllImport("comctl32.dll")]static extern nint DefSubclassProc(nint h,uint m,nuint w,nint l);
 [DllImport("user32.dll")]static extern bool GetClientRect(nint h,out Win32.RECT r);
 [DllImport("user32.dll")]static extern int FillRect(nint dc,ref Win32.RECT r,nint brush);
 [DllImport("gdi32.dll")]static extern nint CreateSolidBrush(uint color);
 public SettingsResizeSurface(Window window,SettingsStore store){this.store=store;this.window=window;callback=Procedure;var h=UI.Ui.Handle(window);SetWindowSubclass(h,callback,818,0);window.Closed+=(_,_)=>RemoveWindowSubclass(h,callback,818);}
 nint Procedure(nint h,uint m,nuint w,nint l,nuint id,nuint data){
  if(m==0x14&&w!=0){bool dark=(window.Content as FrameworkElement)?.ActualTheme==ElementTheme.Dark;var color=System.Drawing.Color.FromArgb(dark?32:243,dark?32:243,dark?32:243);if(store.Value.MaterialFor("Settings")==PanelMaterial.Solid)try{color=System.Drawing.ColorTranslator.FromHtml(store.Value.PanelSolidColor);}catch{}var brush=CreateSolidBrush((uint)(color.R|color.G<<8|color.B<<16));try{GetClientRect(h,out var r);FillRect((nint)w,ref r,brush);}finally{Win32.DeleteObject(brush);}return 1;}
  return DefSubclassProc(h,m,w,l);
 }
}