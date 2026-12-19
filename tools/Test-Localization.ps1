param([string]$Catalog = (Join-Path (Split-Path $PSScriptRoot -Parent) 'Assets/Localization.tsv'))
$ErrorActionPreference = 'Stop'
$rows = Get-Content -LiteralPath $Catalog -Encoding UTF8 | Where-Object { $_.Trim().Length -gt 0 }
$keys = @{}
$line = 0
$placeholders = { param($text) ([regex]::Matches($text, '\{\d+\}') | ForEach-Object Value) -join ',' }
foreach ($row in $rows) {
    $line++
    $parts = $row.Split("`t")
    if ($parts.Count -ne 8) { throw "Line ${line}: expected 8 columns, found $($parts.Count)" }
    if ($keys.ContainsKey($parts[0])) { throw "Line ${line}: duplicate key $($parts[0])" }
    $keys[$parts[0]] = $true
    $expected = & $placeholders $parts[0]
    foreach ($value in $parts[1..7]) {
        if ([string]::IsNullOrWhiteSpace($value)) { throw "Line ${line}: empty translation for $($parts[0])" }
        $actual = & $placeholders $value
        if ($actual -ne $expected) { throw "Line ${line}: placeholder mismatch for $($parts[0])" }
    }
}
Write-Output "PASS: $($rows.Count) localization keys, 7 locales each, no duplicates or empty cells."
