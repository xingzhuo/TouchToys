using System.Drawing;
using System.Drawing.Drawing2D;
using TouchAssistant.Models;
namespace TouchAssistant.Native;
internal static class NativeMaterial{
 internal static Brush Create(Settings settings,string group,Color color,RectangleF bounds){
  return new SolidBrush(color);
 }
}