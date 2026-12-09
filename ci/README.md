# CI and release workflow

The GitHub workflow builds the following targets on native amd64 or arm64
runners, using containers so that the package dependencies match the target OS.

| Target | Base | Architecture | Release gate |
| --- | --- | --- | --- |
| debian13-core | Debian 13 | amd64 | required |
| debian13-tde | Debian 13 + TDE PTB | amd64 | required |
| devuan6-tde | Devuan 6 + TDE PTB | amd64 | required |
| devuan6-tde | Devuan 6 + TDE PTB | arm64 | experimental |

TDE uses the R14.2 development API. The upstream [Preliminary Testing Builds](https://wiki.trinitydesktop.org/Preliminary_Testing_Builds)
repository provides Trixie and Excalibur packages. These are rolling builds, not
an immutable snapshot. The dependency image is cached in GHCR with a tag derived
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

The DEB assets have target-specific filenames but retain the normal internal
package name `tde-services` and project version. Install only the variant
appropriate for your system. The core and GUI variants are alternatives, not
co-installable packages.

## Publishing

Historical tags v0.1.0 through v0.6.1 are reconstructed source snapshots and
predate CI; pushing these tags does not rebuild or publish them. A push to
main runs CI and uploads packages as Actions artifacts. Future version tags
contain the workflow and automatically publish a GitHub Release only when all
required builds and tests pass. The experimental arm64 build is not a release
gate. Release assets include SHA256SUMS. Existing releases are never silently
replaced.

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
