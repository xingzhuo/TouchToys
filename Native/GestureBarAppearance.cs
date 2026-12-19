using System;
using System.Drawing;
using System.Drawing.Drawing2D;
using System.Drawing.Imaging;
using System.Runtime.InteropServices;
using System.Text;

namespace TouchAssistant.Native;

internal static class GestureBarAppearance
{
    [DllImport("user32", CharSet = CharSet.Unicode)] private static extern nint FindWindowEx(nint parent, nint after, string cls, string? title);
    [DllImport("user32")] private static extern bool IsWindowVisible(nint h);
    [DllImport("gdi32")] private static extern uint GetPixel(nint dc, int x, int y);
    public static int Bottom(Win32.RECT screen)
    {
        int bottom = screen.Bottom;
        foreach (string cls in new[] { "Shell_TrayWnd", "Shell_SecondaryTrayWnd" }) {
          nint window = 0;
          while ((window = FindWindowEx(0, window, cls, null)) != 0) {
            if (IsWindowVisible(window) && Win32.GetWindowRect(window, out var r)
                && r.Right > screen.Left && r.Left < screen.Right && r.Bottom >= screen.Bottom - 2 && r.Top > screen.Top + screen.Height / 2 && r.Top < screen.Bottom - 4)
                bottom = Math.Min(bottom, r.Top);
          }
        }
        return bottom;
    }
    public static bool Light(int x, int y, int width, bool? previous = null)
    {
        nint dc = Win32.GetDC(0);
        if(dc==0)return previous??true;
        try {
            double total = 0; int samples = 0;
            for (int i = 1; i <= 5; i++) { uint pixel = GetPixel(dc, x + width * i / 6, y - 3); if (pixel == uint.MaxValue) continue; total += .2126 * (pixel & 255) + .7152 * ((pixel >> 8) & 255) + .0722 * ((pixel >> 16) & 255); samples++; }
            return samples == 0 || total / samples < (previous == true ? 155 : previous == false ? 125 : 140);
        } finally { Win32.ReleaseDC(0, dc); }
    }
    public static void Draw(nint window, int x, int y, int width, int height, bool light,bool hint=false)
    {
        using var bitmap = new Bitmap(width, height, PixelFormat.Format32bppPArgb);
        using (var graphics = Graphics.FromImage(bitmap)) {
            graphics.SmoothingMode = SmoothingMode.AntiAlias;
            using var shape = new GraphicsPath(); float diameter = height - 1;
            shape.AddArc(0, 0, diameter, diameter, 90, 180); shape.AddArc(width - height, 0, diameter, diameter, 270, 180); shape.CloseFigure();
            using var fill = new SolidBrush(hint?Color.FromArgb(128,128,128,128):light ? Color.FromArgb(235, 245, 245, 245) : Color.FromArgb(235, 25, 25, 25)); graphics.FillPath(fill, shape);
        }
        LayeredFrame.Present(window,bitmap,new Win32.POINT(x,y));
    }
}
