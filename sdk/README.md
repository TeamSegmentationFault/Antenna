# Antenna module SDK v1

Build profile `antenna-s3-build@1` targets ESP32-S3 with host ABI `antenna-host@1`, ESP-IDF v6.1.1 and Espressif ELF Loader 2.1.0. The compiler produces a freestanding Xtensa ELF32 little-endian PIC shared object. The SDK's profile section identifies the required host, build profile and target. The upload and board runtime check the metadata independently.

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

To build both bundled samples in an activated ESP-IDF v6.1.1 shell, run `python build.py`. The build script accepts `--cc /path/to/xtensa-esp32s3-elf-gcc` and `--out DIRECTORY`.

Call `prepare_upload(kind="elf")` with the file size, SHA-256 and profile. PUT the file to the returned URL using the upload bearer token, then pass the resulting artifact ID to `deploy_module`. A successful deployment publishes the program's registered capabilities through `inspect_device`.

## Write a module

Include `include/antenna_host.h`. The entry point is `int app_main(int argc, char **argv)`. Register one `antenna_module_t` before the entry point returns. Set `abi_version`, `struct_size`, a JSON capabilities manifest, and the synchronous callbacks. A successful initialization returns zero. Keep mutable application state in the module's static storage. The firmware copies the callback table, keeps the ELF resident, and runs callbacks serially on an application task.

- The manifest's `operations` array describes each named operation and its JSON input and output schemas. A handler uses `antenna_arguments_json` to read the entire JSON object or `antenna_arg_i32` to inspect a single integer field. Publish the result with `antenna_return_json` and an optional completed binary output with `antenna_output`. Report a diagnostic with `antenna_fail`.
- The optional `tick` callback receives the board's wrapping millisecond uptime. Use differences of unsigned timestamps for intervals. Emit a physical event with `antenna_emit`. The host copies accepted events into its bounded delivery queue.
- Declare streams in `channels`. A channel callback receives open, data and close notifications. Emit outbound frames through `antenna_channel_send`. Input buffers are borrowed until the callback returns. Copy bytes that must outlive the call.
- Return promptly from callbacks. The host guards module execution with a five-second recovery timer. Release module resources in `stop` before returning zero. The host then releases its peripheral handles and frees the ELF. A cold boot starts the resident firmware.

The exported host symbols are the `antenna_*` functions declared in the public header, plus the four freestanding memory operations `memcpy`, `memmove`, `memset` and `memcmp`. The device inventory identifies the button and LED available through this firmware revision. Native modules execute with the privilege of their trusted device owner.

## Exercise the samples

| Operation | Arguments | Result |
| --- | --- | --- |
| `sample_once` | `{}` | Physical BOOT level as a `pressed` boolean, board uptime in milliseconds, effective sampling period, and last applied RGB values. |
| `set_period` | `{"period_ms":500}` | Applies 100 to 60000 ms and returns the state. The default is 250 ms. |
| `set_rgb` | `{"red":8,"green":12,"blue":16}` | Applies 0 to 255 per channel and returns the state after the RMT transfer. |
| `echo_blob` | `{}`, one uploaded input ID | Binary output with identical contents, and a JSON `size_bytes` count. |
| `invert_color` | `{}` | The plus sample computes 255 minus each RGB channel, applies it and returns the state. |

Both samples emit `button_pressed` with `{"pressed":true}` after a new physical BOOT press has remained stable for at least 40 ms. Release the button before pressing it again.

On the `board_io` duplex channel, send exactly three unsigned bytes in red, green, blue order. Each outgoing sample contains five bytes, a four-byte big-endian unsigned board uptime in milliseconds followed by a single debounced BOOT byte (0 released, 1 pressed). Sampling starts on the first tick after opening the channel and follows the current period. Reliable events and commands use the device control path.

The loader relocates the compiled module and resolves its host symbols when the board activates it. [ESP ELF Loader 2.1.0 reference](https://components.espressif.com/components/espressif/elf_loader/versions/2.1.0/readme)

## Appendix: build with Docker

From the extracted SDK root, the pinned ESP-IDF v6.1.1 image can build both bundled samples into the mounted `build/` directory. [Espressif container guide](https://docs.espressif.com/projects/esp-idf/en/v6.1.1/esp32s3/api-guides/tools/idf-docker-image.html)

```sh
docker run --rm -v "$PWD:/sdk" -w /sdk \
  espressif/idf:v6.1.1@sha256:2b4f966c37eaedc19542b0637a5f850b2eff9478d8e858192aa0073d92c2dc91 \
  python build.py
```
