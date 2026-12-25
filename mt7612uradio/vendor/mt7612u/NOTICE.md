# Vendored `mt7612u` driver crate

This directory contains the MT7612U USB radio driver subset from
[HowlDrop](https://github.com/MrSco/howl-drop):

- Source revision: `f9fb7280f84c2cfe132dd4e2f11bfd21a3c113d6`
- Upstream crate path: `crates/mt7612u`
- License: MIT (see `LICENSE`; the same text is also in
  `../../licenses/HowlDrop-MIT.txt`)

Copied files: `src/lib.rs`, `src/channel.rs`, `src/mcu.rs`, `src/rate.rs`,
`src/regs.rs`, `src/rx.rs`, `src/tx.rs`, `Cargo.toml` (rewritten as a
standalone manifest) and `LICENSE`.

Local modifications for this repository:

- Removed the `awdl` module and the `owly-awdl` dependency from the vendored
  copy, because the NekoDrop radio plugin uses only the MT7612U hardware
  driver. No driver logic was changed.
- Removed workspace-only manifest fields and examples that depended on the
  removed module.

The vendored copy is a normal relative path dependency of
`mt7612uradio/Cargo.toml`; no external checkout or absolute path is needed to
build the plugin.
