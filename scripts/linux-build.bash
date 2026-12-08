#!/bin/bash
set -euo pipefail

SCRIPT_DIR="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
if [[ -f "${SCRIPT_DIR}/CMakeLists.txt" ]]; then
    SOURCE_DIR="${SCRIPT_DIR}"
elif [[ -f "${SCRIPT_DIR}/../CMakeLists.txt" ]]; then
    SOURCE_DIR="$(cd -- "${SCRIPT_DIR}/.." && pwd)"
else
    printf 'ERROR: could not locate the XLuke44 Prismlauncher source root (CMakeLists.txt).\n' >&2
    exit 1
fi

if [[ -z "${JAVA_HOME:-}" ]]; then
    JAVAC_PATH="$(command -v javac || true)"
    if [[ -n "${JAVAC_PATH}" ]]; then
        JAVA_HOME="$(cd -- "$(dirname -- "$(readlink -f -- "${JAVAC_PATH}")")/.." && pwd)"
    fi
fi
if [[ -z "${JAVA_HOME:-}" ]]; then
    printf 'ERROR: a JDK is required. Set JAVA_HOME or make javac available on PATH.\n' >&2
    exit 1
fi

BUILD_DIR="${SOURCE_DIR}/build-linux-portable"
DIST_DIR="${SOURCE_DIR}/dist/linux-portable"
PROJECT_VERSION="$(sed -nE 's/^project\(Launcher VERSION ([0-9]+\.[0-9]+\.[0-9]+\.[0-9]+)\).*/\1/p' "${SOURCE_DIR}/CMakeLists.txt" | head -n 1)"
if [[ -z "${PROJECT_VERSION}" ]]; then
    printf 'ERROR: could not determine the project version from CMakeLists.txt.\n' >&2
    exit 1
fi
ARCHIVE="${SOURCE_DIR}/XLuke44s-Prismlauncher-${PROJECT_VERSION}-linux-portable.tar.gz"

for tool in java javac jar; do
    if [[ ! -x "${JAVA_HOME}/bin/${tool}" ]]; then
        printf 'ERROR: required build-time Java tool is missing or not executable: %s\n' "${JAVA_HOME}/bin/${tool}" >&2
        exit 1
    fi
done

JAVA_VERSION="$("${JAVA_HOME}/bin/javac" -version 2>&1)"
if [[ "${JAVA_VERSION}" != "javac 1.8"* ]]; then
    printf 'ERROR: this release build requires JDK 8; found %s. Set JAVA_HOME to a JDK 8 installation.\n' "${JAVA_VERSION}" >&2
    exit 1
fi

for tool in cmake ninja tar nproc ldd readelf awk find sort cp; do
    if ! command -v "${tool}" >/dev/null 2>&1; then
        printf 'ERROR: required build tool is missing: %s\n' "${tool}" >&2
        exit 1
    fi
done

export JAVA_HOME
export PATH="${JAVA_HOME}/bin:${PATH}"

CURRENT_EPOCH="$(date +%s)"
while IFS= read -r -d '' cmake_input; do
    touch -- "${cmake_input}"
done < <(find "${SOURCE_DIR}" -type f \
    \( -name 'CMakeLists.txt' -o -name '*.cmake' -o -name '*.cmake.in' -o -name '*.cmakein' \) \
    -newermt "@${CURRENT_EPOCH}" -print0)
rm -rf "${BUILD_DIR}" "${DIST_DIR}"
find "${SOURCE_DIR}" -maxdepth 1 -type f -name 'XLuke44s-Prismlauncher-*-linux-portable.tar.gz' -delete
mkdir -p "${DIST_DIR}"

cmake -S "${SOURCE_DIR}" -B "${BUILD_DIR}" -G Ninja \
    -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_INSTALL_PREFIX="${DIST_DIR}" \
    -DJava_JAVA_EXECUTABLE="${JAVA_HOME}/bin/java" \
    -DJava_JAVAC_EXECUTABLE="${JAVA_HOME}/bin/javac" \
    -DJava_JAR_EXECUTABLE="${JAVA_HOME}/bin/jar" \
    -DLauncher_QT_VERSION_MAJOR=5 \
    -DLauncher_BUILD_PLATFORM=linux-portable \
    -DLauncher_APP_BINARY_NAME=xluke44s-prismlauncher \
    -DLauncher_FORCE_BUNDLED_LIBS=ON \
    -DINSTALL_BUNDLE=full

cmake --build "${BUILD_DIR}" --parallel "$(nproc)"
cmake --install "${BUILD_DIR}"
cmake --install "${BUILD_DIR}" --component portable

LIB_DIR="${DIST_DIR}/lib"
if [[ -d "${DIST_DIR}/lib64" ]]; then
    LIB_DIR="${DIST_DIR}/lib64"
fi
mkdir -p "${LIB_DIR}"

is_base_os_library() {
    local name="$(basename -- "$1")"
    case "${name}" in
        linux-vdso*|ld-linux*|ld-musl*|libc.so.*|libm.so.*|libpthread.so.*|libdl.so.*|librt.so.*|libresolv.so.*|libnss_*.so*|libutil.so.*|libanl.so.*|libthread_db.so.*|libBrokenLocale.so.*|libGL.so*|libEGL.so*|libGLX.so*|libOpenGL.so*|libGLdispatch.so*|libgbm.so*|libdrm.so*)
            return 0
            ;;
        *)
            return 1
            ;;
    esac
}

copy_runtime_dependency() {
    local dependency="$1"
    local resolved destination
    if [[ ! -r "${dependency}" ]] || is_base_os_library "${dependency}"; then
        return 0
    fi
    resolved="$(readlink -f -- "${dependency}")"
    if [[ -z "${resolved}" || ! -r "${resolved}" ]]; then
        return 0
    fi
    destination="${LIB_DIR}/$(basename -- "${dependency}")"
    if [[ ! -e "${destination}" ]]; then
        cp -L -- "${resolved}" "${destination}"
    fi
}

copy_ldd_dependencies() {
    local candidate="$1"
    local dependency
    while IFS= read -r dependency; do
        [[ -n "${dependency}" ]] && copy_runtime_dependency "${dependency}"
    done < <(ldd "${candidate}" 2>/dev/null | awk '$2 == "=>" && $3 ~ /^\// { print $3 } $1 ~ /^\// { print $1 }')
}

for pass in 1 2 3 4 5 6 7 8; do
    before="$(find "${LIB_DIR}" -maxdepth 1 -type f | wc -l)"
    while IFS= read -r -d '' candidate; do
        copy_ldd_dependencies "${candidate}"
    done < <(find "${DIST_DIR}/bin" "${LIB_DIR}" "${DIST_DIR}/plugins" -type f \
        \( -perm /111 -o -name '*.so' -o -name '*.so.*' \) -print0 2>/dev/null)
    after="$(find "${LIB_DIR}" -maxdepth 1 -type f | wc -l)"
    if [[ "${before}" == "${after}" ]]; then
        break
    fi
done

if command -v ldconfig >/dev/null 2>&1; then
    for soname in libssl.so.3 libcrypto.so.3 libssl.so.1.1 libcrypto.so.1.1 libssl.so.1.0.2 libcrypto.so.1.0.2 libbz2.so.1.0; do
        resolved="$(ldconfig -p 2>/dev/null | awk -v soname="${soname}" '$1 == soname { print $NF; exit }')"
        if [[ -n "${resolved}" && -r "${resolved}" ]]; then
            cp -L -- "${resolved}" "${LIB_DIR}/${soname}"
        fi
    done
fi

export LD_LIBRARY_PATH="${LIB_DIR}"
missing_dependencies=""
while IFS= read -r -d '' candidate; do
    missing="$(ldd "${candidate}" 2>/dev/null | awk '/not found/ { print $1 }')"
    if [[ -n "${missing}" ]]; then
        missing_dependencies+="${candidate}: ${missing}"$'\n'
    fi
done < <(find "${DIST_DIR}/bin" "${LIB_DIR}" "${DIST_DIR}/plugins" -type f \
    \( -perm /111 -o -name '*.so' -o -name '*.so.*' \) -print0 2>/dev/null)
if [[ -n "${missing_dependencies}" ]]; then
    printf 'ERROR: portable runtime dependency closure is incomplete:\n%s' "${missing_dependencies}" >&2
    exit 1
fi

cat > "${DIST_DIR}/README-linux-portable.txt" <<'PORTABLE_README'
XLuke44's Prism Launcher — Linux portable release

Extract the archive to any writable directory and run the launcher script in the extracted directory. No installation step, package manager, or library-path configuration is required.

The portable distribution contains the launcher libraries, Qt runtime, Qt plugins, and the non-base shared-library dependencies detected during packaging. The launcher script loads libraries and Qt plugins from this distribution and does not append host LD_LIBRARY_PATH or Qt plugin paths.

Unavoidable host requirements:
- A Linux kernel and ELF dynamic loader compatible with the glibc ABI used to build this release. glibc itself is not bundled because replacing the host C library and dynamic loader is not a safe application-level deployment strategy.
- An active graphical session and its display-server connection (X11 or Wayland, depending on the Qt platform plugin selected by the system environment).
- A compatible system graphics driver and its kernel interface for hardware-accelerated rendering. Vendor GPU drivers are not bundled.
- The host certificate-authority trust store for validating HTTPS server certificates.

The launcher bundles application-level runtime libraries and does not require users to install Qt, OpenSSL, bzip2, or other application dependencies separately.
PORTABLE_README

find "${DIST_DIR}" -type f ! -name manifest.txt -printf '%P\n' | sort > "${DIST_DIR}/manifest.txt"

tar --sort=name --owner=0 --group=0 --numeric-owner -czf "${ARCHIVE}" \
    -C "${SOURCE_DIR}/dist" linux-portable

printf '\nLinux Portable package created: %s\n' "${ARCHIVE}"
