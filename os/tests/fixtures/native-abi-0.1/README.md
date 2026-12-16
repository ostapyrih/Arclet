# Immutable native Game ABI 0.1 regression package

The accompanying MIT example was compiled for ESP32 and ESP32-S3 by
the official Arclet-SDK v0.1.1 release, before the compatibility changes.
Payload SDK is 0.1.0, with archive SHA-256 `2a36b2de56c4d5afdd4973f1810704afd3597f33889a7ef0422f9949851b9cbb`.
It was signed with an independent test-only Ed25519 key. Only its public key
is retained, and only the host loader regression trusts it. Do not copy
this key to the firmware keyring. Do not rebuild or re-sign the test during CI.

Original .arc SHA-256: `c1ada3ccd50b0c5702eca8f59b28c61a6db84e05b4fc694673a82eb88d56d668`.
