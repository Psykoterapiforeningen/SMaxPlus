# SMaxPlus CI, Packaging & Release Automation

**Scope:** the GitHub Actions pipelines under [`.github/`](../../.github), the two
composite setup actions, the archive/checksum/release contract they produce, and the
part of the installer scripts that consumes those artifacts.

**Authoritative sources:** [`pr-test.yml`](../../.github/workflows/pr-test.yml),
[`main-build.yml`](../../.github/workflows/main-build.yml),
[`release.yml`](../../.github/workflows/release.yml),
[`setup-linux/action.yml`](../../.github/actions/setup-linux/action.yml),
[`setup-windows/action.yml`](../../.github/actions/setup-windows/action.yml),
[`install.sh`](../../scripts/install.sh), [`install.ps1`](../../scripts/install.ps1),
[`CMakeLists.txt`](../../CMakeLists.txt), and
[`tests/CMakeLists.txt`](../../tests/CMakeLists.txt). When this document and those
files disagree, the files win.

**Related documents:** [ARCHITECTURE.md](ARCHITECTURE.md) (subsystem overview and
§9 CI summary), [BUILDING.md](BUILDING.md) (dependencies, local build commands, and
the **full** installer option tables), [TESTING.md](TESTING.md) (suite
registration, tool-skip behavior, smoke-test semantics), and the
[Glossary](../GLOSSARY.md) (canonical terms such as *Notebook*, *Plot cell*,
*captured plot*).

---

## 1. Purpose & Responsibility

CI has three jobs-to-be-done, one per workflow, plus a shared setup layer:

| Area | Responsibility | Authoritative file |
| --- | --- | --- |
| Pull-request verification | Build the Release configuration on Linux and Windows, run the full CTest suite, and run the offscreen QML startup smoke test. No artifacts, no uploads. | [`pr-test.yml`](../../.github/workflows/pr-test.yml) |
| `main` build artifacts | Build, test, run the Linux ELF COPY-relocation check and smoke test, package Linux `.tar.gz` / Windows `.zip` (including a packaged-bundle Windows smoke test), and upload `smaxplus-linux-x86_64` / `smaxplus-windows-x86_64` for 90 days. These are the artifacts `install.sh --main` / `install.ps1 -Main` consume. | [`main-build.yml`](../../.github/workflows/main-build.yml) |
| Release packaging & publishing | Rebuild and test on a published release (or manual dispatch), package versioned archives + SHA-256 files (including a packaged-bundle Windows smoke test), attach them to the GitHub Release, and leave the same artifact names the installers recognize. | [`release.yml`](../../.github/workflows/release.yml) |
| Shared environment | APT/ccache/MSYS2/Defender setup so all three workflows share caches and tool versions. | [`setup-linux/action.yml`](../../.github/actions/setup-linux/action.yml), [`setup-windows/action.yml`](../../.github/actions/setup-windows/action.yml) |
| Artifact contract | Consume releases, prereleases, `main`, or commit builds; verify checksums. Documented here only where it touches CI artifacts; the complete option tables live in [BUILDING.md](BUILDING.md#advanced-installer-options). | [`install.sh`](../../scripts/install.sh), [`install.ps1`](../../scripts/install.ps1) |

**Not owned here:**

- What each CTest suite asserts — see [TESTING.md](TESTING.md) and the
  `tests/tst_*.cpp` files.
- Build prerequisites and the ordinary local build — see
  [BUILDING.md](BUILDING.md).
- Why the code is shaped the way it is — see [ARCHITECTURE.md](ARCHITECTURE.md).
- Installer options unrelated to CI artifacts (`--prefix`, `--system`,
  `--uninstall`, `-InstallDir`, `-NoPath`, …) — see
  [BUILDING.md](BUILDING.md#advanced-installer-options).

---

## 2. Public Surface: Workflows, Actions, Inputs

### 2.1 Triggers, permissions, concurrency

| Workflow | File | Triggers | Permissions | Concurrency |
| --- | --- | --- | --- | --- |
| Pull Request Tests | [`pr-test.yml`](../../.github/workflows/pr-test.yml) `on` | `pull_request` (no `types`, `paths`, or `branches` filters, so GitHub's default PR activity types apply) and `workflow_dispatch` | `contents: read` | `group: pr-test-${{ github.ref }}`, `cancel-in-progress: true` |
| Main Branch Build & Artifacts | [`main-build.yml`](../../.github/workflows/main-build.yml) `on` | `push` to `branches: [main]` restricted by the `paths` list below, plus `workflow_dispatch` | `contents: read` | none |
| Release Test & Build | [`release.yml`](../../.github/workflows/release.yml) `on` | `release` with `types: [published]`, plus `workflow_dispatch` | `contents: read` (workflow); `contents: write` (`publish-release` job only) | none |

`main-build.yml` `on.push.paths` (a push that changes none of these does **not**
start the workflow):

```text
CMakeLists.txt
cmake/**
src/**
third_party/**
tests/**
icons/**
dk.insanitysmp.smaxplus.desktop
dk.insanitysmp.smaxplus.metainfo.xml
dk.insanitysmp.smaxplus.xml
.github/workflows/main-build.yml
.github/actions/**
```

`release.yml` keeps workflow-level permissions at `contents: read` and grants
`contents: write` solely to the `publish-release` job that attaches release
assets; PR and `main` builds are read-only. All third-party GitHub Actions in
the workflows and composite actions are pinned to immutable commit SHAs.

### 2.2 `workflow_dispatch` inputs

Only `release.yml` declares an input:

| Input | Type | Required | Default | Used for |
| --- | --- | --- | --- | --- |
| `version` | string | no | `dev` | Application and archive version for manual runs. Published releases use the tag. |

Resolution logic (both platform jobs):

- `github.event_name == 'release'` → `github.event.release.tag_name`.
- otherwise → `inputs.version || 'dev'`.

Both jobs use the same `VERSION` environment variable for CMake and packaging.
Labels must start with an ASCII letter or digit and may also contain `.`, `_`, `+` and `-`.

### 2.3 Composite action inputs

Both actions expose exactly one input, a string that is compared against the
literal `'true'`:

| Input | Action | Required | Default | Effect |
| --- | --- | --- | --- | --- |
| `save-ccache` | [`setup-linux/action.yml`](../../.github/actions/setup-linux/action.yml) `inputs.save-ccache` | no | `'true'` | `'true'` → `actions/cache@v6` (restore **and** save). Any other value → `actions/cache/restore@v6` (restore only). `release.yml` passes `'false'`. |
| `save-ccache` | [`setup-windows/action.yml`](../../.github/actions/setup-windows/action.yml) `inputs.save-ccache` | no | `'true'` | Same switch for the Windows ccache. `release.yml` passes `'false'`. |

### 2.4 Pinned action versions

| Action | Version | Used by |
| --- | --- | --- |
| `actions/checkout` | `@v5` | All three workflows, always with `persist-credentials: false` |
| `actions/cache` | `@v6` | Both setup actions (save path) |
| `actions/cache/restore` | `@v6` | Both setup actions (restore-only path) |
| `actions/upload-artifact` | `@v7` | `main-build.yml` and `release.yml` only |
| `actions/download-artifact` | `@v8` | `release.yml` `publish-release` only |
| `msys2/setup-msys2` | `@v2` | `setup-windows/action.yml` |
| `softprops/action-gh-release` | `@v2` | `release.yml` `publish-release` only |

`pr-test.yml` has **no** artifact upload or download step.

### 2.5 Runners, containers, shells

| Job | Runner | Container | Default shell |
| --- | --- | --- | --- |
| `pr-test.yml` `test-linux` | `ubuntu-latest` | `ubuntu:26.04` | container default (`bash`) |
| `pr-test.yml` `test-windows` | `windows-latest` | none | `msys2 {0}` |
| `main-build.yml` `build-linux` | `ubuntu-latest` | `ubuntu:26.04` | container default (`bash`) |
| `main-build.yml` `build-windows` | `windows-latest` | none | `msys2 {0}` |
| `release.yml` `build-linux` | `ubuntu-latest` | `ubuntu:26.04` | container default (`bash`) |
| `release.yml` `build-windows` | `windows-latest` | none | `msys2 {0}` |
| `release.yml` `publish-release` | `ubuntu-latest` | none | default (`bash`) |

The MSYS2 environment is `UCRT64`; `msys2/setup-msys2@v2` is configured with
`msystem: UCRT64`, `update: true`, and `cache: true`.

### 2.6 Environment variables

Workflow-level:

| Variable | Value | Workflows |
| --- | --- | --- |
| `GIT_DEFAULT_HASH` | `sha256` | All three |
| `VERSION` | Release tag or manual label (§2.2) | `release.yml` |

Both `main-build.yml` jobs set `VERSION` to `main-<first seven characters of GITHUB_SHA>`
in `$GITHUB_ENV` before configuring CMake.

Linux job-level (all Linux build jobs):

| Variable | Value |
| --- | --- |
| `DEBIAN_FRONTEND` | `noninteractive` |
| `LC_ALL` | `C.UTF-8` |
| `QT_QPA_PLATFORM` | `offscreen` |
| `XDG_RUNTIME_DIR` | `/tmp/xdg-runtime` |

Windows job-level (all Windows build jobs): `QT_QPA_PLATFORM=offscreen` only.
Windows jobs do not set `XDG_RUNTIME_DIR` and run the offscreen QML startup smoke
test with `./build/smaxplus.exe` after CTest.

Set by both setup actions into `$GITHUB_ENV`:

| Variable | Value |
| --- | --- |
| `CCACHE_DIR` | Linux `/tmp/smax-ccache`; Windows `$RUNNER_TEMP/smax-ccache` (backslashes rewritten to `/`) |
| `CCACHE_MAXSIZE` | `500M` |
| `CCACHE_BASEDIR` | `$GITHUB_WORKSPACE` (Windows: backslashes rewritten to `/`) |
| `CCACHE_NOHASHDIR` | `true` |
| `CCACHE_SLOPPINESS` | `time_macros,locale` |

`GIT_DEFAULT_HASH` is Git's default object format for **newly initialized**
repositories. No CI step here runs `git init`; `actions/checkout` fetches into an
existing repository. Its practical build effect is therefore unproven.
`[NEEDS REVIEW: confirm whether GIT_DEFAULT_HASH is required by the SHA-256
repository configuration or is informational only.]`

### 2.7 Cache keys and restore/save strategy

#### Linux APT archive cache

| Field | Value |
| --- | --- |
| Path | `/var/cache/apt/archives` |
| Key | `apt-ubuntu-26.04-v2-${{ hashFiles('.github/actions/setup-linux/action.yml') }}` |
| Restore keys | `apt-ubuntu-26.04-v2-` |
| Action | `actions/cache@v6` (always) |

The key changes only when `setup-linux/action.yml` changes; all workflows share
one package cache. GitHub's cache action skips the post-job save on an exact-key
hit, so archives downloaded during such a run are not written back under that key.

#### Linux ccache

| Field | Value |
| --- | --- |
| Path | `/tmp/smax-ccache` |
| Key | `ccache-ubuntu2604-release-v2-${{ github.ref_name }}-${{ github.sha }}` |
| Restore keys (in order) | `ccache-ubuntu2604-release-v2-${{ github.ref_name }}-`, `ccache-ubuntu2604-release-v2-main-`, `ccache-ubuntu2604-release-v2-` |

`save-ccache: 'true'` → `actions/cache@v6` (restore prefix chain, save under the
exact SHA key). `save-ccache: 'false'` → `actions/cache/restore@v6` (restore only,
never writes). The restore chain means a PR warms from the same branch, then from
`main`, then from the newest cache with the shared prefix. The `-v2` suffix is a
manual cache-format generation; bumping it invalidates old objects.

#### Windows ccache

| Field | Value |
| --- | --- |
| Path | `${{ runner.temp }}/smax-ccache` |
| Key | `ccache-windows-ucrt64-release-v2-${{ github.ref_name }}-${{ github.sha }}` |
| Restore keys (in order) | `ccache-windows-ucrt64-release-v2-${{ github.ref_name }}-`, `ccache-windows-ucrt64-release-v2-main-`, `ccache-windows-ucrt64-release-v2-` |

Same save/restore switch. The MSYS2 package cache is handled separately by
`msys2/setup-msys2@v2`'s `cache: true`; the action file does not define its key.

### 2.8 Package installation

#### Linux (`ubuntu:26.04` container)

Before installing, `setup-linux/action.yml` optimizes the ephemeral container:

- Rewrites `http://archive.ubuntu.com/ubuntu` and
  `http://security.ubuntu.com/ubuntu` to
  `http://azure.archive.ubuntu.com/ubuntu` in `/etc/apt/sources.list` and
  `/etc/apt/sources.list.d/ubuntu.sources` (whichever exist).
- Removes `/etc/apt/apt.conf.d/docker-clean`.
- Writes `/etc/apt/apt.conf.d/99ci-fast` with
  `Binary::apt::APT::Keep-Downloaded-Packages "true"`, `Acquire::Languages "none"`,
  `Acquire::Retries "3"`.
- Writes `force-unsafe-io` to `/etc/dpkg/dpkg.cfg.d/99unsafe-io`.
- Runs `apt-get update -q` then
  `apt-get install -y -q -o Dpkg::Use-Pty=0 --no-install-recommends …`.

Installed set (37 packages, verbatim):

```text
breeze-icon-theme ccache cmake g++ gettext gnuplot-nox libgl1-mesa-dev
libkf6config-dev libkf6coreaddons-dev libkf6i18n-dev libkf6iconthemes-dev
libkf6syntaxhighlighting-dev libkirigami-dev maxima maxima-doc maxima-share
ninja-build pkg-config qml6-module-org-kde-breeze qml6-module-org-kde-config
qml6-module-org-kde-coreaddons qml6-module-org-kde-desktop
qml6-module-org-kde-iconthemes qml6-module-org-kde-ki18n
qml6-module-org-kde-kirigami qml6-module-org-kde-syntaxhighlighting
qml6-module-qtqml-workerscript qml6-module-qtquick
qml6-module-qtquick-controls qml6-module-qtquick-dialogs
qml6-module-qtquick-layouts qml6-module-qtquick-templates
qml6-module-qtquick-window qt6-base-dev qt6-declarative-dev qt6-svg-dev
qt6-svg-plugins
```

This installs `maxima` (so Linux live Maxima slots run) but **no** `pdflatex` or
`dvisvgm`, so live LaTeX slots skip. See
[TESTING.md §6.2](TESTING.md#62-tool--suite-matrix).

#### Windows (`UCRT64`)

`setup-windows/action.yml` first adds Defender exclusions, then installs 19
packages through `msys2/setup-msys2@v2`:

```text
mingw-w64-ucrt-x86_64-gcc
mingw-w64-ucrt-x86_64-ccache
mingw-w64-ucrt-x86_64-cmake
mingw-w64-ucrt-x86_64-ninja
mingw-w64-ucrt-x86_64-qt6-base
mingw-w64-ucrt-x86_64-qt6-declarative
mingw-w64-ucrt-x86_64-qt6-svg
mingw-w64-ucrt-x86_64-qt6-tools
mingw-w64-ucrt-x86_64-kcoreaddons
mingw-w64-ucrt-x86_64-ki18n
mingw-w64-ucrt-x86_64-kconfig
mingw-w64-ucrt-x86_64-kiconthemes
mingw-w64-ucrt-x86_64-kirigami
mingw-w64-ucrt-x86_64-syntax-highlighting
mingw-w64-ucrt-x86_64-qqc2-desktop-style
mingw-w64-ucrt-x86_64-sonnet
mingw-w64-ucrt-x86_64-kitemmodels
mingw-w64-ucrt-x86_64-breeze-icons
mingw-w64-ucrt-x86_64-gnuplot
```

No `maxima` and no LaTeX tooling: Windows live `maxima` slots skip. Defender
exclusions are `$RUNNER_TEMP`, `$GITHUB_WORKSPACE`, `C:\msys64` (paths) and
`pacman.exe`, `g++.exe`, `cc1plus.exe`, `ld.exe`, `ccache.exe`, `cmake.exe`,
`ninja.exe`, `windeployqt6.exe`, `7z.exe` (processes). Both calls pass
`-ErrorAction SilentlyContinue` and are wrapped in `try/catch`, so a locked-down
runner only logs a skip message.

### 2.9 Configure, build, and test commands

All three workflows use the same base Release configuration. Packaging jobs also pass
`-DSMAXPLUS_BUILD_VERSION="$VERSION"` on both platforms. On Linux they check that
`./build/smaxplus --version` prints `smaxplus $VERSION` before staging the archive.

```bash
ccache -z
cmake -B build -G Ninja \
  -DCMAKE_BUILD_TYPE=Release \
  [-DCMAKE_INSTALL_PREFIX=/usr] \
  -DCMAKE_CXX_COMPILER_LAUNCHER=ccache \
  -DBUILD_TESTING=ON
cmake --build build -j"$(nproc)"
ccache -s
```

| Platform / job | `-DCMAKE_INSTALL_PREFIX=/usr` | Notes |
| --- | --- | --- |
| Linux (`pr-test`, `main-build`, `release`) | yes | Required so `cmake --install` lays files under `<stage>/usr/…` for packaging. |
| Windows (`pr-test`, `main-build`, `release`) | **no** | Windows packaging copies `build/smaxplus.exe` directly; CMake install rules are not used. |

`ccache -z` resets statistics at the start and `ccache -s` prints them after the
build. The ELF-relocation-safety flags (`-mno-direct-extern-access` for GNU,
`-fno-direct-access-external-data` for Clang) are added automatically by
[`CMakeLists.txt`](../../CMakeLists.txt) (`if(CMAKE_SYSTEM_NAME STREQUAL "Linux")`),
not by the workflow YAML.

CTest invocation:

| Job | Command | Extra setup |
| --- | --- | --- |
| Linux (all three) | `ctest --test-dir build --output-on-failure` | `mkdir -p "$XDG_RUNTIME_DIR"` and `chmod 700 "$XDG_RUNTIME_DIR"` first |
| Windows (all three) | `ctest --test-dir build --output-on-failure` | none |

No `-R`, `-j`, `-L`, or `--repeat` is passed. CTest runs every suite registered by
[`tests/CMakeLists.txt`](../../tests/CMakeLists.txt), which is currently **12**
(`tst_latexparser`, `tst_maximasymbolformatter`, `tst_latexengine`,
`tst_gnuplotengine`, `tst_notebookio`, `tst_maximasession`, `tst_maximareference`,
`tst_undo`, `tst_mcpprotocol`, `tst_mcptools`, `tst_mcpbridge`,
`tst_plottoolbar`). The suite count is derived from the CMake file, not from a
number in the workflow.

### 2.10 ELF COPY relocation check

Runs only in `main-build.yml` `build-linux` and `release.yml` `build-linux`, after
CTest, before the smoke test:

```bash
if readelf -r ./build/smaxplus | grep -q 'R_.*_COPY'; then
  echo "Error: Release binary contains COPY relocations (incompatible with Qt6 built with GNU_PROPERTY_1_NEEDED_INDIRECT_EXTERN_ACCESS):"
  readelf -r ./build/smaxplus | grep 'R_.*_COPY'
  exit 1
fi
```

Rationale: the release binary must run on distributions whose Qt6 libraries
require `GNU_PROPERTY_1_NEEDED_INDIRECT_EXTERN_ACCESS`. `CMakeLists.txt` adds
`-mno-direct-extern-access` (GCC) or `-fno-direct-access-external-data` (Clang)
when the compiler supports it, and this check fails the build if any `R_*_COPY`
relocation still appears. `pr-test.yml` does **not** run this check.

### 2.11 Offscreen QML startup smoke test

Runs in all three **Linux** jobs and all three **Windows** jobs (Windows uses
`./build/smaxplus.exe`):

```bash
mkdir -p "$XDG_RUNTIME_DIR"
chmod 700 "$XDG_RUNTIME_DIR"
set +e
timeout 3 ./build/smaxplus > /tmp/smax_smoke.log 2>&1
status=$?
set -e
cat /tmp/smax_smoke.log
if [ "$status" -ne 124 ]; then
  echo "Expected clean offscreen run terminated by timeout (124), got exit code $status"
  exit 1
fi
```

| Exit status | Meaning in this step |
| --- | --- |
| `124` | `timeout` killed a still-running app after 3 s — accepted as clean startup. |
| anything else | The app exited or crashed early — the step fails. |

This is separate from CTest and is not a registered suite. See
[TESTING.md §7.3](TESTING.md#73-offscreen-qml-startup-smoke-test) for the local
form of the same check.

In `main-build.yml` and `release.yml`, the Windows packaging jobs also run a
**packaged-bundle smoke test** after staging and before upload. It first asserts
that every expected directory under `$STAGE_DIR/qml/org/kde/` exists
(`kirigami`, `desktop`, `qqc2desktopstyle`, `syntaxhighlighting`, `i18n`,
`coreaddons`, `iconthemes`, `config`, `sonnet`, `kitemmodels`). It then
temporarily moves MSYS2's `/ucrt64/share/qt6/qml/org/kde` aside (restored by an
`EXIT` trap), runs `$STAGE_DIR/smaxplus.exe` with `PATH=/usr/bin` under the
same 3-second timeout, and requires exit status `124`. This catches modules or
DLLs that resolve in the build tree but were omitted from the bundled archive;
`pr-test.yml` runs only the build-tree smoke test.

### 2.12 Packaging: Linux

Both Linux packaging jobs use the version from the build step.

```bash
STAGE_DIR="$PWD/dist/smaxplus-${VERSION}-linux-x86_64"
mkdir -p "$STAGE_DIR"
DESTDIR="$STAGE_DIR" cmake --install build
cp README.md "$STAGE_DIR/"

mkdir -p artifacts
ARCHIVE="smaxplus-${VERSION}-linux-x86_64.tar.gz"
tar -C dist -czf "artifacts/${ARCHIVE}" "smaxplus-${VERSION}-linux-x86_64"
(cd artifacts && sha256sum "${ARCHIVE}" > "${ARCHIVE}.sha256")
```

Resulting archive layout (top-level directory inside the tarball):

| Path | Source |
| --- | --- |
| `smaxplus-<version>-linux-x86_64/usr/bin/smaxplus` | `install(TARGETS smaxplus RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})` |
| `smaxplus-<version>-linux-x86_64/usr/share/applications/dk.insanitysmp.smaxplus.desktop` | `install(FILES …)` |
| `smaxplus-<version>-linux-x86_64/usr/share/metainfo/dk.insanitysmp.smaxplus.metainfo.xml` | `install(FILES …)` |
| `smaxplus-<version>-linux-x86_64/usr/share/mime/packages/dk.insanitysmp.smaxplus.xml` | `install(FILES …)` |
| `smaxplus-<version>-linux-x86_64/usr/share/icons/hicolor/scalable/apps/dk.insanitysmp.smaxplus.svg` | `install(FILES …)` |
| `smaxplus-<version>-linux-x86_64/README.md` | `cp README.md` into the stage root |

Because `DESTDIR` prefixes `CMAKE_INSTALL_PREFIX=/usr`, the installer scripts find
`<extracted>/usr/bin/smaxplus` — the layout `install.sh` validates.

### 2.13 Packaging: Windows

Windows packaging does not use CMake install. It copies the executable, then
deploys the runtime:

```bash
STAGE_DIR="$PWD/dist/smaxplus-${VERSION}-windows-x86_64"
mkdir -p "$STAGE_DIR"
cp build/smaxplus.exe "$STAGE_DIR/"
cp README.md "$STAGE_DIR/"

windeployqt6 --qmldir src/qml --no-translations "$STAGE_DIR/smaxplus.exe"

mkdir -p "$STAGE_DIR/qml/org/kde"
for mod in kirigami desktop qqc2desktopstyle syntaxhighlighting i18n coreaddons iconthemes config sonnet kitemmodels; do
  if [ ! -d "/ucrt64/share/qt6/qml/org/kde/${mod}" ]; then
    echo "Missing KDE QML module in MSYS2: org.kde.${mod}" >&2
    exit 1
  fi
  cp -r "/ucrt64/share/qt6/qml/org/kde/${mod}" "$STAGE_DIR/qml/org/kde/"
done
if [ -f "/ucrt64/share/icons/breeze/breeze-icons.rcc" ]; then
  mkdir -p "$STAGE_DIR/data"
  cp "/ucrt64/share/icons/breeze/breeze-icons.rcc" "$STAGE_DIR/data/icontheme.rcc"
fi

find "$STAGE_DIR" -type f \( -name "*.exe" -o -name "*.dll" \) -print0 \
  | xargs -0 ldd 2>/dev/null \
  | awk '/=> \/ucrt64\/bin\// { print $3 }' \
  | sort -u \
  | xargs -r cp -u -t "$STAGE_DIR"
```

Archive creation, with a 7-Zip fast path and a PowerShell fallback:

```bash
ARCHIVE="smaxplus-${VERSION}-windows-x86_64.zip"
SEVENZ="/c/Program Files/7-Zip/7z.exe"
if [ -x "$SEVENZ" ]; then
  (cd dist && "$SEVENZ" a -tzip -mmt=on -bd -bso0 "../artifacts/${ARCHIVE}" "smaxplus-${VERSION}-windows-x86_64")
else
  powershell.exe -NoProfile -Command "Compress-Archive -Path 'dist/smaxplus-${VERSION}-windows-x86_64' -DestinationPath 'artifacts/${ARCHIVE}'"
fi
(cd artifacts && sha256sum "${ARCHIVE}" > "${ARCHIVE}.sha256")
```

`-mmt=on` enables multi-threaded compression; `-bd -bso0` suppress progress and
standard output. The 7-Zip branch is used when
`C:\Program Files\7-Zip\7z.exe` is executable (the standard `windows-latest`
image); otherwise `Compress-Archive` produces the same archive name.

Archive layout:

| Path | Source |
| --- | --- |
| `…/smaxplus.exe` | copied from `build/` |
| `…/README.md` | copied |
| `…/*.dll`, plugin folders | `windeployqt6 --qmldir src/qml --no-translations` |
| `…/qml/org/kde/{kirigami,desktop,qqc2desktopstyle,syntaxhighlighting,i18n,coreaddons,iconthemes,config,sonnet,kitemmodels}` | copied from `/ucrt64/share/qt6/qml/org/kde/`; packaging fails if any module is missing |
| `…/data/icontheme.rcc` | `/ucrt64/share/icons/breeze/breeze-icons.rcc`, when present |
| `…/*.dll` (transitive UCRT64 runtime) | `find` + `ldd` + `awk` + `sort -u` + `cp -u -t` |

The `awk` filter keeps only libraries resolved under `/ucrt64/bin/`, so MSYS2
POSIX emulation DLLs from `/usr/bin` are not bundled.

### 2.14 Artifacts: names, contents, retention

| Workflow | Upload step | Artifact name | `path` | Retention |
| --- | --- | --- | --- | --- |
| `main-build.yml` | `Upload Linux build artifact` | `smaxplus-linux-x86_64` | `artifacts/*` | `retention-days: 90` |
| `main-build.yml` | `Upload Windows build artifact` | `smaxplus-windows-x86_64` | `artifacts/*` | `retention-days: 90` |
| `release.yml` | `Upload Linux release artifact` | `smaxplus-${{ env.VERSION }}-linux-x86_64` | `artifacts/*` | not set — GitHub's repository default (normally 90 days) |
| `release.yml` | `Upload Windows release artifact` | `smaxplus-${{ env.VERSION }}-windows-x86_64` | `artifacts/*` | not set — repository default |

Each upload contains exactly two files for the platform: the archive
(`…-linux-x86_64.tar.gz` / `…-windows-x86_64.zip`) and its `.sha256` sibling.
`actions/upload-artifact@v7` requires artifact names to be unique within a single
workflow run; these workflows upload one artifact per job, so the fixed names are
safe per run, and a new run gets fresh artifacts.

### 2.15 Checksums

Both platforms run `sha256sum "<archive>" > "<archive>.sha256"` from inside
`artifacts/`, so the checksum file contains the **bare** archive filename (no
directory), which is what `sha256sum -c` expects when run in the same directory.
The `.sha256` file is included in the artifact and in the GitHub Release, and both
installers verify it when present.

### 2.16 Release attachment

`release.yml` `publish-release`:

| Property | Value |
| --- | --- |
| `needs` | `[build-linux, build-windows]` |
| `if` | `github.event_name == 'release'` |
| Runner | `ubuntu-latest` (no container) |
| Steps | `actions/download-artifact@v8` with `path: artifacts`, `merge-multiple: true`; then `softprops/action-gh-release@v2` with `files: artifacts/*` |
| Effective assets | Linux `.tar.gz` + `.sha256`, Windows `.zip` + `.sha256` |

The action targets the release identified by the workflow's tag ref (release
events), so the four downloaded files are attached to the release that triggered
the run. Manual `workflow_dispatch` runs stop after uploading workflow artifacts
because `publish-release` is gated off.

### 2.17 Installer contract for CI artifacts

The full option tables are in
[BUILDING.md § Advanced Installer Options](BUILDING.md#advanced-installer-options).
Only the CI-artifact-relevant behavior is documented here.

#### Linux — `scripts/install.sh`

| Option | CI-relevant behavior |
| --- | --- |
| `--main` | Sets `INSTALL_MAIN=1`, queries `…/actions/workflows/main-build.yml/runs?branch=main&status=success&per_page=10`, finds a non-expired artifact named `smaxplus-linux-x86_64` or matching `^smaxplus-.*-linux-x86_64$`, downloads its zip through the artifact API, and expects `smaxplus-*-linux-x86_64.tar.gz` inside. Display version becomes `main-<first 7 chars of run SHA>`. |
| `--commit <sha>` | Validates `^[0-9a-fA-F]{4,64}$`, resolves the full SHA via `…/commits/<sha>`, queries `main-build.yml` runs by `head_sha`, then falls back to `…/actions/runs?head_sha=…`. Requires a non-expired Linux artifact. |
| `--version <tag>` | Downloads `https://github.com/<repo>/releases/download/<tag>/smaxplus-<tag>-linux-x86_64.tar.gz` plus `.sha256`. `--version main` is equivalent to `--main`. |
| `--prerelease` | Only affects `latest` resolution: uses `…/releases?per_page=20` (then the `releases.atom` feed) instead of `/releases/latest`. Without it, a missing stable release falls back to the latest prerelease **with a warning**. |
| `--token <token>` | Token for GitHub API calls that download artifacts. Also honored: `SMAXPLUS_GITHUB_TOKEN`, `GITHUB_TOKEN`, `GH_TOKEN`, and `gh auth token`. |
| `--repo <owner/repo>` | Changes every API/release URL prefix; default `Psykoterapiforeningen/SMaxPlus` (`SMAXPLUS_REPO`). |

Rejected combinations (exit 1): `--main` with `--commit`; `--commit` with an
explicit non-`latest` `--version`; `--main` with an explicit `--version` other
than `latest`/`main`; an invalid commit SHA. The script also refuses non-Linux and
non-`x86_64` hosts, and `--version`/`--commit`/`--main` do not bypass the
`usr/bin/smaxplus` layout validation described in §2.12.

#### Windows — `scripts/install.ps1`

| Parameter | CI-relevant behavior |
| --- | --- |
| `-Main` | Same `main-build.yml` run query; matches artifact `smaxplus-windows-x86_64` or `^smaxplus-.*-windows-x86_64$`; expects `smaxplus-*-windows-x86_64.zip` inside and installs the contained `smaxplus.exe`. Display version `main-<7>`; sets `-Version main` equivalent. |
| `-Commit <sha>` | Same SHA validation/resolution and `main-build.yml`-then-any-run fallback. |
| `-Version <tag>` | Downloads `smaxplus-<tag>-windows-x86_64.zip` and `.sha256` from the release download URL. |
| `-Prerelease` | Same stable-then-prerelease resolution (API → `releases.atom` fallback). |
| `-Token <token>` | Artifact-download authentication; otherwise `SMAXPLUS_GITHUB_TOKEN`, `GITHUB_TOKEN`, `GH_TOKEN`, or `gh auth token`. |
| `-Repo <owner/repo>` | URL prefix override (`SMAXPLUS_REPO`). |

`-Main` + `-Commit`, `-Commit` + explicit non-`latest` `-Version`, and
`-Main` + explicit `-Version` other than `latest`/`main` throw. The script also
requires a 64-bit Windows host.

#### Authentication rule

Downloading a **workflow artifact** (`--main`, `--commit`, `-Main`, `-Commit`)
requires authentication: the artifact endpoint
`…/actions/artifacts/<id>/zip` returns a redirect to blob storage, and the
installers either let `curl` strip the `Authorization` header on the cross-host
redirect or resolve the redirect first and download without it. Without a token
both scripts fail with an explicit message pointing at `gh auth login`,
`GITHUB_TOKEN`, or `--token`/`-Token`. Downloading a **published release asset**
is public and needs no token.

---

## 3. Key Data Flows & Dependencies

```mermaid
flowchart LR
    subgraph Source
        SRC["src/ + tests/ + CMakeLists.txt"]
    end
    subgraph Setup["Composite actions"]
        SL["setup-linux<br/>APT cache + ccache"]
        SW["setup-windows<br/>Defender + MSYS2 + ccache"]
    end
    subgraph Builds["Workflow jobs"]
        PR["pr-test<br/>build + ctest + smoke"]
        MB["main-build<br/>build + ctest + ELF + smoke<br/>+ package + upload"]
        REL["release<br/>build + ctest + package<br/>+ upload"]
        PUB["publish-release<br/>download + attach"]
    end
    subgraph Outputs["Artifacts"]
        A1["smaxplus-linux-x86_64<br/>(tar.gz + sha256)"]
        A2["smaxplus-windows-x86_64<br/>(zip + sha256)"]
        A3["smaxplus-&lt;tag&gt;-linux-x86_64"]
        A4["smaxplus-&lt;tag&gt;-windows-x86_64"]
        GH["GitHub Release assets"]
    end
    subgraph Clients["Installers"]
        SH["install.sh<br/>--main / --commit / --version"]
        PS["install.ps1<br/>-Main / -Commit / -Version"]
    end

    SRC --> PR
    SRC --> MB
    SRC --> REL
    SL --> PR
    SL --> MB
    SL --> REL
    SW --> PR
    SW --> MB
    SW --> REL
    MB --> A1
    MB --> A2
    REL --> A3
    REL --> A4
    A3 --> PUB
    A4 --> PUB
    PUB --> GH
    A1 --> SH
    A2 --> PS
    A3 --> SH
    A4 --> PS
    GH --> SH
    GH --> PS
```

1. **Shared environment → every build.** Both setup actions run before configure.
   They export the same `CCACHE_*` variables into successive steps, install a
   common package set, and restore a cache keyed by branch/SHA with a
   branch → `main` → prefix fallback chain.
2. **Source → build → test.** Every job configures `build/` with
   `CMAKE_BUILD_TYPE=Release`, `CMAKE_CXX_COMPILER_LAUNCHER=ccache`, and
   `BUILD_TESTING=ON`, then runs `ctest --test-dir build --output-on-failure`
   under `QT_QPA_PLATFORM=offscreen`.
3. **Platform-specific gates.** `readelf` COPY-relocation verification exists
   only in Linux jobs. The `timeout 3` offscreen startup test runs in both Linux
   and Windows jobs (Windows launches `./build/smaxplus.exe`).
4. **Version resolution → archive names.** Release events use
   `github.event.release.tag_name`; manual runs use the `version` input
   (default `dev`). `main` pushes use `main-<first 7 chars of GITHUB_SHA>`.
   That string appears in **Help → About SMaxPlus**, the staged directory, the
   archive filename, the artifact name (release only), and the checksum file.
5. **Staging → input for installers.** Linux uses
   `DESTDIR=<stage> cmake --install build` with
   `CMAKE_INSTALL_PREFIX=/usr`, producing the FHS tree the installer copies from.
   Windows copies the executable and deploys the Qt/KF6 runtime. `install.sh`
   expects `<extract>/usr/bin/smaxplus`; `install.ps1` expects an extracted
   `smaxplus.exe`.
6. **Artifact names → installer discovery.** `main-build.yml` uploads fixed names
   (`smaxplus-linux-x86_64`, `smaxplus-windows-x86_64`), which are exactly the
   names the installers prefer; release uploads use
   `smaxplus-<version>-<platform>-x86_64`, matched by the installers'
   `^smaxplus-.*-(linux|windows)-x86_64$` patterns. This is why `--commit` can
   consume either a `main` artifact or a tag artifact.
7. **Release event → attachment.** A published release starts `release.yml`;
   `publish-release` runs only on that event, merges both platform artifacts into
   one `artifacts/` directory, and attaches everything to the release. Assets are
   then publicly downloadable, while `--main`/`--commit` still need a token.

**Dependency notes**

- The ELF check depends on `CMakeLists.txt` compiling with
  `-mno-direct-extern-access` / `-fno-direct-access-external-data`; if a future
  compiler dropped those flags, `main-build.yml` and `release.yml` would fail at
  that step rather than at runtime on Arch-like Qt6 builds.
- Live-tool coverage differs by platform because of the package sets:
  Linux has `maxima` (and `maxima-doc`), Windows does not; neither installs
  `pdflatex`/`dvisvgm`. Skipped slots are expected, not failures — see
  [TESTING.md §6](TESTING.md#6-live-tool-detection-and-qskip).
- The ccache chains make `main` the warm source for PRs and tags. `release.yml`
  deliberately uses `save-ccache: 'false'`, so a release cache read never
  overwrites or replaces the `main`-warmed objects.

---

## 4. Verified Usage Example (Adapted, Not Executed in CI)

> **Adapted from CI.** The sequence below is the Linux job body from
> [`pr-test.yml`](../../.github/workflows/pr-test.yml) combined with the ELF check
> and staging commands from
> [`main-build.yml`](../../.github/workflows/main-build.yml). It has **not** been
> run in GitHub Actions. It was verified against the workflow YAML line by line,
> and its shell syntax was checked with `bash -n`; the `readelf` pipeline was
> exercised on a system binary to confirm the match/fail logic.

### 4.1 Prerequisites

Use the same package set as `setup-linux` (§2.8), or run inside an
`ubuntu:26.04` container. At minimum: CMake ≥ 3.24, Ninja, a C++20 compiler,
ccache, Qt 6.6+, KF6 6.0+, `maxima`, `gnuplot`, and (locally) `pdflatex` +
`dvisvgm` if you want the LaTeX live slots to run instead of skipping.

### 4.2 Linux reproduction

```bash
# Adapted from .github/workflows/pr-test.yml (test-linux) and
# .github/workflows/main-build.yml (build-linux). Not run in CI from this doc.
set -euo pipefail

export QT_QPA_PLATFORM=offscreen
export XDG_RUNTIME_DIR=/tmp/xdg-runtime
mkdir -p "$XDG_RUNTIME_DIR"
chmod 700 "$XDG_RUNTIME_DIR"

VERSION="main-$(printf '%.7s' "${GITHUB_SHA:-$(git rev-parse HEAD)}")"
ccache -z
cmake -B build -G Ninja \
  -DSMAXPLUS_BUILD_VERSION="$VERSION" \
  -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_INSTALL_PREFIX=/usr \
  -DCMAKE_CXX_COMPILER_LAUNCHER=ccache \
  -DBUILD_TESTING=ON
cmake --build build -j"$(nproc)"
ccache -s

ctest --test-dir build --output-on-failure

./build/smaxplus --version | grep -Fx "smaxplus $VERSION"

# main-build.yml: ELF COPY relocation gate
if readelf -r ./build/smaxplus | grep -q 'R_.*_COPY'; then
  echo "Error: Release binary contains COPY relocations"
  readelf -r ./build/smaxplus | grep 'R_.*_COPY'
  exit 1
fi

# all workflows: offscreen QML startup smoke test (Windows uses smaxplus.exe)
set +e
timeout 3 ./build/smaxplus > /tmp/smax_smoke.log 2>&1
status=$?
set -e
cat /tmp/smax_smoke.log
if [ "$status" -ne 124 ]; then
  echo "Expected clean offscreen run terminated by timeout (124), got exit code $status"
  exit 1
fi

# main-build.yml: stage and package (optional, requires a clean build tree)
STAGE_DIR="$PWD/dist/smaxplus-${VERSION}-linux-x86_64"
mkdir -p "$STAGE_DIR"
DESTDIR="$STAGE_DIR" cmake --install build
cp README.md "$STAGE_DIR/"
mkdir -p artifacts
ARCHIVE="smaxplus-${VERSION}-linux-x86_64.tar.gz"
tar -C dist -czf "artifacts/${ARCHIVE}" "smaxplus-${VERSION}-linux-x86_64"
(cd artifacts && sha256sum "${ARCHIVE}" > "${ARCHIVE}.sha256")
ls -lh artifacts/
```

Expected results:

| Step | Expected |
| --- | --- |
| Configure | Ends with `Configuring done` / `Generating done`; `BUILD_TESTING=ON` creates 31 test targets. |
| CTest | All 31 suites pass; live-tool slots may report **Skipped** when `maxima`/`gnuplot`/LaTeX tooling is absent. |
| ELF check | No output and exit 0. Any `R_*_COPY` line is a hard failure. |
| Smoke test | `timeout` returns `124`; the log may show warnings but no fatal QML error. |
| Packaging | `artifacts/` contains `smaxplus-main-<7>-linux-x86_64.tar.gz` and its `.sha256`. |

### 4.3 Windows reproduction (reference only)

The Windows jobs run inside an MSYS2 UCRT64 shell. Adapted from
[`main-build.yml`](../../.github/workflows/main-build.yml) `build-windows`:

```bash
# Requires an MSYS2 UCRT64 shell with the setup-windows package set.
export QT_QPA_PLATFORM=offscreen

VERSION="main-$(printf '%.7s' "${GITHUB_SHA:-$(git rev-parse HEAD)}")"
ccache -z
cmake -B build -G Ninja \
  -DSMAXPLUS_BUILD_VERSION="$VERSION" \
  -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_CXX_COMPILER_LAUNCHER=ccache \
  -DBUILD_TESTING=ON
cmake --build build -j"$(nproc)"
ccache -s

ctest --test-dir build --output-on-failure

set +e
timeout 3 ./build/smaxplus.exe > /tmp/smax_smoke.log 2>&1
status=$?
set -e
cat /tmp/smax_smoke.log
if [ "$status" -ne 124 ]; then
  echo "Expected clean offscreen run terminated by timeout (124), got exit code $status"
  exit 1
fi
```

There is no ELF check and no `-DCMAKE_INSTALL_PREFIX` in the Windows jobs.
Packaging then follows §2.13 verbatim, including the packaged-bundle smoke test
described in §2.11.

### 4.4 Why this example is not a CI claim

- The workflow runs in `ubuntu:26.04` with the package set from §2.8; a normal
  developer machine may lack KF6 development packages, so configure can fail
  before the build starts.
- `GITHUB_SHA` exists only in Actions; the snippet falls back to
  `git rev-parse HEAD` so the packaging step is reproducible locally and produces
  the same seven-character suffix strategy.
- No artifact upload, cache save, or release attachment happens locally; those
  steps are GitHub Actions-only.

---

## 5. Verification Notes & Discrepancies

These were checked against the YAML and CMake files, not copied from the
architecture summary.

| Observation | Verified detail | Follow-up |
| --- | --- | --- |
| Suite count | [`tests/CMakeLists.txt`](../../tests/CMakeLists.txt) registers **31** suites (including `tst_plottoolbar`, `tst_startuplog`, and `tst_notebookexporter`); every workflow runs `ctest` over all registered suites. | — |
| Artifact uploads in PR CI | [`ARCHITECTURE.md`](ARCHITECTURE.md) §9 says all three workflows use `actions/upload-artifact@v7`. `pr-test.yml` has no upload or download step. | `[NEEDS REVIEW: qualify the ARCHITECTURE.md sentence to the two packaging workflows.]` |
| Release download action | `release.yml` uses `actions/download-artifact@v8`, which §9 does not list. | `[NEEDS REVIEW: add `download-artifact@v8` to the ARCHITECTURE.md §9 action list.]` |
| Smoke-test coverage | The offscreen startup smoke test runs in all three Linux jobs and all three Windows jobs. The two packaging workflows additionally smoke-test the staged Windows bundle so missing bundled QML modules fail CI. | Documented here and in ARCHITECTURE.md §9. |
| ELF COPY check coverage | Present in `main-build.yml` and `release.yml` only; absent from `pr-test.yml`. | Documented here. |
| `GIT_DEFAULT_HASH: sha256` | Set in all three workflows, but no step initializes a Git repository; `actions/checkout` fetches into an existing one. | `[NEEDS REVIEW: confirm intent (SHA-256 repo compatibility) or remove.]` |
| Release artifact retention | `main-build.yml` pins `retention-days: 90`; `release.yml` omits it, so release uploads use the repository default. | `[NEEDS REVIEW: decide whether release artifacts should also pin 90 days.]` |
| Concurrent `main`/release runs | Only `pr-test.yml` defines `concurrency`; `main-build.yml` and `release.yml` can run overlapping jobs. | `[NEEDS REVIEW: add concurrency groups if overlapping runs are undesirable.]` |
| Suite file map | [`ARCHITECTURE.md`](ARCHITECTURE.md) §3 omits `tests/tst_plottoolbar.cpp` (also noted in [TESTING.md §10](TESTING.md#10-documentation-consistency-notes)). | `[NEEDS REVIEW: add the missing test file to the repository tree.]` |
| LaTeX in CI | Neither setup action installs `pdflatex`/`dvisvgm`, so live LaTeX slots skip in all workflows. This is consistent with [TESTING.md §6.2](TESTING.md#62-tool--suite-matrix), not a regression. | None. |

---

## 6. Related Documents

- [ARCHITECTURE.md](ARCHITECTURE.md) — subsystem layout, build system notes, and the §9 CI summary.
- [BUILDING.md](BUILDING.md) — dependencies, local build/test commands, and the complete installer option tables.
- [TESTING.md](TESTING.md) — the 31 CTest suites, `smax_add_test()`, tool-skip matrix, and smoke-test semantics.
- [Glossary](../GLOSSARY.md) — canonical terminology used in workflow names, archive names, and artifact names.
- [`.github/workflows/`](../../.github/workflows) — `pr-test.yml`, `main-build.yml`, `release.yml`, `openwiki-update.yml`.
- [`.github/actions/`](../../.github/actions) — `setup-linux/action.yml`, `setup-windows/action.yml`.
- [`scripts/install.sh`](../../scripts/install.sh) and [`scripts/install.ps1`](../../scripts/install.ps1) — artifact consumers.
- [`CMakeLists.txt`](../../CMakeLists.txt) and [`tests/CMakeLists.txt`](../../tests/CMakeLists.txt) — install rules, relocation-safety flags, and the registered suite list.
