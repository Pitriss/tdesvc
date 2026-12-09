#!/bin/bash
set -euo pipefail

root=$(cd "$(dirname "$0")/.." && pwd)
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
mkdir -p "$tmp/config/tde-services/services" "$tmp/bin" "$tmp/extra-dir"
touch "$tmp/config/tde-services/services/alpha.service" \
      "$tmp/config/tde-services/services/beta.service" \
      "$tmp/config/tde-services/services/worker-1.service" \
      "$tmp/config/tde-services/services/not a service.service"
export XDG_CONFIG_HOME="$tmp/config"
export TDESVC_COMPLETION_CALL_LOG="$tmp/tdesvc-calls"
cat > "$tmp/bin/tdesvc" <<'MOCK'
#!/bin/sh
printf '%s\n' "$*" >> "$TDESVC_COMPLETION_CALL_LOG"
exit 99
MOCK
chmod +x "$tmp/bin/tdesvc"
export PATH="$tmp/bin:$PATH"

_init_completion() {
    cur=${COMP_WORDS[COMP_CWORD]}
    prev=${COMP_WORDS[COMP_CWORD-1]:-}
    words=("${COMP_WORDS[@]}")
    cword=$COMP_CWORD
    return 0
}

source "$root/completions/tdesvc"
source "$root/completions/tde-services-session"

COMP_WORDS=(tdesvc sta)
COMP_CWORD=1
_tdesvc
[[ " ${COMPREPLY[*]} " == *" start "* ]]

COMP_WORDS=(tdesvc start a)
COMP_CWORD=2
_tdesvc
[[ " ${COMPREPLY[*]} " == *" alpha "* ]]
[[ " ${COMPREPLY[*]} " != *" beta "* ]]
[[ " ${COMPREPLY[*]} " != *" not "* ]]

COMP_WORDS=(tdesvc logs '')
COMP_CWORD=2
_tdesvc
[[ " ${COMPREPLY[*]} " == *" -f "* ]]
[[ " ${COMPREPLY[*]} " == *" worker-1 "* ]]

COMP_WORDS=(tdesvc logs -f w)
COMP_CWORD=3
_tdesvc
[[ " ${COMPREPLY[*]} " == *" worker-1 "* ]]

COMP_WORDS=(tdesvc import-environment PA)
COMP_CWORD=2
_tdesvc
[[ " ${COMPREPLY[*]} " == *" PATH "* ]]

COMP_WORDS=(tde-services-session i)
COMP_CWORD=1
_tde_services_session
[[ " ${COMPREPLY[*]} " == *" install "* ]]

COMP_WORDS=(tde-services-session res)
COMP_CWORD=1
_tde_services_session
[[ " ${COMPREPLY[*]} " == *" restart "* ]]
[[ " ${COMPREPLY[*]} " != *" remove "* ]]

COMP_WORDS=(tde-services-session install "$tmp/e")
COMP_CWORD=2
_tde_services_session
[[ " ${COMPREPLY[*]} " == *" $tmp/extra-dir "* ]]

[[ ! -e "$TDESVC_COMPLETION_CALL_LOG" ]]
printf 'bash completion tests passed\n'
