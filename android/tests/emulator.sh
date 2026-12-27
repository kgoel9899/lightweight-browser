#!/usr/bin/env bash
# Starts an Android emulator without a window: emulator.sh [API level] [memory in MB]. Needs the Android SDK and KVM.
# With "get" as a third word it only downloads what that needs.
set -euo pipefail
api=${1:-36}; ram=${2:-4096}; sdk=${ANDROID_HOME:?}; image="system-images;android-$api;google_apis;x86_64"
bin=$sdk/cmdline-tools/latest/bin
if [ ! -d "$sdk/system-images/android-$api/google_apis/x86_64" ] || [ ! -x "$sdk/emulator/emulator" ]; then
  (yes 2>/dev/null || true) | "$bin/sdkmanager" --install "$image" emulator platform-tools > /tmp/sdk.log 2>&1 || { grep -v '%' /tmp/sdk.log | tail -20; exit 1; }
fi
[ "${3:-}" = get ] && exit 0
export ANDROID_AVD_HOME=${ANDROID_AVD_HOME:-$HOME/.android/avd}; mkdir -p "$ANDROID_AVD_HOME"
echo no | "$bin/avdmanager" create avd --force -n feather -k "$image" -d pixel_6 > /dev/null
avd=$ANDROID_AVD_HOME/feather.avd
sed -i '/^hw.ramSize\|^hw.lcd\|^disk.dataPartition.size\|^hw.keyboard=/d' "$avd/config.ini"
printf 'hw.ramSize=%s\nhw.lcd.width=1080\nhw.lcd.height=2280\nhw.lcd.density=420\ndisk.dataPartition.size=3G\nhw.keyboard=yes\n' "$ram" >> "$avd/config.ini"
# Without Vulkan and the PC's video decoder: heavy pages and videos bring the emulator down with them.
nohup "$sdk/emulator/emulator" -avd feather -no-window -no-snapshot -no-boot-anim -no-audio -gpu swiftshader_indirect -feature -Vulkan,-HardwareDecoder -memory "$ram" -cores "$(nproc)" > /tmp/emulator.log 2>&1 &
for _ in $(seq 150); do
  kill -0 $! 2>/dev/null || break
  [ "$(timeout 5 "$sdk/platform-tools/adb" shell getprop sys.boot_completed 2>/dev/null | tr -d '\r')" = 1 ] && break
  sleep 2
done
adb() { timeout 60 "$sdk/platform-tools/adb" "$@"; }
if [ "$(adb shell getprop sys.boot_completed 2>/dev/null | tr -d '\r')" != 1 ]; then echo "The emulator didn't start"; tail -40 /tmp/emulator.log; exit 1; fi
# A freshly made phone is busy for a while. Wait until it has calmed down, and keep its "isn't responding" boxes away.
adb root > /dev/null || true; sleep 2; adb wait-for-device || true
adb shell 'settings put global hide_error_dialogs 1; settings put global window_animation_scale 0; settings put global transition_animation_scale 0; settings put global animator_duration_scale 0' || true
for _ in $(seq 24); do
  load=$(adb shell cat /proc/loadavg 2>/dev/null | cut -d. -f1 || true)
  [ "${load:-9}" -lt 4 ] && break
  sleep 5
done
echo "Android $api is up, load ${load:-unknown}"
