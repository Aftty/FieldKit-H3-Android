package kr.fieldkit.h3.mac

import java.util.Locale

/**
 * Numbers as the launcher's texts show them, in one place so that every screen says the same thing the same way.
 * The words are R.string / R.plurals texts (strings.xml); counted nouns use Android's plural forms per language.
 */

/**
 * A size for the player: "12.4 GB", "830 MB", "64 KB" (binary units, named as the phone's own screens name them).
 * Whole megabytes and kilobytes, one decimal for gigabytes.
 */
fun sizeText(bytes: Long): String {
    val b = bytes.coerceAtLeast(0)
    return when {
        b >= 1L shl 30 -> String.format(Locale.US, str(R.string.size_gb), b / 1073741824.0)
        b >= 1L shl 20 -> str(R.string.size_mb, b shr 20)
        else -> str(R.string.size_kb, b shr 10)
    }
}

/** [n] files, in the interface language. */
fun filesText(n: Int): String = plural(R.plurals.count_files, n)

fun localizedProblem(problem: String, ru: String = "", uk: String = ""): String = problem
