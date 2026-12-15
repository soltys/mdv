#!/bin/sh
# Puts one version's winget manifests on a branch of the winget-pkgs fork,
# ready for a pull request into microsoft/winget-pkgs that is opened by hand.
#
#   GH_TOKEN=<token> tools/winget-branch.sh VERSION MANIFEST_DIR
#
# The branch soltys.mdv-VERSION is made from Microsoft's current master with
# one commit on top that adds manifests/s/soltys/mdv/VERSION/ (an existing
# branch of that name is replaced). Only the GitHub API is used: no clone of
# the (huge) winget-pkgs repository. GH_TOKEN needs write access to the fork
# (fine-grained: Contents and Workflows, read and write; see docs/winget.md).
# WINGET_FORK overrides the fork (default soltys/winget-pkgs). Writes Markdown
# to stdout (CI puts it in an issue): the branch, the PR title, the link
# that opens the PR, and the filled-in PR description to paste.
set -eu

if [ $# -ne 2 ]; then
    echo "usage: $0 VERSION MANIFEST_DIR" >&2
    exit 2
fi
version=$1
src=$2
id=soltys.mdv
upstream=microsoft/winget-pkgs
fork=${WINGET_FORK:-soltys/winget-pkgs}
path=manifests/s/soltys/mdv/$version
branch=$id-$version

for f in "$id.yaml" "$id.installer.yaml" "$id.locale.en-US.yaml"; do
    [ -f "$src/$f" ] || { echo "missing $src/$f" >&2; exit 2; }
done

# New package or a new version of one already in winget-pkgs?
if gh api "repos/$upstream/contents/manifests/s/soltys/mdv" --silent 2>/dev/null; then
    title="New version: $id version $version"
else
    title="New package: $id version $version"
fi

base=$(gh api "repos/$upstream/commits/master" --jq .sha)
base_tree=$(gh api "repos/$upstream/git/commits/$base" --jq .tree.sha)

# A fork shares Git objects with its upstream, so Microsoft's commit and
# tree can be used in the fork directly.
entries=
for f in "$id.yaml" "$id.installer.yaml" "$id.locale.en-US.yaml"; do
    blob=$(base64 -w0 < "$src/$f" | jq -Rn '{content: input, encoding: "base64"}' |
           gh api "repos/$fork/git/blobs" --input - --jq .sha)
    entries="$entries$(jq -n --arg p "$path/$f" --arg s "$blob" \
        '{path: $p, mode: "100644", type: "blob", sha: $s}'),"
done
tree=$(printf '{"base_tree": "%s", "tree": [%s]}' "$base_tree" "${entries%,}" |
       gh api "repos/$fork/git/trees" --input - --jq .sha)
commit=$(jq -n --arg m "$title" --arg t "$tree" --arg p "$base" \
             '{message: $m, tree: $t, parents: [$p]}' |
         gh api "repos/$fork/git/commits" --input - --jq .sha)

if gh api "repos/$fork/git/ref/heads/$branch" --silent 2>/dev/null; then
    jq -n --arg s "$commit" '{sha: $s, force: true}' |
        gh api -X PATCH "repos/$fork/git/refs/heads/$branch" --input - --silent
else
    jq -n --arg r "refs/heads/$branch" --arg s "$commit" '{ref: $r, sha: $s}' |
        gh api "repos/$fork/git/refs" --input - --silent
fi

owner=${fork%%/*}
cat <<EOF
Branch [\`$branch\`](https://github.com/$fork/tree/$branch) in $fork: one commit on top of Microsoft's current master, adding \`$path/\`.

1. **[Open the pull request](https://github.com/$upstream/compare/master...$owner:${fork#*/}:$branch?expand=1)** into $upstream.
2. Title: \`$title\`
3. Description: paste the block below, then tick the boxes you have done.

\`\`\`\`markdown
<!-- PR Title Format: "New package: Publisher.Name version X.Y.Z" or "Update: Publisher.Name to X.Y.Z" -->

## 📖 Description

$title.

mdv is a fast Markdown viewer and editor for Windows, written in C. It renders GitHub-flavored Markdown (tables, alerts, highlighted code, TeX math, Mermaid diagrams, emoji), and it can run Neovim alongside the preview as the editor.

- Installer: NSIS (\`nullsoft\`), per-user scope, no elevation, x64
- Source: https://github.com/soltys/mdv (MIT)
- Installer URL: https://github.com/soltys/mdv/releases/download/v$version/mdv-$version-setup.exe
- Silent install uses the standard NSIS \`/S\` (and \`/D=\` for \`--location\`). The installer writes its own Apps & features entry \`HKCU\\...\\Uninstall\\mdv\` (ProductCode \`mdv\`, DisplayVersion \`$version\`, Publisher \`soltys\`) and adds the install folder to the user PATH (command \`mdv\`).

I am the author of mdv.

## ✅ Checklist
<!-- Place an "x" between the brackets to check an item. e.g: [x] -->

- [ ] Signed the [Contributor License Agreement](https://cla.opensource.microsoft.com)
- [ ] Linked to an issue (if applicable)
  <!-- Example: Resolves #328283 -->
  - Resolves #[Issue Number]

## 📦 Manifest Checklist

- [ ] Checked that there aren't other open [pull requests](https://github.com/microsoft/winget-pkgs/pulls) for the same manifest update/change
- [x] This PR only modifies one (1) manifest
- [ ] Validated manifest locally with \`winget validate --manifest <path>\` ([validation guide](https://github.com/microsoft/winget-pkgs/blob/master/doc/ValidationFailureGuide.md))
- [ ] Tested manifest locally with \`winget install --manifest <path>\`
- [x] Manifest conforms to the [1.28 schema](https://github.com/microsoft/winget-pkgs/tree/master/doc/manifest/schema/1.28.0)

> **Note:** \`<path>\` is the directory containing the manifest you're submitting.
\`\`\`\`
EOF
