# Graphics and gamepad adapter boundaries

The official graphics and gamepad feature tables retain their original V1 prefix.
Their optional extensions are declared in `pal4mods/graphics_video.h` and
`pal4mods/gamepad_routing.h`. A host must check `struct_size` before accessing
an extension. Older graphics providers can use the compatibility bridge. Older gamepad providers must be updated; there is no second copy of the controller state machine in the host.

The graphics provider selects the video rectangle and executes the frame policy
(update, draw, or close) through game-facing callbacks. The host resolves the
native game calls and records media events. Texture availability is queried after
the update to preserve native playback ordering.

The gamepad provider selects input context, configured button action, D-pad mode,
and gameplay shortcut action. The same existing policy implementations are reused
by the official provider and by the legacy compatibility path. Device polling and
camera pitch are also provider-owned. The full per-frame controller state machine is hosted by the official gamepad DLL.
The private same-build bridge provides shared game state, UI and input operations,
VR interactions and four-party operations without duplicating runtime state. The
host retains native game-control hook adapters. MOD settings are read by the DLL
through `get_setting`; the host consumes the provider's interpreted values.
Old gamepad providers lacking the runtime extension must be upgraded. Legacy
non-MOD runtime uses its existing persisted preferences through the bridge.
