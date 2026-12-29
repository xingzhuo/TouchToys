# Optional lightweight formal package

Build alongside (not over) the self-contained fallback with `Build-CompatPayloads.ps1 -Lean -PrivateBrandingDirectory <pinned private branding>`. The lightweight package keeps native Core, host/bridge roles, PRI and branding. It uses a static Windows App Runtime package dependency and a normal framework-dependent .NET host. Build-SingleExe generates the same architecture-specific updater-compatible filename in a separate lean artifact directory.

Prerequisites:
- Native .NET Desktop Runtime 8.0.23 or newer 8.0.x (includes Core).
  - x64: https://dotnet.microsoft.com/en-us/download/dotnet/thank-you/runtime-desktop-8.0.23-windows-x64-installer
  - ARM64: https://dotnet.microsoft.com/en-us/download/dotnet/thank-you/runtime-desktop-8.0.23-windows-arm64-installer
  - Latest security servicing: https://dotnet.microsoft.com/zh-cn/download/dotnet/8.0
- Windows App Runtime 1.8.11 (1.8.260804001; installed framework package version >= 8000.946.1701.0). Official archive: https://learn.microsoft.com/windows/apps/windows-app-sdk/downloads-archive
  - x64: https://aka.ms/windowsappsdk/1.8/1.8.260804001/windowsappruntimeinstall-x64.exe
  - ARM64: https://aka.ms/windowsappsdk/1.8/1.8.260804001/windowsappruntimeinstall-arm64.exe

The official runtime installer includes Main, Singleton, DDLM and Framework. Inspection of the actual Microsoft framework MSIX showed only a Windows.Universal minimum 17763 dependency and no additional external framework dependency. TouchToys retains minimum Windows 19041 and app-local VC CRT. The setup checks the machine-native .NET files and registered exact-architecture Microsoft framework package for the same user, displays only missing runtime official links and stops prior to installation or UAC; manually install then retry. No runtime is downloaded or installed automatically. Existing signing SDK download and certificate consent remain separate. No application launch or dependency registration occurs during read-only preflight.
