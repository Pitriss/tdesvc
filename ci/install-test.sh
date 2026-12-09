#!/usr/bin/env bash
# Run only in a disposable runtime container. Install the exact candidate,
# without development packages, then exercise the installed binaries as a user.
set -euo pipefail
package=${1:?usage: ci/install-test.sh DEB VERSION ARCH}
version=${2:?missing version}
arch=${3:?missing architecture}
[[ $(id -u) == 0 ]]
[[ $(dpkg --print-architecture) == "$arch" ]]
[[ $(dpkg-deb -f "$package" Package) == tde-services ]]
[[ $(dpkg-deb -f "$package" Version) == "$version" ]]
[[ $(dpkg-deb -f "$package" Architecture) == "$arch" ]]
# A clean runtime base must not already have the package installed.
if [[ $(dpkg-query -W -f='${db:Status-Status}' tde-services 2>/dev/null || true) == installed ]]; then
    echo 'Runtime image already contains tde-services.' >&2
    exit 1
fi
apt-get -o Acquire::Retries=3 update
apt-get install -y --no-install-recommends "$package"
[[ $(dpkg-query -W -f='${db:Status-Status} ${Version} ${Architecture}' tde-services) == "installed $version $arch" ]]

files=$(dpkg-query -L tde-services)
kcm=$(grep -E '/kcm_tdeservices\.so$' <<< "$files")
[[ -f "$kcm" && -f "${kcm%.so}.la" ]]
[[ -f /opt/trinity/share/applications/tde/kcm_tdeservices.desktop ]]
for binary in /usr/bin/tdesvc /usr/bin/tde-servicesd /usr/bin/tde-services-gui "$kcm"; do
    [[ -f "$binary" ]]
    echo "=== ABI: $binary ==="
    report=$(LC_ALL=C runuser -u nobody -- ldd -r "$binary" 2>&1) || { printf '%s\n' "$report" >&2; exit 1; }
    printf '%s\n' "$report"
    if grep -Ei 'not found|undefined symbol|not a dynamic executable' <<< "$report"; then
        echo "Unresolved dependency or symbol in $binary" >&2
        exit 1
    fi
done

home=$(mktemp -d)
trap 'rm -rf -- "$home"' EXIT
install -d -m 0700 -o nobody -g "$(id -gn nobody)" "$home/run"
chown nobody:"$(id -gn nobody)" "$home"
# Isolated standalone IPC smoke test. Never start a real desktop session here.
runuser -u nobody -- env -u DISPLAY -u SESSION_MANAGER HOME="$home" XDG_CONFIG_HOME="$home/cfg" XDG_STATE_HOME="$home/state" XDG_RUNTIME_DIR="$home/run" timeout 30 bash -euo pipefail -c '
    [[ $(id -u) != 0 ]]
    [[ $(tdesvc --version) == "tdesvc $1" ]]
    [[ $(tde-servicesd --version) == "tde-servicesd $1" ]]
    tdesvc new smoke
    tde-servicesd --standalone &
    daemon=$!
    trap '\''kill "$daemon" 2>/dev/null || true; wait "$daemon" || true'\'' EXIT
    ready=false
    for ((i=0;i<50;i++)); do
        if status=$(tdesvc daemon-status 2>/dev/null) && grep -qx "state=ready" <<< "$status"; then
            ready=true
            break
        fi
        sleep 0.1
    done
    [[ $ready == true ]]
    tdesvc list
    tdesvc status smoke
    tdesvc shutdown
    wait "$daemon"
    trap - EXIT
' smoke "$version"
echo "Runtime compatibility passed: $(. /etc/os-release; printf '%s' "$PRETTY_NAME") / $arch"
