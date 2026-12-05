# ESP32-S3 v2 capabilities on the v1 device transport

The authenticated device WebSocket retains its existing framing and version. The board advertises `antenna-host@2`, `antenna-s3-build@2` and its supported features in its hello. A Relay can serve an older board and its original module SDK during a staged rollout. A v2 board requires modules built for its compatibility tuple.

| Message | Purpose |
| --- | --- |
| `hello`, `device.status` | Supply confirmed inventory and runtime state, including `active_deployment`, `previous_deployment`, `persistence` and `last_crash`. A new boot supplies a fresh boot ID. |
| `inventory.apply` | Relay sends a monotonic `inventory_revision` and the full selected `peripheral_ids`. The board supplies the fixed wiring. |
| `inventory.result` | Board returns the revision and the applied `peripherals`, or an error. A newer pending desired revision remains pending until confirmed. |
| `module.stop`, `module.rollback`, `device.reboot` | Guarded operational jobs carry `expected_boot_id`, nullable `expected_active` and request identity. Rollback also checks `expected_previous` and receives a fresh deployment ID. |
| `module.result` | Operational acknowledgment. A reboot completes after a different boot ID is reported. If the reboot interrupts delivery of its ordinary acknowledgment, the next hello can supply `last_control` matching the request ID, job ID and originating boot ID. |
| `job.diagnostic` | A bounded diagnostic for a job carries `job_id`, `level`, `message` and `uptime_ms`. A recent fault snapshot is also available after reconnect. |

## Inventory and discovery

GPIO0 BOOT and GPIO38 RGB are mandatory. `st7789_gmt020` and `cam12_usb` are optional. The first board boot has only mandatory peripherals. The Relay records desired state in SQLite and the device restores the last confirmed selection locally while disconnected. The demo page locks editing during module execution. A stale edit fails without replacing a newer selection.

Authenticated MCP clients discover device snapshots at `antenna://devices/<device_id>` and versioned Skill text at `antenna://skills/<category>/<name>@<version>`. `list_devices` includes the provisioned ID before its first connection. Use `get_skill` to obtain transferable attachment credentials.

## Module qualification

The device runs its application worker before joining Wi-Fi. A candidate qualifies after 30 healthy seconds or explicit successful application completion. The Flash update protects the incumbent verified image, checks the new written bytes and commits the catalog transition. The two-slot capacity can leave one healthy image if power fails during the oldest-slot overwrite.

Reboot and rollback create a fresh activation identity. Channels and invocations bind to their activation. A module-attributed crash quarantines the faulty version and returns to the base firmware. A deliberate stop disables automatic restart until a deployment or explicit rollback. Build with the SDK's `--debug` option to retain a matching executable for translating module addresses.
