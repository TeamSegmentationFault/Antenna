# Deploy the Relay on Linux

Run one Relay process with a stable DNS name, a server TLS certificate for that name, and a persistent disk. MCP, uploads, downloads and device or client WebSockets share the same origin. The agent's build environment needs to reach the HTTPS origin to PUT bytes. The board only needs outbound network access.

## Build and configure

Install Go 1.25 or newer, a C compiler with the platform's libc headers, and Python with cryptography. From a source checkout, package the SDK and build the Relay for the host.

```sh
python3 scripts/local_setup.py --package-only
(cd relay && CGO_ENABLED=1 go build -trimpath -o ../build-relay .)
```

Create an unprivileged system user named `antenna`. Install `build-relay` as `/opt/antenna/relay` and copy the entire `skills/` tree including its generated SDK attachment to `/opt/antenna/skills/`. Provision independently generated agent, device and webhook credentials. Store the following in `/etc/antenna/relay.env` with restricted permissions. Replace the example domain and markers before starting the service.

```ini
ANTENNA_LISTEN=:443
ANTENNA_BASE_URL=https://relay.example.org
ANTENNA_TLS_CERT=/etc/antenna/tls/fullchain.pem
ANTENNA_TLS_KEY=/etc/antenna/tls/privkey.pem
ANTENNA_DEVICE_ID=board-demo
ANTENNA_AGENT_TOKEN=<random-agent-credential>
ANTENNA_DEVICE_TOKEN=<random-device-credential>
ANTENNA_DATA_DIR=/var/lib/antenna
ANTENNA_SKILLS_DIR=/opt/antenna/skills
ANTENNA_WEBHOOK_URL=https://agent.example.org/events
ANTENNA_WEBHOOK_TOKEN=<shared-webhook-credential>
```

A minimal systemd unit for `/etc/systemd/system/antenna.service` follows. Give the service user read access to the server certificate chain and its private key. Arrange certificate renewal and a service restart after renewal.

```ini
[Unit]
Description=Antenna MCP Relay
After=network-online.target

[Service]
User=antenna
Group=antenna
EnvironmentFile=/etc/antenna/relay.env
ExecStart=/opt/antenna/relay
StateDirectory=antenna
AmbientCapabilities=CAP_NET_BIND_SERVICE
CapabilityBoundingSet=CAP_NET_BIND_SERVICE
NoNewPrivileges=true
UMask=0077
Restart=on-failure

[Install]
WantedBy=multi-user.target
```

Reload systemd, enable and start `antenna.service`, and permit inbound TCP 443 in the host and hosting provider firewall. Inspect the journal for the listener and the authenticated device hello. Back up `/var/lib/antenna` as one coherent SQLite database and object set. For a filesystem copy, stop the service first. Restore that directory with the service account as owner.

## Point the board and agent at the public origin

On the board build host, create a private provisioning file with `ssid`, `password`, `device_id`, `device_token`, `relay_url` and `ca_file`. Set `relay_url` to `wss://relay.example.org/v1/device/ws` and `ca_file` to a PEM trust anchor for the server chain. The firmware verifies the certificate name and chain. Build with `scripts/firmware-build.ps1 -ProvisionFile <path> -FlashPort COM6`.

Configure the agent for Streamable HTTP at `https://relay.example.org/mcp` and provide its bearer token. Verify `tools/list`, `inspect_device`, the platform skill download, and one complete upload and board invocation. A cloud build sandbox retrieves the SDK with the attachment-specific token and runs the digest-pinned container command in the platform skill.

## Webhook contract

The Relay POSTs authenticated JSON to the configured URL and sets `Idempotency-Key` to the device/event identity. The body includes device_id, event_id, deployment_id, name, uptime_ms, payload and output_ids. The receiver authenticates the token, durably accepts the idempotency key and associated work, and returns a 2xx response. Repeated delivery of the same key must return success without creating another run. Bind the device to its authorized conversation at the receiving host.

For local validation, `go run ./cmd/webhook` from `relay/` starts the reference receiver. Set `ANTENNA_WEBHOOK_TOKEN`, `ANTENNA_DATA_DIR` and optionally `ANTENNA_WEBHOOK_LISTEN` (default `127.0.0.1:8181`). The receiver logs accepted event IDs and persists receipts to `webhook.db`. A production host can enqueue its actual agent run in the same durable acceptance transaction.

