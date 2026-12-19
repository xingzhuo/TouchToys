using System;
using System.Drawing;
using TouchAssistant.Core;

namespace TouchAssistant.Native;

internal static class GamepadButtonCaption
{
    internal static void Draw(Graphics g, string text, Brush ink, float width, float height, bool underIcon, StringFormat format)
    {
        if (text.Length == 0) return;
        float inset = Math.Clamp(width * .08f, 2f, 6f);
        float top = underIcon ? height * .47f : 0f;
        var bounds = new RectangleF(inset, top, width - inset * 2f, height - top);
        if (bounds.Width <= 0 || bounds.Height <= 0) return;
        float initial = Math.Clamp(Math.Min(width * .23f, bounds.Height * .63f), 6f, 24f);
        using var font = new Font("Microsoft YaHei UI", initial, GraphicsUnit.Pixel);
        float measured = g.MeasureString(text, font, PointF.Empty, format).Width;
        float fitted = GamepadLabelPolicy.FitFontSize(initial, measured, bounds.Width);
        if (fitted < initial)
        {
            using var smaller = new Font(font.FontFamily, fitted, GraphicsUnit.Pixel);
            g.DrawString(text, smaller, ink, bounds, format);
        }
        else g.DrawString(text, font, ink, bounds, format);
    }
}
