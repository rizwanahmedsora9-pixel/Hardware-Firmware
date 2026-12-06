#!/usr/bin/env python3
"""Start AliSimulator TV GUI with the latest bundled firmware & matching sidecar.

Usage:
    python3 run_tv.py                    # auto-loads the latest firmware in dumps/
    python3 run_tv.py path/to/fw.abs     # opens a specific firmware image
    python3 run_tv.py --scale 0.75       # pass any tv_gui.py option through
    python3 run_tv.py --print-default    # print the auto-selected firmware & sidecar, then exit
    python3 run_tv.py --debugger         # launch the step/register debugger GUI instead
"""
from __future__ import annotations

import importlib.util
import os
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
SRC = HERE / "src"

REQUIRED_MODULES = (
    ("unicorn", "unicorn"),
    ("numpy", "numpy"),
    ("PIL", "pillow"),
    ("capstone", "capstone"),
)


def _check_deps(*, need_tk: bool) -> int:
    missing = [pkg for mod, pkg in REQUIRED_MODULES if importlib.util.find_spec(mod) is None]
    if missing:
        print("Missing Python package(s): " + ", ".join(missing), file=sys.stderr)
        print(f"Install once with:  {sys.executable} -m pip install -r \"{HERE / 'requirements.txt'}\"",
              file=sys.stderr)
        return 1
    if need_tk and importlib.util.find_spec("tkinter") is None:
        print("Missing Python tkinter GUI module (on Debian/Ubuntu install python3-tk).",
              file=sys.stderr)
        return 1
    return 0


def main(argv: list[str] | None = None) -> int:
    args = list(sys.argv[1:] if argv is None else argv)
    debugger = False
    print_default = False
    if "--debugger" in args:
        args.remove("--debugger")
        debugger = True
    if "--print-default" in args:
        args.remove("--print-default")
        print_default = True

    sys.path.insert(0, str(SRC))
    os.chdir(HERE)

    if print_default:
        import dump_catalog
        target = dump_catalog.default_dump()
        sc = dump_catalog.load(target) if os.path.isfile(target) else None
        coding = ((sc or {}).get("device") or {}).get("irCoding") if sc else None
        n_vk = len(((sc or {}).get("simulator") or {}).get("irKeyTable") or {}) if sc else 0
        n_nm = len(((sc or {}).get("simulator") or {}).get("irKeyNames") or {}) if sc else 0
        presets = dump_catalog.sidecar_presets()
        print(f"firmware : {target}")
        print(f"exists   : {os.path.isfile(target)}")
        print(f"sidecar  : {'loaded' if sc else 'MISSING'} (irCoding={coding}, vkeys={n_vk}, names={n_nm})")
        print(f"presets  : {len(presets) - 2} sidecar preset(s) visible in JSON dropdown")
        return 0 if (os.path.isfile(target) and sc and coding == "nec" and n_vk > 0) else 1

    rc = _check_deps(need_tk=True)
    if rc != 0:
        return rc

    import dump_catalog
    has_positional = False
    i = 0
    while i < len(args):
        tok = args[i]
        if tok in ("--scale", "--family", "--json"):
            i += 2
            continue
        if tok.startswith("-"):
            i += 1
            continue
        has_positional = True
        break

    if not has_positional:
        default_img = dump_catalog.default_dump()
        if not os.path.isfile(default_img):
            print(f"No firmware image found in {HERE / 'dumps'}.", file=sys.stderr)
            print("Build one with: make -C ali_m3510c_fw full   (or pass a .abs path).",
                  file=sys.stderr)
            return 1
        sc = dump_catalog.load(default_img)
        coding = ((sc or {}).get("device") or {}).get("irCoding") if sc else "none"
        n_vk = len(((sc or {}).get("simulator") or {}).get("irKeyTable") or {}) if sc else 0
        print(f"Auto-loading firmware: {os.path.basename(default_img)} "
              f"(irCoding={coding}, {n_vk} remote VKEYs)")
        args.insert(0, default_img)

    sys.argv = [str(SRC / ("gui_simulator.py" if debugger else "tv_gui.py")), *args]
    if debugger:
        import gui_simulator
        gui_simulator.main()
    else:
        import tv_gui
        tv_gui.main()
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
