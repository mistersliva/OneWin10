# OneWin10 — Windows 10 Mobile (Dedicated OneOS Edition)

[![Release](https://img.shields.io/github/v/release/mistersliva/OneWin10?style=flat-square&color=1C5FD6)](https://github.com/mistersliva/OneWin10/releases/latest)
[![License: GPL v3](https://img.shields.io/badge/License-GPLv3-blue.svg?style=flat-square)](LICENSE)

**OneWin10** runs unmodified **Windows 10 Mobile (ARM64, Build 10.0.15254)** alongside Samsung One UI on rooted ARM64 Android phones using **real OneOS-style userspace takeover** — stopping One UI (`zygote` + `system_server`) and booting Windows 10 Mobile directly onto `SurfaceFlinger` at up to **120 Hz** with **Vulkan GPU acceleration**.

- **Dedicated Package ID:** `com.onewin10.os` (coexists cleanly with both OneOS and WinDroid).
- **Windows 10 Mobile Only:** All other Android guest systems from OneOS have been removed.
- **No VM, No Flashing:** Unmodified ARM64 Windows 10 Mobile binaries execute natively on the phone's CPU via the user-mode NT kernel (`pocketnt`) and Vulkan D3D11 worker (`pntgpu`).
- **Devices tested:** only on **Samsung S25 (S931B `pa1q`)**.

---

## Features

- **Real OneOS Userspace Takeover:** Stops One UI (`ctl.stop zygote`), frees host RAM/CPU, removes Android's 32-child-process limit (`POCKETNT_PROCESSES=0`), disarms & feeds Samsung's `WatchdogSoftdog` (`/dev/watchdog`), and renders Windows 10 Mobile 1:1 on the full physical display via standalone `app_process64` + `SurfaceControl` + `libw10mscreen.so`.
- **120 Hz & Low-Latency Pipeline:**
  - Kernel dirty-frame coalescing reduced to `≤ 1.5 ms` at ≥ 90 Hz (`kernel/src/win32k/host.cpp`).
  - Hardware **Vulkan GPU (`pntgpu`)** enabled by default (`Adreno`, `Mali`, `Xclipse`), with automatic fallback to WARP.
  - Triple-buffered `AHardwareBuffer` + `EGLImageKHR` + NEON non-temporal stores (`w10m-screen`).
  - Locks One UI LTPO refresh rate during sessions and restores it automatically upon return.
- **Hardware & System Bridges (while One UI is stopped):**
  - Raw Linux multi-touch (`sec_touchscreen` / MT Protocol B) and hardware volume buttons via `/dev/input/event*`.
  - Audio output directly to `audioserver` via AAudio (`w10m-sound`).
  - Live **Wi-Fi & Internet** while One UI is stopped (freezes Android Wi-Fi HAL / `wificond` / `wpa_supplicant` via `SIGSTOP` so `wlan0` keeps its radio link, pins `wlan0` policy routing, and uses direct UDP DNS in `pocketnt`).
  - Live **Battery level & charging status** and **Timezone** directly from Linux sysfs (`/sys/class/power_supply/battery`).
- **In-Windows OneWIN Control Center & Two Ways Back to One UI:**
  - Tap the **OneWIN** tile on the Windows 10 Mobile Start screen (or quick-press **Volume Up + Volume Down**) to open the Windows 10 Mobile-styled control center with **CPU/battery temperatures**, an **interactive brightness slider**, **live session/kernel logs**, and a **two-step confirmed Return to One UI**.
  - Hold **Volume Up + Volume Down for 3 seconds** anywhere inside Windows 10 Mobile for immediate return.
  - Automatic in-place One UI recovery (`SIGCONT` Wi-Fi daemons + `ctl.start zygote`) with a 30-second failsafe reboot if recovery stalls.
- **Built-in Store & Sideloading:** Pre-installed local Store server (`http://127.0.0.1:8088`) plus direct `.appx`, `.appxbundle`, `.msix`, `.msixbundle`, and `.xap` installation.

---

## Current Limitations

- **Bluetooth:** Not yet implemented in the `pocketnt` NT kernel.
- **Camera (Takeover Mode):** Android's `Camera2` API depends on `system_server` permission checks while `zygote` is stopped; a native NDK/HAL camera bridge is planned for a future release.
- **Microsoft Online Services:** Retired Microsoft servers (Microsoft Account sign-in, legacy Microsoft Store, OneDrive sync) no longer operate.

---

## Getting Started

1. Download and install the latest APK from [Releases](https://github.com/mistersliva/OneWin10/releases/latest).
2. Grant **Superuser (root)** to **OneWin10** (`com.onewin10.os`) in **KernelSU / Magisk / APatch**.
3. Open **OneWin10** and tap **Download & Set Up Windows 10 Mobile** to download and unpack `windows.w10p` (or import a local `.w10p` file).
4. Once setup finishes, tap **Switch to Windows 10 Mobile → Switch now**.
5. To return to One UI, tap **Back to One UI** on the Windows Start screen or hold **Volume Up + Volume Down for 3 seconds**.

---

## Building from Source

### Option 1: GitHub Actions (Recommended)
Run the **APK** workflow in the **Actions** tab (`.github/workflows/apk.yml`) to build `pocketnt`, `pntgpu`, all Rust crates, and a signed `OneWin10-*.apk`.

### Option 2: Local Build
Requirements: **JDK 21**, **Android SDK** (`platforms;android-36`, `build-tools;36.0.0`, `ndk;28.2.13676358`), **CMake 3.20+**, **Ninja**, **Rust** (`rustup target add aarch64-linux-android`).

```sh
export ANDROID_HOME=/path/to/android-sdk
export ANDROID_NDK_HOME=$ANDROID_HOME/ndk/28.2.13676358

# 1. Build the native ARM64 NT kernel (pocketnt + pntgpu)
cmake -S kernel -B work/build/kernel -G Ninja \
  -DCMAKE_TOOLCHAIN_FILE="$ANDROID_NDK_HOME/build/cmake/android.toolchain.cmake" \
  -DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM=android-31 -DCMAKE_BUILD_TYPE=Release
cmake --build work/build/kernel -j

# 2. Build Rust native libraries and OneWin10 APK (com.onewin10.os)
cd app
./gradlew assembleRelease -Pw10m.pack=
```

Output APK: `app/build/outputs/apk/release/OneWin10-release.apk`.

---

## Credits & License

Built on **[WinDroid](https://github.com/WindySha/WinDroid)** (GPLv3), **[PocketNT](https://github.com/everettjf/PocketNT)**, and inspired by **[OneOS](https://github.com/fahadalijaved/OneOS)** (Apache-2.0) and **[OneiOS](https://github.com/akshaynexus/OneiOS)**.

Licensed under the **GNU General Public License v3.0** — see [LICENSE](LICENSE) and [THIRD-PARTY.md](THIRD-PARTY.md).
