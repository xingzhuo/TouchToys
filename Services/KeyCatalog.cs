using System.Collections.Generic;
using System.Linq;

namespace TouchAssistant.Services;

internal static class KeyCatalog
{
    public static readonly (string Name, int Code)[] Special =
    {
        ("鼠标左键",0x201),("鼠标右键",0x202),("鼠标中键",0x203),("滚轮向前",0x204),("滚轮向后",0x205),
        ("Win",0x5B),("Ctrl",0x11),("Shift",0x10),("Alt",0x12),
        ("上一首键",0xB1),("下一首键",0xB0),("播放暂停键",0xB3),("静音键",0xAD),("音量加键",0xAF),("音量减键",0xAE),
        ("ESC键",0x1B),("TAB键",9),("Insert键",0x2D),("Home键",0x24),("PgUp键",0x21),("PgDn键",0x22),
        ("Delete键",0x2E),("End键",0x23),("Backspace键",8),("空格键",0x20),("Enter键",0x0D),
        ("方向上键",0x26),("方向下键",0x28),("方向左键",0x25),("方向右键",0x27),
        ("CapsLock键",0x14),("Print键",0x2A),("滚动锁定键",0x91),("增加显示器亮度",0x100),("减小显示器亮度",0x101),
        ("搜索键",0xAA),("PrintScreen",0x2C),
        ("F1",0x70),("F2",0x71),("F3",0x72),("F4",0x73),("F5",0x74),("F6",0x75),("F7",0x76),("F8",0x77),("F9",0x78),("F10",0x79),("F11",0x7A),("F12",0x7B),
        ("F13",0x7C),("F14",0x7D),("F15",0x7E),("F16",0x7F),("F17",0x80),("F18",0x81),("F19",0x82),("F20",0x83),("F21",0x84),("F22",0x85),("F23",0x86),("F24",0x87),
        ("NumLock",0x90),("Pause / Break",0x13),("应用菜单键",0x5D),("浏览器后退",0xA6),("浏览器前进",0xA7),("浏览器刷新",0xA8),("浏览器停止",0xA9),("收藏夹",0xAB),("浏览器主页",0xAC),("停止播放",0xB2),("邮件",0xB4),("选择媒体",0xB5),("启动应用1",0xB6),("启动应用2",0xB7),
        ("小键盘0",0x60),("小键盘1",0x61),("小键盘2",0x62),("小键盘3",0x63),("小键盘4",0x64),("小键盘5",0x65),("小键盘6",0x66),("小键盘7",0x67),("小键盘8",0x68),("小键盘9",0x69),("小键盘乘",0x6A),("小键盘加",0x6B),("小键盘减",0x6D),("小键盘小数点",0x6E),("小键盘除",0x6F)
    };
    public static string Name(int key)
    {
        var known = Special.FirstOrDefault(x => x.Code == key);
        if (known.Name != null)
        {
            string name = Localization.T(known.Name);
            // Simplified Chinese keeps the historical compact key caps; the
            // translated locales spell the key naturally and are left intact.
            return Localization.Language == "zh-CN" ? name.Replace("键", "") : name;
        }
        if (key >= 0x30 && key <= 0x5A) return ((char)key).ToString();
        if (key >= 0x70 && key <= 0x87) return "F" + (key - 0x6F);
        return Symbol(key,false) ?? ((Windows.System.VirtualKey)key).ToString();
    }
    private static string? Symbol(int key,bool shift) => key switch {
        >=0x30 and <=0x39 when shift => ")!@#$%^&*("[key-0x30].ToString(),
        0xBA=>shift?":":";",0xBB=>shift?"+":"=",0xBC=>shift?"<":",",0xBD=>shift?"_":"-",0xBE=>shift?">":".",0xBF=>shift?"?":"/",0xC0=>shift?"~":"`",0xDB=>shift?"{":"[",0xDC=>shift?"|":"\\",0xDD=>shift?"}":"]",0xDE=>shift?"\"":"'",_=>null};
    public static string Format(IEnumerable<int> keys) {
        var values=keys.Select(Normalize).ToArray();bool shifted=values.Contains(0x10);
        bool symbol=shifted&&values.Count(k=>k!=0x10)==1&&Symbol(values.First(k=>k!=0x10),true)!=null;
        return string.Join(" + ",values.Where(k=>!symbol||k!=0x10).Select(k=>symbol?Symbol(k,true)!:Name(k)));
    }
    public static int Normalize(int key) => key switch { 0xA0 or 0xA1 => 0x10, 0xA2 or 0xA3 => 0x11, 0xA4 or 0xA5 => 0x12, 0x5C => 0x5B, _ => key };
}
