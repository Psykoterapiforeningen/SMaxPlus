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
    Release tag to install (e.g., "0.2.1"), or "main" for the latest main branch build. Defaults to "latest" (or $env:SMAXPLUS_VERSION).

.PARAMETER Prerelease
    Include prereleases when resolving the latest release (or set $env:SMAXPLUS_PRERELEASE = "1").

.PARAMETER Main
    Install the latest successful build artifact from the main branch.

.PARAMETER Commit
    Install the build artifact for a specific commit SHA (or set $env:SMAXPLUS_COMMIT).

.PARAMETER Token
    GitHub token for downloading build artifacts (also honors SMAXPLUS_GITHUB_TOKEN, GITHUB_TOKEN, GH_TOKEN, or 'gh auth token').

.PARAMETER Repo
    GitHub repository in "owner/repo" format. Defaults to "Psykoterapiforeningen/SMaxPlus".

.PARAMETER NoPath
    Do not add the installation directory to the user PATH.

.PARAMETER NoShortcut
    Do not create a Start Menu shortcut.

.PARAMETER DesktopShortcut
    Also create a Desktop shortcut.

.PARAMETER SkipChecksum
    Skip SHA-256 checksum verification (not recommended).

.PARAMETER Uninstall
    Uninstall SMaxPlus from InstallDir, remove shortcuts, and clean up the user PATH.

.EXAMPLE
    irm https://raw.githubusercontent.com/Psykoterapiforeningen/SMaxPlus/main/scripts/install.ps1 | iex

.EXAMPLE
    .\scripts\install.ps1 -Prerelease -DesktopShortcut

.EXAMPLE
    .\scripts\install.ps1 -Version 0.2.1 -DesktopShortcut

.EXAMPLE
    .\scripts\install.ps1 -Main

.EXAMPLE
    .\scripts\install.ps1 -Commit 0f027da
#>
[CmdletBinding()]
param(
    [string]$InstallDir = $(if (-not [string]::IsNullOrWhiteSpace($env:SMAXPLUS_INSTALL_DIR)) { $env:SMAXPLUS_INSTALL_DIR } else { Join-Path $env:LOCALAPPDATA "SMaxPlus" }),
    [string]$Version = $(if (-not [string]::IsNullOrWhiteSpace($env:SMAXPLUS_VERSION)) { $env:SMAXPLUS_VERSION } else { "latest" }),
    [string]$Commit = $(if (-not [string]::IsNullOrWhiteSpace($env:SMAXPLUS_COMMIT)) { $env:SMAXPLUS_COMMIT } else { "" }),
    [string]$Token = $(if (-not [string]::IsNullOrWhiteSpace($env:SMAXPLUS_GITHUB_TOKEN)) { $env:SMAXPLUS_GITHUB_TOKEN } elseif (-not [string]::IsNullOrWhiteSpace($env:GITHUB_TOKEN)) { $env:GITHUB_TOKEN } elseif (-not [string]::IsNullOrWhiteSpace($env:GH_TOKEN)) { $env:GH_TOKEN } else { "" }),
    [string]$Repo = $(if (-not [string]::IsNullOrWhiteSpace($env:SMAXPLUS_REPO)) { $env:SMAXPLUS_REPO } else { "Psykoterapiforeningen/SMaxPlus" }),
    [switch]$Prerelease,
    [switch]$Main,
    [switch]$NoPath,
    [switch]$NoShortcut,
    [switch]$DesktopShortcut,
    [switch]$SkipChecksum,
    [switch]$Uninstall
)

Set-StrictMode -Version Latest
$ErrorActionPreference = "Stop"

function Assert-ValidRepo {
    param([string]$Repository)
    if ($Repository -notmatch '^[A-Za-z0-9._-]+/[A-Za-z0-9._-]+$' -or $Repository.Contains('..')) {
        throw "Invalid repository '$Repository' (expected owner/repo)."
    }
}

function Assert-ValidVersion {
    param([string]$Tag)
    if ($Tag -notmatch '^[A-Za-z0-9][A-Za-z0-9._+-]*$' -or $Tag.Contains('..')) {
        throw "Invalid version tag '$Tag'."
    }
}

function Assert-SafeInstallDir {
    param([string]$Dir)
    if ([string]::IsNullOrWhiteSpace($Dir)) {
        throw "Install directory cannot be empty."
    }
    $fullPath = [System.IO.Path]::GetFullPath($Dir)
    $pathRoot = [System.IO.Path]::GetPathRoot($fullPath)
    $normalized = $fullPath.TrimEnd('\', '/')
    $normalizedRoot = $pathRoot.TrimEnd('\', '/')
    if ([string]::IsNullOrWhiteSpace($normalized) -or ($normalized -ieq $normalizedRoot)) {
        throw "Refusing to modify drive or filesystem root: '$fullPath'."
    }

    $protectedDirs = @(
        $env:USERPROFILE,
        $env:LOCALAPPDATA,
        $env:APPDATA,
        $env:TEMP,
        $env:TMP,
        [System.IO.Path]::GetTempPath(),
        $env:ProgramFiles,
        ${env:ProgramFiles(x86)},
        $env:ProgramData,
        $env:SystemRoot,
        $env:WINDIR,
        [Environment]::GetFolderPath("Desktop"),
        [Environment]::GetFolderPath("MyDocuments"),
        [Environment]::GetFolderPath("Programs"),
        [Environment]::GetFolderPath("StartMenu"),
        [Environment]::GetFolderPath("UserProfile"),
        [Environment]::GetFolderPath("ApplicationData"),
        [Environment]::GetFolderPath("LocalApplicationData")
    ) | Where-Object { -not [string]::IsNullOrWhiteSpace($_) } | ForEach-Object {
        [System.IO.Path]::GetFullPath($_).TrimEnd('\', '/')
    } | Select-Object -Unique

    foreach ($protected in $protectedDirs) {
        if ($normalized -ieq $protected) {
            throw "Refusing to modify protected directory: '$fullPath'."
        }
    }

    if (Test-Path -LiteralPath $fullPath) {
        $items = @(Get-ChildItem -LiteralPath $fullPath -Force -ErrorAction Stop)
        if ($items.Count -gt 0) {
            $hasExe = Test-Path -LiteralPath (Join-Path $fullPath "smaxplus.exe")
            $hasMarker = Test-Path -LiteralPath (Join-Path $fullPath ".smaxplus-install")
            if (-not ($hasExe -or $hasMarker)) {
                throw "Refusing to remove '$fullPath': directory is not empty and does not appear to be an SMaxPlus installation (missing smaxplus.exe)."
            }
        }
    }
}

Assert-ValidRepo -Repository $Repo
if (($Version -ne "latest") -and ($Version -ne "main")) {
    Assert-ValidVersion -Tag $Version
}

$InstallMain = $Main.IsPresent
if ($Version -eq "main") {
    $InstallMain = $true
}

$VersionExplicit = $PSBoundParameters.ContainsKey("Version") -or (-not [string]::IsNullOrWhiteSpace($env:SMAXPLUS_VERSION))
if ($InstallMain -and (-not [string]::IsNullOrWhiteSpace($Commit))) {
    throw "-Main and -Commit cannot be used together."
}
if ((-not [string]::IsNullOrWhiteSpace($Commit)) -and $VersionExplicit -and ($Version -ne "latest")) {
    throw "-Commit and -Version cannot be used together."
}
if ($InstallMain -and $VersionExplicit -and ($Version -ne "latest") -and ($Version -ne "main")) {
    throw "-Main and -Version cannot be used together."
}
if ((-not [string]::IsNullOrWhiteSpace($Commit)) -and ($Commit -notmatch '^[0-9a-fA-F]{4,64}$')) {
    throw "Invalid commit SHA: '$Commit' (expected 4-64 hexadecimal characters)."
}

$IncludePrerelease = $false
if ($PSBoundParameters.ContainsKey("Prerelease")) {
    $IncludePrerelease = $Prerelease.IsPresent
} elseif (-not [string]::IsNullOrWhiteSpace($env:SMAXPLUS_PRERELEASE)) {
    if ($env:SMAXPLUS_PRERELEASE -match '^(?i:1|true|yes)$') {
        $IncludePrerelease = $true
    } elseif ($env:SMAXPLUS_PRERELEASE -notmatch '^(?i:0|false|no)$') {
        throw "Invalid value for SMAXPLUS_PRERELEASE: '$($env:SMAXPLUS_PRERELEASE)' (expected 0/1 or true/false)."
    }
}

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
    $parts = @($currentPath -split ';' | Where-Object {
        -not [string]::IsNullOrWhiteSpace($_) -and ($_.TrimEnd('\') -ine $normalizedTarget)
    })
    [Environment]::SetEnvironmentVariable("Path", ($parts -join ';'), "User")
}

function Add-ToUserPath {
    param([string]$Dir)
    $currentPath = [Environment]::GetEnvironmentVariable("Path", "User")
    $normalizedTarget = $Dir.TrimEnd('\')
    $parts = @()
    if (-not [string]::IsNullOrWhiteSpace($currentPath)) {
        $parts = @($currentPath -split ';' | Where-Object { -not [string]::IsNullOrWhiteSpace($_) })
    }
    $alreadyPresent = @($parts | Where-Object { $_.TrimEnd('\') -ieq $normalizedTarget })
    if ($alreadyPresent.Count -eq 0) {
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
    Assert-SafeInstallDir -Dir $InstallDir
    Write-Host "Uninstalling SMaxPlus from $InstallDir..."
    Get-Process -Name "smaxplus" -ErrorAction SilentlyContinue | Stop-Process -Force -ErrorAction SilentlyContinue
    if (Test-Path $StartMenuShortcut) { Remove-Item -Force $StartMenuShortcut }
    if (Test-Path $DesktopShortcutPath) { Remove-Item -Force $DesktopShortcutPath }
    Remove-FromUserPath -Dir $InstallDir
    if (Test-Path -LiteralPath $InstallDir) { Remove-Item -LiteralPath $InstallDir -Recurse -Force }
    Write-Host "SMaxPlus uninstalled."
    exit 0
}

if (-not [Environment]::Is64BitOperatingSystem) {
    throw "Prebuilt Windows releases are only available for 64-bit Windows (x86_64)."
}

$script:ResolvedGitHubToken = $null
function Get-GitHubToken {
    if ($null -ne $script:ResolvedGitHubToken) {
        return $script:ResolvedGitHubToken
    }
    if (-not [string]::IsNullOrWhiteSpace($Token)) {
        $script:ResolvedGitHubToken = $Token.Trim()
        return $script:ResolvedGitHubToken
    }
    if (Get-Command gh -ErrorAction SilentlyContinue) {
        try {
            $ghToken = (& gh auth token 2>$null)
            if ($LASTEXITCODE -eq 0 -and -not [string]::IsNullOrWhiteSpace([string]$ghToken)) {
                $script:ResolvedGitHubToken = ([string]$ghToken).Trim()
                return $script:ResolvedGitHubToken
            }
        } catch {
        }
    }
    $script:ResolvedGitHubToken = ""
    return ""
}

function Get-GitHubApiHeaders {
    $headers = @{
        "User-Agent" = "smaxplus-installer"
        "Accept"     = "application/vnd.github+json"
    }
    $tok = Get-GitHubToken
    if (-not [string]::IsNullOrWhiteSpace($tok)) {
        $headers["Authorization"] = "Bearer $tok"
    }
    return $headers
}

function Find-WindowsArtifactInRuns {
    param(
        [string]$Repository,
        [object[]]$Runs
    )
    $apiHeaders = Get-GitHubApiHeaders
    foreach ($run in $Runs) {
        if (-not $run -or -not $run.PSObject.Properties["id"] -or -not $run.PSObject.Properties["head_sha"]) {
            continue
        }
        if ($run.status -ne "completed" -or $run.conclusion -ne "success") {
            continue
        }
        try {
            $artResp = Invoke-RestMethod -Uri "https://api.github.com/repos/$Repository/actions/runs/$($run.id)/artifacts?per_page=30" -Headers $apiHeaders
        } catch {
            continue
        }
        if (-not $artResp -or -not $artResp.PSObject.Properties["artifacts"]) {
            continue
        }
        $artifact = @($artResp.artifacts) | Where-Object {
            $_ -and
            (-not ($_.PSObject.Properties["expired"] -and $_.expired)) -and
            $_.PSObject.Properties["name"] -and
            ($_.name -eq "smaxplus-windows-x86_64" -or $_.name -match '^smaxplus-.*-windows-x86_64$')
        } | Select-Object -First 1
        if ($artifact) {
            return [pscustomobject]@{
                ArtifactId   = [string]$artifact.id
                ArtifactName = [string]$artifact.name
                HeadSha      = [string]$run.head_sha
            }
        }
    }
    return $null
}

function Download-GitHubArtifact {
    param(
        [string]$Repository,
        [string]$ArtifactId,
        [string]$OutFile
    )
    $tok = Get-GitHubToken
    if ([string]::IsNullOrWhiteSpace($tok)) {
        throw "Downloading build artifacts from GitHub requires authentication. Sign in with GitHub CLI ('gh auth login'), set GITHUB_TOKEN, or pass -Token <token>."
    }

    $apiUrl = "https://api.github.com/repos/$Repository/actions/artifacts/$ArtifactId/zip"
    $req = [System.Net.HttpWebRequest]::Create($apiUrl)
    $req.Method = "GET"
    $req.AllowAutoRedirect = $false
    $req.UserAgent = "smaxplus-installer"
    $req.Accept = "application/vnd.github+json"
    $req.Headers.Add("Authorization", "Bearer $tok")

    $redirectUrl = $null
    try {
        $resp = $req.GetResponse()
        try {
            $redirectUrl = $resp.Headers["Location"]
        } finally {
            $resp.Close()
        }
    } catch [System.Net.WebException] {
        if ($_.Exception.Response) {
            $httpResp = $_.Exception.Response
            try {
                $statusCode = [int]$httpResp.StatusCode
                if ($statusCode -ge 300 -and $statusCode -lt 400) {
                    $redirectUrl = $httpResp.Headers["Location"]
                } else {
                    throw
                }
            } finally {
                $httpResp.Close()
            }
        } else {
            throw
        }
    }

    if ([string]::IsNullOrWhiteSpace($redirectUrl)) {
        throw "Could not resolve download URL for artifact $ArtifactId."
    }

    $downloadHeaders = @{ "User-Agent" = "smaxplus-installer" }
    Invoke-WebRequest -Uri $redirectUrl -OutFile $OutFile -Headers $downloadHeaders -UseBasicParsing
}

function Resolve-LatestStableTag {
    param([string]$Repository)
    $apiHeaders = Get-GitHubApiHeaders
    try {
        $release = Invoke-RestMethod -Uri "https://api.github.com/repos/$Repository/releases/latest" -Headers $apiHeaders
        if ($release -and $release.PSObject.Properties["tag_name"] -and -not [string]::IsNullOrWhiteSpace([string]$release.tag_name)) {
            return [string]$release.tag_name
        }
    } catch {
        # Fallback to releases/latest redirect if GitHub API rate limit is hit or no stable release exists
    }

    try {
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
        if ($finalUri -match '/releases/tag/([^/?#]+)') {
            return [System.Uri]::UnescapeDataString($Matches[1])
        }
    } catch {
        # No stable release or network error
    }

    return $null
}

function Resolve-LatestPrereleaseTag {
    param([string]$Repository)
    $apiHeaders = Get-GitHubApiHeaders
    try {
        $releases = @(Invoke-RestMethod -Uri "https://api.github.com/repos/$Repository/releases?per_page=20" -Headers $apiHeaders)
        $release = $releases | Where-Object {
            $_ -and
            (-not ($_.PSObject.Properties["draft"] -and $_.draft)) -and
            $_.PSObject.Properties["tag_name"] -and
            (-not [string]::IsNullOrWhiteSpace([string]$_.tag_name))
        } | Select-Object -First 1
        if ($release) {
            return [string]$release.tag_name
        }
    } catch {
        # Fallback to Atom feed if GitHub API rate limit is hit
    }

    try {
        $headers = @{ "User-Agent" = "smaxplus-installer" }
        $atom = Invoke-WebRequest -Uri "https://github.com/$Repository/releases.atom" -Headers $headers -UseBasicParsing
        if ($atom.Content -match 'href="[^"]*/releases/tag/([^"]+)"') {
            return [System.Uri]::UnescapeDataString($Matches[1])
        }
    } catch {
        # Could not fetch Atom feed
    }

    return $null
}

function Resolve-LatestTag {
    param(
        [string]$Repository,
        [switch]$AllowPrerelease
    )
    if ($AllowPrerelease) {
        $tag = Resolve-LatestPrereleaseTag -Repository $Repository
        if ([string]::IsNullOrWhiteSpace($tag)) {
            throw "Could not resolve latest release tag (including prereleases) for $Repository."
        }
        return $tag
    }

    $tag = Resolve-LatestStableTag -Repository $Repository
    if (-not [string]::IsNullOrWhiteSpace($tag)) {
        return $tag
    }

    $tag = Resolve-LatestPrereleaseTag -Repository $Repository
    if (-not [string]::IsNullOrWhiteSpace($tag)) {
        Write-Warning "No stable release found for $Repository; falling back to prerelease $tag. Pass -Prerelease to install prereleases without this warning."
        return $tag
    }

    throw "Could not resolve latest release tag for $Repository."
}

$TempDir = Join-Path ([System.IO.Path]::GetTempPath()) ("smaxplus-install-" + [Guid]::NewGuid().ToString("N"))
New-Item -ItemType Directory -Path $TempDir -Force | Out-Null

try {
    $ExtractDir = Join-Path $TempDir "extract"
    $headers = @{ "User-Agent" = "smaxplus-installer" }
    $ZipPath = $null
    $ShaPath = $null
    $ArchiveName = $null

    if ($InstallMain -or (-not [string]::IsNullOrWhiteSpace($Commit))) {
        $apiHeaders = Get-GitHubApiHeaders
        $artifactInfo = $null

        if ($InstallMain) {
            Write-Host "Resolving latest successful main branch build from github.com/$Repo..."
            try {
                $runsResp = Invoke-RestMethod -Uri "https://api.github.com/repos/$Repo/actions/workflows/main-build.yml/runs?branch=main&status=success&per_page=10" -Headers $apiHeaders
                if ($runsResp -and $runsResp.PSObject.Properties["workflow_runs"]) {
                    $artifactInfo = Find-WindowsArtifactInRuns -Repository $Repo -Runs @($runsResp.workflow_runs)
                }
            } catch {
            }
            if (-not $artifactInfo) {
                throw "Could not find a successful Windows build artifact on branch 'main' for $Repo."
            }
        } else {
            Write-Host "Resolving build for commit $Commit from github.com/$Repo..."
            $fullSha = $Commit
            try {
                $commitResp = Invoke-RestMethod -Uri "https://api.github.com/repos/$Repo/commits/$Commit" -Headers $apiHeaders
                if ($commitResp -and $commitResp.PSObject.Properties["sha"] -and -not [string]::IsNullOrWhiteSpace([string]$commitResp.sha)) {
                    $fullSha = [string]$commitResp.sha
                }
            } catch {
            }

            try {
                $runsResp = Invoke-RestMethod -Uri "https://api.github.com/repos/$Repo/actions/workflows/main-build.yml/runs?head_sha=$fullSha&status=success&per_page=10" -Headers $apiHeaders
                if ($runsResp -and $runsResp.PSObject.Properties["workflow_runs"]) {
                    $artifactInfo = Find-WindowsArtifactInRuns -Repository $Repo -Runs @($runsResp.workflow_runs)
                }
            } catch {
            }

            if (-not $artifactInfo) {
                try {
                    $runsResp = Invoke-RestMethod -Uri "https://api.github.com/repos/$Repo/actions/runs?head_sha=$fullSha&status=success&per_page=20" -Headers $apiHeaders
                    if ($runsResp -and $runsResp.PSObject.Properties["workflow_runs"]) {
                        $artifactInfo = Find-WindowsArtifactInRuns -Repository $Repo -Runs @($runsResp.workflow_runs)
                    }
                } catch {
                }
            }

            if (-not $artifactInfo) {
                throw "Could not find a non-expired Windows build artifact for commit $Commit in $Repo."
            }
        }

        $shortSha = $artifactInfo.HeadSha.Substring(0, [Math]::Min(7, $artifactInfo.HeadSha.Length))
        if ($InstallMain) {
            $Version = "main-$shortSha"
        } else {
            $Version = "commit-$shortSha"
        }

        $artifactZip = Join-Path $TempDir "artifact.zip"
        $artifactDir = Join-Path $TempDir "artifact"
        Write-Host "Downloading SMaxPlus $Version build artifact ($($artifactInfo.ArtifactName))..."
        Download-GitHubArtifact -Repository $Repo -ArtifactId $artifactInfo.ArtifactId -OutFile $artifactZip
        Expand-Archive -Path $artifactZip -DestinationPath $artifactDir -Force

        $zipItem = Get-ChildItem -Path $artifactDir -Filter "smaxplus-*-windows-x86_64.zip" -Recurse | Select-Object -First 1
        if (-not $zipItem) {
            throw "Unexpected artifact contents: could not find smaxplus-*-windows-x86_64.zip."
        }
        $ZipPath = $zipItem.FullName
        $ArchiveName = $zipItem.Name
        if (Test-Path "$ZipPath.sha256") {
            $ShaPath = "$ZipPath.sha256"
        }
    } else {
        if ($Version -eq "latest") {
            if ($IncludePrerelease) {
                Write-Host "Resolving latest SMaxPlus release (including prereleases) from github.com/$Repo..."
            } else {
                Write-Host "Resolving latest SMaxPlus release from github.com/$Repo..."
            }
            $Version = Resolve-LatestTag -Repository $Repo -AllowPrerelease:$IncludePrerelease
        }

        Assert-ValidVersion -Tag $Version

        $ArchiveName = "smaxplus-$Version-windows-x86_64.zip"
        $BaseUrl = "https://github.com/$Repo/releases/download/$Version"
        $ArchiveUrl = "$BaseUrl/$ArchiveName"
        $ShaUrl = "$BaseUrl/$ArchiveName.sha256"

        $ZipPath = Join-Path $TempDir $ArchiveName
        $candidateShaPath = Join-Path $TempDir "$ArchiveName.sha256"

        Write-Host "Downloading SMaxPlus $Version ($ArchiveName)..."
        Invoke-WebRequest -Uri $ArchiveUrl -OutFile $ZipPath -Headers $headers -UseBasicParsing

        try {
            Invoke-WebRequest -Uri $ShaUrl -OutFile $candidateShaPath -Headers $headers -UseBasicParsing
            $ShaPath = $candidateShaPath
        } catch {
            $ShaPath = $null
        }
    }

    if ($SkipChecksum) {
        Write-Warning "Skipping SHA-256 checksum verification (-SkipChecksum specified)."
    } elseif (-not $ShaPath) {
        throw "Checksum file not found for $ArchiveName. Refusing to install without SHA-256 verification (pass -SkipChecksum to override)."
    } else {
        Write-Host "Verifying SHA-256 checksum..."
        $expectedHash = ((Get-Content -Path $ShaPath -Raw).Trim() -split '\s+')[0].ToLowerInvariant()
        if ($expectedHash -notmatch '^[0-9a-f]{64}$') {
            throw "Invalid SHA-256 checksum format in $(Split-Path -Leaf $ShaPath)."
        }
        $actualHash = (Get-FileHash -Path $ZipPath -Algorithm SHA256).Hash.ToLowerInvariant()
        if ($actualHash -ne $expectedHash) {
            throw "SHA-256 checksum mismatch! Expected $expectedHash, got $actualHash."
        }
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
    Assert-SafeInstallDir -Dir $InstallDir
    if (Test-Path -LiteralPath $InstallDir) {
        Remove-Item -LiteralPath $InstallDir -Recurse -Force
    }
    New-Item -ItemType Directory -Path $InstallDir -Force | Out-Null
    Copy-Item -Path (Join-Path $StageDir "*") -Destination $InstallDir -Recurse -Force
    Set-Content -LiteralPath (Join-Path $InstallDir ".smaxplus-install") -Value $Version -Encoding ASCII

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
        Write-Host "Open SMaxPlus Settings to install missing tools or set their paths."
    }
} finally {
    if (Test-Path $TempDir) {
        Remove-Item -Recurse -Force $TempDir -ErrorAction SilentlyContinue
    }
}
