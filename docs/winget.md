# mdv on winget

Package identifier: `soltys.mdv` (`winget install soltys.mdv`, moniker `mdv`).
winget installs the release's `mdv-<version>-setup.exe` quietly (`/S`) for the
current user, so no administrator rights are needed. The installer keeps its
usual defaults: PATH entry, Start menu shortcut, "Open with" for `.md` files,
and the GitHub Copilot skill when Copilot is found. `winget upgrade` runs the
new installer over the old one, `winget uninstall` runs `Uninstall.exe /S`.
winget matches the installed copy by its Apps & features key
`HKCU\...\Uninstall\mdv` (ProductCode `mdv`, DisplayVersion = version).

## Manifests

`tools/winget-manifests.ps1` (PowerShell 7) writes the three manifests
(schema 1.28.0) into `build/winget/manifests/s/soltys/mdv/<version>/`, the same
layout as [microsoft/winget-pkgs](https://github.com/microsoft/winget-pkgs).
Descriptions, tags and the license live in that script.

```
pwsh tools/winget-manifests.ps1 -Installer build\vs2026\mdv-0.7.4-setup.exe
pwsh tools/winget-manifests.ps1 -Version 0.7.4 -Sha256 <hash> -ReleaseDate 2026-12-15
```

The version defaults to the one in CMakeLists.txt, the date to today (UTC),
the folder to `build/winget` (`-OutDir`).

The CI `winget` job runs when *winget* is ticked (separately from
*github_release*): it downloads the installer of GitHub release `v<version>`
(made in the same run, or earlier), builds the manifests from it and keeps
them as the artifact `winget-soltys.mdv-<version>`. With *winget* alone the
version must already be released.

## First submission (by hand, once)

On Windows, with the manifests folder of a published release:

```
winget validate --manifest <folder>
winget settings --enable LocalManifestFiles        :: once, as administrator
winget install --manifest <folder>                 :: test the real install
winget list mdv                                    :: shows soltys.mdv, version matches
winget uninstall soltys.mdv
```

Then submit it, either with
[wingetcreate](https://github.com/microsoft/winget-create)
(`winget install Microsoft.WingetCreate`, then
`wingetcreate submit --token <classic PAT> <folder>`), or by forking
microsoft/winget-pkgs, copying the folder to `manifests/s/soltys/mdv/<version>/`
and opening a pull request. The winget bots validate it, install it in a VM
and scan it; a moderator merges it, which usually takes a few days.

## After each release (automatic up to the pull request)

The CI `winget` job, after a release run:

1. builds the manifests (artifact `winget-soltys.mdv-<version>`);
2. with the secret `WINGET_PKGS_TOKEN`, runs `tools/winget-branch.sh`: a
   branch `soltys.mdv-<version>` in the fork
   [soltys/winget-pkgs](https://github.com/soltys/winget-pkgs), made from
   Microsoft's current master plus one commit with the manifests (GitHub API
   only, no clone);
3. opens an issue in soltys/mdv assigned to soltys (so GitHub emails it) with
   the release, the artifact, the branch, a link that opens the pull request
   into microsoft/winget-pkgs, its title and a filled-in description.

The pull request itself is opened by hand from that link.

`WINGET_PKGS_TOKEN` (Settings > Secrets and variables > Actions): a
fine-grained personal access token with access to the repository
soltys/winget-pkgs only, permissions **Contents: Read and write** and
**Workflows: Read and write** (the branch starts at Microsoft's master, whose
workflow files can differ from the fork's). Without the secret steps 1 and 3
still run.

## Submitting with Komac (the *komac* tick)

Tick *komac* together with *winget* and, instead of step 2,
[Komac](https://github.com/russellbanks/Komac) opens the pull request into
microsoft/winget-pkgs itself: `komac update soltys.mdv --version <v> --urls
<installer of the GitHub release> --submit`. Komac builds the new manifests
from the version already in winget-pkgs (descriptions, tags and so on carry
over) and the new installer, pushes a branch to the fork soltys/winget-pkgs
and opens the PR; the issue then links that PR. The artifact from step 1 is
still made.

Needs:

- soltys.mdv already in microsoft/winget-pkgs (`komac update` only adds
  versions; the first one goes in by hand, above). The job checks this first.
- the secret `KOMAC_TOKEN`: a **classic** personal access token with the
  `public_repo` scope (Komac can't open the PR with a fine-grained token).

If Komac fails, the job falls back to step 2 (fork branch) and the issue says
so. Komac is built with `cargo install` on the runner, which adds a few
minutes.
