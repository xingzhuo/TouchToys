function Initialize-StoreShellAssets([string]$stage,[string]$OriginalIcon){
Add-Type -AssemblyName System.Drawing
New-Item -ItemType Directory -Path (Join-Path $stage 'Assets/Shell') -Force | Out-Null
$original=[Drawing.Image]::FromFile($OriginalIcon)
try{
 function Save-Logo([int]$size,[string]$name){
  $bitmap=[Drawing.Bitmap]::new($size,$size);$graphics=[Drawing.Graphics]::FromImage($bitmap)
  try{
   $graphics.Clear([Drawing.Color]::Transparent)
   $graphics.CompositingMode=[Drawing.Drawing2D.CompositingMode]::SourceCopy
   $graphics.InterpolationMode=[Drawing.Drawing2D.InterpolationMode]::HighQualityBicubic
   $graphics.PixelOffsetMode=[Drawing.Drawing2D.PixelOffsetMode]::HighQuality
   $graphics.DrawImage($original,0,0,$size,$size)
   $bitmap.Save((Join-Path $stage "Assets/Shell/$name.png"),[Drawing.Imaging.ImageFormat]::Png)
  }finally{$graphics.Dispose();$bitmap.Dispose()}
 }
 foreach($size in @(44,50,150)){Save-Logo $size "StoreLogo$size"}
 # Shell icons need target-size resources, otherwise Windows shrinks the logo
 # and adds a colored plate even when VisualElements.BackgroundColor is transparent.
 foreach($size in @(16,20,24,30,32,36,40,48,60,64,72,80,96,256)){
  Save-Logo $size "StoreLogo44.targetsize-$size"
  Save-Logo $size "StoreLogo44.targetsize-${size}_altform-unplated"
  Save-Logo $size "StoreLogo44.targetsize-${size}_altform-lightunplated"
 }
 foreach($scale in @(125,150,200,400)){Save-Logo ([int](44*$scale/100)) "StoreLogo44.scale-$scale"}
}finally{$original.Dispose()}
$iconList=Join-Path $stage 'shell-icons.resfiles'
Get-ChildItem -LiteralPath (Join-Path $stage 'Assets/Shell') -Filter '*.png' | ForEach-Object {'Assets\Shell\'+$_.Name} | Set-Content -LiteralPath $iconList -Encoding utf8
return $iconList
}