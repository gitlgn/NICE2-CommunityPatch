<#
.SYNOPSIS
  Removes the N.I.C.E. 2 community patch: restores the original exes and dgVoodoo files from
  _N2CDA_backup\ and deletes N2CDA.dll. N2CDA.ini, logs and Music\ are kept unless -All is given.
  Game settings stay in HKCU\<RegistryKey> (see N2CDA.ini).
#>
[CmdletBinding()]
param(
    [string]$GamePath,
    [switch]$All
)
$ErrorActionPreference = 'Stop'

if (-not $GamePath) {
    foreach ($k in 'HKLM:\SOFTWARE\WOW6432Node\GOG.com\Games\1238184378', 'HKLM:\SOFTWARE\GOG.com\Games\1238184378') {
        $p = Get-ItemProperty -Path $k -Name path -ErrorAction SilentlyContinue
        if ($p -and (Test-Path (Join-Path $p.path '_N2CDA_backup'))) { $GamePath = $p.path; break }
    }
    if (-not $GamePath -and (Test-Path (Join-Path $PSScriptRoot '_N2CDA_backup'))) { $GamePath = $PSScriptRoot }
}
if (-not $GamePath) { throw 'Game folder not found. Start with -GamePath "<game folder>".' }
$backup = Join-Path $GamePath '_N2CDA_backup'
if (-not (Test-Path $backup)) { throw "No backup found in $backup - nothing to restore." }
if (@(Get-Process -Name nice2, N2_Setup, BreakNeck, BN_Setup, n2_std, n2_arc, n2_lite, n2_netz, n2l_netz -ErrorAction SilentlyContinue).Count) {
    throw 'N.I.C.E. 2 (or its setup/launcher) is running. Close it and start again.'
}

foreach ($f in Get-ChildItem $backup -File) {
    Copy-Item $f.FullName (Join-Path $GamePath $f.Name) -Force
    Write-Host "restored $($f.Name)"
}
$dgv = Join-Path $backup 'dgVoodoo'
if (Test-Path $dgv) {
    foreach ($f in Get-ChildItem $dgv -File) {
        Copy-Item $f.FullName (Join-Path $GamePath $f.Name) -Force
        Write-Host "restored $($f.Name)"
    }
}
Remove-Item (Join-Path $GamePath 'N2CDA.dll') -Force -ErrorAction SilentlyContinue
if ($All) {
    Remove-Item (Join-Path $GamePath 'N2CDA.ini'), (Join-Path $GamePath 'N2CDA_*.log') -Force -ErrorAction SilentlyContinue
    Remove-Item (Join-Path $GamePath 'Music') -Recurse -Force -ErrorAction SilentlyContinue
}
Remove-Item $backup -Recurse -Force
Write-Host 'N2CDA removed, original files restored.'
