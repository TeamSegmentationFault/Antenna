# Changelog

## Unreleased

## 0.1.2 - 2026-12-06

Agents can now build ESP32-S3 modules on AMD64 and ARM64 Linux using Espressif's standalone Xtensa toolchain. The board firmware connects to the production Relay over TLS 1.3, and a native Codex acceptance workflow exercises module deployment, binary transfers and duplex control on a physical board.

### Changed

- The platform Skill and SDK guide now target Espressif's standalone Xtensa toolchain for module builds on Linux AMD64 and ARM64. They include the official archive checksums and a build recipe that runs without root privileges.
- ESP32-S3 firmware builds default to the public Relay at `mcp.tongji.sh`, negotiate TLS 1.3 and validate its certificate with the ESP-IDF root bundle. Select `-RelayProfile lan` to build with a local Relay URL and CA.

### Added

- A production acceptance workflow for Codex to discover a connected board over MCP, build and deploy a custom RGB operation, verify its device readback, and exercise bulk data and a duplex channel.

## 0.1.1 - 2026-12-06

Deploy the Relay with Docker Compose behind Nginx on AMD64 or ARM64. The published image includes the module SDK.

### Added

- An AMD64 and ARM64 Relay image with bundled skills and SDK, published to GHCR by GitHub Actions on version tags.
- Docker Compose deployment with a persistent data volume and an explicit proxy listener for host Nginx. The Arch Linux guide includes production and temporary development configurations.
- A Go Relay with nine Streamable HTTP MCP tools for device discovery, build skills, module deployment, runtime calls, binary objects and duplex channels.
- ESP32-S3-DevKitC-1 v1.1 N16R8 firmware with Wi-Fi station mode, authenticated WSS, GPIO inventory and hot replacement of resident Xtensa ELF modules.
- Persistent jobs, device reconnection and reconciliation, scoped transfer tickets, and authenticated webhook delivery with retries and event deduplication.
- A downloadable C module SDK, two BOOT/RGB examples and a digest-pinned ESP-IDF v6.1.1 container recipe.
- LAN provisioning, hardware acceptance tools, measured performance results, and a Linux deployment guide.

### Security

- The board synchronizes its clock and checks the Relay certificate's trust chain, hostname and validity dates. Agent, device and webhook credentials have separate roles.
- Local credentials, private keys, event data, build measurements and design notes under `.local/` are excluded from Git.

### Licensing

- The project and its downloadable SDK are distributed under the Apache License, Version 2.0.

