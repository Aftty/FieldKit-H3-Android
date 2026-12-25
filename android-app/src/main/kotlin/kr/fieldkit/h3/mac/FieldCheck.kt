package kr.fieldkit.h3.mac

import java.io.File
import java.io.RandomAccessFile
import java.util.Locale

/** Read-only probes. The byte counts identify a reference build, not the contents of each file. */
object FieldCheck {
    const val APP = "Hitman WOA.app"
    const val ID = "1659040"
    const val BUILD = "27284921"
    const val DEFAULT_FOLDER = "FieldKit/$APP"
    private const val DYLIB = 6

    data class Record(val path: String, val bytes: Long)
    data class Difference(val path: String, val expected: Long, val found: Long?) {
        fun describe(): String {
            val actual = when (found) {
                null -> "Missing or unreadable"
                0L -> "Empty file"
                else -> "%,d B".format(Locale.US, found)
            }
            return "$path\n$actual  /  Reference %,d B".format(Locale.US, expected)
        }
    }

    data class Result(val files: Int, val rpkg: Int, val bytes: Long, val differences: List<Difference>,
                      val appId: String, val total: Int, val packages: Int) {
        val missing = differences.filter { it.found == null || it.found == 0L }.map { it.path.substringAfterLast('/') }
        val changed = differences.filter { (it.found ?: 0L) > 0L }.map { it.path.substringAfterLast('/') }
        fun counts() = "Files $files/$total  ·  RPKG $rpkg/$packages  ·  %.2f GiB".format(Locale.US, bytes/1073741824.0)
        fun report() = differences.joinToString("\n\n") { it.describe() }
        fun error(): String? = when {
            missing.isNotEmpty() -> "Missing, empty or unreadable files · ${missing.size}\n" + missing.take(3).joinToString(", ")
            appId != ID -> "Check that Contents/Resources/steam_appid.txt contains $ID."
            else -> null
        }
    }

    fun locate(folder: File): File? {
        val app = when {
            folder.name.equals(APP,true) -> folder
            folder.name == "Contents" -> folder.parentFile ?: return null
            else -> File(folder,APP)
        }
        return app.takeIf { it.name.equals(APP,true) && it.isDirectory }
    }

    fun manifest(lines: List<String>): List<Record> = lines.filter { it.isNotBlank() }.map {
        val (size, path) = it.split('\t', limit=2)
        check(path.startsWith("Contents/") && ".." !in path)
        Record(path,size.toLong())
    }

    fun readAppId(file: File): String = runCatching {
        require(file.length() in 1L..64L)
        file.readText().removePrefix("\uFEFF").trim { it.isWhitespace() || it=='\u0000' }
    }.getOrDefault("")

    fun inspect(app: File, expected: List<Record>): Result {
        var bytes=0L
        var files=0
        var packages=0
        val differences=mutableListOf<Difference>()
        for (row in expected) {
            if (Thread.currentThread().isInterrupted) throw InterruptedException()
            val f = File(app,row.path)
            val size = runCatching {
                require(f.isFile)
                RandomAccessFile(f,"r").use { data ->
                    val n=data.length()
                    if(n>0) {
                        data.readByte()
                        data.seek(n-1)
                        data.readByte()
                    }
                    n
                }
            }.getOrNull()
            if (size != row.bytes) differences.add(Difference(row.path, row.bytes, size))
            if (size==null || (size==0L && row.bytes>0L)) continue
            files++
            bytes+=size
            if (f.extension.equals("rpkg",true)) packages++
        }
        val id=readAppId(File(app,"Contents/Resources/steam_appid.txt"))
        return Result(files,packages,bytes,differences,id,expected.size,expected.count { it.path.endsWith(".rpkg", true) })
    }

    fun inspectBundle(app: File): MacBundle {
        val bundle = MacBundles.inspect(app) ?: error("Cannot read Contents/Info.plist.")
        require(bundle.bundleId == "dk.ioi.ios.hitman") { "Select the macOS version of HITMAN World of Assassination." }
        val exe = bundle.executable
        require(exe != null && exe.name == "Hitman WOA" && bundle.arch.hasArm64 &&
                MachO.arm64FileType(exe) == MachO.MH_EXECUTE) { "Check the ARM64 executable in MacOS/Hitman WOA." }
        require(MachO.arm64FileType(File(app,"Contents/MacOS/libsteam_api.dylib")) == DYLIB) {
            "Check the ARM64 library in MacOS/libsteam_api.dylib."
        }
        require(bundle.problem == null) { "Check the macOS game bundle." }
        return bundle
    }
}
