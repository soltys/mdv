# mdv on winget

Package identifier: `soltys.mdv` (`winget install soltys.mdv`, moniker `mdv`).
winget installs the release's `mdv-<version>-setup.exe` quietly (`/S`) for the
current user, so no administrator rights are needed. The installer keeps its
usual defaults: PATH entry, Start menu shortcut, "Open with" for `.md` files,
and the GitHub Copilot skill when Copilot is found. `winget upgrade` runs the
new installer over the old one, `winget uninstall` runs `Uninstall.exe /S`.
winget matches the installed copy by its Apps & features key
`HKCU\...\Uninstall\mdv` (ProductCode `mdv`, DisplayVersion = version).

Everything goes through [Komac](https://github.com/russellbanks/Komac), which
reads the NSIS installer itself, writes the manifests and opens the pull
request in [microsoft/winget-pkgs](https://github.com/microsoft/winget-pkgs)
from the fork [soltys/winget-pkgs](https://github.com/soltys/winget-pkgs).

## Token

Komac needs a **classic** personal access token with the `public_repo` scope
(it can't open the pull request with a fine-grained token). For CI, store it
as the repository secret `KOMAC_TOKEN` (Settings > Secrets and variables >
Actions). Locally: `komac token add`.

## First submission (once, on Windows)

Done for 0.7.4 by hand:
[microsoft/winget-pkgs#507032](https://github.com/microsoft/winget-pkgs/pull/507032)
(validation passed, waiting for a moderator). Once it is merged, CI handles
every later version. The steps below are only needed if that ever has to be
redone.

`komac update` only adds versions to a package that is already in
winget-pkgs, so the first version is submitted from a terminal with
`komac new` (`winget install komac`). It asks for what the flags don't give
(installer details such as commands and file extensions: `mdv`, and `md`,
`markdown`):

```
komac new soltys.mdv --version <v> ^
  --urls https://github.com/soltys/mdv/releases/download/v<v>/mdv-<v>-setup.exe ^
  --package-locale en-US --publisher soltys --publisher-url https://github.com/soltys ^
  --publisher-support-url https://github.com/soltys/mdv/issues ^
  --package-name mdv --package-url https://github.com/soltys/mdv --moniker mdv ^
  --author "Paweł Sołtysiak" --license MIT ^
  --license-url https://github.com/soltys/mdv/blob/main/LICENSE ^
  --short-description "Fast Markdown viewer and editor for Windows." ^
  --release-notes-url https://github.com/soltys/mdv/releases/tag/v<v> ^
  --output build\winget
```

Komac shows the manifests and asks whether to submit. To test the install
before that, answer no, then:

```
winget validate --manifest build\winget\manifests\s\soltys\mdv\<v>
winget settings --enable LocalManifestFiles        :: once, as administrator
winget install --manifest build\winget\manifests\s\soltys\mdv\<v>
winget uninstall soltys.mdv
```

and run the same `komac new` again with `--submit`. The winget bots validate
the pull request, install it in a VM and scan it; a moderator merges it,
which usually takes a few days.

## Every later version (CI)

Run the CI workflow on `main` with *winget* ticked (together with
*github_release* for a new version, or alone for a version released
earlier). The `winget` job:

1. checks that `KOMAC_TOKEN` is set, that soltys.mdv is in winget-pkgs and
   that release `v<version>` has `mdv-<version>-setup.exe`;
2. builds Komac (pinned `KOMAC_VERSION` in ci.yml, cached between runs);
3. runs `komac sync` so that your fork of winget-pkgs is level with
   microsoft/winget-pkgs (Komac branches from upstream's latest commit, and
   that failed with "does not have the correct permissions to execute
   `CreateRef`" while the fork was behind);
4. runs `komac update soltys.mdv --version <v> --urls "<release installer>|x64"
   --submit --skip-pr-check` (the `|x64` tells Komac the architecture, which it would
   otherwise guess as x86 from the 32-bit NSIS stub; Komac's own check for an
   earlier pull request also counts closed ones, so it is skipped: close an
   open pull request of the same version before running the job again): the new manifests are the previous version's (descriptions,
   tags, license carry over) with the new installer, URL and hash;
5. puts the pull request link in the run summary and keeps the manifests as
   the artifact `winget-soltys.mdv-<version>`.
