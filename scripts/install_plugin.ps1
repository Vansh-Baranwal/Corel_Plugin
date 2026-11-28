param(
    [switch]$Uninstall,
    [switch]$ForceCloseCorel
)

$ErrorActionPreference = "Stop"
$scriptRoot = Split-Path -Parent $MyInvocation.MyCommand.Path
$repoRoot = Split-Path -Parent $scriptRoot
$x64Src = Join-Path $repoRoot "dist\x64\ShapeOutlinePlugin.cpg"
$x86Src = Join-Path $repoRoot "dist\x86\ShapeOutlinePlugin.cpg"

if (-not $Uninstall) {
    if (-not (Test-Path $x64Src) -or -not (Test-Path $x86Src)) {
        throw "Plugin binaries not found. Run build.bat first."
    }
}

$isAdmin = ([Security.Principal.WindowsPrincipal][Security.Principal.WindowsIdentity]::GetCurrent()).IsInRole(
    [Security.Principal.WindowsBuiltInRole]::Administrator
)

$targets = @()
$bases = @(
    "C:\Program Files\Corel",
    "C:\Program Files (x86)\Corel"
)

foreach ($b in $bases) {
    if (-not (Test-Path $b)) { continue }
    Get-ChildItem $b -Directory -Filter "CorelDRAW*" -ErrorAction SilentlyContinue | ForEach-Object {
        $suiteDir = $_.FullName
        $draw64 = Join-Path $suiteDir "Draw\Plugins64"
        $draw32 = Join-Path $suiteDir "Draw\Plugins"
        $prog64 = Join-Path $suiteDir "Programs64"
        $prog32 = Join-Path $suiteDir "Programs"
        if (Test-Path $prog64) {
            $targets += [PSCustomObject]@{ Arch = "x64"; Dir = $draw64; Src = $x64Src }
        }
        if (Test-Path $prog32) {
            $targets += [PSCustomObject]@{ Arch = "x86"; Dir = $draw32; Src = $x86Src }
        }
    }
}

if ($targets.Count -eq 0) {
    Write-Warning "No CorelDRAW installation directories found."
    exit 0
}

if (-not $isAdmin) {
    Write-Host "Administrator privileges are required to copy into C:\Program Files\Corel\...\Draw\Plugins64."
    $runningCorel = Get-Process "CorelDRW" -ErrorAction SilentlyContinue
if ($runningCorel) {
    if ($ForceCloseCorel) {
        $runningCorel | Stop-Process -Force
        Start-Sleep -Seconds 1
    } else {
        Write-Warning "CorelDRW.exe is currently running ($($runningCorel.Count) process(es)) and may lock ShapeOutlinePlugin.cpg."
        Write-Warning "Close CorelDRAW (or re-run with -ForceCloseCorel) if Copy-Item reports a file lock."
    }
}

foreach ($t in $targets) {
        Write-Host "  Target [$($t.Arch)]: $($t.Src) -> $($t.Dir)\ShapeOutlinePlugin.cpg"
    }
    Write-Host "Re-run this script in an elevated PowerShell prompt as Administrator."
    exit 2
}

$runningCorel = Get-Process "CorelDRW" -ErrorAction SilentlyContinue
if ($runningCorel) {
    if ($ForceCloseCorel) {
        $runningCorel | Stop-Process -Force
        Start-Sleep -Seconds 1
    } else {
        Write-Warning "CorelDRW.exe is currently running ($($runningCorel.Count) process(es)) and may lock ShapeOutlinePlugin.cpg."
        Write-Warning "Close CorelDRAW (or re-run with -ForceCloseCorel) if Copy-Item reports a file lock."
    }
}

foreach ($t in $targets) {
    $dest = Join-Path $t.Dir "ShapeOutlinePlugin.cpg"
    if ($Uninstall) {
        if (Test-Path $dest) {
            Remove-Item $dest -Force
            Write-Host "Removed [$($t.Arch)]: $dest"
        }
    } else {
        New-Item -ItemType Directory -Force -Path $t.Dir | Out-Null
        Copy-Item $t.Src $dest -Force
        Write-Host "Installed [$($t.Arch)]: $dest"
    }
}
