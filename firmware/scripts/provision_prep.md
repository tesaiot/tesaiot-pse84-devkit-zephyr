# Edge Protect Provisioning Preparation (SPEC T2.8)

Status: PREPARATION ONLY. Nothing in this repo performs provisioning.

## Hard rules

1. **Provisioning is irreversible.** OEM-key provisioning advances the
   device lifecycle state permanently. A mistake bricks the board for
   normal development.
2. **Sacrificial board only.** T2.8 is executed late in the project on a
   dedicated KIT_PSE84_AI unit that is expected to be lost to development.
3. **Read-only until then.** The only sanctioned commands are the ones in
   `provision_check.sh` (`edgeprotecttools version`,
   `edgeprotecttools -t pse84 device-info`, `probe-list`). Never run
   `provision-device`, `create-provisioning-packet`, key injection or
   lifecycle-transition commands against a board outside the sacrificial
   T2.8 session.

## Tooling

- `edgeprotecttools` (Infineon Edge Protect Tools), installed via pip.
  User install lands in `~/Library/Python/3.14/bin` - the scripts export
  that onto PATH.
- KitProg3 provides the access port; close any OpenOCD/probe-rs session
  before running `edgeprotecttools` (they contend for the probe).

## Current state read-out

```
scripts/provision_check.sh
```

Expected on a virgin kit: lifecycle NORMAL, silicon family PSE84,
no OEM key material. Record the output in the project log before and
after any future provisioning session.

## T2.8 session outline (for the future sacrificial run - do NOT execute)

1. `edgeprotecttools -t pse84 init` in a scratch workspace (generates
   default policy templates; local files only, still safe).
2. Generate OEM key pair (local files only, still safe). Store in the
   project secret store, never in git.
3. Review policy JSON: boot configuration, debug policy (keep DAP open
   for the first attempt), key hashes.
4. `create-provisioning-packet` (local artifact, still safe).
5. `provision-device` - **THE IRREVERSIBLE STEP**. Only on the
   sacrificial board, only after steps 1-4 reviewed by a second person.
6. Verify signed-image boot with the OEM key; record `device-info` delta.

References: Infineon AN235935 (PSOC Edge security), Edge Protect Tools
user guide (`edgeprotecttools --help`, per-command `--help`).
