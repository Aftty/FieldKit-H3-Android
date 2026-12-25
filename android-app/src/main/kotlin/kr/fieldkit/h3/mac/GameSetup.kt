package kr.fieldkit.h3.mac

import android.content.Context
import java.io.File
import java.util.Locale
class GameSetup(private val ctx: Context, val game: GameEntry) {
    companion object {
        /** RAM the kernel manages, MiB (/proc/meminfo MemTotal: a little under the advertised size), 0 = unreadable. */
        val DEVICE_RAM_MB: Int by lazy {
            try {
                File("/proc/meminfo").useLines { lines ->
                    lines.first { it.startsWith("MemTotal:") }.split(Regex("\\s+"))[1].toLong() / 1024
                }.toInt()
            } catch (_: Exception) {
                0
            }
        }

        /**
         * "Memory the game sees" choices, MiB (0 = the device's real RAM). Only sizes below the phone's own RAM: an
         * 8 GB phone (~7.4 GiB managed) is not offered "8 GB", which would be more than it has.
         */
        val GAME_RAM_OPTIONS_MB: List<Int>
            get() = listOf(0) + listOf(8192, 6144, 4096).filter { DEVICE_RAM_MB == 0 || it < DEVICE_RAM_MB }
        const val FIELD_USE_DEVICE_RAM = "fieldkit_use_device_ram"
        fun fieldRamMb(prefs: android.content.SharedPreferences, saved: Int): Int {
            val options = GAME_RAM_OPTIONS_MB
            if (saved > 0 && saved in options) return saved
            if (prefs.getBoolean(FIELD_USE_DEVICE_RAM, false)) return 0
            return if (DEVICE_RAM_MB > 8192) 8192 else 0
        }
    }
    var renderHeight = GameActivity.DEFAULT_RENDER_HEIGHT
    var driverId = DriverStore.SYSTEM_ID
    var live = LiveSettings()
        private set

    /** Memory the game is told the machine has, MiB; 0 = the device's real RAM. This game's own (LiveSettings). */
    var gameRamMb: Int
        get() = live.gameRamMb.let { if (it in GAME_RAM_OPTIONS_MB) it else 0 }
        set(v) { live.gameRamMb = v }

    fun prefs() = LogStorage.gamePrefs(ctx)
    fun dataDir(): File = GameLibrary.dataDir(ctx, game.id)
    fun exe(): File = File(game.exePath)
    fun load() {
        val p = prefs()
        live = LiveSettings.load(ctx)
        renderHeight = GameActivity.resolutionForHeight(
            p.getInt(LogStorage.KEY_RENDER_HEIGHT, GameActivity.DEFAULT_RENDER_HEIGHT),
        ).third
        driverId = p.getString(LogStorage.KEY_VK_DRIVER, DriverStore.SYSTEM_ID) ?: DriverStore.SYSTEM_ID
    }
}
