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
    "Exec": "tdecmshell tdeservices",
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

cmake = (root / "CMakeLists.txt").read_text(encoding="utf-8")
for required in (
    "add_executable(tde-services-gui src/gui.cpp $<TARGET_OBJECTS:tdesvc-gui-widget>)",
    "add_library(kcm_tdeservices MODULE src/kcm.cpp $<TARGET_OBJECTS:tdesvc-gui-widget>",
    'OUTPUT_NAME "kcm_tdeservices"',
    'PREFIX ""',
    'data/kcm_tdeservices.desktop',
    'src/service_manager_widget.cpp',
):
    if required not in cmake:
        raise SystemExit(f"CMakeLists.txt: missing KCM build integration {required!r}")
print("KControl module metadata tests passed")
