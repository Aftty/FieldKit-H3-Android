package kr.fieldkit.h3.mac

/**
 * What the HUD can show, each switched by itself (up to 0.5.56: a compact and a detailed set). [key]: its name in the
 * settings file. No Android here (tests/test_overlay).
 */
enum class HudItem(val key: String, /** There may be nothing to say of it: then it is left out instead of a dash. */ val optional: Boolean = false) {
    FPS("fps"), GENERATED("generated", true), FRAME_TIME("ms"),
    CPU_LOAD("cpu"), CPU_TEMP("cpu_temp"), THREAD("thread"),
    GPU_LOAD("gpu"), GPU_TEMP("gpu_temp"),
    RAM("ram"), GAME_RAM("game_ram"),
    BATTERY("battery"), BATTERY_TEMP("battery_temp"), POWER("power"),
    CLOCK("clock"),
    FSR4("fsr4", true), NET("net", true);

    companion object {
        val USUAL: Set<HudItem> = setOf(FPS, GENERATED, FRAME_TIME)
        /** The detailed HUD of builds up to 0.5.56. */
        val DETAILED: Set<HudItem> = values().toSet() - BATTERY - POWER - CLOCK

        /** Memory as it is written: [part] of [whole] in per cent (owner, 2026-12-22: not in gigabytes). Null when it is not known. */
        fun share(part: Long, whole: Long): String? = if (part <= 0L || whole <= 0L) null else "${((part * 100.0 / whole) + 0.5).toLong().coerceIn(1L, 100L)}%"

        /** The set for the mode those builds stored: 1 = compact, 2 = detailed. */
        fun ofMode(mode: Int): Set<HudItem> = if (mode >= 2) DETAILED else USUAL

        fun write(items: Set<HudItem>): String = values().filter { it in items }.joinToString(",") { it.key }

        /** Null when nothing usable is stored. A name of another version of the app is passed over. */
        fun read(text: String?): Set<HudItem>? = text?.split(',')?.mapNotNull { k -> values().firstOrNull { it.key == k.trim() } }
            ?.toSet()?.takeIf { it.isNotEmpty() }

        /** What a game can have on its HUD: the PC's row for a game played from one, FSR 4 Lite's while it is chosen. */
        fun offered(fromPc: Boolean, fsr4Lite: Boolean): List<HudItem> = values().filter { (it != NET || fromPc) && (it != FSR4 || fsr4Lite) }

        /** What of [items] a game with [offered] shows: the frame rate when all the player chose is what this game has nothing of. */
        fun here(items: Set<HudItem>, offered: List<HudItem>): Set<HudItem> = items.filter { it in offered }.toSet().ifEmpty { setOf(FPS) }

        /** [items] with [item] switched in such a game; the same set when it was the last one there (the HUD itself is switched off instead). */
        fun switched(items: Set<HudItem>, item: HudItem, on: Boolean, offered: List<HudItem>): Set<HudItem> {
            val shown = items + here(items, offered)
            return (if (on) shown + item else shown - item).takeIf { left -> left.any { it in offered } } ?: items
        }
    }
}

/** The word in front of a run of figures; NONE: they speak for themselves. */
enum class HudLabel { NONE, CPU, THREAD, GPU, RAM, GAME, BATTERY }

/** Figures under one label: "CPU 43% 71°". */
class HudRun(val label: HudLabel, vararg val items: HudItem)

/** What stands together: a row of the column, a part of the line. In the order on the card. */
enum class HudGroup(vararg val runs: HudRun) {
    FRAMES(HudRun(HudLabel.NONE, HudItem.FPS, HudItem.GENERATED), HudRun(HudLabel.NONE, HudItem.FRAME_TIME)),
    CPU(HudRun(HudLabel.CPU, HudItem.CPU_LOAD, HudItem.CPU_TEMP), HudRun(HudLabel.THREAD, HudItem.THREAD)),
    GPU(HudRun(HudLabel.GPU, HudItem.GPU_LOAD, HudItem.GPU_TEMP)),
    MEMORY(HudRun(HudLabel.RAM, HudItem.RAM), HudRun(HudLabel.GAME, HudItem.GAME_RAM)),
    BATTERY(HudRun(HudLabel.BATTERY, HudItem.BATTERY, HudItem.BATTERY_TEMP, HudItem.POWER)),
    CLOCK(HudRun(HudLabel.NONE, HudItem.CLOCK)),
    FSR4(HudRun(HudLabel.NONE, HudItem.FSR4)),
    NET(HudRun(HudLabel.NONE, HudItem.NET));

    /** Its runs with only what [there] says is to be shown; a run left with nothing is not among them. */
    fun shown(there: (HudItem) -> Boolean): List<Pair<HudLabel, List<HudItem>>> =
        runs.map { it.label to it.items.filter(there) }.filter { it.second.isNotEmpty() }

    companion object {
        private val byItem = Array(HudItem.entries.size) { i ->
            entries.first { g -> g.runs.any { HudItem.entries[i] in it.items } }
        }
        fun of(item: HudItem): HudGroup = byItem[item.ordinal]
    }
}

/** Last rendered values for the 4 Hz HUD. No history or per-FPS string table. */
internal class HudFrameText {
    private var lastFps = Long.MIN_VALUE
    private var lastSuffix: String? = null
    private var fpsText = ""
    private var lastTenths = Long.MIN_VALUE
    private var msText = ""

    // Non-null suffix identifies a FieldKit run, including a fixed-size drawable ("").
    fun fps(fps10: Long, suffix: String?): String {
        if (fps10 != lastFps || suffix != lastSuffix) {
            lastFps = fps10
            lastSuffix = suffix
            val rate = "${fps10 / 10}.${fps10 % 10} fps"
            fpsText = if (suffix == null) rate else "Render $rate$suffix"
        }
        return fpsText
    }

    fun frameTime(fps10: Long, pattern: String, missing: String): String {
        if (fps10 <= 0) return missing
        if (pattern != "%.1f ms") return String.format(java.util.Locale.US, pattern, 10_000.0 / fps10)
        // 10,000 / fps10 ms, rounded half up to tenths like the localized formatter.
        val tenths = (100_000L + fps10 / 2) / fps10
        if (tenths != lastTenths) {
            lastTenths = tenths
            msText = "${tenths / 10}.${tenths % 10} ms"
        }
        return msText
    }
}

/** Group membership is stable while the numbers change. UI thread only. */
internal class HudRows(private val visible: (HudItem) -> Boolean) {
    private val rows = java.util.EnumMap<HudGroup, List<Pair<HudLabel, List<HudItem>>>>(HudGroup::class.java)
    fun get(group: HudGroup) = rows.getOrPut(group) { group.shown(visible) }
    fun presenceChanged(item: HudItem) {
        if (item.optional) rows.remove(HudGroup.of(item))
    }
    fun reset() = rows.clear()
}
