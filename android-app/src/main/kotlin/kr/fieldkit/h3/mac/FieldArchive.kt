package kr.fieldkit.h3.mac

import java.io.File
import java.io.InputStream
import java.util.zip.ZipInputStream

/** Stream SAF documents into a fresh private directory. Bound expanded bytes even for entries without sizes. */
object FieldArchive {
    private const val MIB = 1024L * 1024
    private val lib = Regex("[A-Za-z0-9_+.-]{1,150}[.]so")

    fun extract(source:InputStream, dest:File):Set<String> {
        val names = mutableSetOf<String>()
        val bytes = ByteArray(64*1024)
        var budget = 384*MIB
        check(dest.isDirectory && dest.list()?.isEmpty()==true)
        ZipInputStream(source.buffered()).use { input ->
            while(true) {
                val entry = input.nextEntry ?: break
                val name = entry.name.removeSuffix("/")
                check(name.length in 1..240 && '\\' !in name && name.none { it.code<32 } &&
                    name.split('/').none { it.isEmpty() || it==".." || it=="." } &&
                    names.size < 256 && names.add(name)) {"Invalid or duplicate archive path."}
                val limit = when {
                    entry.isDirectory -> 0L
                    name.substringAfterLast('/')=="meta.json" -> 64*1024L
                    else -> 192*MIB
                }
                val f = File(dest,name)
                if(entry.isDirectory) {
                    check(input.read()==-1) { "Directory entry contains data." }
                    continue
                }
                check(f.parentFile?.isDirectory==true || f.parentFile?.mkdirs()==true)
                check(f.createNewFile())
                f.outputStream().use { output ->
                    var n=0L
                    while(true) {
                        val count=input.read(bytes)
                        if(count<0) break
                        n+=count
                        budget-=count
                        check(n<=limit && budget>=0) { "Extracted files exceed the size limit." }
                        output.write(bytes,0,count)
                    }
                }
            }
        }
        check(names.isNotEmpty()) { "Empty or unreadable archive." }
        return names
    }

    data class Driver(val folder:File,val library:String,val meta:JsonObj,val api:Int)

    fun driver(root:File,names:Set<String>,api:Int):Driver {
        val android = names.filter { "linux" !in it.lowercase().split('/') }
        val metaFile = android.filter { it.substringAfterLast('/')=="meta.json" }
            .minByOrNull { when { it=="meta.json" -> 0; "android" in it.lowercase().split('/') -> 1; else -> 2 } }
        val info = if(metaFile==null) JsonObj() else MiniJson.parseObject(File(root,metaFile).readText().removePrefix("\uFEFF"))
        val fallback = android.filter { it.endsWith(".so") && "vulkan" in it.substringAfterLast('/') }
        val file = metaFile ?: fallback.singleOrNull() ?: error("Check meta.json and the Vulkan library.")
        val folder = File(root,file).parentFile!!
        val main = info.str("libraryName").ifEmpty { fallback.filter { File(root,it).parentFile==folder }
            .singleOrNull()?.substringAfterLast('/') ?: error("Cannot identify the Vulkan library.") }
        check(lib.matches(main) && !main.startsWith('.')) { "Invalid library name." }
        val minApi = info.map["minApi"]?.toString()?.let { it.toIntOrNull() ?: error("Invalid Android API level.") } ?: 0
        check(minApi in 0..api) { "This driver requires Android API $minApi or later." }
        val so=File(folder,main)
        check(so.isFile && so.length()>=64) { "Missing or damaged driver." }
        val h=ByteArray(20)
        so.inputStream().use { java.io.DataInputStream(it).readFully(h) }
        check(h.copyOfRange(0,7).contentEquals(byteArrayOf(127,69,76,70,2,1,1)) &&
              h.copyOfRange(16,20).contentEquals(byteArrayOf(3,0,183.toByte(),0))) { "An Android ARM64 shared library is required." }
        return Driver(folder,main,info,minApi)
    }
}
