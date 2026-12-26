package kr.fieldkit.h3.mac

import java.io.File
import java.io.InputStream

/** Rebuild a bounded report from known counters and literals. Never copy a raw log line. */
object SessionSummary {
    data class Report(val text: String, val gpu: String, val applied: String? = null)
    private val number = Regex("[0-9]{1,9}")
    private const val maxLine = 2048

    fun format(lines: Sequence<String>): String = collect(lines).text

    fun collect(lines: Sequence<String>): Report {
        val perf = FieldPerformance()
        val other = linkedMapOf<String, String>()
        var applied: GpuTrial? = null
        for (line in lines) {
            val event = line.substringAfter("FKH3 stage=", "").trimEnd()
            if (event.isEmpty() || event.length > maxLine) continue
            when {
                event.startsWith("performance check=gpu_options ") -> {
                    if (applied == null) applied = GpuTrial.entries.firstOrNull { it.record() == "FKH3 stage=$event" }
                }
                event.startsWith("performance check=adaptive ") ->
                    FieldAdaptive.parse("FKH3 stage=$event")?.let { other["adaptive"] = it.label() }
                event.startsWith("performance check=") -> perf.accept(event.removePrefix("performance check="))
                event.startsWith("memory check=residency unit=MiB ") -> {
                    val fields = event.split(' ').associate { it.substringBefore('=') to it.substringAfter('=') }
                    fun value(key: String) = fields[key]?.takeIf(number::matches) ?: "—"
                    other["memory"] = str(R.string.fk_memory_summary, value("run_gpu"), value("run_available_min"))
                }
            }
        }
        val text = (perf.summary(applied?.diagnostic == true) + other.values).joinToString("\n\n")
        return Report(text.ifEmpty { str(R.string.fk_no_performance_samples_yet) }, perf.copy(), applied?.description())
    }

    // Most lines are unrelated to the shareable report. Check raw bytes first
    // so large sessions do not allocate a String for every driver log message.
    private val marker = "FKH3 stage=".encodeToByteArray()
    private fun reportLine(line: ByteArray, size: Int): String? {
        if (size !in marker.size..maxLine) return null
        for (start in 0..size - marker.size) {
            if (line[start] != marker[0]) continue
            var i = 1
            while (i < marker.size && line[start+i] == marker[i]) i++
            if (i == marker.size) return line.decodeToString(start, size)
        }
        return null
    }

    // Native logs can exceed several MiB between samples. Stream a snapshot on the worker thread,
    // skipping oversized lines in full rather than parsing a prefix that may have been cut off.
    private fun lines(input: InputStream, length: Long) = sequence {
        val buffer = ByteArray(65536)
        val line = ByteArray(maxLine)
        var used = 0
        var left = length
        while (left > 0) {
            val count = input.read(buffer, 0, minOf(left,buffer.size.toLong()).toInt())
            if (count <= 0) break
            left -= count
            for (i in 0 until count) {
                val byte = buffer[i]
                if (byte == 10.toByte()) {
                    reportLine(line, used)?.let { yield(it) }
                    used = 0
                } else if (used < maxLine) line[used++] = byte
                else used = maxLine + 1
            }
        }
        reportLine(line, used)?.let { yield(it) }
    }

    fun read(file: File) = runCatching {
        file.inputStream().use { collect(lines(it, it.channel.size())) }
    }.getOrDefault(Report(str(R.string.fk_no_session_data_available), ""))
}
