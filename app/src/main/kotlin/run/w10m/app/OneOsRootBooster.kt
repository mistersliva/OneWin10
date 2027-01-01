package run.w10m.app

import android.util.Log
import java.io.File
import java.util.concurrent.TimeUnit

/**
 * OneOS-inspired root performance & display controller for Windows 10 Mobile.
 *
 * Works seamlessly on rooted Samsung Galaxy devices (KernelSU, APatch, Magisk) while
 * degrading gracefully on non-rooted devices without errors.
 */
object OneOsRootBooster {
    private const val TAG = "OneWin10.Root"

    data class RootStatus(
        val available: Boolean,
        val provider: String,
    )

    @Volatile
    private var cachedStatus: RootStatus? = null

    @Volatile
    private var savedMinRefresh: String? = null

    @Volatile
    private var savedPeakRefresh: String? = null

    @Volatile
    private var refreshLocked = false

    /** Detects root manager (KernelSU / APatch / Magisk / su) once and caches the result. */
    fun probe(force: Boolean = false): RootStatus {
        if (!force) cachedStatus?.let { return it }
        val provider = when {
            File("/data/adb/ksu").exists() -> "KernelSU"
            File("/data/adb/ap").exists() -> "APatch"
            File("/data/adb/magisk").exists() -> "Magisk"
            else -> "su"
        }
        val ok = runSu("id -u", timeoutSec = 3)?.trim() == "0"
        val status = RootStatus(available = ok, provider = if (ok) provider else "none")
        cachedStatus = status
        return status
    }

    /**
     * Prepares the host Android / One UI environment before entering Windows 10 Mobile:
     * 1. Lifts Android 12+ 32-child-process phantom process limit automatically.
     * 2. Optionally trims background One UI apps to free RAM.
     * 3. Locks One UI LTPO display refresh rate to [targetHz] (e.g. 120 Hz) during the session.
     */
    fun applyBeforeSwitch(trimBackground: Boolean, targetHz: Int): Boolean {
        if (!probe().available) return false
        val cmds = mutableListOf(
            "device_config set_sync_disabled_for_tests persistent",
            "device_config put activity_manager max_phantom_processes 2147483647",
            "settings put global settings_enable_monitor_phantom_procs false",
        )
        if (trimBackground) {
            cmds += "am kill-all"
        }
        if (targetHz >= 90 && !refreshLocked) {
            savedMinRefresh = runSu("settings get system min_refresh_rate")?.trim()
            savedPeakRefresh = runSu("settings get system peak_refresh_rate")?.trim()
            val hzStr = "${targetHz}.0"
            cmds += "settings put system peak_refresh_rate $hzStr"
            cmds += "settings put system min_refresh_rate $hzStr"
            refreshLocked = true
        }
        val ok = runSu(cmds.joinToString("; "), timeoutSec = 5) != null
        Log.i(TAG, "applyBeforeSwitch(trim=$trimBackground, hz=$targetHz) -> $ok")
        return ok
    }

    /**
     * Raises CPU scheduling priority and lowers OOM kill score for the pocketnt kernel process
     * (and any spawned pntgpu Vulkan worker) so Windows 10 Mobile stays smooth at 120 Hz.
     */
    fun boostKernelProcess(pid: Long) {
        if (pid <= 0L || !probe().available) return
        val script = buildString {
            append("renice -n -10 -p $pid 2>/dev/null; ")
            append("ionice -c 1 -n 0 -p $pid 2>/dev/null; ")
            append("echo -500 > /proc/$pid/oom_score_adj 2>/dev/null; ")
            append("for c in /proc/$pid/task/*/children; do ")
            append("for cp in \$(cat \"\$c\" 2>/dev/null); do ")
            append("renice -n -8 -p \$cp 2>/dev/null; ")
            append("echo -400 > /proc/\$cp/oom_score_adj 2>/dev/null; ")
            append("done; done")
        }
        runSu(script, timeoutSec = 3)
    }

    /** Restores One UI display refresh rate settings when returning from Windows 10 Mobile. */
    fun restoreOnReturn() {
        if (!refreshLocked || !probe().available) return
        val cmds = mutableListOf<String>()
        val minVal = savedMinRefresh
        val peakVal = savedPeakRefresh
        if (minVal.isNullOrEmpty() || minVal == "null") {
            cmds += "settings delete system min_refresh_rate"
        } else {
            cmds += "settings put system min_refresh_rate $minVal"
        }
        if (peakVal.isNullOrEmpty() || peakVal == "null") {
            cmds += "settings delete system peak_refresh_rate"
        } else {
            cmds += "settings put system peak_refresh_rate $peakVal"
        }
        runSu(cmds.joinToString("; "), timeoutSec = 3)
        refreshLocked = false
        Log.i(TAG, "restoreOnReturn: restored One UI refresh rate settings")
    }

    /** Runs a root shell command via `su -c`, returning stdout or null on failure/timeout. */
    private fun runSu(command: String, timeoutSec: Long = 4): String? = runCatching {
        val proc = ProcessBuilder("su", "-c", command)
            .redirectErrorStream(true)
            .start()
        if (!proc.waitFor(timeoutSec, TimeUnit.SECONDS)) {
            proc.destroyForcibly()
            return null
        }
        val out = proc.inputStream.bufferedReader().readText()
        if (proc.exitValue() == 0) out else null
    }.getOrNull()
}
