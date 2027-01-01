#!/usr/bin/env bash
set -euo pipefail

REPO="${SMAXPLUS_REPO:-Psykoterapiforeningen/SMaxPlus}"
VERSION="${SMAXPLUS_VERSION:-latest}"
VERSION_SET=0
[[ -n "${SMAXPLUS_VERSION:-}" ]] && VERSION_SET=1
COMMIT="${SMAXPLUS_COMMIT:-}"
INSTALL_MAIN=0
GITHUB_TOKEN_VALUE="${SMAXPLUS_GITHUB_TOKEN:-${GITHUB_TOKEN:-${GH_TOKEN:-}}}"
PREFIX="${SMAXPLUS_PREFIX:-}"
SYSTEM_INSTALL=0
UNINSTALL=0
PRERELEASE=0
SKIP_CHECKSUM=0

case "${SMAXPLUS_PRERELEASE:-0}" in
    1|true|TRUE|True|yes|YES|Yes) PRERELEASE=1 ;;
    0|false|FALSE|False|no|NO|No|"") PRERELEASE=0 ;;
    *)
        echo "Error: Invalid value for SMAXPLUS_PRERELEASE: ${SMAXPLUS_PRERELEASE} (expected 0/1 or true/false)" >&2
        exit 1
        ;;
esac

usage() {
    cat <<'EOF'
SMaxPlus Linux Installer

Usage:
  install.sh [options]
  curl -fsSL https://raw.githubusercontent.com/Psykoterapiforeningen/SMaxPlus/main/scripts/install.sh | bash -s -- [options]

Options:
  --prefix <dir>    Install prefix (default: ~/.local, or /usr/local if root)
  --system          Install system-wide to /usr/local (uses sudo if not root)
  --version <tag>   Release tag to install (default: latest; or "main" for main branch)
  --prerelease      Include prereleases when resolving the latest release
  --main            Install the latest build from the main branch
  --commit <sha>    Install the build for a specific commit SHA
  --token <token>   GitHub token for downloading build artifacts (or use gh auth login)
  --repo <o/r>      GitHub repository (default: Psykoterapiforeningen/SMaxPlus)
  --skip-checksum   Skip SHA-256 checksum verification (not recommended)
  --uninstall       Remove SMaxPlus from the target prefix
  -h, --help        Show this help message

Environment variables:
  SMAXPLUS_PREFIX        Default install prefix
  SMAXPLUS_VERSION       Default release version tag
  SMAXPLUS_PRERELEASE    Set to 1/true to include prereleases by default
  SMAXPLUS_COMMIT        Default commit SHA to install
  SMAXPLUS_GITHUB_TOKEN  GitHub token (also honors GITHUB_TOKEN and GH_TOKEN)
  SMAXPLUS_REPO          Default GitHub repository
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
            VERSION_SET=1
            shift 2
            ;;
        --prerelease)
            PRERELEASE=1
            shift
            ;;
        --main)
            INSTALL_MAIN=1
            shift
            ;;
        --commit)
            [[ $# -ge 2 ]] || { echo "Error: --commit requires a commit SHA" >&2; exit 1; }
            COMMIT="$2"
            shift 2
            ;;
        --token)
            [[ $# -ge 2 ]] || { echo "Error: --token requires a value" >&2; exit 1; }
            GITHUB_TOKEN_VALUE="$2"
            shift 2
            ;;
        --repo)
            [[ $# -ge 2 ]] || { echo "Error: --repo requires owner/repo" >&2; exit 1; }
            REPO="$2"
            shift 2
            ;;
        --skip-checksum)
            SKIP_CHECKSUM=1
            shift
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

validate_repo() {
    local repo="$1"
    if [[ ! "$repo" =~ ^[A-Za-z0-9._-]+/[A-Za-z0-9._-]+$ || "$repo" == *".."* ]]; then
        echo "Error: Invalid repository '${repo}' (expected owner/repo)." >&2
        exit 1
    fi
}

validate_version() {
    local ver="$1"
    if [[ ! "$ver" =~ ^[A-Za-z0-9][A-Za-z0-9._+-]*$ || "$ver" == *".."* ]]; then
        echo "Error: Invalid version tag '${ver}'." >&2
        exit 1
    fi
}

validate_repo "$REPO"
if [[ "$VERSION" != "latest" && "$VERSION" != "main" ]]; then
    validate_version "$VERSION"
fi

if [[ "$VERSION" == "main" ]]; then
    INSTALL_MAIN=1
fi

if [[ "$INSTALL_MAIN" -eq 1 && -n "$COMMIT" ]]; then
    echo "Error: --main and --commit cannot be used together." >&2
    exit 1
fi
if [[ -n "$COMMIT" && "$VERSION_SET" -eq 1 && "$VERSION" != "latest" ]]; then
    echo "Error: --commit and --version cannot be used together." >&2
    exit 1
fi
if [[ "$INSTALL_MAIN" -eq 1 && "$VERSION_SET" -eq 1 && "$VERSION" != "latest" && "$VERSION" != "main" ]]; then
    echo "Error: --main and --version cannot be used together." >&2
    exit 1
fi
if [[ -n "$COMMIT" && ! "$COMMIT" =~ ^[0-9a-fA-F]{4,64}$ ]]; then
    echo "Error: Invalid commit SHA: ${COMMIT} (expected 4-64 hexadecimal characters)." >&2
    exit 1
fi

if [[ -z "$PREFIX" ]]; then
    if [[ "$(id -u)" -eq 0 ]]; then
        PREFIX="/usr/local"
    else
        PREFIX="${HOME}/.local"
    fi
fi

if [[ "$PREFIX" == *$'\n'* || "$PREFIX" == *$'\r'* ]]; then
    echo "Error: Install prefix cannot contain newline characters." >&2
    exit 1
fi

while [[ "$PREFIX" != "/" && "$PREFIX" == */ ]]; do
    PREFIX="${PREFIX%/}"
done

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
    if command -v update-mime-database >/dev/null 2>&1 && [[ -d "${PREFIX}/share/mime" ]]; then
        $SUDO update-mime-database "${PREFIX}/share/mime" >/dev/null 2>&1 || true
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
        "${PREFIX}/share/mime/packages/dk.insanitysmp.smaxplus.xml" \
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

resolve_github_token() {
    local candidate=""
    if [[ -n "$GITHUB_TOKEN_VALUE" ]]; then
        candidate="$GITHUB_TOKEN_VALUE"
    elif command -v gh >/dev/null 2>&1; then
        local gh_token=""
        gh_token="$(gh auth token 2>/dev/null || true)"
        if [[ -n "$gh_token" ]]; then
            GITHUB_TOKEN_VALUE="$gh_token"
            candidate="$GITHUB_TOKEN_VALUE"
        fi
    fi
    if [[ -n "$candidate" ]]; then
        if [[ "$candidate" == *$'\n'* || "$candidate" == *$'\r'* ]]; then
            echo "Error: GitHub token must not contain newline characters." >&2
            return 1
        fi
        printf '%s' "$candidate"
        return 0
    fi
    return 1
}

write_wget_auth_config() {
    local token="$1"
    local cfg_file=""
    cfg_file="$(mktemp "${WORK_DIR}/wget-auth.XXXXXX")"
    chmod 600 "$cfg_file"
    printf 'header = Authorization: Bearer %s\n' "$token" > "$cfg_file"
    printf '%s\n' "$cfg_file"
}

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

fetch_url() {
    local url="$1"
    local token=""
    if [[ "$url" == https://api.github.com/* ]]; then
        token="$(resolve_github_token || true)"
    fi
    if command -v curl >/dev/null 2>&1; then
        if [[ "$url" == https://api.github.com/* ]]; then
            if [[ -n "$token" ]]; then
                local escaped_token="${token//\\/\\\\}"
                escaped_token="${escaped_token//\"/\\\"}"
                printf 'header = "Authorization: Bearer %s"\n' "$escaped_token" | \
                    curl -fsSL -K - \
                        -H "User-Agent: smaxplus-installer" \
                        -H "Accept: application/vnd.github+json" \
                        "$url"
            else
                curl -fsSL -H "User-Agent: smaxplus-installer" -H "Accept: application/vnd.github+json" "$url"
            fi
        else
            curl -fsSL -H "User-Agent: smaxplus-installer" "$url"
        fi
    elif command -v wget >/dev/null 2>&1; then
        if [[ "$url" == https://api.github.com/* ]]; then
            if [[ -n "$token" ]]; then
                local wget_cfg=""
                wget_cfg="$(write_wget_auth_config "$token")"
                local rc=0
                wget -qO- --config="$wget_cfg" \
                    --header="User-Agent: smaxplus-installer" \
                    --header="Accept: application/vnd.github+json" \
                    "$url" || rc=$?
                rm -f "$wget_cfg"
                return "$rc"
            else
                wget -qO- --header="User-Agent: smaxplus-installer" --header="Accept: application/vnd.github+json" "$url"
            fi
        else
            wget -qO- --header="User-Agent: smaxplus-installer" "$url"
        fi
    else
        echo "Error: Neither curl nor wget is installed." >&2
        exit 1
    fi
}

download_github_artifact() {
    local artifact_id="$1"
    local dest="$2"
    local token=""
    if ! token="$(resolve_github_token)"; then
        echo "Error: Downloading build artifacts from GitHub requires authentication." >&2
        echo "Sign in with GitHub CLI ('gh auth login'), set GITHUB_TOKEN, or pass --token <token>." >&2
        exit 1
    fi
    local api_url="https://api.github.com/repos/${REPO}/actions/artifacts/${artifact_id}/zip"
    if command -v curl >/dev/null 2>&1; then
        # curl strips Authorization on cross-host redirects by default
        local escaped_token="${token//\\/\\\\}"
        escaped_token="${escaped_token//\"/\\\"}"
        printf 'header = "Authorization: Bearer %s"\n' "$escaped_token" | \
            curl -fsSL -K - \
                -H "User-Agent: smaxplus-installer" \
                -H "Accept: application/vnd.github+json" \
                "$api_url" -o "$dest"
    elif command -v wget >/dev/null 2>&1; then
        # Resolve redirect first so Authorization is not forwarded to Azure Blob Storage
        local wget_cfg=""
        wget_cfg="$(write_wget_auth_config "$token")"
        local redirect_url=""
        redirect_url="$(wget --max-redirect=0 -S --spider \
            --config="$wget_cfg" \
            --header="User-Agent: smaxplus-installer" \
            --header="Accept: application/vnd.github+json" \
            "$api_url" 2>&1 | awk 'tolower($1) == "location:" { print $2; exit }' | tr -d '\r' || true)"
        rm -f "$wget_cfg"
        if [[ -z "$redirect_url" ]]; then
            echo "Error: Could not resolve download URL for artifact ${artifact_id}." >&2
            exit 1
        fi
        wget -qO "$dest" --header="User-Agent: smaxplus-installer" "$redirect_url"
    else
        echo "Error: Neither curl nor wget is installed." >&2
        exit 1
    fi
}

extract_zip() {
    local zip_file="$1"
    local dest_dir="$2"
    mkdir -p "$dest_dir"
    if command -v unzip >/dev/null 2>&1; then
        unzip -q "$zip_file" -d "$dest_dir"
    elif command -v python3 >/dev/null 2>&1; then
        python3 -m zipfile -e "$zip_file" "$dest_dir"
    elif command -v bsdtar >/dev/null 2>&1; then
        bsdtar -xf "$zip_file" -C "$dest_dir"
    else
        echo "Error: Neither unzip, python3, nor bsdtar is installed; cannot extract build artifact." >&2
        exit 1
    fi
}

require_json_parser() {
    if ! command -v jq >/dev/null 2>&1 && ! command -v python3 >/dev/null 2>&1; then
        echo "Error: jq or python3 is required to query GitHub Actions build artifacts." >&2
        exit 1
    fi
}

extract_commit_sha_from_json() {
    local json="$1"
    local sha=""
    if command -v jq >/dev/null 2>&1; then
        sha="$(printf '%s' "$json" | jq -r '.sha // empty' 2>/dev/null || true)"
    elif command -v python3 >/dev/null 2>&1; then
        sha="$(printf '%s' "$json" | python3 -c 'import json, sys
try:
    data = json.load(sys.stdin)
    if isinstance(data, dict) and data.get("sha"):
        print(data["sha"])
except Exception:
    pass' 2>/dev/null || true)"
    fi
    [[ -n "$sha" ]] && printf '%s\n' "$sha"
}

extract_runs_from_json() {
    local json="$1"
    if command -v jq >/dev/null 2>&1; then
        printf '%s' "$json" | jq -r '
            (.workflow_runs // [])[]
            | select(.status == "completed" and .conclusion == "success")
            | "\(.id) \(.head_sha)"
        ' 2>/dev/null || true
    elif command -v python3 >/dev/null 2>&1; then
        printf '%s' "$json" | python3 -c 'import json, sys
try:
    data = json.load(sys.stdin)
    for run in data.get("workflow_runs", []) if isinstance(data, dict) else []:
        if isinstance(run, dict) and run.get("status") == "completed" and run.get("conclusion") == "success":
            run_id = run.get("id")
            head_sha = run.get("head_sha")
            if run_id and head_sha:
                print(f"{run_id} {head_sha}")
except Exception:
    pass' 2>/dev/null || true
    fi
}

extract_linux_artifact_from_json() {
    local json="$1"
    if command -v jq >/dev/null 2>&1; then
        printf '%s' "$json" | jq -r '
            (.artifacts // [])[]
            | select(.expired == false and (.name == "smaxplus-linux-x86_64" or (.name | test("^smaxplus-.*-linux-x86_64$"))))
            | "\(.id) \(.name)"
        ' 2>/dev/null | head -n 1 || true
    elif command -v python3 >/dev/null 2>&1; then
        printf '%s' "$json" | python3 -c 'import json, re, sys
try:
    data = json.load(sys.stdin)
    for art in data.get("artifacts", []) if isinstance(data, dict) else []:
        if not isinstance(art, dict) or art.get("expired", False):
            continue
        name = art.get("name", "")
        if name == "smaxplus-linux-x86_64" or re.match(r"^smaxplus-.*-linux-x86_64$", name):
            art_id = art.get("id")
            if art_id:
                print(f"{art_id} {name}")
                break
except Exception:
    pass' 2>/dev/null || true
    fi
}

find_artifact_in_runs_json() {
    local runs_json="$1"
    local run_id="" run_sha="" art_json="" art_info="" art_id="" art_name=""
    while read -r run_id run_sha; do
        [[ -n "$run_id" ]] || continue
        art_json="$(fetch_url "https://api.github.com/repos/${REPO}/actions/runs/${run_id}/artifacts?per_page=30" 2>/dev/null || true)"
        [[ -n "$art_json" ]] || continue
        art_info="$(extract_linux_artifact_from_json "$art_json" || true)"
        if [[ -n "$art_info" ]]; then
            read -r art_id art_name <<< "$art_info"
            printf '%s %s %s\n' "$art_id" "$run_sha" "$art_name"
            return 0
        fi
    done < <(extract_runs_from_json "$runs_json")
    return 1
}

extract_tag_from_release_json() {
    local json="$1"
    local tag=""
    if command -v jq >/dev/null 2>&1; then
        tag="$(printf '%s' "$json" | jq -r '
            if type == "array" then
                [.[] | select(.draft == false)][0].tag_name // empty
            elif type == "object" then
                .tag_name // empty
            else
                empty
            end
        ' 2>/dev/null || true)"
    elif command -v python3 >/dev/null 2>&1; then
        tag="$(printf '%s' "$json" | python3 -c 'import json, sys
try:
    data = json.load(sys.stdin)
    if isinstance(data, dict) and data.get("tag_name"):
        print(data["tag_name"])
    elif isinstance(data, list):
        for rel in data:
            if isinstance(rel, dict) and not rel.get("draft", False) and rel.get("tag_name"):
                print(rel["tag_name"])
                break
except Exception:
    pass' 2>/dev/null || true)"
    fi
    [[ -n "$tag" ]] && printf '%s\n' "$tag"
}

resolve_latest_stable_tag() {
    local effective_url=""
    local redirect_ok=0
    if command -v curl >/dev/null 2>&1; then
        if effective_url="$(curl -fsSLI -o /dev/null -w '%{url_effective}' -H "User-Agent: smaxplus-installer" "https://github.com/${REPO}/releases/latest" 2>/dev/null)"; then
            redirect_ok=1
        else
            effective_url=""
        fi
    elif command -v wget >/dev/null 2>&1; then
        local wget_out=""
        if wget_out="$(wget --spider --max-redirect=5 -S "https://github.com/${REPO}/releases/latest" 2>&1)"; then
            redirect_ok=1
            effective_url="$(printf '%s\n' "$wget_out" | awk 'tolower($1) == "location:" { loc=$2 } END { print loc }' | tr -d '\r' || true)"
        fi
    else
        echo "Error: Neither curl nor wget is installed." >&2
        exit 1
    fi

    if [[ "$redirect_ok" -eq 1 && "$effective_url" == *"/releases/tag/"* ]]; then
        local tag="${effective_url##*/releases/tag/}"
        tag="${tag%%[?#]*}"
        tag="${tag%/}"
        if [[ -n "$tag" ]]; then
            printf '%s\n' "$tag"
            return 0
        fi
    fi

    # If the redirect check failed outright (rather than redirecting to /releases), try the API.
    if [[ "$redirect_ok" -eq 0 || -z "$effective_url" ]]; then
        local json=""
        local tag=""
        if json="$(fetch_url "https://api.github.com/repos/${REPO}/releases/latest" 2>/dev/null)"; then
            tag="$(extract_tag_from_release_json "$json" || true)"
            if [[ -n "$tag" ]]; then
                printf '%s\n' "$tag"
                return 0
            fi
        fi
    fi

    return 1
}

resolve_latest_prerelease_tag() {
    local json=""
    local tag=""
    if json="$(fetch_url "https://api.github.com/repos/${REPO}/releases?per_page=20" 2>/dev/null)"; then
        tag="$(extract_tag_from_release_json "$json" || true)"
    fi

    if [[ -z "$tag" ]]; then
        local atom=""
        if atom="$(fetch_url "https://github.com/${REPO}/releases.atom" 2>/dev/null)"; then
            tag="$(printf '%s\n' "$atom" | awk '
                !found && match($0, /href="[^"]*\/releases\/tag\/[^"]*"/) {
                    s = substr($0, RSTART, RLENGTH)
                    sub(/^.*\/releases\/tag\//, "", s)
                    sub(/"$/, "", s)
                    print s
                    found = 1
                }
            ' || true)"
        fi
    fi

    if [[ -z "$tag" ]]; then
        return 1
    fi
    printf '%s\n' "$tag"
}

format_desktop_exec_path() {
    local path="$1"
    # Escape literal '%' as '%%' per the Desktop Entry specification.
    path="${path//%/%%}"
    if [[ "$path" =~ [^A-Za-z0-9_./+:@,-] ]]; then
        # Step 1: Quote and escape Exec-level special characters inside "...".
        path="${path//\\/\\\\}"
        path="${path//\"/\\\"}"
        path="${path//\$/\\\$}"
        path="${path//\`/\\\`}"
        path="\"${path}\""
        # Step 2: Escape backslashes for the Desktop Entry string value parser.
        path="${path//\\/\\\\}"
    fi
    printf '%s\n' "$path"
}

rewrite_desktop_exec() {
    local src="$1"
    local dst="$2"
    local exec_path="$3"
    local formatted_path=""
    formatted_path="$(format_desktop_exec_path "$exec_path")"

    local line="" suffix=""
    : > "$dst"
    while IFS= read -r line || [[ -n "$line" ]]; do
        if [[ "$line" == Exec=smaxplus || "$line" == Exec=smaxplus[[:space:]]* ]]; then
            suffix="${line#Exec=smaxplus}"
            printf 'Exec=%s%s\n' "$formatted_path" "$suffix" >> "$dst"
        else
            printf '%s\n' "$line" >> "$dst"
        fi
    done < "$src"
}

WORK_DIR="$(mktemp -d)"
trap 'rm -rf "$WORK_DIR"' EXIT

ARCHIVE_PATH=""
SHA_PATH=""

if [[ "$INSTALL_MAIN" -eq 1 || -n "$COMMIT" ]]; then
    require_json_parser
    ARTIFACT_INFO=""

    if [[ "$INSTALL_MAIN" -eq 1 ]]; then
        echo "Resolving latest successful main branch build from github.com/${REPO}..."
        RUNS_JSON="$(fetch_url "https://api.github.com/repos/${REPO}/actions/workflows/main-build.yml/runs?branch=main&status=success&per_page=10" 2>/dev/null || true)"
        if [[ -n "$RUNS_JSON" ]]; then
            ARTIFACT_INFO="$(find_artifact_in_runs_json "$RUNS_JSON" || true)"
        fi
        if [[ -z "$ARTIFACT_INFO" ]]; then
            echo "Error: Could not find a successful Linux build artifact on branch 'main' for ${REPO}." >&2
            exit 1
        fi
    else
        echo "Resolving build for commit ${COMMIT} from github.com/${REPO}..."
        FULL_SHA="$COMMIT"
        COMMIT_JSON="$(fetch_url "https://api.github.com/repos/${REPO}/commits/${COMMIT}" 2>/dev/null || true)"
        if [[ -n "$COMMIT_JSON" ]]; then
            RESOLVED_SHA="$(extract_commit_sha_from_json "$COMMIT_JSON" || true)"
            [[ -n "$RESOLVED_SHA" ]] && FULL_SHA="$RESOLVED_SHA"
        fi

        RUNS_JSON="$(fetch_url "https://api.github.com/repos/${REPO}/actions/workflows/main-build.yml/runs?head_sha=${FULL_SHA}&status=success&per_page=10" 2>/dev/null || true)"
        if [[ -n "$RUNS_JSON" ]]; then
            ARTIFACT_INFO="$(find_artifact_in_runs_json "$RUNS_JSON" || true)"
        fi
        if [[ -z "$ARTIFACT_INFO" ]]; then
            RUNS_JSON="$(fetch_url "https://api.github.com/repos/${REPO}/actions/runs?head_sha=${FULL_SHA}&status=success&per_page=20" 2>/dev/null || true)"
            if [[ -n "$RUNS_JSON" ]]; then
                ARTIFACT_INFO="$(find_artifact_in_runs_json "$RUNS_JSON" || true)"
            fi
        fi
        if [[ -z "$ARTIFACT_INFO" ]]; then
            echo "Error: Could not find a non-expired Linux build artifact for commit ${COMMIT} in ${REPO}." >&2
            exit 1
        fi
    fi

    read -r ARTIFACT_ID RUN_SHA ARTIFACT_NAME <<< "$ARTIFACT_INFO"
    SHORT_SHA="${RUN_SHA:0:7}"
    if [[ "$INSTALL_MAIN" -eq 1 ]]; then
        VERSION="main-${SHORT_SHA}"
    else
        VERSION="commit-${SHORT_SHA}"
    fi

    ARTIFACT_ZIP="${WORK_DIR}/artifact.zip"
    ARTIFACT_DIR="${WORK_DIR}/artifact"
    echo "Downloading SMaxPlus ${VERSION} build artifact (${ARTIFACT_NAME})..."
    download_github_artifact "$ARTIFACT_ID" "$ARTIFACT_ZIP"
    extract_zip "$ARTIFACT_ZIP" "$ARTIFACT_DIR"

    ARCHIVE_PATH="$(find "$ARTIFACT_DIR" -maxdepth 2 -type f -name 'smaxplus-*-linux-x86_64.tar.gz' | head -n 1)"
    if [[ -z "$ARCHIVE_PATH" ]]; then
        echo "Error: Unexpected artifact contents; could not find smaxplus-*-linux-x86_64.tar.gz." >&2
        exit 1
    fi
    ARCHIVE="$(basename "$ARCHIVE_PATH")"
    if [[ -f "${ARCHIVE_PATH}.sha256" ]]; then
        SHA_PATH="${ARCHIVE_PATH}.sha256"
    fi
else
    if [[ "$VERSION" == "latest" ]]; then
        if [[ "$PRERELEASE" -eq 1 ]]; then
            echo "Resolving latest SMaxPlus release (including prereleases) from github.com/${REPO}..."
            if ! VERSION="$(resolve_latest_prerelease_tag)"; then
                echo "Error: Could not resolve latest release tag (including prereleases) for ${REPO}." >&2
                exit 1
            fi
        else
            echo "Resolving latest SMaxPlus release from github.com/${REPO}..."
            if ! VERSION="$(resolve_latest_stable_tag)"; then
                if VERSION="$(resolve_latest_prerelease_tag)"; then
                    echo "Warning: No stable release found for ${REPO}; falling back to prerelease ${VERSION}." >&2
                    echo "Warning: Pass --prerelease to install prereleases without this warning." >&2
                else
                    echo "Error: Could not resolve latest release tag for ${REPO}." >&2
                    exit 1
                fi
            fi
        fi
    fi

    validate_version "$VERSION"

    ARCHIVE="smaxplus-${VERSION}-linux-x86_64.tar.gz"
    BASE_URL="https://github.com/${REPO}/releases/download/${VERSION}"
    ARCHIVE_URL="${BASE_URL}/${ARCHIVE}"
    SHA_URL="${BASE_URL}/${ARCHIVE}.sha256"
    ARCHIVE_PATH="${WORK_DIR}/${ARCHIVE}"

    echo "Downloading SMaxPlus ${VERSION} (${ARCHIVE})..."
    download_file "$ARCHIVE_URL" "$ARCHIVE_PATH"

    if download_file "$SHA_URL" "${WORK_DIR}/${ARCHIVE}.sha256" 2>/dev/null; then
        SHA_PATH="${WORK_DIR}/${ARCHIVE}.sha256"
    fi
fi

if [[ "$SKIP_CHECKSUM" -eq 1 ]]; then
    echo "Warning: Skipping SHA-256 checksum verification (--skip-checksum specified)." >&2
elif [[ -z "$SHA_PATH" ]]; then
    echo "Error: Checksum file not found for ${ARCHIVE}." >&2
    echo "Refusing to install without SHA-256 verification (pass --skip-checksum to override)." >&2
    exit 1
else
    echo "Verifying SHA-256 checksum..."
    expected_hash="$(awk 'NR==1 { print tolower($1) }' "$SHA_PATH")"
    if [[ ! "$expected_hash" =~ ^[0-9a-f]{64}$ ]]; then
        echo "Error: Invalid SHA-256 checksum format in $(basename "$SHA_PATH")." >&2
        exit 1
    fi
    actual_hash=""
    if command -v sha256sum >/dev/null 2>&1; then
        actual_hash="$(sha256sum "$ARCHIVE_PATH" | awk '{ print tolower($1) }')"
    elif command -v shasum >/dev/null 2>&1; then
        actual_hash="$(shasum -a 256 "$ARCHIVE_PATH" | awk '{ print tolower($1) }')"
    else
        echo "Error: Neither sha256sum nor shasum found; cannot verify checksum." >&2
        echo "Install coreutils/sha256sum or pass --skip-checksum to override." >&2
        exit 1
    fi
    if [[ "$actual_hash" != "$expected_hash" ]]; then
        echo "Error: SHA-256 checksum mismatch for ${ARCHIVE}!" >&2
        echo "  Expected: ${expected_hash}" >&2
        echo "  Actual:   ${actual_hash}" >&2
        exit 1
    fi
fi

echo "Extracting ${ARCHIVE}..."
tar -xzf "$ARCHIVE_PATH" -C "$WORK_DIR"

STAGE_DIR="$(find "$WORK_DIR" -mindepth 1 -maxdepth 1 -type d -name 'smaxplus-*' | head -n 1)"
if [[ -z "$STAGE_DIR" || ! -f "${STAGE_DIR}/usr/bin/smaxplus" ]]; then
    echo "Error: Unexpected archive layout; could not find usr/bin/smaxplus." >&2
    exit 1
fi

echo "Installing SMaxPlus ${VERSION} to ${PREFIX}..."
$SUDO install -Dm755 "${STAGE_DIR}/usr/bin/smaxplus" "${PREFIX}/bin/smaxplus"

if [[ -f "${STAGE_DIR}/usr/share/applications/dk.insanitysmp.smaxplus.desktop" ]]; then
    DESKTOP_TMP="${WORK_DIR}/dk.insanitysmp.smaxplus.desktop"
    if [[ "$PREFIX" != "/usr" && "$PREFIX" != "/usr/local" ]]; then
        rewrite_desktop_exec \
            "${STAGE_DIR}/usr/share/applications/dk.insanitysmp.smaxplus.desktop" \
            "$DESKTOP_TMP" \
            "${PREFIX%/}/bin/smaxplus"
    else
        cp "${STAGE_DIR}/usr/share/applications/dk.insanitysmp.smaxplus.desktop" "$DESKTOP_TMP"
    fi
    $SUDO install -Dm644 "$DESKTOP_TMP" "${PREFIX}/share/applications/dk.insanitysmp.smaxplus.desktop"
fi

if [[ -f "${STAGE_DIR}/usr/share/metainfo/dk.insanitysmp.smaxplus.metainfo.xml" ]]; then
    $SUDO install -Dm644 "${STAGE_DIR}/usr/share/metainfo/dk.insanitysmp.smaxplus.metainfo.xml" \
        "${PREFIX}/share/metainfo/dk.insanitysmp.smaxplus.metainfo.xml"
fi

if [[ -f "${STAGE_DIR}/usr/share/mime/packages/dk.insanitysmp.smaxplus.xml" ]]; then
    $SUDO install -Dm644 "${STAGE_DIR}/usr/share/mime/packages/dk.insanitysmp.smaxplus.xml" \
        "${PREFIX}/share/mime/packages/dk.insanitysmp.smaxplus.xml"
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
    echo "Open SMaxPlus Settings to install missing tools or set their paths."
fi
