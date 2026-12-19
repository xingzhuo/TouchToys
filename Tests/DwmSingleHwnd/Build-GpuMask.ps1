param([ValidateSet('x64','ARM64','Both')][string]$Platform='Both')
$ErrorActionPreference='Stop'
$env:DOTNET_CLI_UI_LANGUAGE='en-US'
$vswhere=Join-Path ([Environment]::GetFolderPath('ProgramFilesX86')) 'Microsoft Visual Studio\Installer\vswhere.exe'
$vs=& $vswhere -latest -products '*' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
if(!$vs){throw 'Visual Studio C++ toolchain missing'}
$dev=Join-Path $vs 'Common7\Tools\VsDevCmd.bat'
$project=Join-Path $PSScriptRoot 'DwmSingleHwnd.csproj'
$cpp=Join-Path $PSScriptRoot 'GpuMask.cpp'
$vector=Join-Path $PSScriptRoot 'GpuVector.cpp'
$arches=if($Platform -eq 'Both'){@('x64','ARM64')}else{@($Platform)}
foreach($arch in $arches){
    & dotnet build $project -c Release "-p:Platform=$arch"
    if($LASTEXITCODE -ne 0){throw "$arch managed build failed"}
    $rid="win-"+$arch.ToLowerInvariant()
    $out=(Resolve-Path (Join-Path $PSScriptRoot "bin/$arch/Release/net8.0-windows10.0.22621.0/$rid")).Path
    Push-Location $out
    try{
        $cmd='call "'+$dev+'" -arch='+$arch.ToLowerInvariant()+' -host_arch=x64 && cl /nologo /std:c++17 /O2 /MT /EHsc /LD /W4 "'+$cpp+'" "'+$vector+'" /link /OUT:GpuMaskFixture.dll /IMPLIB:GpuMaskFixture.lib dcomp.lib d3d11.lib d2d1.lib dxgi.lib user32.lib windowsapp.lib'
        & cmd.exe /d /c $cmd
        if($LASTEXITCODE -ne 0){throw "$arch native build failed"}
        Write-Output "NATIVE_GPU_MASK_BUILD=$arch OK"
    }finally{Pop-Location}
}
