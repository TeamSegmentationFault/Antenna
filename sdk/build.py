"""Build an Antenna Xtensa ELF module using the ESP-IDF v6.1.1 toolchain."""
import argparse
from pathlib import Path
import shutil
import subprocess

ROOT = Path(__file__).resolve().parent
FLAGS = [
    "-std=c11", "-O2", "-Wall", "-Wextra", "-Werror", "-ffreestanding",
    "-fPIC", "-mlongcalls", "-mtext-section-literals", "-fvisibility=hidden",
    "-fdata-sections", "-ffunction-sections", "-fno-stack-protector",
    "-nostdlib", "-nostartfiles", "-shared", "-Wl,-e,app_main",
    "-Wl,--gc-sections", "-Wl,-u,antenna_profile_note", "-Wl,--strip-all", "-Wl,--build-id=none",
]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("sources", type=Path, nargs="*", help="Build one .app.elf per C source")
    parser.add_argument("--cc", default="xtensa-esp32s3-elf-gcc", help="Cross compiler path or name")
    parser.add_argument("--out", default=ROOT / "build", type=Path, help="Output directory")
    args = parser.parse_args()
    compiler = shutil.which(args.cc)
    if compiler is None:
        parser.error(f"Compiler {args.cc} unavailable. Activate ESP-IDF v6.1.1 or pass --cc.")
    cc = Path(compiler)
    strip = cc.with_name(cc.name.replace("gcc", "strip"))
    args.out.mkdir(parents=True, exist_ok=True)
    for source in args.sources or sorted((ROOT / "examples").glob("*.c")):
        output = args.out / f"{source.stem}.app.elf"
        staging = output.with_suffix(".tmp")
        try:
            subprocess.run([cc, *FLAGS, "-I", ROOT / "include", ROOT / "profile.c", source, "-o", staging], check=True)
            subprocess.run([strip, "--strip-unneeded", "--remove-section=.comment", "--remove-section=.xt.lit",
                            "--remove-section=.xt.prop", "--remove-section=.xtensa.info", staging], check=True)
            staging.replace(output)
        finally:
            staging.unlink(missing_ok=True)
        print(output)


if __name__ == "__main__":
    main()
