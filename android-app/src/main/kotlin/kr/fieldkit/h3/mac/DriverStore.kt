package kr.fieldkit.h3.mac

import android.content.Context
import android.net.Uri
import org.json.JSONObject
import java.io.File
import java.io.IOException
import java.nio.file.Files

/**
 * Custom Vulkan drivers installed from adrenotools-style .zip packages (meta.json + driver .so files).
 * Packages are unpacked into filesDir/drivers/<id>/; the runtime loads <dir>/<libraryName> through
 * its own hook (runtime/graphics/vulkan/vk_driver_loader.cpp, docs/custom_drivers.md).
 *
 * Supported layouts (checked against real packages): meta.json + .so at the archive root
 * (Turnip / Qualcomm packages), or a per-platform folder (android/meta.json next to linux/...).
 */
object DriverStore {
    const val SYSTEM_ID = ""
    private const val INSTALL_INFO = "mlr_install.json"

    data class Driver(
        val id: String,
        val dir: File,
        val libraryName: String,
        val name: String,
        val description: String,
        val vendor: String,
        val author: String,
        val driverVersion: String,
        val minApi: Int,
        val sizeBytes: Long,
        val zipSha256: String?,
        val librarySha256: String?,
    ) {
        val isMesa: Boolean get() = vendor.contains("mesa", ignoreCase = true) ||
            libraryName.contains("freedreno", ignoreCase = true) || name.contains("turnip", ignoreCase = true)
    }

    fun root(ctx: Context): File = File(ctx.filesDir, "drivers").apply { mkdirs() }

    fun list(ctx: Context): List<Driver> =
        root(ctx).listFiles { f -> f.isDirectory && !f.name.startsWith(".") }
            ?.mapNotNull { read(it) }
            ?.sortedBy { it.name.lowercase() }
            .orEmpty()

    fun find(ctx: Context, id: String): Driver? =
        if (!id.matches(Regex("[A-Za-z0-9_-][A-Za-z0-9._-]*"))) null else File(root(ctx), id).takeIf { it.isDirectory }?.let { read(it) }

    fun delete(ctx: Context, id: String): Boolean {
        if (id.isEmpty() || id.contains('/') || id.startsWith(".")) return false
        return File(root(ctx), id).deleteRecursively()
    }

    private fun read(dir: File): Driver? {
        val info = File(dir, INSTALL_INFO)
        if (!info.isFile) return null
        return runCatching {
            val j = JSONObject(info.readText())
            Driver(
                id = dir.name,
                dir = dir,
                libraryName = j.getString("libraryName"),
                name = j.optString("name", dir.name),
                description = j.optString("description"),
                vendor = j.optString("vendor"),
                author = j.optString("author"),
                driverVersion = j.optString("driverVersion"),
                minApi = j.optInt("minApi", 0),
                zipSha256 = FieldDriverInfo.digest(j.optString("zipSha256")),
                librarySha256 = FieldDriverInfo.digest(j.optString("librarySha256")),
                sizeBytes = dir.walkTopDown().filter { it.isFile }.sumOf { it.length() },
            )
        }.getOrNull()
    }

    /** Unpacks a driver package. Throws IOException with a user-readable reason on failure. */
    @Synchronized fun install(ctx:Context,uri:Uri,displayName:String):Driver {
        val tmp=Files.createTempDirectory(root(ctx).toPath(),".install-").toFile()
        try {
            val (names,zipHash) = ctx.contentResolver.openInputStream(uri)?.use { FieldDriverInfo.extract(it,tmp) }
                ?: throw IOException("Cannot open the driver ZIP.")
            val (folder,lib,meta,minApi)=FieldArchive.driver(tmp,names,android.os.Build.VERSION.SDK_INT)
            fun label(key:String) = meta.str(key).filter { it.code>=32 }.take(96)
            val title = label("name").ifBlank { displayName.removeSuffix(".zip").take(96) }
            val libraryHash=FieldDriverInfo.sha256(File(folder,lib))
            val info=JSONObject().apply {
                put("zipSha256",zipHash)
                put("librarySha256",libraryHash)
                put("libraryName",lib)
                put("name",title)
                for (key in listOf("description","author","vendor","driverVersion")) put(key,label(key))
                put("minApi",minApi)
            }
            // Reimport on upgrade can attest an old install, but a matching .so alone does
            // not identify the archive or the other installed libraries.
            list(ctx).firstOrNull { existing ->
                existing.libraryName == lib &&
                    (existing.zipSha256 == null || existing.zipSha256 == zipHash) &&
                    samePackage(existing.dir, folder)
            }?.let { existing ->
                val metadata = File(existing.dir, INSTALL_INFO)
                val updated = JSONObject(metadata.readText()).put("zipSha256",zipHash).put("librarySha256",libraryHash)
                val next = File(tmp,".updated-install")
                next.writeText(updated.toString())
                check(next.renameTo(metadata)) { "Cannot update the driver record." }
                return checkNotNull(read(existing.dir))
            }
            File(folder,INSTALL_INFO).writeText(info.toString())
            val dest=File(root(ctx),uniqueId(ctx,sanitize(title)))
            check(folder.renameTo(dest)) { "Cannot save the driver." }
            return checkNotNull(read(dest))
        } finally {
            if(tmp.exists()) tmp.deleteRecursively()
        }
    }

    private fun samePackage(installed: File, unpacked: File): Boolean {
        fun files(root: File) = root.walkTopDown().filter { it.isFile }
            .map { it.relativeTo(root).path }.filter { it != INSTALL_INFO }.toSet()
        val paths = files(unpacked)
        return paths == files(installed) && paths.all { sameBytes(File(installed,it),File(unpacked,it)) }
    }

    private fun sameBytes(a: File, b: File): Boolean {
        if (!a.isFile || a.length() != b.length()) return false
        a.inputStream().buffered(1 shl 16).use { x -> b.inputStream().buffered(1 shl 16).use { y ->
            while (true) {
                val v = x.read()
                if (v != y.read()) return false
                if (v < 0) return true
            }
        } }
    }

    private fun sanitize(s: String): String =
        s.replace(Regex("[^A-Za-z0-9._-]+"), "_").trim('_', '.').take(48).ifEmpty { "driver" }

    private fun uniqueId(ctx: Context, base: String): String {
        var id = base
        var n = 2
        while (File(root(ctx), id).exists()) id = "${base}_${n++}"
        return id
    }
}
