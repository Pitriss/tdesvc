# Changelog

The history through v0.6.1 was reconstructed from the original 0.1.0
source archive and the 17 incremental patches. Commit dates record the
reconstruction, not the original development dates. Historical tags preserve
the source states; they are not claims of historical CI runs.

## Unreleased

- Add `Type=oneshot`, successful `completed` state, and ordinary on-failure
  restart handling for finite initialization commands.
- Schedule `Requires` and `After` dependencies, validate the full graph before
  startup/reload, and report waiting/failure reasons. Confirm exec before
  releasing a foreground prerequisite.
- Add `Session.AutostartDelay`, a dependency picker and service-ID source
  completion in the shared GUI/KControl editor, documentation and tests.

## 0.6.2

- Add WTFPL v2 license, GitHub Actions CI and release tooling.
- Build one shared Devuan 6 / Debian 13 TDE package per architecture, with
  installation and ABI verification on both distributions. Keep Debian core
  as a regression check; arm64 remains experimental. Publish only verified
  packages for future version tags.
- Use the current TQt pkg-config module (`tqt-mt`) without obsolete `tqt.pc`.

## 0.6.1

- Native icon picker, executable picker, TDE application-menu and desktop-file import.
- Duplicate, import and export service definitions; INI syntax highlighting.
- Adapt desktop-file and standard-directory includes to the TDE development API.

## 0.6.0

- Match proxy windows to the supervised process group, with optional class,
  instance and title filters; attach ksystraycmd using an explicit XID.
- Add interactive X11 window selection and proxy recovery.
- Explain reload and refresh with GUI tooltips.

## 0.5.0

- Add form and source modes to the service editor, INI completion and validation.

## 0.4.1

- Coordinate shutdown/start with the daemon lock; add session restart command.

## 0.4.0

- Add desktop service type and native/proxy tray configuration.

## 0.3.0

- Add Bash completion, KControl integration and manual tabs.
- Correct KControl module metadata, libtool archive and launch command.

## 0.2.0

- Add service creation/removal, optional TQt3/TDE graphical manager and manuals.
- Correct TQt pkg-config and moc build issues.

## 0.1.0

- Initial session-bound C++ supervisor and CLI, XSMP integration, service
  definitions, autostart, process groups, restart policies and log rotation.
