# Rust transport RPC

Start `nekodrop-cli.exe daemon --events` and read stdout continuously as UTF-8 JSON Lines.
Match responses by their top-level `id`. Events may arrive before a response. A transport
starts only after an explicit request, so inspecting settings never starts discovery.
Use one owner for each protocol to avoid port conflicts with the desktop client.

## Commands

Every command takes a `params.protocol` string. Built-ins are `airdrop`, `localsend`,
`quickshare`, `huaweishare`, `mta` and `xiaomi`. For an installed third-party module,
use `plugin:<manifest.id>`. The respective settings switch must be enabled. AirDrop
uses `Discoverable`. A disabled or missing executable returns an error.

| Method | Additional params | Meaning |
| --- | --- | --- |
| `protocol.start` | none | Request supervised startup |
| `protocol.look` | `on` boolean | Set discovery, restored on worker restart |
| `protocol.stop` | none | Remove the registration and request shutdown |
| `transfer.send` | `id`, `peer`, either `files` or `urls` | Queue absolute file paths or HTTP(S) URLs |
| `transfer.answer` | `id`, `accept` boolean | Answer a received request |
| `transfer.cancel` | `id` | Cancel a send or incoming request |
| `plugin.reply` | `id`, `ok`, optional `text`, `button`, `error` | Answer a permission-checked host call once |

Use the peer and request identifiers exactly as emitted. For outbound transfers generate
a unique string ID separate from the RPC request ID. Wait for `protocol.started` before
submitting transfers. A queued response only acknowledges the local command queue.
Track `protocol.event` frames by protocol and `data.id` for the final outcome.

```json
{"id":1,"method":"protocol.start","params":{"protocol":"localsend"}}
{"id":2,"method":"protocol.look","params":{"protocol":"localsend","on":true}}
```

## Events and recovery

- `protocol.started` indicates the worker process and its command pipe are available.
  A network listener may still be initializing.
- `protocol.waiting`, `protocol.failed` and `protocol.stopped` report unavailable LAN,
  startup errors and process retirement. Crashed workers use a capped retry delay.
  Interrupted sends report failure and are never replayed.
- `protocol.event` wraps engine events under `data`, including `peer`, `asked`,
  `incoming`, `stored`, `lost` and `send`. The envelope identifies the originating protocol.
- `plugin.call` contains `data.id`, `data.name` and `data.args`. Check the requested action
  in the UI before acting. Calls expire after 60 seconds or on worker exit.
- `runtime.status` lists live protocols. After a daemon restart request the desired
  registrations again. Send `quit` or close stdin to stop all workers.

Only the installed `nekodrop-plugin-host.exe` relay may launch third-party modules.
It resolves the installed manifest and uses the existing Windows AppContainer launcher.
A missing relay or sandbox failure leaves the module offline.

## Windows smoke test

Build the debug CLI, LocalSend and sandbox relay, then run the test from the repo root.

```powershell
cargo build --locked --manifest-path rust/Cargo.toml -p nekodrop-cli -p nekodrop-localsend
dotnet build app/NekoDrop.PluginHost
python scripts/test-rust-transports.py --localsend
```

The test uses a stand-in AirDrop executable and a temporary AppContainer module.
The optional LocalSend check starts the real listener on port 53317 and transfers
a file over loopback. Omit `--localsend` when the port is already in use.
