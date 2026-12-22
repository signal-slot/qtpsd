#!/usr/bin/env bash
# Installs the toolchain of the headless React Native capture
# (scripts/reactnative2png.sh) outside the source tree:
#
#   <home>/node-<version>-linux-<arch>/   Node.js from nodejs.org (only when the
#                                         host has no node >= 22.12)
#   <home>/app/node_modules/             npm packages pinned by package-lock.json
#   <home>/browsers/                     chrome-headless-shell (the build that
#                                         the pinned puppeteer-core expects)
#   <home>/env.sh                        RN_CAPTURE_* variables for the capture
#
# <home> is $REACTNATIVE_CAPTURE_HOME, else $CONNECTED_DEPS_DIR/reactnative_capture,
# else <repo>/build/reactnative_capture. Idempotent: every step is skipped when
# its result is already there (the npm step when the lockfile did not change).
set -euo pipefail

script_dir="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
repo_root="$(cd -- "${script_dir}/../.." && pwd)"

if [[ -n "${REACTNATIVE_CAPTURE_HOME:-}" ]]; then
  home="${REACTNATIVE_CAPTURE_HOME}"
elif [[ -n "${CONNECTED_DEPS_DIR:-}" ]]; then
  home="${CONNECTED_DEPS_DIR}/reactnative_capture"
else
  home="${repo_root}/build/reactnative_capture"
fi
mkdir -p "${home}"
home="$(cd -- "${home}" && pwd)"

node_version="v24.24.0"   # Node.js LTS used when the host has no suitable node
tmp_root="${TMPDIR:-${home}}"

log() { echo "== reactnative_capture: $*" >&2; }

# ---- node --------------------------------------------------------------------
node_ok() {  # node_ok <node binary>: version >= 22.12
  local v
  v="$("$1" -p 'process.versions.node' 2>/dev/null)" || return 1
  local major="${v%%.*}" rest="${v#*.}"
  local minor="${rest%%.*}"
  (( major > 22 || (major == 22 && minor >= 12) ))
}

node_bin=""
if [[ -n "${RN_CAPTURE_NODE:-}" ]] && node_ok "${RN_CAPTURE_NODE}"; then
  node_bin="${RN_CAPTURE_NODE}"
else
  case "$(uname -m)" in
    x86_64) arch=x64 ;;
    aarch64|arm64) arch=arm64 ;;
    *) echo "unsupported architecture: $(uname -m)" >&2; exit 1 ;;
  esac
  node_dir="${home}/node-${node_version}-linux-${arch}"
  if [[ -x "${node_dir}/bin/node" ]] && node_ok "${node_dir}/bin/node"; then
    node_bin="${node_dir}/bin/node"
  elif command -v node >/dev/null 2>&1 && command -v npm >/dev/null 2>&1 && node_ok "$(command -v node)"; then
    node_bin="$(command -v node)"
  else
    log "downloading Node.js ${node_version} (linux-${arch}) into ${home}"
    dl="$(mktemp -d "${tmp_root}/rn-node-XXXXXX")"
    tarball="node-${node_version}-linux-${arch}.tar.xz"
    curl -fsSL -o "${dl}/${tarball}" "https://nodejs.org/dist/${node_version}/${tarball}"
    curl -fsSL -o "${dl}/SHASUMS256.txt" "https://nodejs.org/dist/${node_version}/SHASUMS256.txt"
    (cd "${dl}" && grep " ${tarball}\$" SHASUMS256.txt | sha256sum -c --status) \
      || { echo "checksum mismatch for ${tarball}" >&2; rm -rf "${dl}"; exit 1; }
    rm -rf "${node_dir}.partial"
    mkdir -p "${node_dir}.partial"
    tar -xJf "${dl}/${tarball}" -C "${node_dir}.partial" --strip-components=1
    rm -rf "${node_dir}"
    mv "${node_dir}.partial" "${node_dir}"
    rm -rf "${dl}"
    node_bin="${node_dir}/bin/node"
  fi
fi
node_bin_dir="$(dirname -- "${node_bin}")"
export PATH="${node_bin_dir}:${PATH}"
log "node $("${node_bin}" --version) (${node_bin})"

# ---- npm packages (pinned by the lockfile) -----------------------------------
app="${home}/app"
mkdir -p "${app}"
stamp="${app}/.lock.sha256"
want="$(cat "${script_dir}/package.json" "${script_dir}/package-lock.json" "${script_dir}/.npmrc" | sha256sum | cut -d' ' -f1)"
if [[ ! -d "${app}/node_modules" || ! -f "${stamp}" || "$(cat "${stamp}")" != "${want}" ]]; then
  log "npm ci into ${app}"
  # .npmrc: legacy-peer-deps, so react-native-svg's peer react-native (the
  # native package) is not installed; it is aliased to react-native-web.
  cp "${script_dir}/package.json" "${script_dir}/package-lock.json" "${script_dir}/.npmrc" "${app}/"
  rm -f "${stamp}"
  (cd "${app}" && npm_config_cache="${home}/npm-cache" npm ci --ignore-scripts --no-audit --no-fund --loglevel=error)
  echo "${want}" > "${stamp}"
fi

# ---- chrome-headless-shell -----------------------------------------------------
browsers="${home}/browsers"
build_id="$(cd "${app}" && "${node_bin}" --input-type=module -e \
  "import { PUPPETEER_REVISIONS } from 'puppeteer-core/internal/revisions.js'; console.log(PUPPETEER_REVISIONS['chrome-headless-shell'])")"
chrome="$(cd "${app}" && "${node_bin}" --input-type=module -e \
  "import { computeExecutablePath } from '@puppeteer/browsers'; console.log(computeExecutablePath({ browser: 'chrome-headless-shell', buildId: '${build_id}', cacheDir: '${browsers}' }))")"
if [[ ! -x "${chrome}" ]]; then
  log "installing chrome-headless-shell ${build_id} into ${browsers}"
  (cd "${app}" && "${node_bin}" --input-type=module -e \
    "import { install } from '@puppeteer/browsers'; await install({ browser: 'chrome-headless-shell', buildId: '${build_id}', cacheDir: '${browsers}' })" >&2)
fi
[[ -x "${chrome}" ]] || { echo "chrome-headless-shell is missing after install: ${chrome}" >&2; exit 1; }

# ---- shared libraries chrome-headless-shell needs ------------------------------
# A minimal image may lack some of them (alsa, atk, at-spi, nss, ...). Without
# root they are fetched as the distribution's own packages (apt-get download)
# and unpacked under <home>/syslibs, which the capture puts on LD_LIBRARY_PATH.
syslibs="${home}/syslibs"
syslib_path() {
  local d p=""
  for d in "${syslibs}"/root/usr/lib/*-linux-gnu "${syslibs}"/root/lib/*-linux-gnu; do
    [[ -d "$d" ]] && p="${p:+${p}:}${d}"
  done
  echo "${p}"
}
missing_libs() {
  LD_LIBRARY_PATH="$(syslib_path)${LD_LIBRARY_PATH:+:${LD_LIBRARY_PATH}}" ldd "${chrome}" 2>/dev/null \
    | awk '/not found/ { print $1 }' | sort -u
}
package_for() {  # soname -> candidate Debian/Ubuntu package names
  case "$1" in
    libasound.so.2) echo libasound2t64 libasound2 ;;
    libatk-1.0.so.0) echo libatk1.0-0t64 libatk1.0-0 ;;
    libatk-bridge-2.0.so.0) echo libatk-bridge2.0-0t64 libatk-bridge2.0-0 ;;
    libatspi.so.0) echo libatspi2.0-0t64 libatspi2.0-0 ;;
    libcups.so.2) echo libcups2t64 libcups2 ;;
    libnss3.so|libnssutil3.so|libsmime3.so) echo libnss3 ;;
    libnspr4.so|libplc4.so|libplds4.so) echo libnspr4 ;;
    libgbm.so.1) echo libgbm1 ;;
    libdrm.so.2) echo libdrm2 ;;
    libxkbcommon.so.0) echo libxkbcommon0 ;;
    libXcomposite.so.1) echo libxcomposite1 ;;
    libXdamage.so.1) echo libxdamage1 ;;
    libXfixes.so.3) echo libxfixes3 ;;
    libXrandr.so.2) echo libxrandr2 ;;
    libXext.so.6) echo libxext6 ;;
    libX11.so.6) echo libx11-6 ;;
    libXRes.so.1) echo libxres1 ;;
    libXi.so.6) echo libxi6 ;;
    libXtst.so.6) echo libxtst6 ;;
    libxcb.so.1) echo libxcb1 ;;
    libpango-1.0.so.0) echo libpango-1.0-0 ;;
    libcairo.so.2) echo libcairo2 ;;
    libdbus-1.so.3) echo libdbus-1-3 ;;
    libexpat.so.1) echo libexpat1 ;;
    libglib-2.0.so.0|libgobject-2.0.so.0|libgio-2.0.so.0) echo libglib2.0-0t64 libglib2.0-0 ;;
  esac
}
for _round in 1 2 3; do
  libs="$(missing_libs)"
  [[ -n "${libs}" ]] || break
  command -v apt-get >/dev/null 2>&1 && command -v dpkg-deb >/dev/null 2>&1 || break
  mkdir -p "${syslibs}/debs" "${syslibs}/root"
  fetched=0
  for so in ${libs}; do
    for pkg in $(package_for "${so}"); do
      if (cd "${syslibs}/debs" && apt-get download "${pkg}" >/dev/null 2>&1); then
        log "fetched ${pkg} (${so}) into ${syslibs}"
        fetched=1
        break
      fi
    done
  done
  [[ "${fetched}" == 1 ]] || break
  for deb in "${syslibs}"/debs/*.deb; do dpkg-deb -x "${deb}" "${syslibs}/root"; done
done
libs="$(missing_libs | tr '\n' ' ')"
if [[ -n "${libs// /}" ]]; then
  echo "chrome-headless-shell needs shared libraries this host lacks: ${libs}" >&2
  echo "(install them with the system package manager; apt-get download could not provide them)" >&2
  exit 1
fi

cat > "${home}/env.sh" <<EOF
# Written by tools/reactnative_capture/prepare.sh
export RN_CAPTURE_HOME='${home}'
export RN_CAPTURE_NODE='${node_bin}'
export RN_CAPTURE_CHROME='${chrome}'
export RN_CAPTURE_LD_LIBRARY_PATH='$(syslib_path)'
EOF
log "ready: ${home}/env.sh (chrome-headless-shell ${build_id})"
