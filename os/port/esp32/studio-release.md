# Studio S3 firmware releases

The Studio S3 virtual hardware runs one platform image on desktop and iOS, regardless
of the selected Mono, H1 or Kodeck controls. This firmware is built from Arclet OS
and versioned by `os/version.txt`, not by the iOS app or desktop Studio version.

On the default branch, run **Actions → Release Studio S3**. Leave **Publish**
off to build and inspect the signed Actions artifact. Enable **Publish** only
to create the virtual GitHub release. The six physical-board builds and their
`vX.Y.Z` release workflow remain independent and unchanged.

* Stable signed discovery:
  `https://github.com/ostapyrih/Arclet/releases/download/studio-s3/firmware.json`
  and the adjacent `firmware.json.sig` (the established ArcCert + ArcSignature).
* Versioned Studio prerelease: `studio-s3-vX.Y.Z`. Its signed manifest points to
  `factory-studio-s3.bin` in `factory.studio-s3` and `firmware-studio-s3.bin`
  in `images.studio-s3`. Both entries include SHA-512, exact size, absolute
  immutable release URL and the `arclet_16mb_fs` layout. Both releases use
  prerelease/non-latest settings. Do not query GitHub's generic latest endpoint
  for virtual firmware.
* The factory image initializes a **new** virtual flash. Normal launches reuse
  existing virtual flash, never rebuild OS locally or overwrite saves. The OTA
  application image is for the guest's inactive slot and leaves storage intact;
  it is not a factory image and is not installable on physical boards.
* Verify the manifest against the existing production project root and the
  `system` certificate, then verify the exact asset length and SHA-512. During
  pointer publication the two stable objects can briefly be out of sync. Reject
  the pair, retry with a short bound, or use a previously verified cached image.
  Do not disable or bypass verification. If the publication step fails after
  creating the immutable release, rerun the failed job (same signed artifact)
  to repair the stable pointer without replacing the versioned assets.
