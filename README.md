# OneWin10 — Windows 10 Mobile (Dedicated OneOS Edition)

**OneWin10** — выделенный порт **Windows 10 Mobile (ARM64, Build 10.0.15254)** в формате OneOS с отдельным именем пакета **`com.onewin10.os`** (можно устанавливать рядом с оригинальным OneOS и WinDroid). Все остальные Android-системы из OneOS (ColorOS, Pixel, HyperOS, Nothing OS, OriginOS, OxygenOS, LineageOS и т.д.) полностью вырезаны — оставлена **только Windows 10 Mobile**.

## Что сделано

- **Новое имя пакета:** `com.onewin10.os` (не конфликтует с `com.fahadali.oneos` и `run.w10m.app`).
- **Только Windows 10 Mobile:** единая панель запуска в стиле OneOS (`OneOsDashboardActivity`) без списка других ОС.
- **Нативный запуск ARM64 (движок WinDroid / PocketNT):** бинарники Windows 10 Mobile выполняются напрямую на процессоре ARM64 без тяжёлой виртуальной машины через пользовательское NT-ядро (`pocketnt`, перехват `svc` через `seccomp`) и аппаратное ускорение **Vulkan** (`pntgpu`).
- **Поддержка 120 Гц и оптимизация против лагов:**
  - В ядре (`kernel/src/win32k/host.cpp`) снижена задержка склейки грязных кадров при ≥ 90 Гц до `≤ 1.5 мс` (вместо `4.2 мс`), чтобы не съедать половину бюджета кадра на 120 Гц (`8.33 мс`).
  - Аппаратное ускорение **Vulkan GPU (`pntgpu`)** включено по умолчанию (`Windows.kt`).
  - В `MainActivity.kt` принудительно выставляются `preferredDisplayModeId`, `preferredRefreshRate` и `Surface.setFrameRate(..., FRAME_RATE_COMPATIBILITY_FIXED_SOURCE, CHANGE_FRAME_RATE_ALWAYS)`, чтобы One UI LTPO не сбрасывал экран обратно на 60 Гц.
  - Поток отрисовки `Screen.kt` работает с приоритетом `THREAD_PRIORITY_URGENT_DISPLAY` + triple-buffered `AHardwareBuffer` / `EGLImageKHR` / NEON `stnp`.
- **OneOS Root Performance Boost (`OneOsRootBooster.kt`):**
  - Автоматически определяет root (KernelSU / APatch / Magisk), при этом приложение работает и без root.
  - С root автоматически снимает ограничение Android 12+ на 32 дочерних процесса (`max_phantom_processes 2147483647`), повышает CPU/IO-приоритет и защиту от OOM для `pocketnt` и `pntgpu`, опционально очищает фоновые приложения One UI перед переключением (`am kill-all`) и фиксирует 120 Гц на время сессии с восстановлением при возврате в One UI.
- **Фирменный возврат в One UI:** удержание **Volume Up + Volume Down в течение 3 секунд** (как в OneOS) мгновенно возвращает вас в One UI.

## Сборка APK

### Способ 1: GitHub Actions (рекомендуется, без установки SDK локально)
1. Загрузите содержимое этой папки в ваш репозиторий на GitHub.
2. Откройте вкладку **Actions → APK → Run workflow**.
3. Скачайте готовый `OneWin10-*.apk` из артефактов сборки.
   Образ `windows.w10p` приложение скачает автоматически при первом запуске (либо его можно импортировать вручную).

### Способ 2: Локально (Linux / macOS / WSL2)
Требуются: **JDK 21**, **Android SDK** (`platforms;android-36`, `build-tools;36.0.0`, `ndk;28.2.13676358`), **CMake 3.20+**, **Ninja**, **Rust** (`rustup target add aarch64-linux-android`).

```sh
export ANDROID_HOME=/path/to/android-sdk
export ANDROID_NDK_HOME=$ANDROID_HOME/ndk/28.2.13676358

# 1. Сборка NT-ядра (pocketnt + pntgpu)
kernel/scripts/build.sh

# 2. Сборка Android APK (com.onewin10.os)
cd app
./gradlew assembleRelease -Pw10m.pack=
```

Готовый APK: `app/build/outputs/apk/release/OneWin10-release.apk`.

## Лицензия и благодарности

Основано на проектах **[WinDroid](https://github.com/WindySha/WinDroid)** (GPLv3), **[PocketNT](https://github.com/everettjf/PocketNT)** и идеях **[OneOS](https://github.com/fahadalijaved/OneOS)** (Apache-2.0). Распространяется под лицензией **GNU GPL v3** (см. `LICENSE`).
