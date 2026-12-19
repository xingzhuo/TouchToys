using System;
using System.Drawing;
using System.Drawing.Imaging;
using System.Runtime.InteropServices;
using ZXing;

namespace TouchAssistant.Services;

internal static class QrDecoder
{
    public static string? Decode(byte[] bgra, int width, int height)
    {
        var reader = new BarcodeReaderGeneric { AutoRotate = true, Options = new ZXing.Common.DecodingOptions { TryHarder = true, TryInverted = true, PossibleFormats = new[] { BarcodeFormat.QR_CODE } } };
        return reader.Decode(bgra, width, height, RGBLuminanceSource.BitmapFormat.BGRA32)?.Text;
    }
    public static string? Decode(Bitmap bitmap)
    {
        using var converted = new Bitmap(bitmap.Width, bitmap.Height, PixelFormat.Format32bppArgb);
        using (var graphics = Graphics.FromImage(converted)) graphics.DrawImageUnscaled(bitmap, 0, 0);
        var data = converted.LockBits(new Rectangle(0,0,converted.Width,converted.Height), ImageLockMode.ReadOnly, PixelFormat.Format32bppArgb);
        try { var pixels = new byte[converted.Width * converted.Height * 4]; for (int row = 0; row < converted.Height; row++) Marshal.Copy(data.Scan0 + row * data.Stride, pixels, row * converted.Width * 4, converted.Width * 4); return Decode(pixels, converted.Width, converted.Height); }
        finally { converted.UnlockBits(data); }
    }
    [DllImport("user32")] private static extern int GetSystemMetrics(int index);
    public static string? Screen()
    {
        int x = GetSystemMetrics(76), y = GetSystemMetrics(77), w = GetSystemMetrics(78), h = GetSystemMetrics(79);
        using var image = new Bitmap(w, h); using (var graphics = Graphics.FromImage(image)) graphics.CopyFromScreen(x, y, 0, 0, new Size(w,h));
        return Decode(image);
    }
}
