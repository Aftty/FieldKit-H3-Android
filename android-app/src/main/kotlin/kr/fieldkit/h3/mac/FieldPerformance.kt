package kr.fieldkit.h3.mac

/** A frame header, including an incomplete one, is a hard boundary. Ignore 10-minute totals. */
internal class FieldPerformance {
    private val windows = ArrayDeque<FieldGpuTrace>(3)
    private var current: FieldGpuTrace? = null
    private val checks = setOf("frame","cpu","gpu","thermal","gpu_sync","gpu_barriers",
        "gpu_joins","gpu_depth","gpu_queue","bandwidth","gpu_stores",
        "pacing","frame_budget","upscale","gpu_pass","gpu_samples","gpu_compute")

    fun accept(event: String) {
        val check = event.substringBefore(' ')
        if (check !in checks) return
        val data = event.substringAfter(' ', "")
        if (data.substringBefore(' ') != "span=30s") return
        if (check == "frame") current = null
        val values = linkedMapOf<String,String>()
        for (entry in data.substringAfter(' ', "").split(' ')) {
            val key = entry.substringBefore('=')
            val value = entry.substringAfter('=', "")
            if (key.isEmpty() || value.isEmpty() || values.put(key,value) != null) return
        }
        // A rotated log or a truncated header can start mid-window. Recover valid counters
        // in their own incomplete window, never as an extension of the previous one.
        // Native CPU reports include an arbitrary thread name. Never store or share it.
        if (check == "cpu") values.remove("top")
        val window = current ?: FieldGpuTrace()
        window.accept(check, values)
        if (current == null && window.hasData) {
            if (windows.size == 3) windows.removeFirst()
            windows.addLast(window)
            current = window
        }
    }

    fun copy() = windows.joinToString("\n\n") { it.copy() }

    fun summary(timing: Boolean) = windows.asReversed().mapIndexed { i, window ->
        val title = if (i == 0) str(R.string.fk_last_seconds) else str(R.string.fk_earlier_seconds)
        "$title  ·  ${windows.size-i}/${windows.size}\n" + window.summary(i == 0, timing)
    }
}
