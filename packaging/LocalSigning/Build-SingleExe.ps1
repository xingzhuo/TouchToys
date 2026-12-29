param(
    [Parameter(Mandatory=$true)][ValidateSet('x64','arm64')][string]$Arch,
    [Parameter(Mandatory=$true)][string]$StageDirectory,
    [Parameter(Mandatory=$true)][string]$OutputDirectory,
    [string]$Python='python.exe'
)
$ErrorActionPreference='Stop'
$stage=(Resolve-Path -LiteralPath $StageDirectory).Path
if(Test-Path -LiteralPath $OutputDirectory){throw 'Use a fresh isolated output directory.'}
$out=(New-Item -ItemType Directory -Path $OutputDirectory).FullName
$p=(Resolve-Path -LiteralPath (Join-Path $PSScriptRoot '..\..')).Path
[xml]$project=Get-Content -LiteralPath (Join-Path $p 'TouchToys.csproj') -Raw
$version=($project.Project.PropertyGroup|Where-Object Version|Select-Object -First 1).Version
if($version -notmatch '^\d+\.\d+\.\d+\.\d+$'){throw 'Invalid package version'}
$pf=[Environment]::GetEnvironmentVariable('ProgramFiles(x86)')
$kit=Get-ChildItem "$pf\Windows Kits\10\bin" -Directory|Sort-Object Name -Descending|Where-Object {Test-Path "$($_.FullName)\x64\mt.exe"}|Select-Object -First 1
$mt=Join-Path $kit.FullName 'x64\mt.exe'
function Invoke-Checked([string]$exe,[string[]]$argv){
    & $exe @argv | Out-Host
    if($LASTEXITCODE -ne 0){throw "$exe failed: $LASTEXITCODE"}
}
function Check-HostManifest([string]$file,[string]$stem){
    $mf=Join-Path $out "$stem.manifest.xml"
    Invoke-Checked $mt @('-nologo',"-inputresource:$file;#1","-out:$mf")
    [xml]$m=Get-Content -LiteralPath $mf -Raw
    $r=$m.SelectSingleNode('//*[local-name()="requestedExecutionLevel"]')
    if(!$r -or $r.level -ne 'asInvoker' -or $r.uiAccess -ne 'false'){throw "Unexpected PE manifest: $stem"}
}
foreach($name in @('TouchToys.exe','TouchToysCore.exe')){
    $full=Join-Path $stage $name
    if((Get-AuthenticodeSignature -LiteralPath $full).Status -ne 'NotSigned'){throw "Previously signed role: $name"}
    Check-HostManifest $full ([IO.Path]::GetFileNameWithoutExtension($name))
}
foreach($name in @('TouchToysWinUIBridge.dll','TouchToysPanelGlassBridge.dll')){
    if((Get-AuthenticodeSignature -LiteralPath (Join-Path $stage $name)).Status -ne 'NotSigned'){throw "Previously signed role: $name"}
}
# Pin both historic branding inputs by byte hash; no private assets checked into Git.
$icon=Join-Path $stage 'Assets\TouchToys.ico'
$png=Join-Path $stage 'Assets\TouchToys.png'
if((Get-FileHash -LiteralPath $icon).Hash -ne 'CB5DD69BF1E09E3C23372572D26E8364308BFACE9BD929132A74CF03602D3B08' -or
   (Get-FileHash -LiteralPath $png).Hash -ne '6D3F32579E0E641CBE8F9043E74351C83A90DA7A4F031B6B0D99CBA63E6E5EFA'){throw 'Historic branding pin mismatch'}
Invoke-Checked $Python @((Join-Path $PSScriptRoot 'Prepare-SingleExe.py'),$Arch,$stage,$out,$version)
$fac="$pf\Reference Assemblies\Microsoft\Framework\.NETFramework\v4.8\Facades"
$framework="$env:WINDIR\Microsoft.NET\Framework64\v4.0.30319"
$winmd="$pf\Windows Kits\10\UnionMetadata\$($kit.Name)\Windows.winmd"
$ref=@('mscorlib.dll','System.dll','System.Core.dll','System.Drawing.dll','System.Windows.Forms.dll','System.Xml.dll','System.Xml.Linq.dll','System.IO.Compression.dll','System.IO.Compression.FileSystem.dll','System.Runtime.WindowsRuntime.dll')|ForEach-Object {"/reference:$framework\$_"}
$ref+=@("/reference:$winmd","/reference:$fac\System.Runtime.dll","/reference:$fac\System.Threading.Tasks.dll","/reference:$fac\System.Runtime.InteropServices.WindowsRuntime.dll")
$sdk=(dotnet --list-sdks|Select-Object -Last 1)
if($sdk -notmatch '^([^ ]+) \[(.+)\]$'){throw 'Cannot locate Roslyn C# compiler'}
$csc=Join-Path (Join-Path $Matches[2] $Matches[1]) 'Roslyn\bincore\csc.dll'
if(!(Test-Path -LiteralPath $csc)){throw 'Cannot locate Roslyn C# compiler'}
# ARM64 payload is native; the small setup UI uses the inbox 32-bit .NET Framework on Windows on Arm.
# Native ARM64 .NET Framework requires 4.8.1 + Windows 11. Preserve Windows 10 ARM64 installer feasibility.
$bootstrap=if($Arch -eq 'arm64'){'x86'}else{'x64'}
$lean=(Get-Content -LiteralPath (Join-Path $out "payload-receipt.json") -Raw|ConvertFrom-Json).lean

$exe=Join-Path $out "TouchToys-$version-$Arch-Setup.exe"
$payload=Join-Path $out "$Arch-payload.zip"
Invoke-Checked 'dotnet' (@('exec',$csc,'/nologo','/noconfig','/nostdlib+','/target:winexe',"/platform:$bootstrap",'/optimize+','/deterministic+',"/out:$exe","/win32manifest:$PSScriptRoot\Installer.manifest","/win32icon:$icon","/resource:$payload,TouchToys.Payload.zip,private")+$ref+@("$PSScriptRoot\InstallerBase.cs","$PSScriptRoot\SdkToolPins.cs","$PSScriptRoot\InstallerEntry.cs","$PSScriptRoot\InstallerOps.cs","$out\EmbeddedPins.cs"))
Check-HostManifest $exe 'installer'
$fs=[IO.File]::OpenRead($exe)
try{
    $br=[IO.BinaryReader]::new($fs)
    if($br.ReadUInt16() -ne 0x5a4d){throw 'Not an executable'}
    $fs.Position=60;$fs.Position=$br.ReadInt32()
    if($br.ReadUInt32() -ne 0x4550){throw 'Not PE'}
    $expected=if($bootstrap -eq 'x64'){0x8664}else{0x14c}
    if($br.ReadUInt16() -ne $expected){throw 'Installer machine mismatch'}
}finally{$fs.Dispose()}
$receipt=[ordered]@{architecture=$Arch;bootstrapMachine=$bootstrap;version=$version;filename=(Split-Path $exe -Leaf);bytes=(Get-Item -LiteralPath $exe).Length;sha256=(Get-FileHash -LiteralPath $exe).Hash;payload=(Get-Content -LiteralPath (Join-Path $out 'payload-receipt.json') -Raw|ConvertFrom-Json)}
$receipt|ConvertTo-Json -Depth 6|Set-Content -LiteralPath (Join-Path $out 'installer-receipt.json') -Encoding UTF8
$receipt|ConvertTo-Json -Depth 6
