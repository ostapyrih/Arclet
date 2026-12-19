# ABI 1.0: where the work stands

Released on 19 December 2026: Arclet OS 0.2.0, SDK 0.2.0, Studio Core 0.2.0, CLI 0.2.1,
Store 0.4.0 in the catalog; Arclet Network accepts only SDK 0.2.0 uploads. The contract
is [`abi-1.0.md`](abi-1.0.md), the checklist [`abi-1.0-checklist.md`](abi-1.0-checklist.md).

## Verified

- `./arclet test` passes (admission fixtures, loader, Store catalog, simulator games,
  system apps); SDK, CLI, Store and Network (Go) tests pass in CI.
- Firmware builds for all six boards in CI. Breadboard Mono: Flash 95.7% (1 504 475 B).
- Studio: one Firefly Hollow build runs on a mono 128×64 and a colour 320×240 panel.
- Store catalog republished on ABI 1.0: Store 0.4.0, Java ME 0.2.0, soft3d 0.2.0.

## Not done

- No run on a physical board (Mono or colour).
- Studio GUI does not yet read structured results from Studio Core (checklist item).
- The SDK API reference on the docs site (`sdk-ref-*`) still describes SDK 0.1.12.
- Catalog games built with SDK 0.1.x were removed from the Store; they return when
  rebuilt with SDK 0.2.0 and reviewed again.
