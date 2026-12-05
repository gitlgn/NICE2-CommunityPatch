<#
.SYNOPSIS
  Installs the N.I.C.E. 2 community patch (N2CDA) into an existing installation of the German
  or English GOG version of N.I.C.E. 2 (GOG build 1.1.0; English title BreakNeck).

.DESCRIPTION
  Nothing of the original game is shipped with this patch. The script works on your own
  installation:
    1. checks that all game exes are the unmodified GOG files (SHA-256)
    2. backs them up to _N2CDA_backup\
    3. redirects their ADVAPI32.dll / WINMM.dll imports to N2CDA.dll (a 9-12 byte name change)
    4. embeds a compatibility manifest into N2_Setup.exe / BN_Setup.exe (no admin prompt, no PCA warning)
    5. copies N2CDA.dll and N2CDA.ini (an existing N2CDA.ini is kept)
    6. optional: downloads dgVoodoo 2.87.6 from its official GitHub release and adjusts dgVoodoo.conf
    7. optional: copies the music from your own copy of the "N.I.C.E. 2 Soundtrack" (Steam)
  Undo everything with uninstall.ps1.

.PARAMETER GamePath
  Game folder. Default: the GOG installation from the registry, else the script's folder.
.PARAMETER SoundtrackPath
  Folder of the Steam soundtrack (contains wav\01 Track01.wav ...). Default: searched in all
  Steam libraries (steamapps\music\NICE2_Soundtrack).
.PARAMETER NoDgVoodoo
  Keep the dgVoodoo version that GOG ships (2.8.2) and its settings.
.PARAMETER NoMusic
  Do not copy soundtrack files.
#>
[CmdletBinding()]
param(
    [string]$GamePath,
    [string]$SoundtrackPath,
    [switch]$NoDgVoodoo,
    [switch]$NoMusic
)
$ErrorActionPreference = 'Stop'
Set-StrictMode -Version 2

$BackupDir = '_N2CDA_backup'

# exe -> original SHA-256 and file offsets of the import names to redirect
# German GOG version (N.I.C.E. 2)
$ExesDE = [ordered]@{
    'nice2.exe'    = @{ Hash = '58D10188C93312D66C83CBC0E552F4FF9A77056DAB261F0B7DF261F6A08836D9'; Imports = @(,@('ADVAPI32.dll', 0x4c9a)) }
    'N2_Setup.exe' = @{ Hash = '3D24DD62C57BD7BF9A2F8422D7FCA0C2B86EB7996159AD02F0A63375ED192E60'; Imports = @(,@('ADVAPI32.dll', 0x5dbe)) }
    'n2_std.exe'   = @{ Hash = 'D0DC24EBE14DC652113021D2AC1F4197AD1974278E45F592EA9D02B627044C16'; Imports = @(@('ADVAPI32.dll', 0x176e8e), @('WINMM.dll', 0x1774d8)) }
    'n2_arc.exe'   = @{ Hash = '5A5BB76815CB388E6455116DD8C14770E5B2582C43A39D6BC1562BB209A7D17F'; Imports = @(@('ADVAPI32.dll', 0x68712), @('WINMM.dll', 0x68d16)) }
    'n2_lite.exe'  = @{ Hash = 'B4E7C363C839FA17DCD3BFDF47D71341189D3E3492AF5F170DCA069D89067960'; Imports = @(@('ADVAPI32.dll', 0x61712), @('WINMM.dll', 0x61d16)) }
    'n2_netz.exe'  = @{ Hash = 'F119948E4C3CB817E16AD9E6AC74E66F4A0AEAE103550147F10E52086FAEA939'; Imports = @(@('ADVAPI32.dll', 0x149ab8), @('WINMM.dll', 0x149bb2)) }
    'n2l_netz.exe' = @{ Hash = 'F4DEF09B31E3F7B1A983E9D32FCB345DF20935051C3C1882E0EAB103318CB9D1'; Imports = @(@('ADVAPI32.dll', 0x60eda), @('WINMM.dll', 0x61466)) }
}
# English GOG version (BreakNeck); the same build is sold on Steam
$ExesEN = [ordered]@{
    'BreakNeck.exe' = @{ Hash = '4583FF01777B6DAD644605B3F5532660FC65663B7576D26D4A54A25CE0F31769'; Imports = @(,@('ADVAPI32.dll', 0x4c9a)) }
    'BN_Setup.exe'  = @{ Hash = '8A3EA714923923C97D181CA06661CBF88481604DF2D2D08EA78062E869553EB3'; Imports = @(,@('ADVAPI32.dll', 0x5fec)) }
    'n2_std.exe'    = @{ Hash = '0B510105A71F64660C9688BB570DE59AEEC744EC925CE1C00C49BAC460F8EE90'; Imports = @(@('ADVAPI32.dll', 0x176e8e), @('WINMM.dll', 0x1774d8)) }
    'n2_arc.exe'    = @{ Hash = 'EE13A0E96A5C9688338C5B83883AEE49092EFCF5BFD98DF2F8121B5C748BA67D'; Imports = @(@('ADVAPI32.dll', 0x68712), @('WINMM.dll', 0x68d16)) }
}

$DgvUrl  = 'https://github.com/dege-diosg/dgVoodoo2/releases/download/2.87.6/dgVoodoo2_87_6.zip'
$DgvHash = '9AFA493396FEEC7108F42A2D97661EEF96BBAAC5ADDF0DFB5CFBC3001CD76A0A'
$DgvDlls = 'D3D8.dll', 'D3D9.dll', 'D3DImm.dll', 'DDraw.dll'
# section, key, value
$DgvConf = @(
    @('GeneralExt', 'FPSLimit', '60'),
    @('DirectX', 'Filtering', '16'),
    @('DirectX', 'Resolution', 'max'),
    @('DirectX', 'Antialiasing', '8x'),
    @('DirectXExt', 'ExtraEnumeratedResolutions', 'max'),
    @('DirectXExt', 'PrimarySurfaceBatchedUpdate', 'true'),
    @('Debug', 'Info', 'disable')
)

$Manifest = @'
<?xml version="1.0" encoding="UTF-8" standalone="yes"?>
<assembly xmlns="urn:schemas-microsoft-com:asm.v1" manifestVersion="1.0">
  <assemblyIdentity type="win32" name="Synetic.Nice2.Setup" version="1.0.0.0" processorArchitecture="x86"/>
  <description>N.I.C.E. 2 Setup (not an installer)</description>
  <trustInfo xmlns="urn:schemas-microsoft-com:asm.v3">
    <security>
      <requestedPrivileges>
        <requestedExecutionLevel level="asInvoker" uiAccess="false"/>
      </requestedPrivileges>
    </security>
  </trustInfo>
  <compatibility xmlns="urn:schemas-microsoft-com:compatibility.v1">
    <application>
      <supportedOS Id="{8e0f7a12-bfb3-4fe8-b9a5-48fd50a15a9a}"/>
    </application>
  </compatibility>
</assembly>
'@

function Write-Step($msg) { Write-Host "==> $msg" -ForegroundColor Cyan }

function Find-GamePath {
    foreach ($k in 'HKLM:\SOFTWARE\WOW6432Node\GOG.com\Games\1238184378', 'HKLM:\SOFTWARE\GOG.com\Games\1238184378') {
        $p = Get-ItemProperty -Path $k -Name path -ErrorAction SilentlyContinue
        if ($p -and (Test-Path (Join-Path $p.path 'n2_std.exe'))) { return $p.path }
    }
    if (Test-Path (Join-Path $PSScriptRoot 'n2_std.exe')) { return $PSScriptRoot }
    return $null
}

function Find-Soundtrack {
    $roots = @()
    $steam = Get-ItemProperty -Path 'HKCU:\Software\Valve\Steam' -Name SteamPath -ErrorAction SilentlyContinue
    if ($steam) {
        $roots += $steam.SteamPath
        $vdf = Join-Path $steam.SteamPath 'steamapps\libraryfolders.vdf'
        if (Test-Path $vdf) {
            foreach ($m in [regex]::Matches((Get-Content $vdf -Raw), '"path"\s+"([^"]+)"')) { $roots += $m.Groups[1].Value -replace '\\\\', '\' }
        }
    }
    foreach ($r in $roots | Select-Object -Unique) {
        $p = Join-Path $r 'steamapps\music\NICE2_Soundtrack'
        if (Test-Path (Join-Path $p 'wav')) { return $p }
    }
    return $null
}

function Test-Running {
    $names = 'nice2', 'N2_Setup', 'BreakNeck', 'BN_Setup', 'n2_std', 'n2_arc', 'n2_lite', 'n2_netz', 'n2l_netz'
    return @(Get-Process -Name $names -ErrorAction SilentlyContinue).Count -gt 0
}

Add-Type -TypeDefinition @'
using System;
using System.Runtime.InteropServices;
public static class N2Res {
    [DllImport("kernel32.dll", SetLastError = true, CharSet = CharSet.Unicode)]
    static extern IntPtr BeginUpdateResource(string file, bool deleteExisting);
    [DllImport("kernel32.dll", SetLastError = true)]
    static extern bool UpdateResource(IntPtr h, IntPtr type, IntPtr name, ushort lang, byte[] data, uint size);
    [DllImport("kernel32.dll", SetLastError = true)]
    static extern bool EndUpdateResource(IntPtr h, bool discard);
    public static void SetManifest(string file, byte[] data) {
        IntPtr h = BeginUpdateResource(file, false);
        if (h == IntPtr.Zero) throw new System.ComponentModel.Win32Exception();
        if (!UpdateResource(h, (IntPtr)24, (IntPtr)1, 0, data, (uint)data.Length)) {
            int e = Marshal.GetLastWin32Error(); EndUpdateResource(h, true);
            throw new System.ComponentModel.Win32Exception(e);
        }
        if (!EndUpdateResource(h, false)) throw new System.ComponentModel.Win32Exception();
    }
}
'@

# ---------------------------------------------------------------------------------------------

if (-not $GamePath) { $GamePath = Find-GamePath }
if (-not $GamePath -or -not (Test-Path (Join-Path $GamePath 'n2_std.exe'))) {
    throw 'N.I.C.E. 2 not found. Start with -GamePath "<game folder>" (the folder that contains n2_std.exe).'
}
$GamePath = (Resolve-Path $GamePath).Path
if (Test-Path (Join-Path $GamePath 'BreakNeck.exe')) {
    $Exes = $ExesEN; $SetupExe = 'BN_Setup.exe'; $Edition = 'English GOG version (BreakNeck)'; $RegKey = 'Software\SYNETIC'
} else {
    $Exes = $ExesDE; $SetupExe = 'N2_Setup.exe'; $Edition = 'German GOG version'; $RegKey = 'Software\SYNETIC_DE'
}
Write-Step "Game folder: $GamePath ($Edition)"
if (Test-Running) { throw 'N.I.C.E. 2 (or its setup/launcher) is running. Close it and start again.' }

$dll = Join-Path $PSScriptRoot 'N2CDA.dll'
if (-not (Test-Path $dll)) { $dll = Join-Path $PSScriptRoot 'dist\N2CDA.dll' }
if (-not (Test-Path $dll)) { throw 'N2CDA.dll not found next to install.ps1 (download the release zip or build it with src\build.cmd).' }

# 1. check all exes before touching anything
Write-Step 'Checking game files'
$backup = Join-Path $GamePath $BackupDir
$todo = @()
foreach ($name in $Exes.Keys) {
    $f = Join-Path $GamePath $name
    if (-not (Test-Path $f)) { throw "$name is missing - is this the complete $Edition?" }
    $h = (Get-FileHash $f -Algorithm SHA256).Hash
    if ($h -eq $Exes[$name].Hash) { $todo += $name; continue }
    $b = Join-Path $backup $name
    if ((Test-Path $b) -and (Get-FileHash $b -Algorithm SHA256).Hash -eq $Exes[$name].Hash) {
        Write-Host "    $name is already patched"
        continue
    }
    throw "$name does not match the known $Edition (SHA-256 $h). Nothing was changed."
}

# 2. backup
if ($todo.Count) {
    Write-Step "Backing up originals to $BackupDir\"
    New-Item -ItemType Directory -Force $backup | Out-Null
    foreach ($name in $todo) { Copy-Item (Join-Path $GamePath $name) (Join-Path $backup $name) -Force }
}

# 3. + 4. patch
$new = [Text.Encoding]::ASCII.GetBytes('N2CDA.dll')
foreach ($name in $todo) {
    $f = Join-Path $GamePath $name
    $bytes = [IO.File]::ReadAllBytes($f)
    foreach ($imp in $Exes[$name].Imports) {
        $old = [Text.Encoding]::ASCII.GetBytes($imp[0]); $off = $imp[1]
        for ($i = 0; $i -lt $old.Length; $i++) {
            if ($bytes[$off + $i] -ne $old[$i]) { throw "$name`: unexpected bytes at 0x$('{0:x}' -f $off)" }
        }
        for ($i = 0; $i -lt $old.Length; $i++) { $bytes[$off + $i] = if ($i -lt $new.Length) { $new[$i] } else { 0 } }
    }
    [IO.File]::WriteAllBytes($f, $bytes)
    Write-Host "    $name -> imports from N2CDA.dll"
}
if ($todo -contains $SetupExe) {
    [N2Res]::SetManifest((Join-Path $GamePath $SetupExe), [Text.Encoding]::UTF8.GetBytes($Manifest))
    Write-Host "    $SetupExe -> manifest embedded"
}

# 5. DLL + ini
Write-Step 'Copying N2CDA.dll'
Copy-Item $dll (Join-Path $GamePath 'N2CDA.dll') -Force
$ini = Join-Path $GamePath 'N2CDA.ini'
if (Test-Path $ini) { Write-Host '    N2CDA.ini exists, kept' }
else {
    (Get-Content (Join-Path $PSScriptRoot 'N2CDA.ini')) -replace '^RegistryKey=.*', "RegistryKey=$RegKey" |
        Set-Content -Path $ini -Encoding ASCII
}

# 6. dgVoodoo
if (-not $NoDgVoodoo) {
    Write-Step 'dgVoodoo 2.87.6 (official release by Dege)'
    $dgvBackup = Join-Path $backup 'dgVoodoo'
    if (-not (Test-Path $dgvBackup)) {
        New-Item -ItemType Directory -Force $dgvBackup | Out-Null
        foreach ($f in $DgvDlls + 'dgVoodooCpl.exe', 'dgVoodoo.conf') {
            if (Test-Path (Join-Path $GamePath $f)) { Copy-Item (Join-Path $GamePath $f) $dgvBackup }
        }
    }
    $tmp = Join-Path ([IO.Path]::GetTempPath()) ('n2cda_' + [guid]::NewGuid().ToString('N'))
    New-Item -ItemType Directory $tmp | Out-Null
    try {
        $zip = Join-Path $tmp 'dgVoodoo.zip'
        [Net.ServicePointManager]::SecurityProtocol = [Net.SecurityProtocolType]::Tls12
        Write-Host "    downloading $DgvUrl"
        Invoke-WebRequest -Uri $DgvUrl -OutFile $zip -UseBasicParsing
        if ((Get-FileHash $zip -Algorithm SHA256).Hash -ne $DgvHash) { throw 'dgVoodoo download has an unexpected checksum, not installed.' }
        Expand-Archive $zip (Join-Path $tmp 'x')
        foreach ($f in $DgvDlls) { Copy-Item (Join-Path $tmp "x\MS\x86\$f") (Join-Path $GamePath $f) -Force }
        Copy-Item (Join-Path $tmp 'x\dgVoodooCpl.exe') (Join-Path $GamePath 'dgVoodooCpl.exe') -Force
    } finally { Remove-Item -Recurse -Force $tmp -ErrorAction SilentlyContinue }

    $conf = Join-Path $GamePath 'dgVoodoo.conf'
    if (Test-Path $conf) {
        $lines = [Collections.Generic.List[string]](Get-Content $conf)
        $sec = ''
        for ($i = 0; $i -lt $lines.Count; $i++) {
            if ($lines[$i] -match '^\[(.+)\]') { $sec = $Matches[1]; continue }
            foreach ($c in $DgvConf) {
                if ($sec -eq $c[0] -and $lines[$i] -match "^($([regex]::Escape($c[1]))\s*=\s*)") { $lines[$i] = $Matches[1] + $c[2] }
            }
        }
        Set-Content -Path $conf -Value $lines -Encoding ASCII
        Write-Host '    dgVoodoo.conf adjusted (60 fps cap, 16x AF, 8x MSAA, desktop resolution in the list)'
    } else { Write-Host '    no dgVoodoo.conf found - dgVoodoo runs with its defaults' }
}

# 7. music
if (-not $NoMusic) {
    Write-Step 'Music'
    $music = Join-Path $GamePath 'Music'
    if (-not $SoundtrackPath) { $SoundtrackPath = Find-Soundtrack }
    if ($SoundtrackPath -and (Test-Path (Join-Path $SoundtrackPath 'wav'))) {
        New-Item -ItemType Directory -Force $music | Out-Null
        $n = 0
        foreach ($w in Get-ChildItem (Join-Path $SoundtrackPath 'wav') -Filter '*.wav') {
            if ($w.Name -match 'Track(\d\d)\.wav$') {
                Copy-Item $w.FullName (Join-Path $music "Track$($Matches[1]).wav") -Force; $n++
            }
        }
        Write-Host "    $n tracks copied from $SoundtrackPath"
    } elseif (Test-Path (Join-Path $music 'Track02.wav')) {
        Write-Host '    Music\ already contains tracks'
    } else {
        Write-Host '    Soundtrack not found. The game runs without music; see README (Musik).' -ForegroundColor Yellow
    }
}

Write-Step "Done. Start $SetupExe once to pick the resolution and the mod settings, then play."
