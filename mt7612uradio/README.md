# mt7612uradio 鈥?dedicated MediaTek MT7612U USB AirDrop radio

`mt7612uradio/` is a standalone NPP-Radio v1 plugin for a dedicated
MediaTek MT7612U USB adapter (`0E8D:7612`, WinUSB). It exposes the existing
`radio_link.h` v3 radio pipe to `awdld`; it does not implement AWDL/OWL
itself, and the standard runtime contract remains the upstream adapter
`awdl0` plus pipe `\\.\pipe\winawdl-radio`.

## Limits and contract

- **Hardware:** USB `0E8D:7612` only, driver `winusb` only, one explicitly
  selected device instance.
- **Radio mode:** AWDL only, fixed channel **149**, width **20 MHz**, no
  station and no concurrent mode (`radio.json` declares `channels: [149]`).
- **Identity:** the service passes `--card-instance` plus the captured
  `--card-location`, optional `--card-serial` and optional
  `--card-container`. The plugin re-enumerates with `nusb` and fails closed
  on any instance, WinUSB driver, location, serial (including absence) or
  container mismatch; it never falls back to another USB device or to the
  built-in BE200 path. `nusb` does not expose a container id, so a supplied
  container requirement is rejected until a verifier exists.
- **Interface list:** `nekodrop-mt7612u.exe --list-interfaces` prints a JSON
  array of USB Wi-Fi candidates using the same inclusion rule and
  `USB:bus=<id>;port_chain=[...]` location string as the service. The service
  uses this read-only output for its interface rows.
- **Startup:** the plugin binds `\\.\pipe\winawdl-radio` before touching the
  card, initializes the selected stick, emits
  `{"v":1,"event":"ready","channel":149}` only after both succeed, then
  waits up to 15 seconds for `awdld` to connect. Pipe/hardware failures emit
  an NPP `fault` JSON event with a concrete reason and exit non-zero.
- **No legacy pipe or interface override:** the plugin has no alternate pipe
  CLI or environment-variable compatibility switch. The standard upstream
  `awdl0` + `winawdl-radio` contract is the only supported release contract.

## Firmware and licensing

- **Firmware is user-supplied and never bundled or downloaded.** The user
  must provide `mt7662_rom_patch.bin` and `mt7662.bin` in `firmware/` beside
  the built executable, subject to the MediaTek/Ralink firmware notice in
  `licenses/mt7662-firmware.txt`. No `.bin` files are present in this tree.
- **Plugin code:** GPL-2.0-only, matching NekoDrop (`LICENSE` at repository
  root).
- **MT7612U driver dependency:** the `vendor/mt7612u/` crate is a vendored
  subset of HowlDrop (`https://github.com/MrSco/howl-drop`) at revision
  `f9fb7280f84c2cfe132dd4e2f11bfd21a3c113d6`, MIT licensed; the exact upstream
  paths and local modifications are documented in
  `vendor/mt7612u/NOTICE.md`. The license text is kept in
  `vendor/mt7612u/LICENSE` and `licenses/HowlDrop-MIT.txt`. The plugin
  depends on it through a relative Cargo path, so no external checkout or
  absolute path is required.

## Build and offline tests

From the repository root:

```powershell
cargo test --locked --offline --manifest-path mt7612uradio/Cargo.toml
cargo build --locked --offline --manifest-path mt7612uradio/Cargo.toml
```

The tests cover argument limits (149/20 only), strict identity validation,
`ready` suppression until the pipe is bound, the upstream radio pipe ABI,
the service/plugin USB identity representation, and the `firmware/` path
contract. They use no hardware, no firmware, and no radio/network traffic.

## Packaging and signing (maintainer action required)

`mt7612uradio/radio.json` is the source manifest and intentionally has **no**
`entry.exeSha256` and **no** `radio.json.sig`: this repository does not ship
built binaries or signing keys. When producing an installable plugin bundle,
the release/packaging step must:

1. build `nekodrop-mt7612u.exe` for the target (Windows x64, MSVC or GNU);
2. copy it beside `radio.json`, `licenses/` and `firmware/` (firmware only
   from the user's own copy, never into the repository);
3. insert the built binary's SHA-256 into `entry.exeSha256`; and
4. sign `radio.json` with the NPP-Radio release key to produce
   `radio.json.sig`.

The local-development switch `allowUnsignedLocalRadioPlugins=true` is only
for isolated local testing; do not ship a self-made or placeholder signature.
