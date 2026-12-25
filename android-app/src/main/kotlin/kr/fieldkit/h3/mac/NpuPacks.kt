package kr.fieldkit.h3.mac

import java.io.File

/** Read existing local QNN packs when upgrading. No remote installer. */
object NpuPacks {
    /** [arch]: the Hexagon version the set is for ("73"); [version] is "" when nothing tells it; [source]: the file's name. */
    class Pack(val dir: File, val version: String, val arch: String, val source: String, val size: Long) {
        val id: String get() = dir.name
        val downloaded: Boolean get() = source.isEmpty()
        val title: String get() = "QNN" + (if (version.isEmpty()) "" else " $version") + " · Hexagon V$arch"
    }
    private const val INFO = "pack.txt"
    private const val CHOSEN = "chosen"
    fun root(files: File): File = File(files, "npu")

    /** Every whole set, the newest version first. */
    fun list(files: File): List<Pack> {
        return root(files).listFiles { f -> f.isDirectory && !f.name.startsWith(".") }.orEmpty().mapNotNull { read(it) }
            .sortedWith(compareByDescending<Pack> { it.version }.thenBy { it.arch }.thenBy { it.id })
    }

    /** The set FSR 4 Lite uses: the player's choice; without one, a set made for this chip's NPU ([chip], null = unknown). */
    fun active(files: File, chip: String?): Pack? {
        val all = list(files)
        val chosen = runCatching { File(root(files), CHOSEN).readText() }.getOrDefault("")
        return all.firstOrNull { it.id == chosen } ?: all.firstOrNull { it.arch == chip }
    }

    private fun read(dir: File): Pack? = runCatching {
        val rows = File(dir, INFO).readLines().map { it.split('\t') }
        fun value(key: String) = rows.first { it[0] == key }[1]
        val content = rows.filter { it[0] == "file" }
        if (content.isEmpty() || content.any { File(dir, it[2]).length() != it[1].toLong() }) return null
        Pack(dir, value("version"), value("arch"), value("source"), content.sumOf { it[1].toLong() })
    }.getOrNull()
}
