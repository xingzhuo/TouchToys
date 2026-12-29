param(
    [Parameter(Mandatory=$true)][string]$X64OutputDirectory,
    [Parameter(Mandatory=$true)][string]$Arm64OutputDirectory,
    [Parameter(Mandatory=$true)][string]$EvidenceDirectory,
    [string]$Python='python.exe'
)
$ErrorActionPreference='Stop'
if(Test-Path -LiteralPath $EvidenceDirectory){throw 'Use fresh evidence directory.'}
$out=(New-Item -ItemType Directory -Path $EvidenceDirectory).FullName
function File-Receipt([string]$dir){Get-Content -LiteralPath (Join-Path $dir 'installer-receipt.json') -Raw|ConvertFrom-Json}
$x=File-Receipt $X64OutputDirectory
$a=File-Receipt $Arm64OutputDirectory
$version=$x.version
if($x.architecture -ne 'x64' -or $a.architecture -ne 'arm64' -or $a.version -ne $version){throw 'Unexpected receipts'}
function Snapshot{
    [ordered]@{
        package=@(Get-AppxPackage -Name '8CA9F71E.TouchToys'|ForEach-Object PackageFullName|Sort-Object)
        cert=@(foreach($name in 'Root','TrustedPeople','My'){Get-ChildItem "Cert:\LocalMachine\$name"|ForEach-Object {"$name/$($_.Thumbprint)"}})|Sort-Object
        core=@(Get-Process -Name 'TouchToys','TouchToysCore' -ErrorAction SilentlyContinue|Select-Object -ExpandProperty Id|Sort-Object)
    }
}
$before=Snapshot
$iso=Join-Path $out ([string]([char]0x9a8c)+[char]0x6536+' '+[char]0x4e2d+[char]0x6587)
New-Item -ItemType Directory -Path $iso|Out-Null
$xExe=Join-Path $X64OutputDirectory $x.filename
$aExe=Join-Path $Arm64OutputDirectory $a.filename
foreach($pair in @(@($xExe,$x.sha256),@($aExe,$a.sha256))){
    if((Get-FileHash -LiteralPath $pair[0]).Hash -ne $pair[1]){throw 'Final EXE receipt hash mismatch'}
}
$positive=Join-Path $iso ([IO.Path]::GetFileName($xExe))
Copy-Item -LiteralPath $xExe -Destination $positive
$negative=Join-Path $iso 'tamper-test.exe'
$verify=Join-Path $PSScriptRoot 'Verify-EmbeddedPayload.py'
$xr=(& $Python $verify $positive (Join-Path $X64OutputDirectory 'x64-payload.zip') $negative)
if($LASTEXITCODE){throw 'x64 resource mismatch'}
$ar=(& $Python $verify $aExe (Join-Path $Arm64OutputDirectory 'arm64-payload.zip'))
if($LASTEXITCODE){throw 'arm64 resource mismatch'}
$xr=$xr|ConvertFrom-Json;$ar=$ar|ConvertFrom-Json
if($xr.machine -ne '0x8664' -or $ar.machine -ne '0x14c' -or $xr.payloadSha256 -ne $x.payload.payloadSha256 -or $ar.payloadSha256 -ne $a.payload.payloadSha256){throw 'Bootstrap machine/resource receipt mismatch'}
function Run-Check([string]$exe){
    $si=[Diagnostics.ProcessStartInfo]::new($exe,'--check-only')
    $si.WorkingDirectory=$iso
    $si.UseShellExecute=$false;$si.RedirectStandardOutput=$true;$si.RedirectStandardError=$true;$si.CreateNoWindow=$true
    $p=[Diagnostics.Process]::Start($si)
    try{
        $stdout=$p.StandardOutput.ReadToEndAsync()
        $stderr=$p.StandardError.ReadToEndAsync()
        if(!$p.WaitForExit(45000)){throw 'Read-only preflight timed out'}
        return [ordered]@{code=$p.ExitCode;stdout=$stdout.Result;stderr=$stderr.Result}
    }finally{$p.Dispose()}
}
$r1=Run-Check $positive
if($r1.code -ne 0 -or $r1.stdout -notmatch 'CHECK_ONLY_PASS version=' -or $r1.stdout -notmatch 'arch=x64'){throw "Actual single EXE check failed: $($r1|ConvertTo-Json -Compress)"}
$armWrongArch=Run-Check $aExe
if($armWrongArch.code -ne 1 -or ($armWrongArch.stderr+$armWrongArch.stdout) -notmatch 'CHECK_ONLY_FAIL'){throw 'ARM64 setup on x64 host was not rejected'}
$r2=Run-Check $negative
if($r2.code -ne 1 -or ($r2.stderr+$r2.stdout) -notmatch 'CHECK_ONLY_FAIL'){throw 'Tampered embedded resource did not fail'}
$framework="$env:WINDIR\Microsoft.NET\Framework64\v4.0.30319"
$probe=Join-Path $out 'read-only-single-exe-inspect.exe'
& "$framework\csc.exe" /nologo /platform:x64 /target:exe "/out:$probe" "/reference:$framework\System.Xml.Linq.dll" "/reference:$framework\System.Xml.dll" "/reference:$framework\System.IO.Compression.dll" (Join-Path $PSScriptRoot 'ReadOnly-SingleExeInspect.cs')
if($LASTEXITCODE){throw 'Read-only guard probe build failed'}
$guard=@(& $probe $positive x64)
if($LASTEXITCODE -ne 0 -or $guard -notcontains 'WRONG_ARCH_GUARD_PASS' -or $guard -notcontains 'UNSUPPORTED_CAPABILITY_REJECT_PASS'){throw 'Read-only guard probe failed'}
$framework32="$env:WINDIR\Microsoft.NET\Framework\v4.0.30319"
$probe32=Join-Path $out 'read-only-single-exe-inspect-x86.exe'
& "$framework32\csc.exe" /nologo /platform:x86 /target:exe "/out:$probe32" "/reference:$framework32\System.Xml.Linq.dll" "/reference:$framework32\System.Xml.dll" "/reference:$framework32\System.IO.Compression.dll" (Join-Path $PSScriptRoot 'ReadOnly-SingleExeInspect.cs')
if($LASTEXITCODE){throw 'Read-only ARM64 payload probe build failed'}
$guardArm=@(& $probe32 $aExe arm64)
if($LASTEXITCODE -ne 0 -or $guardArm -notcontains 'WRONG_ARCH_GUARD_PASS' -or $guardArm -notcontains 'UNSUPPORTED_CAPABILITY_REJECT_PASS' -or $guardArm -notcontains 'ARM64_PAYLOAD_INSPECT_PASS'){throw 'Read-only ARM64 payload probe failed'}
@($guard)+@($guardArm)|Set-Content -LiteralPath (Join-Path $out 'read-only-guard-receipt.txt') -Encoding UTF8
# Instantiate real installer form controls without showing a window or invoking installation.
function Check-Presentation([string]$platform,[string]$frameworkRoot,[string]$installer,[string]$targetArch){
    $presentation=Join-Path $out "read-only-presentation-$platform.exe"
    & "$frameworkRoot\csc.exe" /nologo /target:exe "/platform:$platform" "/out:$presentation" "/reference:$frameworkRoot\System.dll" "/reference:$frameworkRoot\System.Core.dll" "/reference:$frameworkRoot\System.Windows.Forms.dll" "/reference:$frameworkRoot\System.Drawing.dll" (Join-Path $PSScriptRoot 'ReadOnly-SetupPresentation.cs')
    if($LASTEXITCODE){throw "Presentation probe build failed: $platform"}
    $report=@(& $presentation $installer $targetArch)
    if($LASTEXITCODE -ne 0 -or ($report -join '') -notlike "SETUP_PRESENTATION_PASS $targetArch*"){throw "Presentation probe failed: $platform"}
    return $report
}
$presentX64=Check-Presentation x64 $framework $positive x64
$presentArm64=Check-Presentation x86 $framework32 $aExe arm64
@($presentX64)+@($presentArm64)|Set-Content -LiteralPath (Join-Path $out 'read-only-presentation-receipt.txt') -Encoding UTF8
$after=Snapshot
if(($before|ConvertTo-Json -Compress -Depth 4) -ne ($after|ConvertTo-Json -Compress -Depth 4)){throw 'Installation/certificate/process state changed during check; inspect evidence.'}
# Keep tamper test executable only until check concludes; file is a synthetic invalid test copy.
Remove-Item -LiteralPath $negative
$result=[ordered]@{positive=$r1;tamper=$r2;x64Resource=$xr;arm64Resource=$ar;guards=$guard;simulatedArm64Guards=$guardArm;arm64WrongArch=$armWrongArch;x64Presentation=$presentX64;arm64Presentation=$presentArm64;stateUnchanged=$true;arm64ActualExecution=$false;installed=$before.package}
$result|ConvertTo-Json -Depth 6|Set-Content -LiteralPath (Join-Path $out 'actual-preflight-receipt.json') -Encoding UTF8
$result|ConvertTo-Json -Depth 6
