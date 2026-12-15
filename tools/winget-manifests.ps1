<#
.SYNOPSIS
Writes the winget manifests (version, installer, default locale) for one mdv
release, laid out the way microsoft/winget-pkgs keeps them:
<OutDir>/manifests/s/soltys/mdv/<version>/soltys.mdv*.yaml

.DESCRIPTION
The installer URL is the GitHub release asset the CI release job uploads
(v<version>/mdv-<version>-setup.exe). Give its SHA-256 with -Sha256, or the
setup file itself with -Installer. Run by the CI winget job; see
docs/winget.md. PowerShell 7 (pwsh).

.EXAMPLE
tools/winget-manifests.ps1 -Installer build/vs2026/mdv-0.7.3-setup.exe

.EXAMPLE
tools/winget-manifests.ps1 -Version 0.7.3 -Sha256 68fdce17...af871 -ReleaseDate 2026-12-15
#>
[CmdletBinding(DefaultParameterSetName = 'Hash')]
param(
    # x.y.z; default: project(mdv VERSION ...) in CMakeLists.txt.
    [ValidatePattern('^[0-9]+(\.[0-9]+){1,3}$')]
    [string] $Version,

    [Parameter(Mandatory, ParameterSetName = 'Hash')]
    [ValidatePattern('^[0-9A-Fa-f]{64}$')]
    [string] $Sha256,

    [Parameter(Mandatory, ParameterSetName = 'File')]
    [string] $Installer,

    # YYYY-MM-DD; default: today (UTC).
    [ValidatePattern('^[0-9]{4}-[0-9]{2}-[0-9]{2}$')]
    [string] $ReleaseDate = [DateTime]::UtcNow.ToString('yyyy-MM-dd'),

    [string] $OutDir = 'build/winget'
)
$ErrorActionPreference = 'Stop'

if (-not $Version) {
    $cmake = Join-Path $PSScriptRoot '..' 'CMakeLists.txt'
    $m = Select-String -Path $cmake -Pattern 'project\(mdv VERSION ([0-9]+\.[0-9]+\.[0-9]+)'
    if (-not $m) { throw "project(mdv VERSION x.y.z) not found in $cmake" }
    $Version = $m.Matches[0].Groups[1].Value
}
if ($Installer) {
    $Sha256 = (Get-FileHash -Algorithm SHA256 -LiteralPath $Installer).Hash
}
$Sha256 = $Sha256.ToUpperInvariant()

$id = 'soltys.mdv'
$schema = '1.12.0'
$repo = 'https://github.com/soltys/mdv'
$author = "Pawe$([char]0x142) So$([char]0x142)tysiak" # ASCII source, any PowerShell code page
$dir = Join-Path $OutDir 'manifests' 's' 'soltys' 'mdv' $Version
New-Item -ItemType Directory -Force -Path $dir | Out-Null

# UTF-8 without BOM, LF line ends: what winget-pkgs expects.
function Write-Manifest([string] $name, [string] $type, [string] $body) {
    $text = "# yaml-language-server: `$schema=https://aka.ms/winget-manifest.$type.$schema.schema.json`n" +
            "# Created by tools/winget-manifests.ps1 in $repo`n`n" +
            ($body.Trim() -replace "`r`n", "`n") + "`n"
    $path = Join-Path $dir $name
    [IO.File]::WriteAllText([IO.Path]::GetFullPath($path), $text, [Text.UTF8Encoding]::new($false))
}

Write-Manifest "$id.yaml" 'version' @"
PackageIdentifier: $id
PackageVersion: $Version
DefaultLocale: en-US
ManifestType: version
ManifestVersion: $schema
"@

# The installer is NSIS, per user (no admin): /S installs quietly, /D=<dir>
# picks the folder, both winget defaults for nullsoft. It writes its own
# Apps & features key HKCU\...\Uninstall\mdv with DisplayVersion = version,
# adds its folder to the user PATH and registers "Open with" for .md files.
Write-Manifest "$id.installer.yaml" 'installer' @"
PackageIdentifier: $id
PackageVersion: $Version
InstallerLocale: en-US
InstallerType: nullsoft
Scope: user
InstallModes:
- interactive
- silent
- silentWithProgress
UpgradeBehavior: install
Commands:
- mdv
FileExtensions:
- markdown
- md
ProductCode: mdv
ReleaseDate: $ReleaseDate
AppsAndFeaturesEntries:
- DisplayName: mdv
  Publisher: soltys
  ProductCode: mdv
InstallationMetadata:
  DefaultInstallLocation: '%LOCALAPPDATA%\soltys\mdv'
Installers:
- Architecture: x64
  InstallerUrl: $repo/releases/download/v$Version/mdv-$Version-setup.exe
  InstallerSha256: $Sha256
ManifestType: installer
ManifestVersion: $schema
"@

Write-Manifest "$id.locale.en-US.yaml" 'defaultLocale' @"
PackageIdentifier: $id
PackageVersion: $Version
PackageLocale: en-US
Publisher: soltys
PublisherUrl: https://github.com/soltys
PublisherSupportUrl: $repo/issues
Author: $author
PackageName: mdv
PackageUrl: $repo
License: MIT
LicenseUrl: $repo/blob/main/LICENSE
ShortDescription: Fast Markdown viewer and editor for Windows.
Description: |-
  mdv opens Markdown files quickly and renders them richly: GitHub-flavored
  tables, task lists, alerts, syntax-highlighted code, images, TeX math,
  Mermaid diagrams and emoji. Neovim (when installed) runs side by side as the
  editor, split horizontally or vertically, with a live preview; without it
  mdv falls back to a simple built-in editor. Tabs, outline, search, zoom,
  light and dark themes, and export to PNG. One self-contained executable.
Moniker: mdv
Tags:
- markdown
- markdown-editor
- markdown-viewer
- mermaid
- neovim
- preview
- viewer
ReleaseNotesUrl: $repo/releases/tag/v$Version
ManifestType: defaultLocale
ManifestVersion: $schema
"@

$dir
