# Single-file architecture-specific EXE installers (compatibility-only product)

The installer embeds one complete pre-packaged, unsigned app source tree as a CLR ZIP resource. No extracted companion folder, CMD, PowerShell, downloaded bootstrap, or UIAccess choice is necessary for the user to launch setup. These are the original WinUI host + independent native Core, not the experimental pure-C++ branch.

Generate the architecture-specific raw payload directories with the product build. For each directory, run:

    .\packaging\LocalSigning\Build-SingleExe.ps1 -Arch x64 -StageDirectory <payload-x64> -OutputDirectory <new-x64-output>
    .\packaging\LocalSigning\Build-SingleExe.ps1 -Arch arm64 -StageDirectory <payload-arm64> -OutputDirectory <new-arm64-output>

Only the resulting TouchToys-<version>-x64-Setup.exe and TouchToys-<version>-arm64-Setup.exe are distributed to end users. The source ZIP, SHA pin and receipts are internal build evidence. Historic local branding is pinned to the prior distributed PNG/ICO hashes; these assets are not included in public Git source. The installer icon also derives from the pinned ICO.

## 安装步骤

1. 选择与设备架构相同的 EXE 应用安装文件：x64 或 ARM64。
2. 双击运行并点击“安装”。无需解压或运行任何脚本。
3. 确认 Windows 管理员授权。
4. 在同一个必要授权提示里确认本机代码签名证书、公钥信任，以及缺少缓存时从微软 NuGet 下载签名工具。不同意时不会创建证书、下载工具或安装应用。
5. 已安装旧版本时会尝试正常关闭 TouchToys、备份原设置，再由 Windows 升级应用。相同/更高版本的防误覆盖规则保留；如需替换同版本，先备份再正常卸载旧版。

The install operation retains the existing same-account elevation, secure directory ACL, pinned official Microsoft SDK tool archive and signature verification, nonexportable per-device signing key, local-signing and package identity, deployment verification and cleanup. The EXE itself is not silently trusted or developer-signed. SmartScreen and UAC remain applicable. The SDK tool download may require network access and user permission, but the app payload is entirely inside the EXE.

The x64 setup executable uses the x64 CLR. The ARM64 package contains only ARM64 product binaries; its short-lived installer bootstrap is compiled x86 to avoid requiring native ARM64 .NET Framework 4.8.1. Windows supports x86 emulation on Windows on Arm. Its native OS architecture is checked by IsWow64Process2, not by its own processor architecture. The x86 bootstrap and ARM64 product role architecture are intentionally different. This avoids adding a Windows 11-only installer runtime dependency; physical ARM64 Windows 10 execution is not claimed by build tests. Official references:
- https://learn.microsoft.com/windows/arm/apps-on-arm-x86-emulation
- https://learn.microsoft.com/en-us/lifecycle/faq/dotnet-framework
- https://learn.microsoft.com/windows/iot/iot-enterprise/development/app_dev

## Non-mutating verification

    .\packaging\LocalSigning\Verify-SingleExe.ps1 -X64OutputDirectory <x64-output> -Arm64OutputDirectory <arm64-output> -EvidenceDirectory <fresh-evidence>

This executes the exact x64 final EXE with --check-only as a sole file in a Chinese-named directory, rejects one-byte corruption of its embedded payload, checks exact embedded payload digests and PE machines for both architecture outputs, rejects executing the ARM64-targeted EXE on an x64 system, exercises the original same-version/downgrade guard, rejects an injected restricted capability, and runs ARM64 payload validation in a read-only x86 inspection fixture. It compares package identity, current TouchToys process IDs and certificate-store thumbprints before and after; there is no install/uninstall, certificate creation, network download or GUI interaction. It does not prove physical ARM64 execution or successful future per-device signed deployment.

## Minimal setup view and progress

The normal no-argument entry point works for both direct double-click setup and a verified, downloaded GitHub update EXE. No update-specific switch bypasses confirmation. The UI only shows version/architecture, declared Windows minimum (10.0.19041.0; Windows 10 LTSC 2021 build 19044 meets the version gate but is not a physical installation acceptance claim), install/cancel, status/progress, and essential consent/results. The visible Check package button is removed; the read-only --check-only command remains. The one certificate authorization conditionally includes official tool download consent if the pinned cache is absent. Installation and upgrade report actual ordered phases, with unknown-duration work shown by an indeterminate bar. The deployment percentage is supplied by Windows DeploymentProgress, never a time estimate, and completion is shown only after verification and cleanup. Successful installation does not start the installed application automatically.

Verify-SingleExe additionally constructs the real setup form without showing a window or running its installation entry. The probe checks the two controls, version and OS applicability, conditional 8/9-stage plan, OS-reported deployment progress binding, inline result/error/cancel, stale progress handling, and explicit contextual consent contents on both installer architectures. It does not interact with UAC, create trust, install an application, or claim live desktop installation acceptance.
