package kr.fieldkit.h3.mac

import java.io.File
import java.io.IOException

/** One sensor-thread buffer. No text conversion or per-field objects for each thread in /proc. */
internal class HudSensors {
    private val data = ByteArray(2048)

    // Sysfs sensors may omit the newline. Task records must be complete.
    private fun read(file: File): Int = try {
        val n = file.inputStream().use { it.read(data) }
        if (n in 1 until data.size) n else 0
    } catch (_: IOException) {
        0 // The thread may have exited.
    } catch (_: SecurityException) {
        0
    }

    private fun number(start: Int, end: Int): Long {
        if (start >= end) return -1
        var value = 0L
        for (i in start until end) {
            val digit = data[i].toInt() - 48
            if (digit !in 0..9 || value > (Long.MAX_VALUE - digit) / 10) return -1
            value = value * 10 + digit
        }
        return value
    }

    fun temperature(file: File): Double? {
        var n = read(file)
        var start = 0
        while (start < n && data[start].toInt() in 1..32) start++
        while (n > start && data[n - 1].toInt() in 1..32) n--
        if (start == n) return null
        val negative = data[start] == 45.toByte()
        if (negative || data[start] == 43.toByte()) start++
        val magnitude = number(start, n)
        if (magnitude < 0) return null
        val raw = if (negative) -magnitude else magnitude
        val c = if (magnitude > 1000) raw / 1000.0 else raw.toDouble()
        return if (c > -40.0 && c < 150.0) c else null
    }

    fun ticks(file: File): Long {
        val n = read(file) - 1
        if (n < 1 || data[n] != 10.toByte()) return -1
        // The task name in field 2 may contain spaces, newlines and parentheses.
        var end = n - 1
        while (end >= 0 && data[end] != 41.toByte()) end--
        if (end < 0) return -1
        end++ // Start on the separator after the name, then the separator after each field.
        var user = 0L
        for (field in 3..15) {
            if (end >= n || data[end] != 32.toByte()) return -1
            val start = ++end
            while (end < n && data[end] != 32.toByte()) end++
            if (start >= end) return -1
            if (field == 14) {
                user = number(start, end)
                if (user < 0) return -1
            }
            if (field == 15) {
                val system = number(start, end)
                if (system < 0 || system > Long.MAX_VALUE - user) return -1
                return user + system
            }
        }
        return -1
    }
}
