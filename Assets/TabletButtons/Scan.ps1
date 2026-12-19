[Console]::OutputEncoding=[Text.UTF8Encoding]::new($false)
$ErrorActionPreference='Stop'
# Fast scan matching the upstream windows-tablet-button-customizer flow:
# enumerate only present HID consumer devices and read their hardware ids.
# The previous version walked up to eight parent properties for every HID
# device, which can exceed the app's scan timeout on a Surface Pro X.
function Info($id,$key){try{(Get-PnpDeviceProperty -InstanceId $id -KeyName $key -ErrorAction Stop).Data}catch{$null}}
$model=try{(Get-CimInstance Win32_ComputerSystem -ErrorAction Stop).Model}catch{''}
$result=@(foreach($device in Get-PnpDevice -PresentOnly -Class HIDClass){
 $hardware=@(Info $device.InstanceId 'DEVPKEY_Device_HardwareIds')
 if(($hardware -join ' ') -notmatch 'UP:000C_U:0001|HID_DEVICE_SYSTEM_CONSUMER'){continue}
 # Surface / ButtonConverter consumer children are selectable by the user.
 # Do not silently drop them when their parent chain is not reported.
 [pscustomobject]@{Id=$device.InstanceId;Name=$device.FriendlyName;Status=$device.Status;Chain='';Model=$model}
})
ConvertTo-Json -InputObject $result -Depth 3 -Compress
