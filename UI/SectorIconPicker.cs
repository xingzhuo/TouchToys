using System;
using System.IO;
using System.Linq;
using System.Threading.Tasks;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;
using Microsoft.UI.Xaml.Media;
using TouchAssistant.Models;

namespace TouchAssistant.UI;

internal static class SectorIconPicker
{
    public static async Task ShowAsync(Window owner, XamlRoot root, GestureAction action, SettingsStore store)
    {
        using var activity=Ui.EnterHostWork();if(activity==null)return;
        var layout = new StackPanel { Spacing = 12 };
        var preview = new FontIcon { Glyph = action.Icon, FontFamily = new FontFamily(SystemIconFont.Resolve(action.IconFont)), FontSize = 32 };
        var font = new ComboBox { Header = TouchAssistant.Services.Localization.T("系统图标字体"), ItemsSource = SystemIconFont.Choices, SelectedItem = SystemIconFont.Resolve(action.IconFont), HorizontalAlignment = HorizontalAlignment.Stretch };
        var code = new TextBox { Header = TouchAssistant.Services.Localization.T("Unicode 编码（十六进制）"), PlaceholderText = TouchAssistant.Services.Localization.T("例如 E90C"), Text = action.Icon.Length > 0 ? ((int)action.Icon[0]).ToString("X4") : "" };
        var error = Ui.Text("点击下面的图标立即保存，也可输入字符编码。", 12);
        var grid = new GridView { SelectionMode = ListViewSelectionMode.Single, IsItemClickEnabled = true, Height = 220 };
        var page = new ComboBox { Header = TouchAssistant.Services.Localization.T("字符范围"), ItemsSource = Enumerable.Range(0, 25).Select(i => $"{0xE000 + i * 256:X4}–{0xE0FF + i * 256:X4}").ToArray(), SelectedIndex = 9, HorizontalAlignment = HorizontalAlignment.Stretch };
        void Populate() {
            string name = font.SelectedItem as string ?? SystemIconFont.Default;
            grid.Items.Clear();
            for (int i = 0; i < 256; i++) {
                int value = 0xE000 + Math.Max(0, page.SelectedIndex) * 256 + i;
                var tile = new FontIcon { Glyph = char.ConvertFromUtf32(value), FontFamily = new FontFamily(name), FontSize = 24, Width = 40, Height = 40, Tag = value };
                ToolTipService.SetToolTip(tile, $"U+{value:X4}"); grid.Items.Add(tile);
            }
        }
        void SaveGlyph() {
            if(Ui.HostExitStarted)return;
            string input = code.Text.Trim().Replace("U+", "", StringComparison.OrdinalIgnoreCase);
            if (input.Length == 0) { action.Icon = ""; action.IconPath = ""; preview.Glyph = ""; store.Save(); return; }
            if (!int.TryParse(input, System.Globalization.NumberStyles.HexNumber, null, out int value) || value < 0x20 || value > 0xFFFF || value is >= 0xD800 and <= 0xDFFF) { error.Text=TouchAssistant.Services.Localization.T("请输入有效的字符编码。"); return; }
            action.Icon = ((char)value).ToString(); action.IconPath = ""; action.IconFont = font.SelectedItem as string ?? SystemIconFont.Default;
            preview.Glyph = action.Icon; preview.FontFamily = new FontFamily(SystemIconFont.Resolve(action.IconFont)); error.Text=TouchAssistant.Services.Localization.T("已保存 · 空白方框表示此字体不包含该字符。"); store.Save();
        }
        code.TextChanged += (_, _) => SaveGlyph();
        font.SelectionChanged += (_, _) => { SaveGlyph(); Populate(); }; page.SelectionChanged += (_, _) => Populate();
        grid.ItemClick += (_, e) => { if (e.ClickedItem is FontIcon { Tag: int value }) code.Text = value.ToString("X4"); };
        layout.Children.Add(preview); layout.Children.Add(font); layout.Children.Add(code); layout.Children.Add(page); layout.Children.Add(grid); layout.Children.Add(error); Populate();
        bool upload = false;
        var dialog = new ContentDialog { XamlRoot = root, Title=TouchAssistant.Services.Localization.T("扇区图标"), Content = layout, PrimaryButtonText = TouchAssistant.Services.Localization.T("上传图片…"), SecondaryButtonText = TouchAssistant.Services.Localization.T("清除图标"), CloseButtonText = TouchAssistant.Services.Localization.T("完成") };
        dialog.PrimaryButtonClick += (_, _) => upload = true;
        dialog.SecondaryButtonClick += (_, _) => { if(Ui.HostExitStarted)return;action.Icon = action.IconPath = ""; store.Save(); };
        await Ui.ShowContentDialogAsync(dialog);
        if (!upload||Ui.HostExitStarted) return;
        try {
            var file = Ui.BrowseImage(owner); if (file == null) return;
            string saved = await Task.Run(() => Import(file));
            if(Ui.HostExitStarted)return;
            action.IconPath = saved; action.Icon = ""; store.Save();
        } catch (Exception exception) { Services.Diagnostics.Error(exception,"Icons.Import"); App.CurrentApp.Report("无法导入图标：" + (string.IsNullOrWhiteSpace(exception.Message)?$"错误 0x{exception.HResult:X8}":exception.Message)); }
    }
    internal static string Import(string path, string? targetDirectory = null)
    {
        if (new FileInfo(path).Length > 16 * 1024 * 1024) throw new InvalidOperationException("请选择小于 16 MB 的图片。");
        using var image = System.Drawing.Image.FromFile(path);
        if ((long)image.Width * image.Height > 16000000) throw new InvalidOperationException("图片尺寸过大，请选择图标文件。");
        double ratio = Math.Min(1, 128d / Math.Max(image.Width, image.Height));
        using var bitmap = new System.Drawing.Bitmap(Math.Max(1, (int)(image.Width * ratio)), Math.Max(1, (int)(image.Height * ratio)), System.Drawing.Imaging.PixelFormat.Format32bppPArgb);
        using (var graphics = System.Drawing.Graphics.FromImage(bitmap)) { graphics.InterpolationMode = System.Drawing.Drawing2D.InterpolationMode.HighQualityBicubic; graphics.DrawImage(image, 0, 0, bitmap.Width, bitmap.Height); }
        string directory = targetDirectory ?? Path.Combine(SettingsStore.DirectoryPath, "Icons"); Directory.CreateDirectory(directory);
        using var bytes = new MemoryStream(); bitmap.Save(bytes, System.Drawing.Imaging.ImageFormat.Png);
        string name = Convert.ToHexString(System.Security.Cryptography.SHA256.HashData(bytes.ToArray())) + ".png";
        string destination = Path.Combine(directory, name); if (!File.Exists(destination)) File.WriteAllBytes(destination, bytes.ToArray()); return destination;
    }
}
