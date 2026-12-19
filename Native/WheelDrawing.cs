using System;
using System.Drawing;
using System.Drawing.Drawing2D;
using System.Drawing.Imaging;
using System.Collections.Generic;
using TouchAssistant.Models;
namespace TouchAssistant.Native;
internal static class WheelDrawing {
 internal static GraphicsPath SectorPath(int i){
    var path=new GraphicsPath();float angle=-112.5f+i*45;
    path.AddArc(-108,-108,216,216,angle+1,43);
    path.AddArc(-50,-50,100,100,angle+42.5f,-40);
    path.CloseFigure();return path;
 }
 public static void Draw(Graphics g,IReadOnlyList<GestureAction> actions,Bitmap?[] customIcons,int selected,double wheelProgress=1,Settings? settings=null,bool glassForeground=false){
                for (int i = 0; i < 8; i++)
                {
                    using var path = SectorPath(i);
                    var accent = UI.AccentTheme.Color;
                    using var fill = new SolidBrush(i == selected ? Color.FromArgb((int)(255 * wheelProgress), accent.R, accent.G, accent.B) : Color.FromArgb((int)(245 * wheelProgress), 92, 92, 92));
                    if(glassForeground&&i!=selected){}else if(settings!=null&&i!=selected){using var material=NativeMaterial.Create(settings,"Touch",fill.Color,new RectangleF(-108,-108,216,216));g.FillPath(material,path);}else g.FillPath(fill,path);
                    var action = actions[i]; if((action.AppearanceDestination&1)==0)continue; string glyph = action.Icon;
                    bool hasIcon = customIcons[i] != null || glyph.Length > 0;
                    double radians = (-90 + i * 45) * Math.PI / 180;
                    float cx = (float)(79 * Math.Cos(radians)), cy = (float)(79 * Math.Sin(radians));
                    float iconY = cy - (action.Label.Length > 0 ? 6 : 0);
                    // Outline glyphs preserve premultiplied alpha during the same transform as the sectors.
                    using var ink = new SolidBrush(Color.FromArgb((int)(255 * wheelProgress), Color.White));
                    using var format = new StringFormat { Alignment = StringAlignment.Center, LineAlignment = StringAlignment.Center };
                    if (customIcons[i] is Bitmap custom)
                    {
                        using var attributes = new ImageAttributes(); attributes.SetColorMatrix(new ColorMatrix { Matrix33 = (float)wheelProgress });
                        float ratio = Math.Min(24f / custom.Width, 24f / custom.Height);
                        var box = Rectangle.Round(new RectangleF(cx - custom.Width * ratio / 2, iconY - custom.Height * ratio / 2, custom.Width * ratio, custom.Height * ratio));
                        g.DrawImage(custom, box, 0, 0, custom.Width, custom.Height, GraphicsUnit.Pixel, attributes);
                    }
                    else if (glyph.Length > 0)
                    {
                        using var family = new FontFamily(SystemIconFont.Resolve(action.IconFont)); using var outline = new GraphicsPath();
                        outline.AddString(glyph, family, 0, 23, new PointF(cx, iconY), format); g.FillPath(ink, outline);
                    }
                    if (action.Label.Length > 0)
                    {
                        using var family = new FontFamily("Segoe UI"); using var letters = new GraphicsPath();
                        format.Trimming = StringTrimming.EllipsisCharacter; format.FormatFlags = StringFormatFlags.NoWrap;
                        using var textInk = new SolidBrush(Color.FromArgb((int)(255 * wheelProgress * action.TextOpacity), ColorTranslator.FromHtml(action.TextColor)));
                        letters.AddString(action.Label, family, 0, 10, new RectangleF(cx - 25, hasIcon ? cy + 6 : cy - 7, 50, 15), format); g.FillPath(textInk, letters);
                    }
                }
                
 }
}
