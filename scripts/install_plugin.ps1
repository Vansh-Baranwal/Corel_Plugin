param(
    [switch]$Uninstall,
    [switch]$ForceCloseCorel,
    [switch]$WorkspaceOnly
)

$ErrorActionPreference = "Stop"
Add-Type -AssemblyName System.Drawing
Add-Type -AssemblyName System.IO.Compression
Add-Type -AssemblyName System.IO.Compression.FileSystem

$scriptRoot = Split-Path -Parent $MyInvocation.MyCommand.Path
$repoRoot = Split-Path -Parent $scriptRoot
$x64Src = Join-Path $repoRoot "dist\x64\ShapeOutlinePlugin.cpg"
$x86Src = Join-Path $repoRoot "dist\x86\ShapeOutlinePlugin.cpg"

$uiItemGuid = "9e4f8c1a-7b2d-4c3e-8f1a-0d5b9a6c7e22"
$shapeBarGuid = "e43cff62-f1a9-4c6d-a7cb-8eba70817123"
$standardBarGuid = "c2b44f69-6dec-444e-a37e-5dbf7ff43dae"
$newBtnGuid = "fa65d0c1-879b-4ef5-9465-af09e00e91ab"
$toolsMenuGuid = "6f114d89-1b8c-4877-a4af-a3624ddd95f6"
$optionsBtnGuid = "a541d252-206b-4f96-bba8-4bcd9cab82c0"
$pluginCmd = "CorelOutlinePlugin.ShapeOutlineTool"
$pluginCat = "ab489730-8791-45d2-a825-b78bbe0d6a5d"

function Ensure-IconFile {
    $iconDir = Join-Path $env:LOCALAPPDATA "CorelOutlinePlugin"
    New-Item -ItemType Directory -Force -Path $iconDir | Out-Null
    $iconPath = Join-Path $iconDir "ShapeOutlineIcon.png"

    $bmp = New-Object System.Drawing.Bitmap 32, 32, ([System.Drawing.Imaging.PixelFormat]::Format32bppArgb)
    $cx = 14.5; $cy = 15.5
    $dark = [System.Drawing.Color]::FromArgb(255, 51, 51, 51)
    $blue = [System.Drawing.Color]::FromArgb(255, 0, 120, 215)
    $white = [System.Drawing.Color]::White
    $clear = [System.Drawing.Color]::Transparent
    for ($y = 0; $y -lt 32; $y++) {
        for ($x = 0; $x -lt 32; $x++) {
            $d = [Math]::Sqrt(($x - $cx) * ($x - $cx) + ($y - $cy) * ($y - $cy))
            $c = $clear
            if ($d -ge 5.0 -and $d -le 7.6) { $c = $dark }
            if ($d -ge 10.5 -and $d -le 13.2) { $c = $blue }
            $bmp.SetPixel($x, $y, $c)
        }
    }
    for ($y = 12; $y -le 19; $y++) {
        for ($x = 24; $x -le 31; $x++) {
            $border = ($x -eq 24 -or $x -eq 31 -or $y -eq 12 -or $y -eq 19)
            $bmp.SetPixel($x, $y, $(if ($border) { $white } else { $blue }))
        }
    }
    try {
        $bmp.Save($iconPath, [System.Drawing.Imaging.ImageFormat]::Png)
    } catch {
        if (-not (Test-Path $iconPath)) { throw }
    } finally {
        $bmp.Dispose()
    }
    return $iconPath
}

function Get-UserDrawXslt([string]$iconUri) {
@"
<?xml version="1.0"?>
<xsl:stylesheet version="1.0"
                xmlns:xsl="http://www.w3.org/1999/XSL/Transform"
                xmlns:frmwrk="Corel Framework Data"
                exclude-result-prefixes="frmwrk">
  <xsl:output method="xml" encoding="UTF-8" indent="yes"/>
  <frmwrk:uiconfig>
    <frmwrk:applicationInfo name="CorelDRAW" framework="CorelDRAW" userConfiguration="true" />
  </frmwrk:uiconfig>

  <xsl:template match="node()|@*">
    <xsl:copy>
      <xsl:apply-templates select="node()|@*"/>
    </xsl:copy>
  </xsl:template>

  <xsl:template match="//items">
    <xsl:copy>
      <xsl:apply-templates select="node()|@*"/>
      <xsl:if test="not(./itemData[@guid='$uiItemGuid'])">
        <itemData guid="$uiItemGuid"
                  dynamicCommand="$pluginCmd"
                  dynamicCategory="$pluginCat"
                  userCaption="Shape Outline"
                  icon="$iconUri"/>
      </xsl:if>
    </xsl:copy>
  </xsl:template>

  <xsl:template match="//commandBarData[@guid='$standardBarGuid']/toolbar">
    <xsl:copy>
      <xsl:apply-templates select="@*"/>
      <xsl:variable name="hasSelf" select="boolean(./item[@guidRef='$uiItemGuid'])"/>
      <xsl:for-each select="node()">
        <xsl:copy>
          <xsl:apply-templates select="node()|@*"/>
        </xsl:copy>
        <xsl:if test="not(`$hasSelf) and name()='item' and @guidRef='$newBtnGuid'">
          <item guidRef="$uiItemGuid"/>
        </xsl:if>
      </xsl:for-each>
      <xsl:if test="not(`$hasSelf) and not(./item[@guidRef='$newBtnGuid'])">
        <item guidRef="$uiItemGuid"/>
      </xsl:if>
    </xsl:copy>
  </xsl:template>

  <xsl:template match="//commandBarData[@guid='$toolsMenuGuid']/menu">
    <xsl:copy>
      <xsl:apply-templates select="@*"/>
      <xsl:variable name="hasSelf" select="boolean(./item[@guidRef='$uiItemGuid'])"/>
      <xsl:for-each select="node()">
        <xsl:if test="not(`$hasSelf) and name()='item' and @guidRef='$optionsBtnGuid'">
          <item guidRef="$uiItemGuid"/>
        </xsl:if>
        <xsl:copy>
          <xsl:apply-templates select="node()|@*"/>
        </xsl:copy>
      </xsl:for-each>
      <xsl:if test="not(`$hasSelf) and not(./item[@guidRef='$optionsBtnGuid'])">
        <item guidRef="$uiItemGuid"/>
      </xsl:if>
    </xsl:copy>
  </xsl:template>

  <xsl:template match="//shortcutKeyTables/table[@tableID='bc175625-191c-4b95-9053-756e5eee26fe']">
    <xsl:copy>
      <xsl:apply-templates select="node()|@*"/>
      <xsl:if test="not(./keySequence[@itemRef='$uiItemGuid'])">
        <keySequence itemRef="$uiItemGuid">
          <key ctrl="true" alt="true">c</key>
        </keySequence>
      </xsl:if>
    </xsl:copy>
  </xsl:template>
</xsl:stylesheet>
"@
}

function Get-BaseShortcutTableXml {
    $candidates = @(
        "C:\Program Files\Corel",
        "C:\Program Files (x86)\Corel"
    )
    foreach ($base in $candidates) {
        if (-not (Test-Path $base)) { continue }
        $drawUi = Get-ChildItem $base -Directory -Filter "CorelDRAW*" -ErrorAction SilentlyContinue |
            ForEach-Object { Join-Path $_.FullName "Draw\UIConfig\DrawUI.xml" } |
            Where-Object { Test-Path $_ } |
            Select-Object -First 1
        if ($drawUi) {
            $raw = [System.IO.File]::ReadAllText($drawUi, [System.Text.Encoding]::UTF8)
            $m = [regex]::Match($raw, '(?s)<table[^>]*tableID="bc175625-191c-4b95-9053-756e5eee26fe"[^>]*>.*?</table>')
            if ($m.Success) { return $m.Value }
        }
    }
    return $null
}

function Patch-UserWorkspaces([string]$iconUri, [switch]$Remove) {
    $corelUserRoot = Join-Path $env:APPDATA "Corel"
    if (-not (Test-Path $corelUserRoot)) { return }

    Get-ChildItem $corelUserRoot -Directory -Filter "CorelDRAW*" -ErrorAction SilentlyContinue | ForEach-Object {
        $wsPath = Join-Path $_.FullName "Draw\Workspace\_default.cdws"
        if (-not (Test-Path $wsPath)) { return }

        if (-not $Remove) {
            $bak = "$wsPath.pre-outline.bak"
            if (-not (Test-Path $bak)) {
                Copy-Item $wsPath $bak -Force
            }
        }

        $zip = [System.IO.Compression.ZipFile]::Open($wsPath, [System.IO.Compression.ZipArchiveMode]::Update)
        try {
            $entry = $zip.GetEntry("content/workspace.xml")
            if (-not $entry) { return }
            $sr = New-Object System.IO.StreamReader($entry.Open(), [System.Text.Encoding]::UTF8)
            $xml = $sr.ReadToEnd()
            $sr.Close()

            # Remove any stale/broken Shape Outline bars, orphan dynamicCommand items, and 1-item shortcut table
            $xml = [regex]::Replace($xml, '<commandBarData[^>]*nonLocalizableName="Shape Outline"[^>]*/>', '')
            $xml = [regex]::Replace($xml, '(?s)<commandBarData[^>]*nonLocalizableName="Shape Outline"[^>]*>.*?</commandBarData>', '')
            $xml = [regex]::Replace($xml, '<itemData[^>]*dynamicCommand="CorelOutlinePlugin\.ShapeOutlineTool"[^>]*/>', '')
            $xml = [regex]::Replace($xml, "<item[^>]*$uiItemGuid[^>]*/>", '')
            $xml = [regex]::Replace($xml, "(?s)<keySequence[^>]*itemRef=`"$uiItemGuid`"[^>]*>.*?</keySequence>", '')
            # If a previous install created a bare shortcutKeyTables with an empty table, strip it so
            # CorelDRAW does not override DrawUI.xml's built-in shortcuts (Ctrl+C, Ctrl+V, etc.).
            $xml = [regex]::Replace($xml, '<shortcutKeyTables>\s*<table[^>]*tableID="bc175625-191c-4b95-9053-756e5eee26fe"[^>]*>\s*</table>\s*</shortcutKeyTables>', '')

            if (-not $Remove) {
                $itemData = "<itemData guid=`"$uiItemGuid`" dynamicCommand=`"$pluginCmd`" dynamicCategory=`"$pluginCat`" userCaption=`"Shape Outline`" icon=`"$iconUri`"/>"
                $xml = $xml.Replace("</items>", "$itemData</items>")

                $stdRegex = [regex]'(?s)(<commandBarData[^>]*guid="c2b44f69-6dec-444e-a37e-5dbf7ff43dae"[^>]*>.*?<item guidRef="fa65d0c1-879b-4ef5-9465-af09e00e91ab"/>)'
                if ($stdRegex.IsMatch($xml)) {
                    $xml = $stdRegex.Replace($xml, ('$1<item guidRef="' + $uiItemGuid + '"/>'), 1)
                }

                $toolsRegex = [regex]'(?s)(<commandBarData[^>]*guid="6f114d89-1b8c-4877-a4af-a3624ddd95f6"[^>]*>.*?<menu[^>]*>)'
                if ($toolsRegex.IsMatch($xml)) {
                    $xml = $toolsRegex.Replace($xml, ('$1<item guidRef="' + $uiItemGuid + '"/>'), 1)
                }

                # Also populate a clean "Shape Outline" toolbar so Window -> Toolbars -> Shape Outline is never empty
                $barXml = "<commandBarData guid=`"$shapeBarGuid`" type=`"toolbar`" nonLocalizableName=`"Shape Outline`" userCaption=`"Shape Outline`" userCreated=`"true`"><toolbar type=`"toolbar`" dock=`"fill`" itemFace=`"notSet`"><item guidRef=`"$uiItemGuid`"/></toolbar></commandBarData>"
                $xml = $xml.Replace("</commandBars>", "$barXml</commandBars>")

                # Seed the full default shortcut table from DrawUI.xml if _default.cdws doesn't have one yet,
                # then append Ctrl+Alt+C so all built-in shortcuts (Ctrl+C, Ctrl+V, F2, F3, etc.) stay intact.
                $keySeq = "<keySequence itemRef=`"$uiItemGuid`"><key ctrl=`"true`" alt=`"true`">c</key></keySequence>"
                $tableId = "bc175625-191c-4b95-9053-756e5eee26fe"
                if ($xml -match "<table[^>]*tableID=`"$tableId`"[^>]*>") {
                    $xml = $xml.Replace("</table>", "$keySeq</table>")
                } else {
                    $baseTable = Get-BaseShortcutTableXml
                    if ($baseTable) {
                        $patchedTable = $baseTable.Replace("</table>", "$keySeq</table>")
                        if ($xml -match "</shortcutKeyTables>") {
                            $xml = $xml.Replace("</shortcutKeyTables>", "$patchedTable</shortcutKeyTables>")
                        } elseif ($xml -match "</uiConfig>") {
                            $xml = $xml.Replace("</uiConfig>", "<shortcutKeyTables>$patchedTable</shortcutKeyTables></uiConfig>")
                        }
                    }
                }
            }

            $entry.Delete()
            $newEntry = $zip.CreateEntry("content/workspace.xml")
            $sw = New-Object System.IO.StreamWriter($newEntry.Open(), (New-Object System.Text.UTF8Encoding($false)))
            $sw.Write($xml)
            $sw.Close()
            Write-Host "$(if ($Remove) { 'Cleaned' } else { 'Updated' }) workspace UI: $wsPath"
        } finally {
            $zip.Dispose()
        }
    }
}

if (-not $Uninstall -and -not $WorkspaceOnly) {
    if (-not (Test-Path $x64Src) -or -not (Test-Path $x86Src)) {
        throw "Plugin binaries not found. Run build.bat first."
    }
}

$runningCorel = Get-Process "CorelDRW" -ErrorAction SilentlyContinue
if ($runningCorel) {
    if ($ForceCloseCorel) {
        $runningCorel | Stop-Process -Force
        Start-Sleep -Seconds 1
    } else {
        Write-Warning "CorelDRW.exe is currently running ($($runningCorel.Count) process(es)) and may lock ShapeOutlinePlugin.cpg or _default.cdws."
        Write-Warning "Close CorelDRAW (or re-run with -ForceCloseCorel) if Copy-Item or workspace update reports a file lock."
    }
}

$iconPath = Ensure-IconFile
$iconUri = ([Uri]$iconPath).AbsoluteUri

if ($WorkspaceOnly) {
    Patch-UserWorkspaces -iconUri $iconUri -Remove:$Uninstall
    exit 0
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
        $hasUiCfg = Test-Path (Join-Path $suiteDir "Draw\UIConfig\DrawUI.xml")
        if (Test-Path $prog64) {
            $targets += [PSCustomObject]@{ Arch = "x64"; Dir = $draw64; Src = $x64Src; AddonDir = (Join-Path $prog64 "Addons\ShapeOutline"); HasUiCfg = $hasUiCfg }
        }
        if (Test-Path $prog32) {
            $targets += [PSCustomObject]@{ Arch = "x86"; Dir = $draw32; Src = $x86Src; AddonDir = (Join-Path $prog32 "Addons\ShapeOutline"); HasUiCfg = $hasUiCfg }
        }
    }
}

if ($targets.Count -eq 0) {
    Write-Warning "No CorelDRAW installation directories found."
    exit 0
}

if (-not $isAdmin) {
    Write-Host "Administrator privileges are required to install into C:\Program Files\Corel\..."
    foreach ($t in $targets) {
        Write-Host "  Target [$($t.Arch)]: $($t.Src) -> $($t.Dir)\ShapeOutlinePlugin.cpg"
    }
    Write-Host "Re-run this script in an elevated PowerShell prompt as Administrator."
    exit 2
}

foreach ($t in $targets) {
    $dest = Join-Path $t.Dir "ShapeOutlinePlugin.cpg"
    if ($Uninstall) {
        if (Test-Path $dest) {
            Remove-Item $dest -Force
            Write-Host "Removed [$($t.Arch)]: $dest"
        }
        if (Test-Path $t.AddonDir) {
            Remove-Item $t.AddonDir -Recurse -Force
            Write-Host "Removed Addon [$($t.Arch)]: $($t.AddonDir)"
        }
    } else {
        New-Item -ItemType Directory -Force -Path $t.Dir | Out-Null
        Copy-Item $t.Src $dest -Force
        Write-Host "Installed [$($t.Arch)]: $dest"

        if ($t.HasUiCfg) {
            New-Item -ItemType Directory -Force -Path $t.AddonDir | Out-Null
            Set-Content -Path (Join-Path $t.AddonDir "CorelDrw.addon") -Value $null -Encoding Byte
            Set-Content -Path (Join-Path $t.AddonDir "UserDraw.xslt") -Value (Get-UserDrawXslt $iconUri) -Encoding UTF8
            Write-Host "Installed UI Addon [$($t.Arch)]: $($t.AddonDir)"
        }
    }
}

Patch-UserWorkspaces -iconUri $iconUri -Remove:$Uninstall
