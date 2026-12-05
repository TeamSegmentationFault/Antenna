# Antenna

Antenna lets an MCP client deploy a native application to an ESP32-S3, interact with it while it runs, and receive physical events by webhook. The board initiates one authenticated WSS connection to a Go Relay. A downloaded module describes its own operations and continuous channels.

## Connect a board to the production Relay

The default firmware profile connects to `wss://mcp.tongji.sh/v1/device/ws`. Use an ESP32-S3-DevKitC-1 v1.1 N16R8 and an activated ESP-IDF v6.1.1 PowerShell environment. The station needs Internet access over 2.4 GHz Wi-Fi, DNS and a reachable time server.

1. Store the production Relay's existing `ANTENNA_DEVICE_ID` and `ANTENNA_DEVICE_TOKEN` in the private file `.local/production/relay.env`. Provide the corresponding `ANTENNA_AGENT_TOKEN` for MCP client acceptance. These values come from the running deployment.
2. Provide the exact hotspot `ssid` and `password` as JSON strings in `.local/run/provision.json`. Optional `ntp_server` selects a reachable time server. The production build uses the ESP-IDF public root certificate bundle.
3. From the repository root, run the agent preflight and check the configured device ID against the intended USB board. Build the production image, then flash it to that board.

   ```powershell
   python scripts/test_agent.py --env-file .local/production/relay.env --preflight
   ./scripts/firmware-build.ps1
   ./scripts/firmware-build.ps1 -FlashPort COM6
   ```

Connect the MCP client at `https://mcp.tongji.sh/mcp` and call `inspect_device`. Match the online board's boot ID to the USB serial log. For the full Codex run, see the [production acceptance plan](docs/plans/0003-production-board-acceptance.md).

## Deploy the Relay on Linux

Run the published Relay image with Docker Compose behind a host Nginx. The image supports AMD64 and ARM64 and includes the SDK used by MCP clients. The [deployment guide](docs/cloud-deployment.md) covers Arch Linux setup, production TLS, a temporary development proxy, and data migration.

## Run the Windows LAN demo

Use an ESP32-S3-DevKitC-1 v1.1 N16R8, ESP-IDF v6.1.1, Go 1.25 or newer and a C compiler for SQLite. Activate the ESP-IDF PowerShell environment. The local setup script uses Python's `cryptography` package. The board test also uses `requests` and `websockets` with its synchronous client API.

1. Put the board and laptop on a reachable network. An iPhone hotspot needs 2.4 GHz for this board; enable Maximize Compatibility. Check the laptop's actual hotspot-facing IPv4 address with `ipconfig`. USB tethering and Wi-Fi can obtain different addresses.
2. From the repository root, generate the LAN CA, server certificate, independent bearer credentials, local firmware provisioning, and downloadable SDK. Enter the exact SSID including Unicode punctuation. The password prompt hides input.

   ```powershell
   python scripts/local_setup.py --ip <laptop-hotspot-ip> --ssid '<exact hotspot SSID>'
   ```

3. Start these services in separate terminals. The Relay listens on TCP 8443. The local event receiver listens on loopback port 8181. Each launcher builds its executable before starting it.

   ```powershell
   python scripts/run_local.py relay
   python scripts/run_local.py webhook
   ```

4. Select the LAN profile to use the local Relay URL, device credential and CA from the private provisioning file. The build uses `build/firmware-lan/sdkconfig` and the checked-in N16R8 defaults. Flashing replaces the application on the selected board. At boot it obtains network time before opening WSS. On an isolated LAN, set `ntp_server` in the private provisioning file to a reachable NTP server.

   ```powershell
   ./scripts/firmware-build.ps1 -RelayProfile lan
   ./scripts/firmware-build.ps1 -RelayProfile lan -FlashPort COM6
   ```

5. Inspect the board using MCP and run the hardware acceptance suite. The suite downloads the SDK through its scoped attachment, builds both modules, writes them to the board, and leaves the final module running. Press and release BOOT on the running board to deliver a physical event.

   ```powershell
   python scripts/test_board.py --inspect
   python scripts/test_board.py --deployments 20
   ```

The local launcher reads `.local/run/relay.json`. Configure your MCP client's Streamable HTTP endpoint as the configured HTTPS origin followed by `/mcp`, send `Authorization: Bearer <ANTENNA_AGENT_TOKEN>`, and trust `.local/run/ca.pem`. Keep the private provisioning directory on this computer. If the host address changes, repeat setup for the new address, restart the Relay, and rebuild and flash the board. Existing local tokens and the CA key are reused.

## Using the running module

Discover its GPIO bindings, build profile and operations with `inspect_device`. Read the platform and peripheral skills using the returned IDs. Use `prepare_upload` and an authenticated raw HTTP PUT to transfer an ELF or binary input. Use `deploy_module` or `invoke_module`, then poll `get_job`. Fetch referenced outputs with `read_output`.

Open the example's `board_io` duplex channel and supply its token as a bearer header when connecting to the returned WSS URL. A three-byte RGB payload controls the LED. The board streams real button state with its uptime. The onboard BOOT button on GPIO0 and RGB LED on GPIO38 are the complete inventory for this assembly.

The base firmware keeps operating when the Relay disconnects. A cold boot clears the active module. Reuse the stored artifact ID to deploy it again.

## Development and deployment

- [Device wire protocol](docs/specs/device-protocol-v1.md)
- [Architecture decision](docs/adrs/0001-relay-and-module-lifecycle.md)
- [Relay container and TLS termination](docs/adrs/0002-compose-relay.md)
- [Implementation and acceptance plan](docs/plans/0001-antenna-v01.md)
- [Module authoring guide](sdk/README.md)
- [Changelog](CHANGELOG.md)

Run `go test -race ./...` and `go vet ./...` in `relay/`. The tests exercise an actual HTTPS MCP client and WSS peer, SQLite persistence, event retry, transfer integrity, and scoped credentials. The board test records physical measurements in `.local/run/board-results.json`.

To exercise the distributed image locally, build it with `docker build -t antenna-relay:dev .` and run `ANTENNA_IMAGE=antenna-relay:dev bash scripts/test-compose.sh` from the repository root with Docker Compose, Go, OpenSSL, Python and Nginx installed. The test creates a temporary proxy and data volume.

For a release, move the Unreleased entries to a dated `## X.Y.Z - YYYY-MM-DD` changelog section with a one-paragraph summary. Update the default version in the Relay, Dockerfile, Compose file and deployment guide, then push the corresponding `vX.Y.Z` tag. GitHub Actions verifies each native image, publishes the multi-platform image to GHCR and creates the release with the summary and deployment link.

## License

Antenna is licensed under the Apache License, Version 2.0. The downloadable SDK includes a copy. See [LICENSE](LICENSE).

