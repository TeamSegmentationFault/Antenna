# Build and deploy an Antenna module

Build profile `antenna-s3-build@1` targets the Xtensa ESP32-S3 and C ABI `antenna-host@1`. The base firmware uses ESP-IDF v6.1.1 and Espressif elf_loader 2.1.0. Download the SDK attachment with its bearer download token, verify the returned SHA-256, and extract it to a fresh directory.

## Native Linux build

From the extracted SDK root, run the block below on Debian or Arch Linux with an x86_64 or arm64 host. It uses Python 3 and checks for the ESP32-S3 compiler and its matching `strip` on `PATH`. If needed, it downloads Espressif’s prebuilt toolchain to a versioned directory under `${XDG_DATA_HOME:-$HOME/.local/share}/antenna/toolchains`. The archive names and SHA-256 values come from the [ESP-IDF v6.1.1 tool manifest](https://github.com/espressif/esp-idf/blob/v6.1.1/tools/tools.json).

The default source is `examples/button_rgb.c` and the resulting upload file is `build/button_rgb.app.elf`. To build your own application, set `ANTENNA_MODULE_SOURCE` to its `.c` path before running the same block. A source named `my_app.c` produces `build/my_app.app.elf`.

```sh
(
set -eu
# Install missing prerequisites with your distribution’s package manager:
# Debian: sudo apt-get update && sudo apt-get install python3 curl ca-certificates tar xz-utils coreutils grep
# Arch:   sudo pacman -S --needed python curl ca-certificates tar xz coreutils grep

tag=esp-15.2.0_20251204
has_toolchain() {
    [ -n "$1" ] && [ -x "$1" ] && [ -x "${1%gcc}strip" ] &&
        "$1" --version | grep -Fq "(crosstool-NG $tag) 15.2.0" &&
        "${1%gcc}strip" --version | grep -Fq "(crosstool-NG $tag)"
}

cc=$(command -v xtensa-esp32s3-elf-gcc || true)
if ! has_toolchain "$cc"; then
    case "$(uname -sm)" in
        "Linux x86_64")
            arch=x86_64
            sha=3d50f5cd5f173acfd524e07c1cd69bc99585731a415ca2e5bce879997fe602b8 ;;
        "Linux aarch64"|"Linux arm64")
            arch=aarch64
            sha=c8a8255009803036ba3def98a97a7134ee5a8ac5db048425e126fcf07f27ce1c ;;
        *) printf 'Unsupported Linux host: %s\n' "$(uname -sm)" >&2; exit 1 ;;
    esac
    cache=${XDG_DATA_HOME:-"$HOME/.local/share"}/antenna/toolchains
    install_dir="$cache/$tag-$arch"
    cc="$install_dir/bin/xtensa-esp32s3-elf-gcc"
    if [ ! -e "$install_dir" ]; then
        mkdir -p -- "$cache"
        stage=$(mktemp -d -- "$cache/.install.XXXXXXXX")
        trap 'rm -rf -- "$stage"' 0
        trap 'exit 1' HUP INT TERM
        archive=xtensa-esp-elf-${tag#esp-}-$arch-linux-gnu.tar.xz
        release=https://github.com/espressif/crosstool-NG/releases/download
        curl --fail --location --retry 3 --output "$stage/$archive" "$release/$tag/$archive"
        (cd "$stage" && printf '%s  %s\n' "$sha" "$archive" | sha256sum --check -)
        tar -xJf "$stage/$archive" -C "$stage"
        has_toolchain "$stage/xtensa-esp-elf/bin/xtensa-esp32s3-elf-gcc" || {
            echo "Compiler or strip in the downloaded archive failed the version check" >&2; exit 1;
        }
        mv -Tn -- "$stage/xtensa-esp-elf" "$install_dir"
    fi
    has_toolchain "$cc" || {
        printf 'Check the existing compiler and strip under %s\n' "$install_dir" >&2; exit 1;
    }
fi

source_file=${ANTENNA_MODULE_SOURCE:-examples/button_rgb.c}
python3 build.py --cc "$cc" --out build -- "$source_file"
name=${source_file##*/}
elf=build/${name%.c}.app.elf
wc -c -- "$elf"
sha256sum -- "$elf"
)
```

## Deploy and invoke

Start with `examples/button_rgb.c`. The SDK supplies the exported declarations in `include/antenna_host.h`, the compatibility marker, and the Xtensa PIC linker options. Register a manifest and a callback table from `app_main`. Keep callbacks bounded. Schedule periodic work in `tick`. All borrowed input buffers expire when the handler returns.

1. Call `inspect_device` and confirm the target, build profile, ABI and wiring. Follow each peripheral skill for its physical interface.
2. Call `prepare_upload` with kind `elf`, the actual byte count, SHA-256, media type and device compatibility values. PUT the raw ELF using the returned upload token. Save the resulting artifact ID.
3. Call `deploy_module` with the observed active deployment (JSON null on the first installation), inventory revision and a unique request ID. Poll `get_job` until terminal. Read the returned operation schemas and named channels.
4. Use `invoke_module` and `get_job` to send JSON and read results. To pass arbitrary bytes, prepare an `input` upload for this deployment, PUT the data and supply its ID with the invocation. Retrieve completed output IDs with `read_output`.
5. The examples declare the duplex `board_io` channel. Open it, connect with the returned bearer token, and send binary messages of three bytes in red, green, blue order. The board emits five-byte samples containing a big-endian uptime in milliseconds and one BOOT state byte. Close the channel when finished.

A complete example also emits `button_pressed` on a debounced edge. The second source adds the `invert_color` operation. Compare deployment IDs and artifact digests after replacing the running application.

