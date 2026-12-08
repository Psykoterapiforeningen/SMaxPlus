#!/usr/bin/env bash
set -euo pipefail

REPO="${SMAXPLUS_REPO:-Psykoterapiforeningen/SMaxPlus}"
VERSION="${SMAXPLUS_VERSION:-latest}"
PREFIX="${SMAXPLUS_PREFIX:-}"
SYSTEM_INSTALL=0
UNINSTALL=0

usage() {
    cat <<'EOF'
SMaxPlus Linux Installer

Usage:
  install.sh [options]

Options:
  --prefix <dir>    Install prefix (default: ~/.local, or /usr/local if root)
  --system          Install system-wide to /usr/local (uses sudo if not root)
  --version <tag>   Release tag to install (default: latest)
  --repo <o/r>      GitHub repository (default: Psykoterapiforeningen/SMaxPlus)
  --uninstall       Remove SMaxPlus from the target prefix
  -h, --help        Show this help message

Environment variables:
  SMAXPLUS_PREFIX   Default install prefix
  SMAXPLUS_VERSION  Default release version tag
  SMAXPLUS_REPO     Default GitHub repository
EOF
}

while [[ $# -gt 0 ]]; do
    case "$1" in
        --prefix)
            [[ $# -ge 2 ]] || { echo "Error: --prefix requires a path" >&2; exit 1; }
            PREFIX="$2"
            shift 2
            ;;
        --system)
            SYSTEM_INSTALL=1
            PREFIX="/usr/local"
            shift
            ;;
        --version)
            [[ $# -ge 2 ]] || { echo "Error: --version requires a tag" >&2; exit 1; }
            VERSION="$2"
            shift 2
            ;;
        --repo)
            [[ $# -ge 2 ]] || { echo "Error: --repo requires owner/repo" >&2; exit 1; }
            REPO="$2"
            shift 2
            ;;
        --uninstall)
            UNINSTALL=1
            shift
            ;;
        -h|--help)
            usage
            exit 0
            ;;
        *)
            echo "Error: Unknown option: $1" >&2
            usage >&2
            exit 1
            ;;
    esac
done

if [[ -z "$PREFIX" ]]; then
    if [[ "$(id -u)" -eq 0 ]]; then
        PREFIX="/usr/local"
    else
        PREFIX="${HOME}/.local"
    fi
fi

needs_sudo() {
    if [[ "$(id -u)" -eq 0 ]]; then
        return 1
    fi
    if [[ "$SYSTEM_INSTALL" -eq 1 ]]; then
        return 0
    fi
    local check="$PREFIX"
    while [[ ! -e "$check" && "$check" != "/" ]]; do
        check="$(dirname "$check")"
    done
    [[ ! -w "$check" ]]
}

SUDO=""
if needs_sudo; then
    if command -v sudo >/dev/null 2>&1; then
        SUDO="sudo"
    else
        echo "Error: Write permission required for ${PREFIX}, and sudo is not available." >&2
        exit 1
    fi
fi

refresh_desktop_caches() {
    if command -v update-desktop-database >/dev/null 2>&1 && [[ -d "${PREFIX}/share/applications" ]]; then
        $SUDO update-desktop-database "${PREFIX}/share/applications" >/dev/null 2>&1 || true
    fi
    if command -v gtk-update-icon-cache >/dev/null 2>&1 && [[ -d "${PREFIX}/share/icons/hicolor" ]]; then
        $SUDO gtk-update-icon-cache -f -t "${PREFIX}/share/icons/hicolor" >/dev/null 2>&1 || true
    fi
    if command -v kbuildsycoca6 >/dev/null 2>&1 && [[ -z "$SUDO" ]]; then
        kbuildsycoca6 --noincremental >/dev/null 2>&1 || true
    fi
}

if [[ "$UNINSTALL" -eq 1 ]]; then
    echo "Uninstalling SMaxPlus from ${PREFIX}..."
    $SUDO rm -f \
        "${PREFIX}/bin/smaxplus" \
        "${PREFIX}/share/applications/dk.insanitysmp.smaxplus.desktop" \
        "${PREFIX}/share/metainfo/dk.insanitysmp.smaxplus.metainfo.xml" \
        "${PREFIX}/share/icons/hicolor/scalable/apps/dk.insanitysmp.smaxplus.svg"
    refresh_desktop_caches
    echo "SMaxPlus uninstalled."
    exit 0
fi

OS="$(uname -s)"
ARCH="$(uname -m)"
if [[ "$OS" != "Linux" ]]; then
    echo "Error: This installer is for Linux (detected: ${OS})." >&2
    exit 1
fi
if [[ "$ARCH" != "x86_64" ]]; then
    echo "Error: Prebuilt Linux releases are currently only available for x86_64 (detected: ${ARCH})." >&2
    exit 1
fi

download_file() {
    local url="$1"
    local dest="$2"
    if command -v curl >/dev/null 2>&1; then
        curl -fsSL -H "User-Agent: smaxplus-installer" "$url" -o "$dest"
    elif command -v wget >/dev/null 2>&1; then
        wget -qO "$dest" --header="User-Agent: smaxplus-installer" "$url"
    else
        echo "Error: Neither curl nor wget is installed." >&2
        exit 1
    fi
}

resolve_latest_tag() {
    local effective_url=""
    if command -v curl >/dev/null 2>&1; then
        effective_url="$(curl -fsSLI -o /dev/null -w '%{url_effective}' -H "User-Agent: smaxplus-installer" "https://github.com/${REPO}/releases/latest")"
    elif command -v wget >/dev/null 2>&1; then
        effective_url="$(wget --spider --max-redirect=5 -S "https://github.com/${REPO}/releases/latest" 2>&1 | awk '/^  Location: / { loc=$2 } END { print loc }' | tr -d '\r')"
    else
        echo "Error: Neither curl nor wget is installed." >&2
        exit 1
    fi

    local tag="${effective_url##*/}"
    if [[ -z "$tag" || "$tag" == "releases" || "$tag" == "latest" ]]; then
        echo "Error: Could not resolve latest release tag for ${REPO}." >&2
        exit 1
    fi
    printf '%s\n' "$tag"
}

if [[ "$VERSION" == "latest" ]]; then
    echo "Resolving latest SMaxPlus release from github.com/${REPO}..."
    VERSION="$(resolve_latest_tag)"
fi

ARCHIVE="smaxplus-${VERSION}-linux-x86_64.tar.gz"
BASE_URL="https://github.com/${REPO}/releases/download/${VERSION}"
ARCHIVE_URL="${BASE_URL}/${ARCHIVE}"
SHA_URL="${BASE_URL}/${ARCHIVE}.sha256"

TMPDIR="$(mktemp -d)"
trap 'rm -rf "$TMPDIR"' EXIT

echo "Downloading SMaxPlus ${VERSION} (${ARCHIVE})..."
download_file "$ARCHIVE_URL" "${TMPDIR}/${ARCHIVE}"

if download_file "$SHA_URL" "${TMPDIR}/${ARCHIVE}.sha256" 2>/dev/null; then
    echo "Verifying SHA-256 checksum..."
    if command -v sha256sum >/dev/null 2>&1; then
        (cd "$TMPDIR" && sha256sum -c "${ARCHIVE}.sha256")
    elif command -v shasum >/dev/null 2>&1; then
        (cd "$TMPDIR" && shasum -a 256 -c "${ARCHIVE}.sha256")
    else
        echo "Warning: Neither sha256sum nor shasum found; skipping checksum verification." >&2
    fi
else
    echo "Warning: Checksum file not found for ${ARCHIVE}; skipping verification." >&2
fi

echo "Extracting ${ARCHIVE}..."
tar -xzf "${TMPDIR}/${ARCHIVE}" -C "$TMPDIR"

STAGE_DIR="$(find "$TMPDIR" -mindepth 1 -maxdepth 1 -type d -name 'smaxplus-*' | head -n 1)"
if [[ -z "$STAGE_DIR" || ! -f "${STAGE_DIR}/usr/bin/smaxplus" ]]; then
    echo "Error: Unexpected archive layout; could not find usr/bin/smaxplus." >&2
    exit 1
fi

echo "Installing SMaxPlus ${VERSION} to ${PREFIX}..."
$SUDO install -Dm755 "${STAGE_DIR}/usr/bin/smaxplus" "${PREFIX}/bin/smaxplus"

if [[ -f "${STAGE_DIR}/usr/share/applications/dk.insanitysmp.smaxplus.desktop" ]]; then
    DESKTOP_TMP="${TMPDIR}/dk.insanitysmp.smaxplus.desktop"
    cp "${STAGE_DIR}/usr/share/applications/dk.insanitysmp.smaxplus.desktop" "$DESKTOP_TMP"
    if [[ "$PREFIX" != "/usr" && "$PREFIX" != "/usr/local" ]]; then
        sed -i "s|^Exec=smaxplus|Exec=${PREFIX}/bin/smaxplus|" "$DESKTOP_TMP"
    fi
    $SUDO install -Dm644 "$DESKTOP_TMP" "${PREFIX}/share/applications/dk.insanitysmp.smaxplus.desktop"
fi

if [[ -f "${STAGE_DIR}/usr/share/metainfo/dk.insanitysmp.smaxplus.metainfo.xml" ]]; then
    $SUDO install -Dm644 "${STAGE_DIR}/usr/share/metainfo/dk.insanitysmp.smaxplus.metainfo.xml" \
        "${PREFIX}/share/metainfo/dk.insanitysmp.smaxplus.metainfo.xml"
fi

if [[ -f "${STAGE_DIR}/usr/share/icons/hicolor/scalable/apps/dk.insanitysmp.smaxplus.svg" ]]; then
    $SUDO install -Dm644 "${STAGE_DIR}/usr/share/icons/hicolor/scalable/apps/dk.insanitysmp.smaxplus.svg" \
        "${PREFIX}/share/icons/hicolor/scalable/apps/dk.insanitysmp.smaxplus.svg"
fi

refresh_desktop_caches

echo ""
echo "SMaxPlus ${VERSION} installed to ${PREFIX}/bin/smaxplus."

case ":${PATH}:" in
    *":${PREFIX}/bin:"*) ;;
    *)
        echo "Note: ${PREFIX}/bin is not in your PATH. Add this to your shell profile:"
        echo "  export PATH=\"${PREFIX}/bin:\$PATH\""
        ;;
esac

MISSING_DEPS=()
command -v maxima >/dev/null 2>&1 || MISSING_DEPS+=("maxima")
command -v gnuplot >/dev/null 2>&1 || MISSING_DEPS+=("gnuplot")
if [[ "${#MISSING_DEPS[@]}" -gt 0 ]]; then
    echo "Note: Runtime tool(s) not found in PATH: ${MISSING_DEPS[*]}"
    echo "Install them with your distro's package manager for full Maxima & Gnuplot support."
fi
