#!/usr/bin/env python3
"""Build the interface's part of the Ghost Play eboot.

The interface is a PS5 React app (app/ghost-play). PS5 React's own build makes
everything it needs for a title - the script bundle, the baked assets, and the
runtime libraries (QuickJS, Embedded React and its bridge) - so this runs that
build first, then compiles the host that runs the interface inside the player
(ui/*.cpp, ui/*.c, and the PS5 React and platform sources they use) with the
same compiler wrapper and the same Embedded React configuration, against the
player's SDK so the eboot has one C++ library. It writes the objects and the
archives to link in build<suffix>/ui/link.txt for scripts/build.sh.

  scripts/build_ui.py            PS5 React build, then the host objects
  scripts/build_ui.py --no-react the host objects from the last PS5 React build
"""
import os
import shlex
import re
import subprocess
import sys
from pathlib import Path

ENGINE = Path(__file__).resolve().parents[1]
APP = ENGINE.parent / "app" / "ghost-play"
REACT = Path(os.environ.get("PS5_REACT", ENGINE.parent / "ps5-react")).resolve()   # scripts/get-ps5-react.sh
SDK = Path(os.environ.get("PS5_PAYLOAD_SDK_PLAYER", Path.home() / "ps5sdk/opt/ps5-payload-sdk"))
LLVM = Path(os.environ.get("PS5_LLVM", "/opt/homebrew/opt/llvm@18/bin"))
OUT = ENGINE / ("build" + os.environ.get("APP_BUILD_SUFFIX", "")) / "ui"


def run(command, **kwargs):
    result = subprocess.run([str(part) for part in command], capture_output=True, text=True, **kwargs)
    if result.returncode:
        sys.stdout.write(result.stdout[-4000:] + result.stderr[-4000:])
        raise SystemExit(f"failed: {' '.join(str(part) for part in command[:3])} ...")
    return result


def clean_bundle(source, target):
    """Copies PS5 React's bundle.c without esbuild's `// <source file>` markers, which would put
    folder names from this Mac into the release eboot. Code and line structure are otherwise kept."""
    text = source.read_text()
    start, end = text.index("{") + 1, text.index("};")
    script = bytes(int(n) for n in text[start:end].split(",")).rstrip(b"\0").decode()
    marker = re.compile(r"^[ \t]*// (?:\.\./|\.deps/|node_modules/)[^\n]*$", re.M)
    # Module labels keep their file names: "../../<folders>/ghost-play/x.png" becomes "ghost-play/x.png".
    script = marker.sub("", script).replace(os.path.relpath(APP, REACT) + "/", APP.name + "/").encode() + b"\0"
    body = ",".join(str(b) for b in script)
    target.write_text(f"const char proof_bundle[] = {{{body}}};\n"
                      f"const unsigned long proof_bundle_length = {len(script) - 1};\n")


def main():
    if "--no-react" not in sys.argv:
        print("==> PS5 React build of app/ghost-play")
        # PS5 React's own environment, not the player build's: that one puts the PS5 SDK's clang
        # first on PATH, which then builds PS5 React's Mac-side tools.
        env = {key: value for key, value in os.environ.items() if key not in ("PS5_PAYLOAD_SDK", "LLVM_CONFIG", "SDKROOT")}
        env["PS5_PAYLOAD_SDK"] = os.environ.get("PS5_REACT_SDK", str(Path.home() / "ps5-payload-sdk-install"))
        env["PATH"] = f"{REACT / '.venv/bin'}:/usr/bin:/bin:/usr/sbin:/sbin:/opt/homebrew/bin"
        run(["npm", "run", "build", "--", "--app-dir", APP], cwd=REACT, env=env)

    build = REACT / ".build" / APP.name
    ps5, generated, runtime = build / "ps5", build / "generated", build / "ps5/runtime"
    deps = REACT / ".deps"
    er, hui, quickjs = deps / "embeddedReact", deps / "platform", deps / "quickjsSource"
    flags_make = runtime / "bridge/engine/CMakeFiles/embedded-react.dir/flags.make"
    defines = next(line.split("=", 1)[1] for line in flags_make.read_text().splitlines() if line.startswith("C_DEFINES ="))

    ui = ENGINE / "ui"
    sources = [
        ui / "gp_ui.cpp", ui / "gp_ui_backend.c", ui / "gp_ui_platform.cpp", ui / "gp_bridge.cpp", ui / "gp_net_platform.cpp",
        ui / "gp_services.cpp", ui / "gp_vfs.cpp", ui / "gp_iptv.cpp", ui / "gp_torrent.cpp", ui / "gp_companion.cpp", ui / "gp_thumbs.cpp", ui / "gp_disc.cpp", ui / "gp_drive.c",
        ui / "gp_report.cpp", ui / "gp_crash_line.c",
        REACT / "native/shared/host_api.cpp", REACT / "native/shared/js_heap.cpp", REACT / "native/shared/input_script.cpp",
        REACT / "native/shared/network.cpp", REACT / "native/shared/network_api.cpp",
        REACT / "native/shared/image_loader.cpp", REACT / "native/shared/image_api.cpp",
        REACT / "native/shared/sound_api.cpp", generated / "sounds.generated.c",
        hui / "src/platform/ps5/pad.cpp", hui / "src/platform/ps5/system.cpp", hui / "src/platform/ps5/audio_out.cpp",
        hui / "src/core/input.cpp", hui / "src/audio/mixer.cpp",
        generated / "assets.generated.c", OUT / "bundle.c",
    ]
    includes = [hui / "src", REACT / "native/shared", REACT / "native/ps5", generated, er / "engine/include",
                er / "bridges/quickjs", er / "engine/text", quickjs, ui, ENGINE / "engine/addons/include",
                deps / "stbImage", SDK / "target/user/homebrew/include", SDK / "target/user/homebrew/include/libxml2", ENGINE / "src", ENGINE / "engine/include", ENGINE / "engine/media/include", ENGINE / "third_party/ps5/include"]
    ours = {ui}
    env = {**os.environ, "PS5_PAYLOAD_SDK": str(SDK), "PS5_CLANG": str(LLVM / "clang"), "USE_CCACHE": "0"}
    (OUT / "obj").mkdir(parents=True, exist_ok=True)
    clean_bundle(ps5 / "bundle.c", OUT / "bundle.c")
    objects = []
    print(f"==> interface host ({len(sources)} sources)")
    for i, source in enumerate(sources):
        obj = OUT / "obj" / f"{i}-{source.name}.o"
        cpp = source.suffix in (".cpp", ".cc")
        warnings = ["-Wall", "-Wno-unused-function"] if source.parent in ours else ["-w"]
        run(["sh", hui / "tooling/prospero-clang18", *(["-std=c++20", "-fno-exceptions", "-fno-rtti"] if cpp else ["-std=c11"]),
             "-O2", "-ffunction-sections", "-fdata-sections", f"-ffile-prefix-map={REACT}=ps5-react", f"-ffile-prefix-map={ENGINE.parent}=ghost-play", *warnings, "-DPROSPERO=1", *shlex.split(defines),
             *[flag for path in includes for flag in ("-I", path)], "-c", source, "-o", obj], env=env)
        objects.append(obj)
    # Text the baked fonts cannot draw (CJK, Arabic, Indic): PS5 React's shaper on its own HarfBuzz.
    # The player links the SDK's HarfBuzz for libass, so every symbol this copy defines gets a gp_
    # prefix, in its objects and in the shaper's, and the two never meet at link time.
    hb_dir, sb_dir = deps / "harfbuzz-14.6.0/src", deps / "SheenBidi-3.0.0"
    shaper_sources = [hb_dir / "harfbuzz.cc", hb_dir / "hb-raster-draw.cc", hb_dir / "hb-raster-image.cc",
                      sb_dir / "Source/SheenBidi.c", REACT / "native/shared/text_shaper.cpp"]
    shaper_objects = []
    for i, source in enumerate(shaper_sources):
        obj = OUT / "obj" / f"t{i}-{source.name}.o"
        cpp = source.suffix in (".cpp", ".cc")
        run(["sh", hui / "tooling/prospero-clang18", *(["-std=c++20", "-fno-exceptions", "-fno-rtti"] if cpp else ["-std=c11"]),
             "-O2", "-ffunction-sections", "-fdata-sections", f"-ffile-prefix-map={REACT}=ps5-react", f"-ffile-prefix-map={ENGINE.parent}=ghost-play", "-w", "-DHB_TINY", "-DHB_HAS_RASTER", "-DSB_CONFIG_UNITY", "-DPROSPERO=1",
             *shlex.split(defines), *[flag for path in [*includes, hb_dir, sb_dir / "Headers", sb_dir / "Source",
                                                      er / "backends/software"] for flag in ("-I", path)],
             "-c", source, "-o", obj], env=env)
        shaper_objects.append(obj)
    names = set()
    for obj in shaper_objects[:3]:
        listing = subprocess.run([LLVM / "llvm-nm", "--defined-only", "--extern-only", "--format=just-symbols", obj],
                                 capture_output=True, text=True, check=True).stdout
        names.update(line.strip() for line in listing.splitlines() if line.strip())
    rename = OUT / "hb-rename.txt"
    rename.write_text("".join(f"{name} gp_{name}\n" for name in sorted(names)))
    for obj in shaper_objects:
        run([LLVM / "llvm-objcopy", f"--redefine-syms={rename}", obj])
    objects += shaper_objects

    archives = [runtime / "bridge/liber-bridge-quickjs.a", runtime / "bridge/engine/libembedded-react.a",
                runtime / "_deps/quickjs-build/libqjs.a", deps / "libclang_rt.builtins-x86_64.a"]
    for archive in archives:
        if not archive.exists():
            raise SystemExit(f"missing {archive}: run without --no-react")
    (OUT / "link.txt").write_text("\n".join(str(path) for path in [*objects, *archives]) + "\n")
    print(f"  ok {len(objects)} objects, {len(archives)} archives -> {OUT / 'link.txt'}")


if __name__ == "__main__":
    main()
