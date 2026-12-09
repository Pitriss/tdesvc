ARG BASE_IMAGE=debian:13
FROM ${BASE_IMAGE}
ARG TDE_SUITE=
ARG TDE_MIRROR=https://mirror.ppa.trinitydesktop.org/trinity/deb
LABEL org.opencontainers.image.source="https://github.com/Pitriss/tdesvc"
ENV DEBIAN_FRONTEND=noninteractive
RUN apt-get update && apt-get install -y --no-install-recommends build-essential cmake pkg-config dpkg-dev python3 bash ca-certificates curl util-linux procps xvfb libx11-6 libxtst6 libsm-dev libice-dev libxcb1-dev ccache && rm -rf /var/lib/apt/lists/*
# TDE R14.2 development packages are in the preliminary testing builds (PTB).
# Use the official HTTPS keyring bootstrap and retain apt signature checks.
RUN if [ -n "$TDE_SUITE" ]; then \
      case "$TDE_SUITE" in trixie|excalibur) ;; *) exit 2 ;; esac; \
      curl --fail --location --retry 3 --proto '=https' --proto-redir '=https' "$TDE_MIRROR/trinity-keyring.deb" -o /tmp/trinity-keyring.deb && \
      dpkg -i /tmp/trinity-keyring.deb && \
      rm /tmp/trinity-keyring.deb && \
      printf 'deb %s/trinity-testing %s deps main\n' "$TDE_MIRROR" "$TDE_SUITE" > /etc/apt/sources.list.d/tde.list && \
      apt-get update && \
      apt-get install -y --no-install-recommends libtqt3-mt-dev libtqt3-headers tqt3-dev-tools tdelibs14-trinity-dev tde-cmake && \
      rm -rf /var/lib/apt/lists/*; \
    fi
ENV PATH=/opt/trinity/bin:${PATH}
WORKDIR /src
