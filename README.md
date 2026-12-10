# tde-services 0.6.2

User-level, session-bound service supervisor for Devuan Excalibur / Trinity
Desktop Environment (TDE). The supervisor and CLI are native C++17 programs
using Unix sockets, POSIX/Linux process groups and the X11 XSMP (libSM/ICE)
protocol. Version 0.4.0 adds explicit desktop-service metadata and a TDE-native
tray proxy based on `ksystraycmd`. No systemd, system init services, root
privileges at runtime or TQt libraries are required for the core.

## Build and install

```sh
sudo apt-get install build-essential cmake pkg-config libsm-dev libice-dev libxcb1-dev python3 xvfb
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j2
ctest --test-dir build --output-on-failure
(cd build && cpack -G DEB)
sudo apt install ./build/tde-services_0.6.2_amd64.deb
```

On architectures other than amd64 the package suffix changes. Alternatively,
`sudo cmake --install build --prefix /usr/local` installs without packaging.
The .deb does not register a system daemon or automatically modify anyone's
Autostart directory. The package uses the Debian 13 runtime ABI (Devuan 6 is
based on Debian 13); the 0.3.0 build and package were tested on Devuan 6 with TDE R14.2.0.
CI release candidates are built once per architecture on Devuan 6 and must
pass installation and ABI checks on both Devuan 6 and Debian 13 before
publication. See [CI and release workflow](ci/README.md).

## Activate in TDE (as the desktop user, never root)

From a terminal opened inside TDE:

```sh
printf 'DISPLAY=%s\nSESSION_MANAGER=%s\n' "$DISPLAY" "$SESSION_MANAGER"
tde-services-session start
tdesvc daemon-status
tdesvc list
```

Normal mode requires both variables and successful X11 and XSMP connections;
it deliberately does not silently fall back to an unbound daemon. If the TDE
terminal lacks SESSION_MANAGER, investigate session environment propagation
before enabling automatic startup. Use `--standalone` only for isolated tests.

Once the current session works, opt in to starting at subsequent logins:

```sh
tde-services-session install
```

This creates only `tde-services.desktop` in the user's TDE Autostart directory.
The default is `$TDEHOME/Autostart` (or `tde-config --localprefix`, then
`~/.trinity/Autostart`). For a customized TDE Autostart path, specify its actual
absolute directory as the second argument. `tde-services-session remove`
removes only this managed entry; it does not stop the current supervisor.
`tde-services-session start` is idempotent and records startup diagnostics in
`session.log` in the display's state directory (`tdesvc paths`). If the
supervisor is stopping, `start` waits for its daemon lock to be released and
then starts a replacement. A successful start requires `state=ready`.
The daemon can also be run directly in the foreground for debugging.

To restart the supervisor safely after upgrading its package:

```sh
tde-services-session restart
```

This requests shutdown, waits for service cleanup (up to 40 seconds for the
old daemon's lock), and starts the new supervisor. If none is running, it
simply starts one. Services enabled for autostart and their required
prerequisites are automatically started again; other manually started services
must be started manually. The helper
refuses to start or restart while the session is saving and does not kill a
stuck supervisor or delete its lock/socket. `flock` from util-linux is used
for lock checks. `tdesvc shutdown` itself remains asynchronous.

## First service

Starting the daemon creates private configuration, runtime and state directories.
Copy the harmless sample (does not autostart):

```sh
cfg=${XDG_CONFIG_HOME:-$HOME/.config}/tde-services/services
cp /usr/share/doc/tde-services/examples/session-probe.service "$cfg/"
tdesvc reload
tdesvc start session-probe
tdesvc status session-probe
tdesvc logs session-probe
tdesvc stop session-probe
```

`tdesvc enable session-probe` makes the service autostart at the next login;
`disable` reverses it. Neither implicitly starts or stops the service. Remove
any duplicate TDE Autostart entries for services you migrate. Service definitions
are in `${XDG_CONFIG_HOME:-$HOME/.config}/tde-services/services/*.service`.
The override is stored separately in `overrides/`, so the original definition
is not rewritten by enable/disable. To revert to a definition's default,
remove the corresponding override file manually while no conflicting operation
is in progress.

## Create a service definition

```sh
tdesvc new my-service
vim "${XDG_CONFIG_HOME:-$HOME/.config}/tde-services/services/my-service.service"
tdesvc reload
tdesvc start my-service
```

`new` works without a running supervisor and prints the path of the new file.
It creates a complete editable definition with `ExecStart=/bin/true` (a safe
no-op), `Restart=no` and `Autostart=false`. Replace the command before use.
Existing files are never overwritten. The command does not start, enable or
reload services; edit the definition first, then reload the running daemon.
Any existing enable/disable override for that name is left unchanged.

## Native TDE GUI and KControl module (optional)

Install the TQt3 and TDE development packages from your existing TDE repository.
On Devuan Excalibur with the current TDE development repository:

```sh
sudo apt-get install libtqt3-mt-dev libtqt3-headers tqt3-dev-tools tdelibs14-trinity-dev tde-cmake
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DBUILD_GUI=ON
cmake --build build -j2
ctest --test-dir build --output-on-failure
./build/tde-services-gui
```

After installing the generated DEB package, open the KControl module with
`tdecmshell kcm_tdeservices` or select **TDE Control Center → TDE Components →
User Services**.

The optional TDE build creates both the standalone `tde-services-gui` window and
a KControl module named **User Services** under **TDE Components**. The module
is registered as `kcm_tdeservices` and can be opened directly with
`tdecmshell kcm_tdeservices`. Both front ends embed the same
`ServiceManagerWidget`; there is only one implementation of the service list,
actions, editor and log view. The standalone window remains available as an
alternative. The KControl module adds separate tabs for the installed manuals:
`tdesvc(1)`, `tde-services-session(1)`, `tde-services-gui(1)`,
`tde-services.service(5)`, `tde-services-kcm(7)` and `tde-servicesd(8)`. It
renders the installed manual pages with `man -P cat`; install `man-db` if the
manual tabs report that the `man` command is unavailable. The KControl module
performs service actions immediately and has no deferred Apply/Reset settings.

The GUI runs as a regular client of the existing supervisor. It uses `tdesvc`
from PATH, so install the matching CLI before testing New/Remove. Its service
list and recent log snapshot (last 64 KiB of the current file) refresh every
1.5 seconds; Follow log can be disabled. The editor offers a structured Form
(General, Environment, Restart, Tray, Session, Logging and Dependencies) and a Source text
mode. The text editor offers context-sensitive section names, keys, choices,
defaults, existing service identifiers for `Requires` and `After`, and help; Ctrl+Space focuses the suggestions, and Enter or double
click inserts the selected suggestion. It does not guess the arguments of the
program in ExecStart. Source text highlights section headers, comments and
known/unknown directives using the TDE palette; the highlighting is not saved
into the service file. The General page provides a Browse button next to
ExecStart which replaces only the executable and preserves existing arguments.
The Tray page offers the native TDE icon chooser and a live icon preview.
The Dependencies page has editable lists and an Add service button for each
list. The Session page includes a bounded autostart delay.
Switching from text to Form requires valid INI; no edits
are discarded if validation fails. Form edits preserve untouched directives,
comments and ordering. The Tray page disables proxy-only controls outside proxy
mode; saving after leaving proxy mode removes its incompatible directives.
Next to WindowMatch, **Detect...** temporarily displays an X11 crosshair.
Click the desired application window to fill WindowClass, WindowInstance and
an escaped, anchored title regex. Escape, right click or a 30-second timeout
cancels without changes. Clear or edit WindowMatch for dynamically changing
titles. The picker never stores a transient XID or PID in the definition.
Editing uses the same INI parser and dependency-graph validation as the daemon
before atomically
replacing the definition. Save requests a reload, not a restart. If reload fails, the edited file remains
on disk and the old running definition is retained by the daemon until a
successful reload. The editor refuses oversized/non-UTF-8 files or detected
external changes. New creates a disabled no-op skeleton; select Edit to set
the actual command. **Duplicate...** copies a selected definition under a new
identifier, with its display Name changed to that identifier. **Import...**
can select an application from the real TDE menu, open a `.desktop` file, or
import a `.service` definition. Imports and duplicates open the editor for
review before creating a file; autostart defaults to false and runtime state,
logs and existing autostart overrides are not copied. Existing definitions are
never overwritten. Desktop import copies the program arguments, localized
Name and Comment, and optional working directory. File/URL field codes are
omitted (no input file); standalone `%i`, `%c`, `%k` and literal `%%` are
expanded. Unsupported shell syntax, embedded field codes, terminal, elevated
and D-Bus-activated launchers are rejected rather than silently converted.
The optional tray proxy uses the desktop icon; no window title is guessed.
Check the command's foreground behavior before starting it. **Export...**
copies the selected definition byte-for-byte, including Environment values,
to a new local `.service` file outside the active services directory. Export
never includes logs or overrides and refuses to overwrite an existing file.
Creation and export require a filesystem supporting atomic hard-link creation.
Removal requires confirmation and an inactive service.
Closing the GUI does not stop any service or the supervisor. There is no
new tray daemon or Autostart entry. Use `BUILD_GUI=OFF` (the default) for a
core-only build without TDE libraries.

## Bash completion

The package installs completion definitions for `tdesvc` and
`tde-services-session` in `/usr/share/bash-completion/completions/`. Install
Debian's `bash-completion` package to enable them in interactive Bash shells.
Service names are read directly from the user service-definition directory,
so completion also works when the supervisor is not running and never starts it. The `import-environment` command completes exported environment
variable names, and the session helper completes its `start`, `install` and
`remove` subcommands.

## CLI

```
tdesvc list
tdesvc daemon-status
tdesvc new SERVICE
tdesvc remove SERVICE
tdesvc start SERVICE
tdesvc stop SERVICE
tdesvc restart SERVICE
tdesvc status SERVICE
tdesvc enable SERVICE
tdesvc disable SERVICE
tdesvc logs SERVICE
tdesvc logs -f SERVICE
tdesvc reload
tdesvc environment
tdesvc import-environment NAME [NAME ...]
tdesvc paths
tdesvc shutdown
```

Start/stop/restart/shutdown acknowledge a request; check `status`/`list` for
its eventual result. `reload` validates all definitions before replacing them;
it does not change existing processes or autostart newly added definitions.
Changes to the dependency lists of a pending start or restart require stopping
that service first. A definition referenced by another service cannot be
removed until its references are removed.
`remove` requires a reachable supervisor and an inactive service; it removes
the definition and its autostart override while keeping logs. A rejected reload
restores the definition. A crash during removal may leave a hidden
`.remove-*` backup in the services directory; restore it if necessary and
reload. Configurations are shared between displays: stop the service in all
sessions and reload each supervisor when changing shared definitions.
Updated settings take
effect when the service next starts. `logs` prints the last 80 lines of the
current log; `-f` follows the filename across rotation. `environment` prints
actual inherited variable values, which may contain secrets; do not paste it
publicly. Import explicitly selected variables from the calling terminal;
unset variables are removed, and session identity/path variables are protected.
The update applies to subsequent launches only. Running processes cannot have
their environment changed externally.

## One-shot commands, dependencies and delayed autostart

Use `Type=oneshot` for finite initialization tasks, for example setting NumLock:

```ini
[Service]
Name=Enable NumLock
Type=oneshot
ExecStart=/usr/bin/numlockx on
Restart=no

[Session]
Autostart=true
AutostartDelay=0
```

A successful one-shot command becomes `completed` after exit status 0 and
process-group cleanup, with no running PID. Nonzero exit or termination by a
signal is a failure; `Restart=on-failure` uses the ordinary restart limit and
delay. `Restart=always` is invalid for one-shot services. A manually stopped
one-shot becomes `stopped`, not `completed`. `start` or `restart` explicitly
runs a completed one-shot again; `stop` clears its completion marker but does
not undo the command's effects. Completion is in-memory and is reset when the
supervisor restarts. A normal `simple` service exiting successfully remains
`exited`, not `completed`.

To request prerequisites for another service, use their service identifiers
(the filenames without `.service`), not their display names:

```ini
[Service]
Name=My desktop application
Type=desktop
ExecStart=/usr/bin/my-app
Requires=numlock, session-setup
After=optional-helper

[Session]
Autostart=true
AutostartDelay=10
```

- `Requires` requests the listed services, even when their independent
  autostart is disabled, and waits for each prerequisite to start. For a
  foreground `simple` or `desktop` service, that means successful `exec` and
  a still-running leader, not application-specific readiness or a visible GUI
  window. For `oneshot`, the prerequisite must finish successfully. If a
  required service fails permanently or is stopped while the dependent is
  waiting, the dependent fails without being launched. Completed prerequisites
  and already-running foreground services are reused.
- `After` only orders starts that are already pending, including delayed
  autostarts and restarts. It does not request another service by itself and
  does not require successful completion of the other service. If the other
  service was not requested, or reaches a terminal state, ordering is satisfied.
- The lists accept whitespace or commas between identifiers. All references
  must exist; self-references and cycles across both lists are rejected on
  startup or reload, including in disabled definitions. The previous live
  definitions remain intact if a reload is rejected.
- `AutostartDelay` is an earliest start time in seconds (0-3600, default 0)
  relative to supervisor startup. Independently enabled prerequisites honor
  their own delay; a disabled prerequisite requested by `Requires` has no
  independent delay. Manual start/restart bypasses the selected service's
  autostart delay. Stop cancels pending starts and backoff.

Dependencies govern startup, not lifetime: stopping a prerequisite does not
stop already-running dependents, and cancelling a dependent does not stop
prerequisites requested on its behalf. There is no readiness protocol or
implicit timeout for a long-running prerequisite. While a service is waiting,
`tdesvc status SERVICE` reports `wait_reason`; a failed prerequisite is named
in `last`. The daemon's `state=ready` means IPC is ready, not that every
service has started. The existing Bash command completion still applies.

## Desktop applications and tray proxy

The supervisor passes the complete TDE session environment to every service,
including `DISPLAY`, `XAUTHORITY`, D-Bus and session-manager variables. Use
`Service.Type=desktop` to mark a graphical application. `Tray.Mode=native`
starts it normally and expects the application to provide its own tray icon.
`Tray.Mode=proxy` starts the application directly and attaches TDE's
`ksystraycmd --wid` to a verified X11 window. This supports ordinary windows
without native tray functionality.

Example using a custom tray icon:

```ini
[Service]
Name=Volume control
Description=PulseAudio volume control in the tray
Type=desktop
ExecStart=/usr/bin/pavucontrol
WorkingDirectory=%h
Restart=on-failure
RestartDelay=3
StopTimeout=5

[Tray]
Mode=proxy
Icon=/home/user/.local/share/icons/volume-control.png
MatchProcess=true
WindowClass=Pavucontrol
WindowInstance=pavucontrol
WindowMatch=^Volume Control$
StartHidden=true
OnTop=false

[Session]
Autostart=false

[Logging]
Enabled=true
MaxSize=2M
KeepFiles=2
```

`Tray.Icon` accepts either a TDE icon-theme name (for example
`audio-volume-high`) or an absolute path to an image. If omitted, the target
window's own icon is used. When an icon is configured, tde-services passes both
`--icon` and `--ownicon` to `ksystraycmd`, so the proxy icon is actually used.
The supervisor always checks `_NET_WM_PID` against the application's live
process group and user. `MatchProcess=true` is optional (the default); false
is rejected. `WindowClass` and `WindowInstance` are exact, case-sensitive
filters on the two `WM_CLASS` components. `WindowMatch` is an optional,
case-sensitive ECMAScript regular expression for the title; all configured
filters must match. If multiple eligible owned windows match, the proxy waits
rather than choosing arbitrarily. Splash windows, non-application window types
and, without a title filter, transient dialogs are ignored. Applications that
do not publish a usable `_NET_WM_PID`, do not appear in the EWMH client list,
or launch their window in an unrelated process are not docked. X11 window
properties are not a security boundary against a malicious X11 client.
`StartHidden` defaults to true and maps to `ksystraycmd --hidden`. `OnTop`
defaults to false and maps to `--ontop`.

`ksystraycmd` is part of TDE (`tdebase-trinity-bin` on Debian/Devuan packages).
The proxy and application are separate processes in the same service group;
`tdesvc status` reports `pid`, `tray_pid`, `tray_window` and `tray_state`.
The application stays running when the helper fails. The supervisor attempts
to restore a hidden target window and reattach a failed helper; a clean Undock
with a visible window is respected until that window disappears or the service
restarts. When the existing tray window survives a Kicker restart, Kicker can
re-embed it. Stopping the service terminates both processes. The proxy uses the
current session's DISPLAY and XAUTHORITY; overrides to a different display or
authority are rejected. Missing X11 or proxy support leaves the application
running without a proxy and reports the reason in tray_state.
The DEB package suggests `tdebase-trinity-bin` because the proxy is optional.

## Definition format

```ini
[Service]
Name=Example worker
Description=My foreground process
Type=simple
ExecStart=/usr/bin/sleep 3600
WorkingDirectory=%h
Environment=EXAMPLE=hello world
Restart=on-failure
RestartDelay=3
RestartLimit=5
RestartInterval=60
StopTimeout=5

[Tray]
Mode=none

[Session]
Autostart=false

[Logging]
Enabled=true
MaxSize=5M
KeepFiles=3
```

- `Type` accepts `simple` (default), `desktop` or `oneshot`. `desktop` marks a
  graphical application; it uses the same inherited TDE session environment.
  `oneshot` records successful completion instead of a running process.
- `ExecStart` is required. Arguments support quotes and backslash escaping.
  There is no implicit shell expansion, globbing or pipeline syntax. Use an
  explicit `/bin/sh -c '...'` if you intentionally need shell behavior. `%h`
  expands to the session home directory, `%%` to a literal percent sign.
- `[Tray] Mode` accepts `none` (default), `native` or `proxy`. `native` leaves
  tray registration to the application. `proxy` uses `ksystraycmd` and requires
  `Type=desktop`. `Icon` accepts a theme icon name or absolute image path and
  overrides the window icon; `MatchProcess` is always true, `WindowClass` and
  `WindowInstance` are exact filters, and `WindowMatch` is an optional title
  regex. `StartHidden` defaults to true; `OnTop` defaults to false.
- `WorkingDirectory` defaults to the session home. `Environment` can be
  repeated; values override the inherited environment for this service only.
- `Restart` accepts `no` (default), `on-failure`, or `always`. The default
  delay is 2 seconds, at most 5 automatic restarts within 60 seconds. A manual
  start/restart clears the rate-limit history. Manual stop suppresses restart.
- `StopTimeout` is in seconds (1–30; default 5). SIGTERM goes to the entire
  process group, then SIGKILL after the timeout. A completed leader with live
  group members is cleaned up before the next start. Stdin is `/dev/null`.
- `Requires` and `After` default to empty lists. `Autostart` defaults to false;
  `AutostartDelay` defaults to 0 seconds. Logging defaults to enabled, 5 MiB and three
  rotated files. `MaxSize` accepts bytes or K/M/G suffixes, 1 KiB to 1 GiB.
  `KeepFiles` is the number of rotated logs (0–20). stdout/stderr are merged.
  Unknown settings and malformed files are rejected, not silently ignored.

## Manual pages

The DEB package and CMake installation include manual pages for the CLI, TDE
session helper, supervisor, and service-definition format:

```sh
man tdesvc
man tde-services-session
man 8 tde-servicesd
man 5 tde-services.service
man 7 tde-services-kcm
```

When built with `-DBUILD_GUI=ON`, the package installs the
`tde-services-gui(1)` and `tde-services-kcm(7)` manual pages.

## Session semantics and limits

- The daemon inherits the entire exported environment of the process that
  launched it, including TDE/X11/DCOP/D-Bus/agent variables if present. It
  cannot reconstruct unexported shell variables or functions. A service can
  use DCOP/D-Bus normally if available in the inherited session environment.
- A private socket and lock are scoped to the normalized X11 DISPLAY value;
  distinct displays have separate supervisors and logs. Configuration and
  enable/disable overrides are shared by the same Unix user. Use the same
  DISPLAY spelling and XDG paths in clients. Two simultaneous sessions on
  the same X display are not independently supported.
- XSMP `SaveYourself` is acknowledged without stopping services. On shutdown
  negotiation, starts/configuration changes pause; cancellation restores normal
  operation. Confirmed `Die` or loss of the X11/ICE connection shuts down all
  supervised groups. The XSMP restart style is `SmRestartNever` to avoid
  restoring the supervisor in addition to its Autostart entry.
- The service command must stay in the foreground, not fork away as a daemon.
  Linux child subreaping and process groups handle ordinary children. Processes
  which deliberately escape the group (setsid/setpgid, independent D-Bus
  activation, etc.) cannot be guaranteed to stop without cgroups. A daemon
  SIGKILL or an external session manager forcibly killing it can also leave
  descendants. The direct child gets a parent-death SIGTERM, not a guarantee
  of termination. An uninterruptible kernel task can delay cleanup. TDE may
  enforce a shorter shutdown deadline than a service's configured timeout.
- Services that independently register with XSMP may themselves be restored
  by TDE. Disable their own restore/autostart mechanisms to avoid duplicates.
- No automatic user daemon restart on supervisor crash, dependency graph,
  ExecStop or DCOP control interface in 0.6.1. These are future
  additions, not silently supported settings. Runtime is Linux-specific.

The automated standalone test checks process supervision and environment.
If Xvfb is installed, a second test uses an isolated mock XSMP server to
verify registration, restart style, logout cancellation, Die and connection
loss. Actual login/logout behavior must also be verified on a real TDE session.

## Development and releases

See [CHANGELOG.md](CHANGELOG.md) for reconstructed release history and
[ci/README.md](ci/README.md) for the build matrix and release workflow.
The project is licensed under [WTFPL v2](LICENSE).
