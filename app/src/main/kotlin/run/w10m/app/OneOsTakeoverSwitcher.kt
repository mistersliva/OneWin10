package run.w10m.app

import android.content.Context
import android.util.Log
import java.io.File
import java.util.concurrent.TimeUnit

/**
 * Real OneOS-style userspace takeover switcher for Windows 10 Mobile.
 *
 * Stages `/data/local/tmp/onewin10/onewin10_switch.sh` and launches it detached as root (`setsid`):
 * 1. Stops One UI (`ctl.stop zygote` + `ctl.stop zygote_secondary`) — freeing all One UI RAM & CPU.
 * 2. Boots `pocketnt` + `pntgpu` natively on the Linux kernel at 120 Hz with zero Android process limits.
 * 3. Runs `OneWin10TakeoverHost` inside standalone `app_process64` directly on SurfaceFlinger + `/dev/input/event*`.
 * 4. On Volume Up + Volume Down (3s) or Windows shutdown, cleanly stops Windows and brings One UI back (`ctl.start zygote`),
 *    with a safety failsafe reboot if One UI fails to return within 30 seconds.
 */
object OneOsTakeoverSwitcher {
    private const val TAG = "OneWin10.Switch"
    private const val STAGE_DIR = "/data/local/tmp/onewin10"

    data class SwitchResult(val started: Boolean, val message: String)

    fun switchToWindows(context: Context, windows: Windows, width: Int, height: Int, refreshHz: Int): SwitchResult {
        if (!OneOsRootBooster.probe().available) {
            return SwitchResult(false, "Root (KernelSU / Magisk / APatch) is required for real OneOS system switch.")
        }
        val drive = windows.drive
        if (!File(drive, "Windows/System32/ntdll.dll").isFile) {
            return SwitchResult(false, "Windows 10 Mobile is not unpacked yet. Complete setup first.")
        }
        // Sync updated overlay manifests (including "Back to One UI" tile on Start) before booting
        runCatching { windows.syncOverlay() }

        val libDir = context.applicationInfo.nativeLibraryDir
        val apkPath = context.applicationInfo.sourceDir
        val pocketnt = File(libDir, "libpocketnt.so").path
        val gpuMode = when {
            !windows.gpu || !windows.gpuDriver() -> "0"
            windows.gpuAllApps -> "apps"
            else -> "1"
        }
        val cacheDir = context.cacheDir.path
        val filesDir = context.filesDir.path
        val appUid = android.os.Process.myUid()

        val script = buildSwitchScript(
            pocketnt = pocketnt,
            drivePath = drive.path,
            libDir = libDir,
            apkPath = apkPath,
            cacheDir = cacheDir,
            filesDir = filesDir,
            appUid = appUid,
            width = width,
            height = height,
            refreshHz = refreshHz.coerceIn(30, 240),
            gpuMode = gpuMode,
        )

        val localScript = File(context.filesDir, "onewin10_switch.sh")
        localScript.writeText(script, Charsets.UTF_8)

        val launchCmd = buildString {
            append("mkdir -p $STAGE_DIR && ")
            append("cp '${localScript.path}' $STAGE_DIR/onewin10_switch.sh && ")
            append("chmod 700 $STAGE_DIR/onewin10_switch.sh && ")
            append("setsid /system/bin/sh $STAGE_DIR/onewin10_switch.sh </dev/null >$STAGE_DIR/session.log 2>&1 &")
        }

        val ok = runCatching {
            val p = ProcessBuilder("su", "-c", launchCmd).redirectErrorStream(true).start()
            p.waitFor(5, TimeUnit.SECONDS) && p.exitValue() == 0
        }.getOrDefault(false)

        Log.i(TAG, "switchToWindows(${width}x${height}@${refreshHz}Hz, gpu=$gpuMode) -> $ok")
        return if (ok) {
            SwitchResult(true, "Switching out of One UI into Windows 10 Mobile…")
        } else {
            SwitchResult(false, "Failed to launch root switcher script.")
        }
    }

    private fun buildSwitchScript(
        pocketnt: String,
        drivePath: String,
        libDir: String,
        apkPath: String,
        cacheDir: String,
        filesDir: String,
        appUid: Int,
        width: Int,
        height: Int,
        refreshHz: Int,
        gpuMode: String,
    ): String = """#!/system/bin/sh
# OneWin10 real OneOS userspace takeover script
STAGE="$STAGE_DIR"
SOCK="onewin10.${'$'}${'$'}"
KERNEL_PID=""
HOST_PID=""
FEEDER_PID=""

echo "[OneWin10] Starting real OneOS switch into Windows 10 Mobile (${width}x${height} @ ${refreshHz}Hz)"

# Detach from app cgroup so stopping zygote/One UI never kills this supervisor
echo ${'$'}${'$'} > /sys/fs/cgroup/cgroup.procs 2>/dev/null || true
echo -800 > /proc/${'$'}${'$'}/oom_score_adj 2>/dev/null || true

# Snapshot One UI refresh rate settings before locking high refresh
OLD_MIN_HZ=${'$'}(settings get system min_refresh_rate 2>/dev/null)
OLD_PEAK_HZ=${'$'}(settings get system peak_refresh_rate 2>/dev/null)

# Disable Android RescueParty so stopping zygote never triggers a rescue reboot
setprop persist.sys.disable_rescue true 2>/dev/null || true
setprop sys.rescue_boot_count 0 2>/dev/null || true
setprop crashrecovery.rescue_boot_count 0 2>/dev/null || true

# Record Samsung WatchdogSoftdog nodes held by system_server (e.g. /dev/watchdog on S25 SM-S931B)
WD_NODES=""
for p in ${'$'}(pidof system_server 2>/dev/null); do
    for fd in /proc/${'$'}p/fd/*; do
        t=${'$'}(readlink "${'$'}fd" 2>/dev/null)
        case "${'$'}t" in /dev/watchdog*|/dev/softdog*) WD_NODES="${'$'}WD_NODES ${'$'}t" ;; esac
    done
done 2>/dev/null
for n in /dev/watchdog /dev/softdog /dev/watchdog0 /dev/watchdog1; do
    [ -c "${'$'}n" ] || continue
    g=${'$'}(stat -c %g "${'$'}n" 2>/dev/null)
    if [ "${'$'}n" = "/dev/watchdog" ] || [ "${'$'}n" = "/dev/softdog" ] || [ "${'$'}g" = "1000" ]; then
        WD_NODES="${'$'}WD_NODES ${'$'}n"
    fi
done
WD_NODES=${'$'}(printf '%s\n' ${'$'}WD_NODES | sort -u | tr '\n' ' ')
echo "[OneWin10] Watchdog nodes: ${'$'}{WD_NODES:-none}"

restore_oneui() {
    echo "[OneWin10] Returning to One UI..."
    [ -n "${'$'}FEEDER_PID" ] && kill -TERM "${'$'}FEEDER_PID" 2>/dev/null || true
    [ -n "${'$'}HOST_PID" ] && kill -TERM "${'$'}HOST_PID" 2>/dev/null || true
    if [ -n "${'$'}KERNEL_PID" ]; then
        kill -TERM "${'$'}KERNEL_PID" 2>/dev/null || true
        sleep 1
        kill -KILL "${'$'}KERNEL_PID" 2>/dev/null || true
    fi
    pkill -f "libpocketnt.so" 2>/dev/null || true
    pkill -f "libpntgpu.so" 2>/dev/null || true
    # Disarm softdog cleanly before handing back to One UI system_server
    for wd in ${'$'}WD_NODES; do
        [ -c "${'$'}wd" ] && printf 'V' > "${'$'}wd" 2>/dev/null || true
    done
    # Clean up standalone wpa_supplicant & temporary policy routing rule before returning to One UI
    if [ -f "${'$'}STAGE/wpa.pid" ]; then
        kill -TERM ${'$'}(cat "${'$'}STAGE/wpa.pid" 2>/dev/null) 2>/dev/null || true
    fi
    rm -f "${'$'}STAGE/wpa.conf" "${'$'}STAGE/wpa.pid" 2>/dev/null || true
    ip rule del pref 50 lookup main 2>/dev/null || true
    # Keep Windows drive accessible to the OneWin10 app after root session
    chown -R $appUid:$appUid "$filesDir/windows" 2>/dev/null || true

    # Restart One UI framework (zygote + system_server) in-place
    setprop ctl.start zygote
    [ -n "${'$'}(getprop init.svc.zygote_secondary 2>/dev/null)" ] && setprop ctl.start zygote_secondary

    # Wait up to 30s for system_server to come back; failsafe reboot if stuck
    n=0
    while [ "${'$'}n" -lt 30 ]; do
        if pidof system_server >/dev/null 2>&1; then
            echo "[OneWin10] One UI system_server is back!"
            sleep 3
            if [ -n "${'$'}OLD_MIN_HZ" ] && [ "${'$'}OLD_MIN_HZ" != "null" ]; then
                settings put system min_refresh_rate "${'$'}OLD_MIN_HZ" 2>/dev/null || true
            else
                settings delete system min_refresh_rate 2>/dev/null || true
            fi
            if [ -n "${'$'}OLD_PEAK_HZ" ] && [ "${'$'}OLD_PEAK_HZ" != "null" ]; then
                settings put system peak_refresh_rate "${'$'}OLD_PEAK_HZ" 2>/dev/null || true
            else
                settings delete system peak_refresh_rate 2>/dev/null || true
            fi
            return 0
        fi
        sleep 1
        n=${'$'}((n + 1))
    done
    echo "[OneWin10] Failsafe: system_server did not recover in 30s -> rebooting into One UI"
    /system/bin/reboot
}
trap restore_oneui EXIT

# Lock high refresh rate on One UI before stopping zygote
if [ "$refreshHz" -ge 90 ]; then
    settings put system peak_refresh_rate "${refreshHz}.0" 2>/dev/null || true
    settings put system min_refresh_rate "${refreshHz}.0" 2>/dev/null || true
fi

# Snapshot Wi-Fi status, nearby networks, IP, gateway & current SSID wpa.conf while Android Wi-Fi is still running
cmd wifi status > "${'$'}STAGE/wifi_status.txt" 2>/dev/null || true
cmd wifi list-scan-results > "${'$'}STAGE/wifi_scan.txt" 2>/dev/null || true
WLAN_CIDR=${'$'}(ip -4 addr show wlan0 2>/dev/null | awk '/inet / {print ${'$'}2; exit}')
WLAN_GW=${'$'}(ip route show table all 2>/dev/null | awk '/default via / && /dev wlan0/ {print ${'$'}3; exit}')
WLAN_SSID=${'$'}(awk -F'"' '/Wifi is connected to "/ {print ${'$'}2; exit}' "${'$'}STAGE/wifi_status.txt" 2>/dev/null)
echo "[OneWin10] Saved wlan0 SSID=${'$'}{WLAN_SSID:-none} IP=${'$'}{WLAN_CIDR:-none} GW=${'$'}{WLAN_GW:-none}"

# Build temporary 0600 wpa.conf for the currently connected Wi-Fi SSID (deleted immediately on exit)
rm -f "${'$'}STAGE/wpa.conf" "${'$'}STAGE/wpa.pid" 2>/dev/null || true
if [ -n "${'$'}WLAN_SSID" ] && [ -f /data/misc/apexdata/com.android.wifi/WifiConfigStore.xml ]; then
    WLAN_PSK=${'$'}(awk -v target="${'$'}WLAN_SSID" '
        /<WifiConfiguration>/ { m=0; psk="" }
        /<string name="SSID">/ {
            s=${'$'}0
            sub(/.*<string name="SSID">/, "", s)
            sub(/<\/string>.*/, "", s)
            gsub(/&quot;/, "", s)
            gsub(/&amp;/, "\\&", s)
            gsub(/&lt;/, "<", s)
            gsub(/&gt;/, ">", s)
            gsub(/&apos;/, "\047", s)
            if (s == target) m=1
        }
        m && /<string name="PreSharedKey">/ {
            p=${'$'}0
            sub(/.*<string name="PreSharedKey">/, "", p)
            sub(/<\/string>.*/, "", p)
            gsub(/&quot;/, "", p)
            gsub(/&amp;/, "\\&", p)
            gsub(/&lt;/, "<", p)
            gsub(/&gt;/, ">", p)
            gsub(/&apos;/, "\047", p)
            psk=p
        }
        m && /<\/WifiConfiguration>/ { print psk; exit }
    ' /data/misc/apexdata/com.android.wifi/WifiConfigStore.xml 2>/dev/null)
    (
        umask 077
        printf 'ctrl_interface=/data/local/tmp/onewin10/wpa_ctrl\nupdate_config=0\nnetwork={\n\tssid="%s"\n' "${'$'}WLAN_SSID"
        if [ -n "${'$'}WLAN_PSK" ]; then
            printf '\tpsk="%s"\n\tkey_mgmt=WPA-PSK SAE\n' "${'$'}WLAN_PSK"
        else
            printf '\tkey_mgmt=NONE\n'
        fi
        printf '}\n'
    ) > "${'$'}STAGE/wpa.conf"
    chmod 600 "${'$'}STAGE/wpa.conf" 2>/dev/null || true
    unset WLAN_PSK
fi

# Give the app 1.2 seconds to show the live switch logs screen before stopping One UI
sleep 1.2

# 1. Stop One UI (zygote + system_server), keeping Linux kernel, SurfaceFlinger, audioserver, Wi-Fi, GPU & evdev alive
echo "[OneWin10] Stopping One UI (zygote)..."
[ -n "${'$'}(getprop init.svc.zygote_secondary 2>/dev/null)" ] && setprop ctl.stop zygote_secondary
setprop ctl.stop zygote
n=0
while [ "${'$'}n" -lt 8 ]; do
    pidof system_server >/dev/null 2>&1 || break
    sleep 0.5
    n=${'$'}((n + 1))
done
kill -9 ${'$'}(pidof system_server 2>/dev/null) 2>/dev/null || true

# Preserve live wlan0 link (re-associate via standalone wpa_supplicant if Android dropped wlan0 on zygote stop)
if [ -n "${'$'}WLAN_CIDR" ]; then
    sleep 1.2
    CARRIER=${'$'}(cat /sys/class/net/wlan0/carrier 2>/dev/null || echo "0")
    if [ "${'$'}CARRIER" != "1" ] && [ -f "${'$'}STAGE/wpa.conf" ] && [ -x /vendor/bin/hw/wpa_supplicant ]; then
        echo "[OneWin10] wlan0 carrier dropped (${'$'}CARRIER) after zygote stop -> reconnecting via standalone wpa_supplicant..."
        pkill -9 wpa_supplicant 2>/dev/null || true
        rm -rf "${'$'}STAGE/wpa_ctrl" 2>/dev/null || true
        ip link set wlan0 up 2>/dev/null || true
        /vendor/bin/hw/wpa_supplicant -B -i wlan0 -D nl80211 -c "${'$'}STAGE/wpa.conf" -P "${'$'}STAGE/wpa.pid" >/dev/null 2>&1 || true
        w=0
        while [ "${'$'}w" -lt 16 ]; do
            CARRIER=${'$'}(cat /sys/class/net/wlan0/carrier 2>/dev/null || echo "0")
            [ "${'$'}CARRIER" = "1" ] && break
            sleep 0.5
            w=${'$'}((w + 1))
        done
    fi
    ip link set wlan0 up 2>/dev/null || true
    ip addr replace "${'$'}WLAN_CIDR" dev wlan0 2>/dev/null || true
    if [ -n "${'$'}WLAN_GW" ]; then
        ip route replace default via "${'$'}WLAN_GW" dev wlan0 table main 2>/dev/null || true
        ip rule del pref 50 lookup main 2>/dev/null || true
        ip rule add pref 50 from all lookup main 2>/dev/null || true
        ip route flush cache 2>/dev/null || true
    fi
    CARRIER=${'$'}(cat /sys/class/net/wlan0/carrier 2>/dev/null || echo "?")
    PING_RES=${'$'}(ping -c 1 -W 2 8.8.8.8 >/dev/null 2>&1 && echo "ONLINE" || echo "OFFLINE")
    echo "[OneWin10] Preserved wlan0 route: ${'$'}WLAN_CIDR via ${'$'}{WLAN_GW:-direct} (carrier=${'$'}CARRIER, 8.8.8.8=${'$'}PING_RES)"
fi

# Disarm Samsung's 100s WatchdogSoftdog immediately & keep feeding it every 5s so the phone NEVER reboots mid-session
for wd in ${'$'}WD_NODES; do
    [ -c "${'$'}wd" ] && printf 'V' > "${'$'}wd" 2>/dev/null || true
done
(
    TICK=0
    while true; do
        for wd in ${'$'}WD_NODES; do
            [ -c "${'$'}wd" ] && printf '1' > "${'$'}wd" 2>/dev/null || true
        done
        # Keep zygote stopped if Samsung init tries to resurrect it
        if [ "${'$'}(getprop init.svc.zygote 2>/dev/null)" = "running" ]; then
            setprop ctl.stop zygote 2>/dev/null || true
        fi
        # Keep wlan0 associated, IP'd & routed in case wificond/netd drops it after zygote stops
        if [ -n "${'$'}WLAN_CIDR" ]; then
            C_NOW=${'$'}(cat /sys/class/net/wlan0/carrier 2>/dev/null || echo "0")
            if [ "${'$'}C_NOW" != "1" ] && [ -f "${'$'}STAGE/wpa.conf" ] && [ -x /vendor/bin/hw/wpa_supplicant ]; then
                if [ ! -f "${'$'}STAGE/wpa.pid" ] || ! kill -0 ${'$'}(cat "${'$'}STAGE/wpa.pid" 2>/dev/null) 2>/dev/null; then
                    pkill -9 wpa_supplicant 2>/dev/null || true
                    rm -rf "${'$'}STAGE/wpa_ctrl" 2>/dev/null || true
                    ip link set wlan0 up 2>/dev/null || true
                    /vendor/bin/hw/wpa_supplicant -B -i wlan0 -D nl80211 -c "${'$'}STAGE/wpa.conf" -P "${'$'}STAGE/wpa.pid" >/dev/null 2>&1 || true
                fi
            fi
            ip addr replace "${'$'}WLAN_CIDR" dev wlan0 2>/dev/null || true
        fi
        if [ -n "${'$'}WLAN_GW" ]; then
            ip route replace default via "${'$'}WLAN_GW" dev wlan0 table main 2>/dev/null || true
            ip rule show 2>/dev/null | grep -q "^50:" || ip rule add pref 50 from all lookup main 2>/dev/null || true
        fi
        TICK=${'$'}((TICK + 1))
        if [ "${'$'}TICK" -eq 2 ]; then
            C10=${'$'}(cat /sys/class/net/wlan0/carrier 2>/dev/null || echo "?")
            IP10=${'$'}(ip -4 addr show wlan0 2>/dev/null | awk '/inet / {print ${'$'}2; exit}')
            P10=${'$'}(ping -c 1 -W 2 8.8.8.8 >/dev/null 2>&1 && echo "ONLINE" || echo "OFFLINE")
            echo "[OneWin10] 10s net check: carrier=${'$'}C10 ip=${'$'}{IP10:-none} 8.8.8.8=${'$'}P10" >> "${'$'}STAGE/session.log"
        fi
        sleep 5
    done
) >/dev/null 2>&1 &
FEEDER_PID=${'$'}!
echo "[OneWin10] One UI stopped & softdog feeder active (pid=${'$'}FEEDER_PID). Starting Windows 10 Mobile NT kernel..."

# 2. Launch pocketnt + pntgpu natively as root with zero Android process limits
export TMPDIR="$cacheDir"
export POCKETNT_SCREEN_SIZE="${width}x${height}"
export POCKETNT_REFRESH_RATE="$refreshHz"
export POCKETNT_GPU="$gpuMode"
export POCKETNT_PROCESSES="0"
export POCKETNT_SUSPENDED="0"
export POCKETNT_LOG_LIMIT="4000000"
export ONEWIN10_DIRECT_DNS="1"
[ -n "${'$'}WLAN_GW" ] && export ONEWIN10_DNS_SERVER="${'$'}WLAN_GW"

cd "$filesDir" || exit 1
"$pocketnt" --root "$drivePath" --log "${'$'}STAGE/kernel.log" --no-console --session "${'$'}SOCK" --boot >"${'$'}STAGE/kernel.stdout.log" 2>&1 &
KERNEL_PID=${'$'}!
renice -n -10 -p "${'$'}KERNEL_PID" 2>/dev/null || true
echo -500 > "/proc/${'$'}KERNEL_PID/oom_score_adj" 2>/dev/null || true

sleep 0.4

# Pre-create OneWin10 Store shortcut inside Windows 10 Mobile (accessible in File Explorer & Edge/Browser+)
mkdir -p "$drivePath/Data/Users/Public/Favorites" "$drivePath/Data/Users/Public/Documents" 2>/dev/null || true
printf '[InternetShortcut]\r\nURL=http://127.0.0.1:8088/\r\n' > "$drivePath/Data/Users/Public/Favorites/OneWin10 Store.url" 2>/dev/null || true
printf '<html><head><meta http-equiv="refresh" content="0;url=http://127.0.0.1:8088/"></head><body>Opening OneWin10 Store...</body></html>' > "$drivePath/Data/Users/Public/Documents/OneWin10 Store.html" 2>/dev/null || true

# 3. Launch standalone SurfaceFlinger + evdev host in app_process64 (no zygote/system_server required)
export CLASSPATH="$apkPath"
export LD_LIBRARY_PATH="$libDir:/system/lib64:/vendor/lib64"
/system/bin/app_process64 /system/bin run.w10m.app.OneWin10TakeoverHost "${'$'}SOCK" "$width" "$height" "$refreshHz" "$drivePath" >"${'$'}STAGE/host.log" 2>&1 &
HOST_PID=${'$'}!
renice -n -12 -p "${'$'}HOST_PID" 2>/dev/null || true
echo -600 > "/proc/${'$'}HOST_PID/oom_score_adj" 2>/dev/null || true

# Wait for either the SurfaceFlinger host or the NT kernel to exit
while kill -0 "${'$'}HOST_PID" 2>/dev/null && kill -0 "${'$'}KERNEL_PID" 2>/dev/null; do
    sleep 0.5
done

echo "[OneWin10] Session ended (host/kernel exited)."
exit 0
"""
}
