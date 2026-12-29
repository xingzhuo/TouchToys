$ErrorActionPreference='Stop'
$p=(Resolve-Path (Join-Path $PSScriptRoot '..\..')).Path
Set-Location -LiteralPath $p
$status=Join-Path $p 'artifacts\formal-local-native-08552.status'
try {
 $pf=[Environment]::GetEnvironmentVariable('ProgramFiles(x86)')
 $vs=& "$pf\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products '*' -property installationPath
 if(!$vs){throw 'Visual Studio missing'}
 $cmake=Join-Path $vs 'Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe'
 $ctest=Join-Path (Split-Path -Parent $cmake) 'ctest.exe'
 foreach($a in 'x64','arm64'){
  "Configuring $a" | Add-Content -LiteralPath $status
  $platform=if($a -eq 'arm64'){'ARM64'}else{'x64'}
  $b=Join-Path $p "artifacts\formal-local-native-$a"
  $common=@('-DTOUCHTOYS_ORIGINAL_HOST_FORMAL_CORE=ON','-DTOUCHTOYS_ORIGINAL_HOST_FORMAL_LOCAL_SIGNER=ON','-DTOUCHTOYS_SUPERVISOR_SIGNER_SHA256=','-DTOUCHTOYS_SUPERVISOR_FUNCTIONAL_TEST=OFF','-DTOUCHTOYS_SUPERVISOR_ISOLATED_ACCEPTANCE=OFF','-DTOUCHTOYS_SUPERVISOR_RELEASE_APPROVED=OFF','-DTOUCHTOYS_SUPERVISOR_UNPACKAGED_FUNCTIONAL_TEST=OFF','-DTOUCHTOYS_SUPERVISOR_LOCAL_INSTALL_SIGNER=OFF')
  & $cmake -S (Join-Path $p 'NativeCore') -B $b -G 'Visual Studio 18 2026' -A $platform @common
  if($LASTEXITCODE -ne 0){throw "Configure failed $a"}
  $targets=@('TouchToysCore','TouchToysWinUIBridge','TouchToysPanelGlassBridge')
  if($a -eq 'x64'){$targets+=@('TabletLeaseTests','FormalLocalSignerTests')}
  # Record direct numbered architecture binary paths once built.
  & $cmake --build $b --config Release --target @targets --parallel 4
  if($LASTEXITCODE -ne 0){throw "Build failed $a"}
  "PASS build $a" | Add-Content -LiteralPath $status
  if($a -eq 'x64'){
   & $ctest --test-dir $b -C Release -R '^(TabletLease|FormalLocalSigner)$' --output-on-failure
   if($LASTEXITCODE -ne 0){throw 'TabletLease failed'}
   'PASS TabletLease and FormalLocalSigner x64' | Add-Content -LiteralPath $status
  }
 }
 'PASS ALL' | Add-Content -LiteralPath $status
}catch{("FAIL "+$_)|Add-Content -LiteralPath $status;throw}
