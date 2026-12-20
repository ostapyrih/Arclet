# Arclet OS releases

After bumping `os/version.txt`, run **Actions → Release** on main. One version, source
commit and GitHub Release (`vX.Y.Z`) cover all physical boards and one virtual
`studio-s3` board. Mono, H1 and Kodeck on the emulator share this factory; no
device setting, extra release, or second manual publish is needed.

* Physical boards keep the existing signed `firmware.json` and per-board images.
* Studio discovers `releases/latest/download/firmware-studio-s3.json` and its
  adjacent `.sig`. Its signed manifest points at this same immutable version's
  `factory-studio-s3.bin` (initialize new flash) and `firmware-studio-s3.bin`
  (in-guest OTA, preserving saves). Never flash these images to a physical board.
* The same release contains the signed guest ZIP, link receipts, and corresponding
  sources/notices. The build rejects unexpected linked archives and tests boot as
  both Mono and Kodeck before any target is published.
* Old version tags and their signed assets are not rewritten. Existing clients
  hard-coded to `releases/download/studio-s3/firmware.json` retain the last
  legacy channel; update the launcher to discover future OS releases. Existing
  virtual consoles can alternatively set a **versioned** URL such as
  `releases/download/vX.Y.Z/firmware-studio-s3.json` for one update, then
  restore the default URL in the updated guest.
  A pinned IPA never silently switches to another image.
