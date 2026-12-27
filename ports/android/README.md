# Android development port

Use the sibling rac-native-launcher checkout's [Android build instructions](../../../rac-native-launcher/android/README.md) for the ISO installer, on-device build and virtual gamepad. Build against the separate rac-engine Android branch via `RAC_ENGINE_DIR` during development. Do not repoint the engine gitlink or change the simulation manifest for local testing.

The launcher loads the locally linked library through the NativeActivity entry point. The Android host gets its working directory and persistent settings/save root from `RAC_ANDROID_ROOT` and `RAC_ANDROID_USER`. The latter stays outside the two installation directories. It receives pad input from the Android event queue and the launcher's multi-touch view. The optional Gradle app here is the legacy developer harness for prepared data, with a separate application ID. It does not include the new launcher.

## Test a LAN session

Use the same game and engine source trees, including local changes, and matching disc data on both ends. Build the Linux executable with `RAC1_NET_LOBBY=ON`. Compare the generated `src/game/net/rac1_sim_id.h` headers, then run in a game checkout with prepared assets and isolated user data.

```sh
test_home=$(mktemp -d)
HOME="$test_home" XDG_CONFIG_HOME="$test_home/config" XDG_DATA_HOME="$test_home/data" \
RAC1_MEMCARD_DIR="$test_home/cards" RAC1_HEADLESS=1 RAC1_ADVANCED=1 RAC1_FRAMES=9999 \
RAC1_NET_AUTO=host RAC1_NET_AUTO_AT=1200 RAC1_NET_AUTO_DRIVER=heroes \
RAC1_NET_AUTO_PLAYERS=2 RAC1_NET_SYNCED=1 RAC1_NET_DROP_IN=1 RAC1_NET_RELAY="" \
  ./build/rac1-native
```

Keep `RAC1_ADVANCED=1` for the touch tests. By default a headless host disables enhancements for all players, including Modern and Lock-Strafe.

On Android, choose Multiplayer → Online → Join → LAN. Check the actual session start, state transfer and hashes in both game logs. A LAN listing or successful handshake only checks discovery or negotiation. For cross-version changes, follow [multiplayer compatibility](../../docs/multiplayer-versions.md).

## Current scope

ARM64, Android 10 or later, Vulkan 1.3. Vulkan-only launch uses the existing graphics settings and safety hooks. Review the small Android guards when rebasing the display and safe-mode work. Android uses the shared engine’s built-in MPEG-2 decoder. Keep movies enabled when configuring the Android kit. Direct Linux HID access and thread affinity are disabled on Android.

## Touch movement in RAC1

Preview 4 uses the virtual cross for automatic strafe during normal gameplay. The left stick remains independent. In Modern the cross holds the existing aim action until release, using the player's camera configuration. In Lock-Strafe the cross also keeps the heading with the wrench, without turning on weapon targeting. Third Person and menu navigation use the original directions. Physical pads and keyboard directions do not request automatic strafe.

The Android host samples the cross before merging hardware input. RAC1 carries its source in bit 2 of the existing pad record flags, alongside the directional buttons. This keeps the record at 15 bytes. Each peer evaluates the action under that hero's own controls. Rebuild the desktop peer from the same sources for LAN testing. With the tablet as player 2, hold and release the cross on Veldin, compare the player's facing on both peers, then check both logs for desyncs.

For a local regression check of profile exchange, run `python3 tools/net/test_coop_start.py ./build/rac1-native --modern-guest` from the prepared RAC1 checkout. It checks that the host applies Third Person to player 1 and Modern with RAC3 movement to player 2. Repeat the physical touch test on Android to verify the cross itself.
