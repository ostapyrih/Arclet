# Arclet Multiplayer Canary

Private Testers candidate. Do not publish this sample on the public Store
to work around missing private Sessions/Runtime admission.

Requires SDK 0.1.8; use Studio Core 0.1.4 or Arclet OS 0.1.50. Register the
same signed WASM Sessions build first. Enable a two-seat WASM queue, and
create a Runtime template named pilot pinned to this exact version:
allow players, on-demand launch, at least two active instances.

1. Press A in two authorized clients to find the match. Both clients
   score with A. At two events they see MATCH COMPLETE.
2. B leaves the match; B again enters the hangar instance.
3. A prepares and transfers to outpost; A again returns. A failed
   destination leaves the client on the current instance; B exits.

The shared counter is just a fixture, not a leaderboard or durable result.
