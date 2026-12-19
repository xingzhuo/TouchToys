param([ValidateSet('x64','ARM64')][string]$Architecture='x64')
$ErrorActionPreference='Stop'
$root=Split-Path $PSScriptRoot -Parent
$vswhere="${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
$vs=& $vswhere -latest -products '*' -property installationPath
if(!$vs){throw 'MSVC installation not found'}
$vcvars=Join-Path $vs 'Common7\Tools\VsDevCmd.bat'
$target=if($Architecture -eq 'ARM64'){'arm64'}else{'x64'}
$sdk=Get-ChildItem "${env:ProgramFiles(x86)}\Windows Kits\10\bin" -Directory | Where-Object {Test-Path (Join-Path $_.FullName 'x64\fxc.exe')} | Sort-Object {[version]$_.Name} -Descending | Select-Object -First 1
if(!$sdk){throw 'fxc not found'}
$fxc=Join-Path $sdk.FullName 'x64\fxc.exe'
$src=Join-Path $root 'NativeCore'
$out=Join-Path $root "artifacts\native-render\$Architecture"
New-Item -ItemType Directory -Force $out | Out-Null
$shaders=@(
 @('glass.hlsl','vs_5_0','VS','g_GlassVS','glass_vs.h'),
 @('glass.hlsl','ps_5_0','PS','g_GlassPS','glass_ps.h'),
 @('glass.hlsl','ps_5_0','PSBasic','g_GlassBasicPS','glass_basic_ps.h'),
 @('compare.hlsl','cs_5_0','CS','g_CompareCS','compare_cs.h'),
 @('backdrop_edge.hlsl','ps_5_0','PS','g_BackdropEdgePS','backdrop_edge_ps.h'))
foreach($s in $shaders){
 & $fxc /nologo /O3 /WX /T $s[1] /E $s[2] /Vn $s[3] /Fh (Join-Path $out $s[4]) (Join-Path $src ('render\'+$s[0]))
 if($LASTEXITCODE){throw "Shader failed: $($s[2])"}
}
$cmd=Join-Path $out 'build.cmd'
@"
@echo off
call "$vcvars" -arch=$target -host_arch=x64
if errorlevel 1 exit /b 1
where cl.exe || exit /b 1
where lib.exe || exit /b 1
cd /d "$out"
cl /nologo /c /std:c++20 /EHsc /utf-8 /W4 /MDd /Zi /Od /DNOMINMAX /DWIN32_LEAN_AND_MEAN /DUNICODE /D_UNICODE /I"$out" /I"$src" "$src\render\gpu.cpp" "$src\render\capture.cpp" "$src\render\glass_renderer.cpp" "$src\log.cpp" "$src\render\render_host.cpp"
if errorlevel 1 exit /b 1
lib /nologo /out:TouchToysRender.lib gpu.obj capture.obj glass_renderer.obj log.obj render_host.obj
exit /b %errorlevel%
"@ | Set-Content -LiteralPath $cmd -Encoding ASCII
& cmd.exe /d /c $cmd
if($LASTEXITCODE){throw "Native build failed: $Architecture"}
Write-Output "Native render static library built: $Architecture"


