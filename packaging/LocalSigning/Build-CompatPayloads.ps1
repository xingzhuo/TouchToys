
param([Parameter(Mandatory)][string]$PrivateBrandingDirectory,[ValidatePattern('^(-r[1-9][0-9]*)?$')][string]$Revision='',[switch]$Lean,[ValidateSet('x64','arm64')][string[]]$Architectures=@('x64','arm64'),[switch]$Resume)
$ErrorActionPreference='Stop'
$p=(Resolve-Path (Join-Path $PSScriptRoot '..\..')).Path
Set-Location -LiteralPath $p
[xml]$project=Get-Content TouchToys.csproj -Raw
$version=($project.Project.PropertyGroup | Where-Object Version | Select-Object -First 1).Version
if($version -notmatch '^\d+\.\d+\.\d+\.\d+$'){throw 'Invalid package version'}
$variant="-CompatOnly$Revision"; $kind=if($Lean){"formal-lean"}else{"formal-compat-only"}; $leanArgs=if($Lean){@("-p:LeanFormal=true","-p:SharedWindowsAppSDK=true","-p:SelfContained=false")}else{@()}
$out=Join-Path $p "artifacts\$kind-$version$Revision"
if(Test-Path -LiteralPath $out){if(!$Resume){throw 'Use a fresh distribution output'};foreach($arch in $Architectures){if((Test-Path -LiteralPath (Join-Path $out "payload-$arch")) -or (Test-Path -LiteralPath (Join-Path $out "publish-$arch"))){throw "Resume refuses existing $arch stage"}}}elseif($Resume){throw 'No existing distribution to resume'}
New-Item -ItemType Directory -Path $out -Force | Out-Null
$brandArgs=@()
if($PrivateBrandingDirectory){
    $pins=@{'TouchToys.png'='6D3F32579E0E641CBE8F9043E74351C83A90DA7A4F031B6B0D99CBA63E6E5EFA';'TouchToys.ico'='CB5DD69BF1E09E3C23372572D26E8364308BFACE9BD929132A74CF03602D3B08'}
    $brand=Join-Path $out 'private-branding'
    New-Item -ItemType Directory -Path $brand -Force | Out-Null
    foreach($name in $pins.Keys){
        $source=Join-Path $PrivateBrandingDirectory $name
        if((Get-FileHash -LiteralPath $source).Hash -ne $pins[$name]){throw "Unverified historical branding asset: $name"}
        if($Resume){if((Get-FileHash -LiteralPath (Join-Path $brand $name)).Hash -ne $pins[$name]){throw "Existing brand pin mismatch: $name"}}else{Copy-Item -LiteralPath $source -Destination $brand}
    }
    $brandArgs=@("-p:PrivateReleaseBrandingDirectory=$brand")
}
$delivery=Join-Path $out 'delivery'
$setup=Join-Path $delivery 'Setup'
New-Item -ItemType Directory -Path $setup -Force | Out-Null
$pf=[Environment]::GetEnvironmentVariable('ProgramFiles(x86)')
$vs=& "$pf\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products '*' -property installationPath
$kit=Get-ChildItem "$pf\Windows Kits\10\bin" -Directory | Sort-Object Name -Descending | Where-Object {Test-Path "$($_.FullName)\x64\makeappx.exe"} | Select-Object -First 1
$mt=Join-Path $kit.FullName 'x64\mt.exe'
$makepri=Join-Path $kit.FullName 'x64\makepri.exe'
$makeappx=Join-Path $kit.FullName 'x64\makeappx.exe'
$redist=Get-ChildItem "$vs\VC\Redist\MSVC" -Directory | Where-Object Name -match '^\d+\.' | Sort-Object {[version]$_.Name} -Descending | Select-Object -First 1
$utf=[Text.UTF8Encoding]::new($false)
function Invoke-Checked([string]$exe,[string[]]$argv){
    & $exe @argv | Out-Host
    if($LASTEXITCODE -ne 0){throw "$exe failed: $LASTEXITCODE"}
}
function Check-HostManifest([string]$file,[string]$stem,[string]$access){
    $mf=Join-Path $out "$stem.manifest.xml"
    Invoke-Checked $mt @('-nologo',"-inputresource:${file};#1","-out:$mf")
    [xml]$m=Get-Content -LiteralPath $mf -Raw
    $r=$m.SelectSingleNode('//*[local-name()="requestedExecutionLevel"]')
    if(!$r -or $r.level -ne 'asInvoker' -or $r.uiAccess -ne $access){throw "PE manifest mismatch: $stem"}
}
. (Join-Path $PSScriptRoot 'StoreShellAssets.ps1')
$template=[IO.File]::ReadAllText((Join-Path $PSScriptRoot 'PackageManifest.template.xml'))
foreach($arch in $Architectures){
    $platform=if($arch -eq 'arm64'){'ARM64'}else{'x64'}
    $native=Join-Path $p "artifacts\formal-local-native-$arch\Release"
    $stage=Join-Path $out "payload-$arch"
    $publish=Join-Path $out "publish-$arch"
    foreach($name in 'TouchToysCore.exe','TouchToysWinUIBridge.dll','TouchToysPanelGlassBridge.dll'){
        $binary=Join-Path $native $name
        if(!(Test-Path -LiteralPath $binary -PathType Leaf) -or (Get-AuthenticodeSignature -LiteralPath $binary).Status -ne 'NotSigned'){throw "Missing/previously signed native role $name"}
    }
    Invoke-Checked 'dotnet' (@('publish','TouchToys.csproj','-c','Release',"-p:Platform=$platform","-p:RuntimeIdentifier=win-$arch","-p:IntermediateOutputPath=obj/$platform/formal-local-$version$variant/","-p:OutputPath=bin/$platform/formal-local-$version$variant/",'-p:FormalHybrid=true','-p:HybridAcceptanceOnly=false','-p:GameInputEventAcceptance=false',"-p:NativeBridgePath=$native\TouchToysWinUIBridge.dll","-p:NativeGlassBridgePath=$native\TouchToysPanelGlassBridge.dll",'-o',$publish,'-v','minimal')+$brandArgs+$leanArgs)
    New-Item -ItemType Directory -Path $stage | Out-Null
    foreach($file in Get-ChildItem -LiteralPath $publish -File -Recurse){
        $relative=$file.FullName.Substring($publish.Length+1)
        if($relative -match '(?i)(^|[\\/])(smoke-state|diagnostics|logs|tools)([\\/]|$)|\.pdb$|\.pfx$|\.cer$|(^|[\\/]).*(check|test|probe|samples|result|stage)\.(json|jsonl|txt|png)$|\.cmd$'){continue}
        $dest=Join-Path $stage $relative
        New-Item -ItemType Directory -Path (Split-Path $dest -Parent) -Force | Out-Null
        Copy-Item -LiteralPath $file.FullName -Destination $dest
    }
    if($Lean){
        $runtimeConfig=Join-Path $stage 'TouchToys.runtimeconfig.json'
        $rc=Get-Content -LiteralPath $runtimeConfig -Raw|ConvertFrom-Json
        if($rc.runtimeOptions.includedFrameworks -or !$rc.runtimeOptions.frameworks){throw 'Expected framework-dependent publish'}
        foreach($f in $rc.runtimeOptions.frameworks){if($f.name -in 'Microsoft.NETCore.App','Microsoft.WindowsDesktop.App'){$f.version='8.0.23'}}
        [IO.File]::WriteAllText($runtimeConfig,($rc|ConvertTo-Json -Depth 20),$utf)
    }
    Copy-Item -LiteralPath (Join-Path $native 'TouchToysCore.exe') -Destination $stage
    $crt=Get-ChildItem (Join-Path $redist.FullName $arch) -Directory -Filter 'Microsoft.VC*.CRT' | Select-Object -First 1
    $names=@('msvcp140.dll','vcruntime140.dll');if($arch -eq 'x64'){$names+='vcruntime140_1.dll'}
    foreach($name in $names){Copy-Item -LiteralPath (Join-Path $crt.FullName $name) -Destination $stage -Force}
    $assets=Get-Content obj/project.assets.json -Raw|ConvertFrom-Json
    $dependency=@($assets.libraries.PSObject.Properties | Where-Object Name -like 'Microsoft.Web.WebView2/*')
    if($dependency.Count -ne 1){throw 'Unexpected WebView2 dependency'}
    $webView=@(foreach($folder in $assets.packageFolders.PSObject.Properties.Name){$candidate=Join-Path $folder ($dependency[0].Value.path+'/lib/Microsoft.Web.WebView2.Core.winmd');if(Test-Path $candidate){$candidate}})
    if($webView.Count -eq 0){throw 'Missing restored WebView2 metadata'}
    Copy-Item -LiteralPath $webView[0] -Destination $stage -Force
    if($PrivateBrandingDirectory){
        foreach($name in $pins.Keys){
            if((Get-FileHash -LiteralPath (Join-Path $stage "Assets/$name")).Hash -ne $pins[$name]){throw "Packaged branding asset mismatch: $arch $name"}
        }
    }
    $iconList=Initialize-StoreShellAssets $stage (Join-Path $stage 'Assets/TouchToys.png')
    $full=$template.Replace('@VERSION@',$version).Replace('@ARCH@',$arch)
    if($full.Contains('@VERSION@') -or !$full.Contains('Version="'+$version+'"')){throw 'Package manifest template failure'}
    if($Lean){$full=$full.Replace("</Dependencies>",'  <PackageDependency Name="Microsoft.WindowsAppRuntime.1.8" Publisher="CN=Microsoft Corporation, O=Microsoft Corporation, L=Redmond, S=Washington, C=US" MinVersion="8000.946.1701.0" />'+[Environment]::NewLine+"  </Dependencies>")}
    [IO.File]::WriteAllText((Join-Path $stage 'AppxManifest.xml'),$full,$utf)
    $pri=Join-Path $stage 'resources.pri'
    Invoke-Checked $makepri @('new','/pr',$stage,'/cf',(Join-Path $PSScriptRoot 'StoreResources.xml'),'/in','8CA9F71E.TouchToys','/of',$pri,'/o')
    $dump=Join-Path $out "pri-$arch.xml"
    Invoke-Checked $makepri @('dump','/if',$pri,'/of',$dump,'/o')
    [xml]$resources=Get-Content -LiteralPath $dump -Raw -Encoding utf8
    $map=$resources.SelectSingleNode('/PriInfo/ResourceMap[@primary="true"]')
    if(!$map -or $map.name -ne '8CA9F71E.TouchToys' -or !$map.SelectSingleNode('ResourceMapSubtree[@name="Files"]/NamedResource[@name="App.xbf"]/Candidate[@type="EmbeddedData"]') -or (!$Lean -and !$map.SelectSingleNode('ResourceMapSubtree[@name="Files"]/ResourceMapSubtree[@name="Microsoft.UI.Xaml"]'))){throw 'Package resource validation failed'}
    $shell=$map.SelectSingleNode('ResourceMapSubtree[@name="Files"]/ResourceMapSubtree[@name="Assets"]/ResourceMapSubtree[@name="Shell"]/NamedResource[@name="StoreLogo44.png"]')
    if(!$shell -or !$shell.SelectSingleNode('Candidate[contains(@qualifiers,"AlternateForm-UNPLATED")]') -or !$shell.SelectSingleNode('Candidate[contains(@qualifiers,"AlternateForm-LIGHTUNPLATED")]')){throw 'Shell icon resources missing'}
    if((Resolve-Path -LiteralPath $iconList).Path -ne (Join-Path $stage 'shell-icons.resfiles')){throw 'Unexpected shell resource path'}
    Remove-Item -LiteralPath $iconList
    $hostPath=Join-Path $stage 'TouchToys.exe'
    Check-HostManifest $hostPath "$arch-host" 'false'
    Check-HostManifest (Join-Path $stage 'TouchToysCore.exe') "$arch-core" 'false'
    [xml]$pm=Get-Content -LiteralPath (Join-Path $stage 'AppxManifest.xml') -Raw -Encoding UTF8
    if($pm.SelectSingleNode('//*[local-name()="Capability" and @Name="uiAccess"]')){throw 'Privileged capability forbidden'}
    if([Reflection.AssemblyName]::GetAssemblyName((Join-Path $stage 'TouchToys.dll')).Version.ToString() -ne $version){throw 'Managed version mismatch'}
    $msix=Join-Path $out "validation-$arch-UNSIGNED.msix"
    Invoke-Checked $makeappx @('pack','/d',$stage,'/p',$msix,'/h','SHA256')
}
Write-Output "Compatibility-only architecture payload directories and validation MSIXs are ready at $out"
