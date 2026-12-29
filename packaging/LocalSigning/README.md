
# Formal compatibility-only local-signing release

The published source uses the reviewed project mark described in THIRD_PARTY_NOTICES.md. An authorized local distribution using the previous product mark must supply the exact prior PNG and ICO via the private branding directory; the two SHA-256 pins are checked. The historical assets stay outside Git.

The formal release retains the WinUI application and independent Core. Both use ordinary tokens, without elevated or UIAccess runtime. Only passive Raw Input gesture recognition and transparent edge strips remain. Old configuration flags cannot enable the retired relay. The top-right edge is enabled for new configurations; existing explicit edge-off settings are preserved.

Build the native roles and two separate compatibility-only raw package trees:

    .\packaging\LocalSigning\Build-Native.ps1
    .\packaging\LocalSigning\Build-CompatPayloads.ps1 -PrivateBrandingDirectory <path-to-verified-original-assets> -Revision -r3

The runtime build uses Windows developer PowerShell, .NET SDK, Visual Studio C++ x64/ARM64 and Windows SDK tooling. The resulting directories are the raw architecture-specific unsigned source payloads (plus validation-only unsigned MSIX). They are not for user installation.

Follow README-SingleExe.md to produce the two independent self-contained installer EXEs. The x64 bootstrap is native x64; the ARM64-targeted bootstrap is x86 for Windows-on-Arm emulation to avoid a Windows 11/.NET 4.8.1 requirement, with a native ARM64 payload and explicit native OS architecture check. Actual installation still requires normal Windows administrator approval and separate user consent to the local certificate. User-facing installation does not use scripts or ZIP extraction.

No release distribution bypasses device policy, UAC, signature validation or existing-version protection. The developer preflight does not install, sign or change trust stores. User-device upgrade, physical touch and Core transitions after actual deployment remain hardware acceptance steps.
