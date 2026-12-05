# Build and deploy an Antenna module

Build profile `antenna-s3-build@1` targets the Xtensa ESP32-S3 and C ABI `antenna-host@1`. The base firmware uses ESP-IDF v6.1.1 and Espressif elf_loader 2.1.0. Download the SDK attachment with its bearer download token, verify the returned SHA-256, and extract it to a fresh directory.

Use an activated ESP-IDF v6.1.1 shell and run `python build.py`. Linux container users can run the following from the extracted directory.

```sh
docker run --rm -v "$PWD:/module" -w /module \
  espressif/idf:v6.1.1@sha256:2b4f966c37eaedc19542b0637a5f850b2eff9478d8e858192aa0073d92c2dc91 \
  python build.py
```

Start with `examples/button_rgb.c` and use `python build.py my_app.c` to compile custom logic into `build/my_app.app.elf`. The SDK supplies the exported declarations in `include/antenna_host.h`, the compatibility marker, and the Xtensa PIC linker options. Register a manifest and a callback table from `app_main`. Keep callbacks bounded. Schedule periodic work in `tick`. All borrowed input buffers expire when the handler returns.

1. Call `inspect_device` and confirm the target, build profile, ABI and wiring. Follow each peripheral skill for its physical interface.
2. Call `prepare_upload` with kind `elf`, the actual byte count, SHA-256, media type and device compatibility values. PUT the raw ELF using the returned upload token. Save the resulting artifact ID.
3. Call `deploy_module` with the observed active deployment (JSON null on the first installation), inventory revision and a unique request ID. Poll `get_job` until terminal. Read the returned operation schemas and named channels.
4. Use `invoke_module` and `get_job` to send JSON and read results. To pass arbitrary bytes, prepare an `input` upload for this deployment, PUT the data and supply its ID with the invocation. Retrieve completed output IDs with `read_output`.
5. The examples declare the duplex `board_io` channel. Open it, connect with the returned bearer token, and send binary messages of three bytes in red, green, blue order. The board emits five-byte samples containing a big-endian uptime in milliseconds and one BOOT state byte. Close the channel when finished.

A complete example also emits `button_pressed` on a debounced edge. The second source adds the `invert_color` operation. Compare deployment IDs and artifact digests after replacing the running application.

