<#
.SYNOPSIS
    Downloads and installs the latest SMaxPlus release from GitHub on Windows.

.DESCRIPTION
    Fetches the latest (or specified) Windows x86_64 release archive from GitHub,
    verifies its SHA-256 checksum, installs it to %LOCALAPPDATA%\SMaxPlus by default,
    adds it to the user PATH, and creates a Start Menu shortcut.

.PARAMETER InstallDir
    Target installation directory. Defaults to "$env:LOCALAPPDATA\SMaxPlus".

.PARAMETER Version
    Release tag to install (e.g., "0.2.0"). Defaults to "latest".

.PARAMETER Repo
    GitHub repository in "owner/repo" format. Defaults to "Psykoterapiforeningen/SMaxPlus".

.PARAMETER NoPath
    Do not add the installation directory to the user PATH.

.PARAMETER NoShortcut
    Do not create a Start Menu shortcut.

.PARAMETER DesktopShortcut
    Also create a Desktop shortcut.

.PARAMETER Uninstall
    Uninstall SMaxPlus from InstallDir, remove shortcuts, and clean up the user PATH.

.EXAMPLE
    irm https://raw.githubusercontent.com/Psykoterapiforeningen/SMaxPlus/main/scripts/install.ps1 | iex

.EXAMPLE
    .\scripts\install.ps1 -Version 0.2.0 -DesktopShortcut
#>
[CmdletBinding()]
param(
    [string]$InstallDir = (Join-Path $env:LOCALAPPDATA "SMaxPlus"),
    [string]$Version = "latest",
    [string]$Repo = "Psykoterapiforeningen/SMaxPlus",
    [switch]$NoPath,
    [switch]$NoShortcut,
    [switch]$DesktopShortcut,
    [switch]$Uninstall
)

Set-StrictMode -Version Latest
$ErrorActionPreference = "Stop"

# Ensure TLS 1.2 on Windows PowerShell 5.1
try {
    [Net.ServicePointManager]::SecurityProtocol = [Net.ServicePointManager]::SecurityProtocol -bor [Net.SecurityProtocolType]::Tls12
} catch {
}

$StartMenuShortcut = Join-Path ([Environment]::GetFolderPath("Programs")) "SMaxPlus.lnk"
$DesktopShortcutPath = Join-Path ([Environment]::GetFolderPath("Desktop")) "SMaxPlus.lnk"

function Remove-FromUserPath {
    param([string]$Dir)
    $currentPath = [Environment]::GetEnvironmentVariable("Path", "User")
    if ([string]::IsNullOrWhiteSpace($currentPath)) { return }
    $normalizedTarget = $Dir.TrimEnd('\')
    $parts = $currentPath -split ';' | Where-Object {
        -not [string]::IsNullOrWhiteSpace($_) -and ($_.TrimEnd('\') -ine $normalizedTarget)
    }
    [Environment]::SetEnvironmentVariable("Path", ($parts -join ';'), "User")
}

function Add-ToUserPath {
    param([string]$Dir)
    $currentPath = [Environment]::GetEnvironmentVariable("Path", "User")
    $normalizedTarget = $Dir.TrimEnd('\')
    $parts = @()
    if (-not [string]::IsNullOrWhiteSpace($currentPath)) {
        $parts = $currentPath -split ';' | Where-Object { -not [string]::IsNullOrWhiteSpace($_) }
    }
    $alreadyPresent = $parts | Where-Object { $_.TrimEnd('\') -ieq $normalizedTarget }
    if (-not $alreadyPresent) {
        $newPath = ($parts + $Dir) -join ';'
        [Environment]::SetEnvironmentVariable("Path", $newPath, "User")
        if (($env:Path -split ';') -notcontains $Dir) {
            $env:Path = "$env:Path;$Dir"
        }
    }
}

function New-AppShortcut {
    param(
        [string]$ShortcutPath,
        [string]$TargetPath,
        [string]$WorkingDirectory
    )
    $wsh = New-Object -ComObject WScript.Shell
    $sc = $wsh.CreateShortcut($ShortcutPath)
    $sc.TargetPath = $TargetPath
    $sc.WorkingDirectory = $WorkingDirectory
    $sc.Description = "SMaxPlus Mathematical Notebook"
    $sc.Save()
}

if ($Uninstall) {
    Write-Host "Uninstalling SMaxPlus from $InstallDir..."
    Get-Process -Name "smaxplus" -ErrorAction SilentlyContinue | Stop-Process -Force -ErrorAction SilentlyContinue
    if (Test-Path $StartMenuShortcut) { Remove-Item -Force $StartMenuShortcut }
    if (Test-Path $DesktopShortcutPath) { Remove-Item -Force $DesktopShortcutPath }
    Remove-FromUserPath -Dir $InstallDir
    if (Test-Path $InstallDir) { Remove-Item -Recurse -Force $InstallDir }
    Write-Host "SMaxPlus uninstalled."
    exit 0
}

if (-not [Environment]::Is64BitOperatingSystem) {
    throw "Prebuilt Windows releases are only available for 64-bit Windows (x86_64)."
}

function Resolve-LatestTag {
    param([string]$Repository)
    $headers = @{ "User-Agent" = "smaxplus-installer" }
    try {
        $release = Invoke-RestMethod -Uri "https://api.github.com/repos/$Repository/releases/latest" -Headers $headers
        if ($release.tag_name) {
            return [string]$release.tag_name
        }
    } catch {
        # Fallback to releases/latest redirect if GitHub API rate limit is hit
    }

    $req = [System.Net.HttpWebRequest]::Create("https://github.com/$Repository/releases/latest")
    $req.Method = "HEAD"
    $req.AllowAutoRedirect = $true
    $req.UserAgent = "smaxplus-installer"
    $resp = $req.GetResponse()
    try {
        $finalUri = $resp.ResponseUri.AbsoluteUri.TrimEnd('/')
    } finally {
        $resp.Close()
    }
    $tag = $finalUri.Split('/')[-1]
    if ([string]::IsNullOrWhiteSpace($tag) -or $tag -eq "releases" -or $tag -eq "latest") {
        throw "Could not resolve latest release tag for $Repository."
    }
    return $tag
}

if ($Version -eq "latest") {
    Write-Host "Resolving latest SMaxPlus release from github.com/$Repo..."
    $Version = Resolve-LatestTag -Repository $Repo
}

$ArchiveName = "smaxplus-$Version-windows-x86_64.zip"
$BaseUrl = "https://github.com/$Repo/releases/download/$Version"
$ArchiveUrl = "$BaseUrl/$ArchiveName"
$ShaUrl = "$BaseUrl/$ArchiveName.sha256"

$TempDir = Join-Path ([System.IO.Path]::GetTempPath()) ("smaxplus-install-" + [Guid]::NewGuid().ToString("N"))
New-Item -ItemType Directory -Path $TempDir -Force | Out-Null

try {
    $ZipPath = Join-Path $TempDir $ArchiveName
    $ShaPath = Join-Path $TempDir "$ArchiveName.sha256"
    $ExtractDir = Join-Path $TempDir "extract"
    $headers = @{ "User-Agent" = "smaxplus-installer" }

    Write-Host "Downloading SMaxPlus $Version ($ArchiveName)..."
    Invoke-WebRequest -Uri $ArchiveUrl -OutFile $ZipPath -Headers $headers -UseBasicParsing

    try {
        Invoke-WebRequest -Uri $ShaUrl -OutFile $ShaPath -Headers $headers -UseBasicParsing
        Write-Host "Verifying SHA-256 checksum..."
        $expectedHash = ((Get-Content -Path $ShaPath -Raw).Trim() -split '\s+')[0].ToLowerInvariant()
        $actualHash = (Get-FileHash -Path $ZipPath -Algorithm SHA256).Hash.ToLowerInvariant()
        if ($actualHash -ne $expectedHash) {
            throw "SHA-256 checksum mismatch! Expected $expectedHash, got $actualHash."
        }
    } catch [System.Net.WebException] {
        Write-Warning "Checksum file not found for $ArchiveName; skipping verification."
    }

    Write-Host "Extracting $ArchiveName..."
    Expand-Archive -Path $ZipPath -DestinationPath $ExtractDir -Force

    $ExeItem = Get-ChildItem -Path $ExtractDir -Filter "smaxplus.exe" -Recurse | Select-Object -First 1
    if (-not $ExeItem) {
        throw "Unexpected archive layout: could not find smaxplus.exe."
    }
    $StageDir = $ExeItem.Directory.FullName

    # Stop running SMaxPlus before replacing files
    $running = Get-Process -Name "smaxplus" -ErrorAction SilentlyContinue
    if ($running) {
        Write-Host "Stopping running SMaxPlus instance..."
        $running | Stop-Process -Force
        Start-Sleep -Milliseconds 300
    }

    Write-Host "Installing SMaxPlus $Version to $InstallDir..."
    if (Test-Path $InstallDir) {
        Remove-Item -Recurse -Force $InstallDir
    }
    New-Item -ItemType Directory -Path $InstallDir -Force | Out-Null
    Copy-Item -Path (Join-Path $StageDir "*") -Destination $InstallDir -Recurse -Force

    $InstalledExe = Join-Path $InstallDir "smaxplus.exe"

    if (-not $NoPath) {
        Add-ToUserPath -Dir $InstallDir
    }

    if (-not $NoShortcut) {
        New-AppShortcut -ShortcutPath $StartMenuShortcut -TargetPath $InstalledExe -WorkingDirectory $InstallDir
    }
    if ($DesktopShortcut) {
        New-AppShortcut -ShortcutPath $DesktopShortcutPath -TargetPath $InstalledExe -WorkingDirectory $InstallDir
    }

    Write-Host ""
    Write-Host "SMaxPlus $Version installed to $InstalledExe."
    if (-not $NoPath) {
        Write-Host "Added $InstallDir to your user PATH (restart open terminals to use 'smaxplus' from CLI)."
    }

    $missing = @()
    if (-not (Get-Command maxima -ErrorAction SilentlyContinue)) { $missing += "maxima" }
    if (-not (Get-Command gnuplot -ErrorAction SilentlyContinue)) { $missing += "gnuplot" }
    if ($missing.Count -gt 0) {
        Write-Host "Note: Runtime tool(s) not found in PATH: $($missing -join ', ')"
        Write-Host "Install Maxima and Gnuplot (or configure their paths in SMaxPlus Settings) for full functionality."
    }
} finally {
    if (Test-Path $TempDir) {
        Remove-Item -Recurse -Force $TempDir -ErrorAction SilentlyContinue
    }
}
