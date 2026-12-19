param([Parameter(Mandatory)][string]$InstanceId,[Parameter(Mandatory)][int]$OwnerPid,[Parameter(Mandatory)][long]$OwnerStart,[Parameter(Mandatory)][string]$Token,[Parameter(Mandatory)][string]$StatusFile)
$ErrorActionPreference='Stop'
$stop=$pause=$pulse=$null
try {
 Set-Content -LiteralPath $StatusFile 'Starting'
# Only a specific validated ButtonConverter consumer child may be paused.
$allowed=@(& (Join-Path $PSScriptRoot 'Scan.ps1') | ConvertFrom-Json)
if(!($allowed | Where-Object {$_.Id -eq $InstanceId -and $_.Status -eq 'OK'})){Set-Content -LiteralPath $StatusFile 'Rejected';exit 2}
$owner=Get-Process -Id $OwnerPid -ErrorAction Stop
if($owner.StartTime.ToUniversalTime().Ticks -ne $OwnerStart){exit 3}
$stop=[Threading.EventWaitHandle]::OpenExisting("Local\TTTablet-$Token-stop")
$pause=[Threading.EventWaitHandle]::OpenExisting("Local\TTTablet-$Token-pause")
$pulse=[Threading.EventWaitHandle]::OpenExisting("Local\TTTablet-$Token-pulse")
} catch {Set-Content -LiteralPath $StatusFile ('Error: '+$_.Exception.Message);exit 4}
$disabled=$false;$clock=[Diagnostics.Stopwatch]::StartNew();$lastPulse=$clock.ElapsedMilliseconds
function Status($text){Set-Content -LiteralPath $StatusFile -Value $text}
try{
 Status 'Ready'
 while(!$stop.WaitOne(50)){
  if($owner.HasExited){break}
  if($pulse.WaitOne(0)){$lastPulse=$clock.ElapsedMilliseconds}
  if($clock.ElapsedMilliseconds-$lastPulse -gt 5000){break}
  $wanted=$pause.WaitOne(0)
  if($wanted -ne $disabled){
   if($wanted){$disabled=$true;Disable-PnpDevice -InstanceId $InstanceId -Confirm:$false -ErrorAction Stop;Status 'Blocked'}
   else{Enable-PnpDevice -InstanceId $InstanceId -Confirm:$false -ErrorAction Stop;$disabled=$false;Status 'Ready'}
  }
 }
}catch{$failure=$_.Exception.Message;Status ('Error: '+$failure)}finally{
 if($disabled){
  $restored=$false
  for($i=0;$i -lt 3 -and !$restored;$i++){try{Enable-PnpDevice -InstanceId $InstanceId -Confirm:$false -ErrorAction Stop;$restored=$true}catch{Start-Sleep -Milliseconds 250}}
  if($restored){Status 'Restored'}else{Status 'RestoreFailed'}
 }else{if($failure){Status ('Error: '+$failure)}else{Status 'Restored'}}
 $stop.Dispose();$pause.Dispose();$pulse.Dispose()
}
