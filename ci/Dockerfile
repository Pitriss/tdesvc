ARG BASE_IMAGE=debian:13
FROM ${BASE_IMAGE} AS runtime
ARG TDE_SUITE=
ARG TDE_MIRROR=http://mirror.ppa.trinitydesktop.org/trinity/deb
LABEL org.opencontainers.image.source="https://github.com/Pitriss/tdesvc"
ENV DEBIAN_FRONTEND=noninteractive
RUN apt-get update && apt-get install -y --no-install-recommends ca-certificates curl gnupg util-linux && rm -rf /var/lib/apt/lists/*
# TDE R14.2 development packages are in the preliminary testing builds (PTB).
# Bootstrap only the official archive key, pinned by its full fingerprint.
# The upstream APT redirector may use HTTP; Release signatures and package
# hashes remain mandatory, scoped to this key via signed-by.
RUN set -eu; if [ -n "$TDE_SUITE" ]; then \
      case "$TDE_SUITE" in trixie|excalibur) ;; *) exit 2 ;; esac; \
      fingerprint=D6D6FAA25E9A3E4ECD9FBDBEC93AF1698685AD8B; \
      keyhome=$(mktemp -d); \
      curl --fail --location --retry 3 --connect-timeout 20 --max-time 120 --proto '=https' --proto-redir '=https' "https://keyserver.ubuntu.com/pks/lookup?op=get&search=0x${fingerprint}" -o "$keyhome/archive.asc"; \
      gpg --batch --homedir "$keyhome" --import-options import-minimal --import "$keyhome/archive.asc"; \
      gpg --batch --homedir "$keyhome" --with-colons --list-keys "$fingerprint" > "$keyhome/fingerprints"; \
      test "$(awk -F: '$1=="pub"{p=1;next} p && $1=="fpr"{print $10;p=0}' "$keyhome/fingerprints")" = "$fingerprint"; \
      gpg --batch --homedir "$keyhome" --export-options export-minimal --export "$fingerprint" > /usr/share/keyrings/tdesvc-trinity.gpg; \
      test -s /usr/share/keyrings/tdesvc-trinity.gpg; \
      chmod 0644 /usr/share/keyrings/tdesvc-trinity.gpg; \
      rm -rf "$keyhome"; \
      printf 'deb [signed-by=/usr/share/keyrings/tdesvc-trinity.gpg] %s/trinity-testing %s deps main\n' "$TDE_MIRROR" "$TDE_SUITE" > /etc/apt/sources.list.d/tde.list; \
    fi
ENV PATH=/opt/trinity/bin:${PATH}
WORKDIR /src

# Default stage: build tools. The runtime stage intentionally has no TDE
# development packages or application libraries that could mask missing Depends.
FROM runtime AS build
ARG TDE_SUITE=
RUN set -eu; apt-get -o Acquire::Retries=3 update; \
    apt-get install -y --no-install-recommends build-essential cmake pkg-config dpkg-dev file python3 bash procps xvfb libx11-6 libxtst6 libsm-dev libice-dev libxcb1-dev ccache; \
    if [ -n "$TDE_SUITE" ]; then \
      apt-get install -y --no-install-recommends libtqt3-mt-dev libtqt3-headers tqt3-dev-tools tdelibs14-trinity-dev tde-cmake; \
    fi; \
    rm -rf /var/lib/apt/lists/*
