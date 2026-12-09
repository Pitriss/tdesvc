#!/usr/bin/env python3
import configparser
import pathlib
import sys

root = pathlib.Path(sys.argv[1])
entry = root / "data" / "kcm_tdeservices.desktop"
config = configparser.ConfigParser(interpolation=None, strict=True)
config.optionxform = str
with entry.open(encoding="utf-8") as handle:
    config.read_file(handle)
item = config["Desktop Entry"]
expected = {
    "Type": "Application",
    "Exec": "tdecmshell kcm_tdeservices",
    "X-TDE-Library": "tdeservices",
    "X-TDE-ParentApp": "kcontrol",
}
for key, value in expected.items():
    if item.get(key) != value:
        raise SystemExit(f"{entry}: {key} must be {value!r}, got {item.get(key)!r}")
if "X-TDE-settings-components" not in item.get("Categories", "").split(";"):
    raise SystemExit(f"{entry}: module is not in TDE Components")
if not item.get("Name") or not item.get("Icon") or not item.get("Comment"):
    raise SystemExit(f"{entry}: Name, Icon and Comment are required")

kcm = (root / "src" / "kcm.cpp").read_text(encoding="utf-8")
manual_pages = (
    'manual_tab(tabs, "tdesvc(1)", "tdesvc.1")',
    'manual_tab(tabs, "session(1)", "tde-services-session.1")',
    'manual_tab(tabs, "GUI(1)", "tde-services-gui.1")',
    'manual_tab(tabs, "service(5)", "tde-services.service.5")',
    'manual_tab(tabs, "KCM(7)", "tde-services-kcm.7")',
    'manual_tab(tabs, "daemon(8)", "tde-servicesd.8")',
)
for page in manual_pages:
    if page not in kcm:
        raise SystemExit(f"src/kcm.cpp: missing embedded manual tab {page!r}")
if "new TQTabWidget(this)" not in kcm or 'tabs->addTab(manager_, "Services")' not in kcm:
    raise SystemExit("src/kcm.cpp: KControl must expose services and manuals as tabs")
if 'execlp("man", "man", "-P", "cat"' not in kcm:
    raise SystemExit("src/kcm.cpp: manual tabs must load installed man pages")
for page in ("tdesvc.1", "tde-services-session.1", "tde-services-gui.1", "tde-services.service.5", "tde-services-kcm.7", "tde-servicesd.8"):
    if not (root / "man" / page).is_file():
        raise SystemExit(f"missing manual source: man/{page}")
cmake_text = (root / "CMakeLists.txt").read_text(encoding="utf-8")
if 'set(CPACK_DEBIAN_PACKAGE_SUGGESTS "bash-completion, man-db, tdebase-trinity-bin")' not in cmake_text:
    raise SystemExit("CMakeLists.txt: package should suggest bash completion, man-db and the optional TDE tray proxy helper")
widget_header = (root / "src" / "service_manager_widget.hpp").read_text(encoding="utf-8")
if "#include <tqcstring.h>" not in widget_header or "class TQByteArray;" in widget_header:
    raise SystemExit("src/service_manager_widget.hpp: TQByteArray must use its TQt typedef declaration")

cmake = (root / "CMakeLists.txt").read_text(encoding="utf-8")
for required in (
    "add_executable(tde-services-gui src/gui.cpp $<TARGET_OBJECTS:tdesvc-gui-widget>)",
    "add_library(kcm_tdeservices MODULE src/kcm.cpp $<TARGET_OBJECTS:tdesvc-gui-widget>",
    'OUTPUT_NAME "kcm_tdeservices"',
    'PREFIX ""',
    'data/kcm_tdeservices.desktop',
    'src/service_manager_widget.cpp',
    'include(TDEMacros)',
    'tde_install_libtool_file(kcm_tdeservices "${TDE_MODULE_INSTALL_DIR}")',
):
    if required not in cmake:
        raise SystemExit(f"CMakeLists.txt: missing KCM build integration {required!r}")
print("KControl module metadata tests passed")
