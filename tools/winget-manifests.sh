#!/bin/sh
# Writes the winget manifests (version, installer, default locale) for one
# mdv release, laid out the way microsoft/winget-pkgs keeps them:
#
#   <out>/manifests/s/soltys/mdv/<version>/soltys.mdv*.yaml
#
#   tools/winget-manifests.sh VERSION SETUP_SHA256 [RELEASE_DATE] [OUT]
#
# RELEASE_DATE is YYYY-MM-DD (default: today, UTC), OUT defaults to
# build/winget. The installer URL is the GitHub release asset the CI release
# job uploads (v<version>/mdv-<version>-setup.exe). Run by the CI release job;
# also works by hand (Git Bash on Windows). See docs/winget.md.
set -eu

if [ $# -lt 2 ]; then
    echo "usage: $0 VERSION SETUP_SHA256 [RELEASE_DATE] [OUT]" >&2
    exit 2
fi
version=$1
sha=$(printf '%s' "$2" | tr 'a-f' 'A-F')
date=${3:-$(date -u +%Y-%m-%d)}
out=${4:-build/winget}

case $version in
    *[!0-9.]* | '' ) echo "bad version: $version" >&2; exit 2 ;;
esac
if ! printf '%s' "$sha" | grep -Eq '^[0-9A-F]{64}$'; then
    echo "bad SHA-256: $2" >&2
    exit 2
fi

id=soltys.mdv
schema=1.12.0
repo=https://github.com/soltys/mdv
dir=$out/manifests/s/soltys/mdv/$version
mkdir -p "$dir"

header() { # $1 = manifest type (version, installer, defaultLocale)
    printf '# yaml-language-server: $schema=https://aka.ms/winget-manifest.%s.%s.schema.json\n' "$1" "$schema"
    printf '# Created by tools/winget-manifests.sh in %s\n\n' "$repo"
}

{
    header version
    cat <<EOF
PackageIdentifier: $id
PackageVersion: $version
DefaultLocale: en-US
ManifestType: version
ManifestVersion: $schema
EOF
} > "$dir/$id.yaml"

# The installer is NSIS, per user (no admin): /S installs quietly, /D=<dir>
# picks the folder, both winget defaults for nullsoft. It writes its own
# Apps & features key HKCU\...\Uninstall\mdv with DisplayVersion = version,
# adds its folder to the user PATH and registers "Open with" for .md files.
{
    header installer
    cat <<EOF
PackageIdentifier: $id
PackageVersion: $version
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
ReleaseDate: $date
AppsAndFeaturesEntries:
- DisplayName: mdv
  Publisher: soltys
  ProductCode: mdv
InstallationMetadata:
  DefaultInstallLocation: '%LOCALAPPDATA%\soltys\mdv'
Installers:
- Architecture: x64
  InstallerUrl: $repo/releases/download/v$version/mdv-$version-setup.exe
  InstallerSha256: $sha
ManifestType: installer
ManifestVersion: $schema
EOF
} > "$dir/$id.installer.yaml"

{
    header defaultLocale
    cat <<EOF
PackageIdentifier: $id
PackageVersion: $version
PackageLocale: en-US
Publisher: soltys
PublisherUrl: https://github.com/soltys
PublisherSupportUrl: $repo/issues
Author: Paweł Sołtysiak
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
ReleaseNotesUrl: $repo/releases/tag/v$version
ManifestType: defaultLocale
ManifestVersion: $schema
EOF
} > "$dir/$id.locale.en-US.yaml"

echo "$dir"
