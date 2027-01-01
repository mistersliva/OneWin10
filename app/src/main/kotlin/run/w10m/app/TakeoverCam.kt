package run.w10m.app

/**
 * Native NDK Camera2 bridge (`libonewin10cam.so`) for OneWin10 takeover mode.
 * Talks directly to `cameraserver` via `libcamera2ndk.so` + `libmediandk.so` without requiring `system_server`.
 */
internal object TakeoverCam {
    private val loaded: Boolean = runCatching {
        System.loadLibrary("w10mcamera")
        System.loadLibrary("onewin10cam")
        true
    }.onFailure {
        System.err.println("[TakeoverCam] loadLibrary failed: $it")
    }.getOrDefault(false)

    @JvmStatic external fun probe(): String
    @JvmStatic external fun start(front: Int, width: Int, height: Int, stream: Int, picturesMem: Long): Boolean
    @JvmStatic external fun stop()

    fun safeProbe(): String = if (loaded) runCatching { probe() }.getOrDefault("") else ""
    fun safeStart(front: Int, width: Int, height: Int, stream: Int, picturesMem: Long): Boolean =
        if (loaded) runCatching { start(front, width, height, stream, picturesMem) }.getOrDefault(false) else false
    fun safeStop() { if (loaded) runCatching { stop() } }
}
