# 构建与测试 / Building and testing

需要 Windows、.NET 8 SDK、Windows SDK 10.0.22621 或兼容的较新版，以及 Visual Studio 的 C++ 桌面开发组件。编译 ARM64 时也要安装对应的 MSVC ARM64 工具链。首次构建会从 NuGet 还原依赖。

在仓库根目录运行：

    dotnet build .\TouchToys.csproj -c Release -p:Platform=x64 -r win-x64
    dotnet run --project .\Tests\CoreChecks.csproj -c Release

ARM64 开发构建：

    dotnet build .\TouchToys.csproj -c Release -p:Platform=ARM64 -r win-arm64

如需单独构建原生组件，在能运行 CMake 的 Visual Studio 开发者终端中：

    cmake -S NativeCore -B out/native-x64 -A x64
    cmake --build out/native-x64 --config Release --target TouchToysCore TouchToysWinUIBridge TouchToysPanelGlassBridge

上述命令不生成生产签名安装包。开发构建和正式安装的权限、系统集成和设备验收不同；包括 ARM64 在内的交叉编译不等同于实机验证。此源码快照不分发第三方底层运行时的二进制文件。
