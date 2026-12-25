package kr.fieldkit.h3.mac

import java.io.File
import java.io.FilterInputStream
import java.io.InputStream
import java.security.DigestInputStream
import java.security.MessageDigest

/** Record the source archive independently of the Android library selected inside it. */
object FieldDriverInfo {
    const val NAME = "fieldkit_last_driver_name"
    const val VERSION = "fieldkit_last_driver_version"
    // Arbitrary package metadata is local. Limit exported versions to conventional version numbers.
    private val versionCode = Regex("""[vV]?[0-9]{1,4}(?:\.[0-9]{1,5}){1,3}(?:-(?:test|devel|rc[0-9]{1,2}))?""")
    fun version(value: String?) = value?.trim()?.takeIf(versionCode::matches)
    const val ZIP = "fieldkit_last_driver_zip"
    const val LIBRARY = "fieldkit_last_driver_library"
    const val V4_ZIP = "657658c9ca3f2ee594e3c70ed23ae9032f1fbcec8ae5e438cd6f4b6b9898d535"
    const val V4_LIBRARY = "3f9d48b624997a6efcd4dc97f4b94c68c7767703e8da0e7262073ef3f8098e19"
    private val digestPattern = Regex("[0-9a-f]{64}")
    fun digest(text: String?) = text?.takeIf(digestPattern::matches)
    private fun MessageDigest.hex() = digest().joinToString("") { "%02x".format(it) }

    private fun drain(source: InputStream) {
        val bytes = ByteArray(65536)
        while (source.read(bytes) >= 0) { /* consume the complete byte stream */ }
    }

    fun sha256(file: File): String {
        val md = MessageDigest.getInstance("SHA-256")
        DigestInputStream(file.inputStream(), md).use { drain(it) }
        return md.hex()
    }

    fun extract(source: InputStream, folder: File): Pair<Set<String>, String> {
        val md = MessageDigest.getInstance("SHA-256")
        return DigestInputStream(source, md).use { raw ->
            // ZipInputStream stops before the end of the central directory. Hash unread bytes too,
            // without reopening a potentially changing content URI or hashing read-ahead twice.
            val files = FieldArchive.extract(object : FilterInputStream(raw) {
                override fun close() = Unit
            }, folder)
            drain(raw)
            files to md.hex()
        }
    }

    // ZIP display names and arbitrary package metadata stay local. Only known names leave the device.
}
