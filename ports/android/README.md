# Android development port

Use the sibling rac-native-launcher checkout's [Android build instructions](../../../rac-native-launcher/android/README.md) for the ISO installer, on-device build and virtual gamepad. Build against the separate rac-engine Android branch via `RAC_ENGINE_DIR` during development. Do not repoint the engine gitlink or change the simulation manifest for local testing.

The launcher loads the locally linked library through the NativeActivity entry point. The Android host gets its working directory and persistent settings/save root from `RAC_ANDROID_ROOT` and `RAC_ANDROID_USER`. The latter stays outside the two installation directories. It receives pad input from the Android event queue and the launcher's multi-touch view. The optional Gradle app here is the legacy developer harness for prepared data, with a separate application ID. It does not include the new launcher.

## Test a LAN session

Use the same game and engine source trees, including local changes, and matching disc data on both ends. Build the Linux executable with `RAC1_NET_LOBBY=ON`. Compare the generated `src/game/net/rac1_sim_id.h` headers, then run in a game checkout with prepared assets and isolated user data.

```sh
test_home=$(mktemp -d)
HOME="$test_home" XDG_CONFIG_HOME="$test_home/config" XDG_DATA_HOME="$test_home/data" \
RAC1_MEMCARD_DIR="$test_home/cards" RAC1_HEADLESS=1 RAC1_FRAMES=6000 \
RAC1_NET_AUTO=host RAC1_NET_AUTO_AT=400 RAC1_NET_AUTO_DRIVER=heroes \
RAC1_NET_AUTO_PLAYERS=2 RAC1_NET_SYNCED=1 RAC1_NET_DROP_IN=1 RAC1_NET_RELAY="" \
  ./build/rac1-native
```

On Android, choose Multiplayer → Online → Join → LAN. Check the actual session start, state transfer and hashes in both game logs. A LAN listing or successful handshake only checks discovery or negotiation. For cross-version changes, follow [multiplayer compatibility](../../docs/multiplayer-versions.md).

## Current scope

ARM64, Android 10 or later, Vulkan 1.3. Vulkan-only launch uses the existing graphics settings and safety hooks. Review the small Android guards when rebasing the display and safe-mode work. Movies are skipped while the MPEG-2 decoder is unavailable. Direct Linux HID access and thread affinity are disabled on Android.
