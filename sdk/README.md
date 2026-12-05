# Antenna module SDK v1

Build profile `antenna-s3-build@1` targets ESP32-S3 with host ABI `antenna-host@1`, ESP-IDF v6.1.1 and Espressif ELF Loader 2.1.0. The compiler produces a freestanding Xtensa ELF32 little-endian PIC shared object. The SDK's profile section identifies the required host, build profile and target. The upload and board runtime check the metadata independently.

## Build

From the extracted SDK directory, build both samples in the official ESP-IDF environment.

```sh
docker run --rm -v "$PWD:/sdk" -w /sdk espressif/idf:v6.1.1@sha256:2b4f966c37eaedc19542b0637a5f850b2eff9478d8e858192aa0073d92c2dc91 python build.py
```

In an activated ESP-IDF v6.1.1 host environment, run `python build.py`. The build script accepts `--cc /path/to/xtensa-esp32s3-elf-gcc` and `--out DIRECTORY`. To build your own application, pass its source path as a positional argument. Filesystem paths and compiler diagnostics stay in the build environment.

The default outputs are `build/button_rgb.app.elf` and `build/button_rgb_plus.app.elf`. Hash the desired file with SHA-256, call `prepare_upload(kind="elf")` with its size and profile, PUT the file to the returned URL using the upload bearer token, then pass the returned artifact ID to `deploy_module`. A successful deployment publishes the program's registered capabilities through `inspect_device`.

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

The [ELF Loader reference](https://components.espressif.com/components/espressif/elf_loader/versions/2.1.0/readme) and [ESP-IDF image guide](https://docs.espressif.com/projects/esp-idf/en/v6.1.1/esp32s3/api-guides/tools/idf-docker-image.html) describe the underlying loading and compiler environment.
