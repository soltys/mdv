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

The CI release job ("release" ticked) also runs the `winget` job, which builds
the manifests from the uploaded installer and keeps them as the artifact
`winget-soltys.mdv-<version>`.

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

## Later versions (automatic)

Once `soltys.mdv` is in winget-pkgs, add a repository secret `WINGET_TOKEN`: a
classic personal access token with the `public_repo` scope (fine-grained
tokens can't open the pull request). Every CI release run then lets
[Komac](https://github.com/russellbanks/Komac) open the update pull request
(`komac update soltys.mdv --version <v> --urls <installer> --submit`), which
copies the descriptions from the previous version. Without the secret the step
is skipped.
