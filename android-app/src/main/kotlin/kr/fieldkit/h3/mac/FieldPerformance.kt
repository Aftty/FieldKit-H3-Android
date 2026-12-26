package kr.fieldkit.h3.mac

/** A frame header, including an incomplete one, is a hard boundary. Ignore 10-minute totals. */
internal class FieldPerformance {
    private val windows = ArrayDeque<FieldGpuTrace>(3)
    private var current: FieldGpuTrace? = null
    private var firstMemoryPart: Map<String, String>? = null
    private val checks = setOf("frame","cpu","gpu","thermal","gpu_sync","gpu_barriers",
        "gpu_joins","gpu_depth","gpu_queue","bandwidth","gpu_stores",
        "pacing","frame_budget","limiter","slow_frame","memory_window","upscale","gpu_pass","gpu_samples","gpu_compute",
        "gpu_compute_detail","gpu_compute_images","gpu_memory_access","gpu_compute_row","gpu_compute_binds",
        "gpu_compute_sources","gpu_memory_large","gpu_waves","gpu_memory_options")

    fun accept(event: String) {
        // Only the next performance event may finish this pair, even in a rotated log.
        val previous = firstMemoryPart
        firstMemoryPart = null
        val check = event.substringBefore(' ')
        // Even a rejected or truncated rank ends the preceding image list.
        if (check != "gpu_compute_images") current?.endImages()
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
        if (check == "gpu_memory_options" && "part" in values) {
            if (values["part"] == "1/2") {
                firstMemoryPart = FieldGpuTrace.memoryHalf(values, first = true)
                return
            }
            val second = FieldGpuTrace.memoryHalf(values, first = false) ?: return
            window.accept(check, (previous ?: return) + second)
        } else window.accept(check, values)
        if (current == null && window.hasData) {
            if (windows.size == 3) windows.removeFirst()
            windows.addLast(window)
            current = window
        }
    }

    fun copy() = windows.joinToString("\n\n") { it.copy() }

    fun summary(timing: Boolean) = windows.asReversed().mapIndexed { i, window ->
        val title = if (i == 0) str(R.string.fk_last_seconds) else str(R.string.fk_earlier_seconds)
        val checks = if (i == 0 && window.targets60) {
            val count = windows.count { it.clean60(timing) }
            str(R.string.fk_clean_windows, count) + "\n" + str(R.string.fk_window_conditions) + "\n"
        } else ""
        "$checks$title  ·  ${windows.size-i}/${windows.size}\n" + window.summary(i == 0, timing)
    }
}
