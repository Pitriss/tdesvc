# CI and release workflow

The workflow builds one GUI/KControl DEB per architecture on native Devuan
6 runners with TDE PTB, then verifies installation of the same bytes on
Devuan 6 and Debian 13. Both distributions share the Debian 13 runtime ABI,
but compatibility of the TDE runtime is a release gate rather than an
assumption. The Debian core build runs regression tests only.

| Target | Architecture | Purpose | Release gate |
| --- | --- | --- | --- |
| debian13-core | amd64 | Core build and tests (no DEB) | required |
| devuan6-tde | amd64 | Build GUI/KControl candidate | required |
| Devuan 6 and Debian 13 | amd64 | Install and verify the same candidate | required |
| devuan6-tde | arm64 | Build GUI/KControl candidate | experimental |
| Devuan 6 and Debian 13 | arm64 | Install and verify the same candidate | experimental |

TDE uses the R14.2 development API. The upstream [Preliminary Testing Builds](https://wiki.trinitydesktop.org/Preliminary_Testing_Builds)
repository provides Trixie and Excalibur packages. These are rolling builds, not
an immutable snapshot. Current TDE uses `tqt-mt.pc` (the separate `tqt.pc`
was removed with tqtinterface). The build dependency image is cached in GHCR with a tag derived
from the Dockerfile, base image, suite and target. On a cache miss the workflow builds the image;
trusted main/tag runs publish it, while pull requests never publish images.
Use the workflow's `rebuild_images` dispatch option on main to deliberately
refresh the rolling dependencies. The repository's Actions token must have
permission to publish its linked GHCR package. Docker Hub images are used for
Debian and Devuan. The required Devuan amd64 job uses the official image.
The experimental Devuan arm64 job uses the [community multiarch image](https://github.com/arfshl/devuan-docker)
pinned to a specific image index digest. The workflow explicitly requests the
native architecture and verifies both image metadata and the root filesystem
architecture before using or publishing a dependency image.
A new GHCR package may initially be private; its visibility can be adjusted
separately. The TDE archive key is fetched over HTTPS and verified against its
[official full fingerprint](https://wiki.trinitydesktop.org/Arch_Trinity_Repository_Installation_Instructions).
APT uses the documented PTB redirector with a repository-specific `signed-by`
keyring, retaining mandatory Release signature and package hash verification
even if the mirror transport is HTTP.

All builds and tests run as an ordinary user in an init-enabled container
(which reaps detached test processes). GUI builds additionally test KControl
metadata and inspect the resulting package for the GUI and KCM files. Xvfb
provides the isolated displays for integration tests. Compiler cache is kept
separately for each architecture and target. No root privileges are needed by
the installed supervisor.

Local container build example (amd64):

```sh
docker build --build-arg BASE_IMAGE=devuan/devuan:excalibur --build-arg TDE_SUITE=excalibur -t tdesvc-devuan6 -f ci/Dockerfile ci
docker run --rm --init --user "$(id -u):$(id -g)" -e HOME=/tmp -v "$PWD:/src" -w /src tdesvc-devuan6 bash ci/build.sh devuan6-tde
```

The release DEBs use the standard names `tde-services_VERSION_amd64.deb`
and `tde-services_VERSION_arm64.deb` without distribution suffixes. A candidate
is installed unchanged in clean runtime containers on both distributions
using APT with only declared runtime dependencies (no development packages
or recommends). The checks cover architecture, installed package metadata,
GUI/KControl files, dynamic-library relocation (`ldd -r`), and a standalone
supervisor/CLI smoke test under an unprivileged user. The candidate checksum
is checked after each installation test. Only a package that passes both
checks is uploaded as a `tdesvc-verified-*` artifact eligible for release.
These checks do not replace testing the actual GUI and tray behavior in TDE.

## Publishing

Historical tags v0.1.0 through v0.6.1 are reconstructed source snapshots and
predate CI; pushing these tags does not rebuild or publish them. A push to
main runs CI and uploads candidates and verified packages as Actions artifacts.
Future version tags contain the workflow and automatically publish a GitHub
Release only when the required core, amd64 build and amd64 compatibility tests
pass. The experimental arm64 build and compatibility checks do not block an
amd64 release; arm64 is included only if both installation tests pass. Release
assets include SHA256SUMS. Existing releases are never silently replaced.

To prepare the next release, on a clean main branch:

```sh
scripts/tdesvc-release prepare 0.6.2
```

Update CHANGELOG.md, test and review the changes, and commit them. Then:

```sh
scripts/tdesvc-release publish 0.6.2
```

The helper validates the version, requires a clean fast-forward main, creates
an annotated tag and atomically pushes main and the tag. It never force-pushes
or moves tags. If a push fails, inspect the remote and local tag before retrying.
The workflow is not a substitute for testing native TDE GUI behavior on a
real desktop session.
