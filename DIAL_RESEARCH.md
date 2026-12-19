# 虚拟 Dial：V0.8.2 开发版的实现范围

本版本提供屏幕旋钮的软件模式。它是可以拖动的圆形浮层，支持外圈旋转、长按选择工具、点击确认，以及音量、滚动、缩放、撤销/重做。新增独立样式/功能设置、最多 360 个可排序工具、顺逆时针功能绑定、中心单击/双击绑定、中央工具提示、惯性回弹与可选晃动关闭。工具通过普通 Windows 媒体键、鼠标滚轮或组合键作用于前台应用，因此应用自身的快捷键支持和权限限制仍然适用。

它没有注册 Surface Dial 设备，也不提供目标应用的 RadialController 专属菜单、屏幕接触事件或物理振动。不能把软件模式当作与真实 Surface Dial 完全兼容的虚拟硬件。

## 已核实的系统接口

- [RadialController](https://learn.microsoft.com/en-us/uwp/api/windows.ui.input.radialcontroller) 供应用接收轮设备输入、配置菜单，不是创建虚拟轮设备的接口。
- [合成指针接口](https://learn.microsoft.com/en-us/windows/win32/api/winuser/ns-winuser-synthetic_device_creation_params) 支持触摸、笔和触摸板类型，没有 Dial 类型。
- [Virtual HID Framework](https://learn.microsoft.com/en-us/windows-hardware/drivers/hid/virtual-hid-framework--vhf-) 可以建立虚拟 HID 设备；微软文档要求实现内核模式的 HID 源驱动。
- [Radial Controller 报告](https://learn.microsoft.com/en-us/windows-hardware/design/component-guidelines/radial-controller-input-reports) 要求按钮与相对旋转数据，可选屏幕位置和接触尺寸。屏幕接触不是移动一个普通桌面窗口就能产生的事件。

## 完整虚拟设备仍需完成

需要独立的 WDK 驱动项目、受控设备通信接口和有效签名的驱动安装包，以及 x64/ARM64、设备加载与卸载、睡眠恢复、前台应用原生 Dial 菜单和屏幕接触映射测试。当前工作区没有配置驱动构建和签名链，本次没有安装驱动、改变启动安全设置或宣称通过硬件兼容验证。

完整硬件兼容属于未完成项；软件旋钮可独立使用，后续驱动接入时可复用旋转、点击与位置交互。
