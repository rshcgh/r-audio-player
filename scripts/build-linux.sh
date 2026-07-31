set -eu
INSTALL_DEPS=0
NO_AUTO_DEPS=0
BOOTSTRAP_VCPKG=0
for arg in "$@"; do
    case "$arg" in
        --install-deps) INSTALL_DEPS=1 ;;
        --no-auto-deps) NO_AUTO_DEPS=1 ;;
        --bootstrap-vcpkg) BOOTSTRAP_VCPKG=1 ;;
        *) echo "unknown option: $arg" >&2; exit 2 ;;
    esac
done
SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd "$SCRIPT_DIR/.." && pwd)"
cd "$REPO_ROOT"
missing_deps() {
    triplet_root="$REPO_ROOT/vcpkg_installed/x64-linux"
    missing=""
    if [ ! -f "$triplet_root/share/taglib/TagLibConfig.cmake" ] && [ ! -f "$triplet_root/share/taglib/taglib-config.cmake" ] && [ ! -f "$triplet_root/share/TagLib/TagLibConfig.cmake" ]; then
        missing="$missing taglib"
    fi
    if [ ! -f "$triplet_root/include/zlib.h" ]; then
        missing="$missing zlib"
    fi
    if [ ! -f "$triplet_root/include/miniaudio.h" ]; then
        missing="$missing miniaudio"
    fi
    if [ ! -f "$triplet_root/include/libavformat/avformat.h" ]; then
        missing="$missing ffmpeg"
    fi
    echo "$missing"
}
if [ -z "${VCPKG_ROOT:-}" ]; then
    export VCPKG_ROOT="$HOME/vcpkg"
fi
if [ ! -d "$VCPKG_ROOT" ]; then
    if [ "$INSTALL_DEPS" -eq 0 ] && [ "$BOOTSTRAP_VCPKG" -eq 0 ]; then
        echo "vcpkg_root wasn't found; run ./scripts/build-linux.sh --install-deps once or set vcpkg_root to an existing vcpkg checkout" >&2
        exit 1
    fi
    git clone https://github.com/microsoft/vcpkg "$VCPKG_ROOT"
fi
if [ ! -x "$VCPKG_ROOT/vcpkg" ]; then
    if [ "$INSTALL_DEPS" -eq 0 ] && [ "$BOOTSTRAP_VCPKG" -eq 0 ]; then
        echo "vcpkg isn't bootstrapped; run ./scripts/build-linux.sh --install-deps once" >&2
        exit 1
    fi
    "$VCPKG_ROOT/bootstrap-vcpkg.sh"
fi
if [ -z "${VCPKG_DEFAULT_BINARY_CACHE:-}" ]; then
    export VCPKG_DEFAULT_BINARY_CACHE="$HOME/.cache/vcpkg/archives"
fi
MISSING="$(missing_deps)"
if [ "$INSTALL_DEPS" -eq 1 ] || { [ -n "$MISSING" ] && [ "$NO_AUTO_DEPS" -eq 0 ]; }; then
    if [ -n "$MISSING" ]; then
        echo "installing missing vcpkg dependencies:$MISSING"
    else
        echo "checking vcpkg dependencies"
    fi
    "$VCPKG_ROOT/vcpkg" install --triplet x64-linux --x-manifest-root="$REPO_ROOT" --x-install-root="$REPO_ROOT/vcpkg_installed"
    MISSING="$(missing_deps)"
fi
if [ -n "$MISSING" ]; then
    echo "missing vcpkg dependencies:$MISSING; run ./scripts/build-linux.sh --install-deps once, already-installed packages are reused from vcpkg_installed & the binary cache" >&2
    exit 1
fi
cmake --preset linux-ninja-vcpkg -DVCPKG_MANIFEST_INSTALL=OFF -DCMAKE_DISABLE_FIND_PACKAGE_WrapVulkanHeaders=ON -Wno-author -Wno-unused-cli
cmake --build --preset linux-ninja-vcpkg
