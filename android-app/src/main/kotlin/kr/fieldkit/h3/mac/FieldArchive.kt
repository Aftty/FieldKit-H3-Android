package kr.fieldkit.h3.mac

import java.io.File
import java.io.InputStream
import java.util.zip.ZipInputStream

/** Stream SAF documents into a fresh private directory. Bound expanded bytes even for entries without sizes. */
object FieldArchive {
    private const val MIB = 1024L * 1024
    val koPart = Regex("chunk(0|[1-9][0-9]?)patch2[.]rpkg")
    private val lib = Regex("[A-Za-z0-9_+.-]{1,150}[.]so")

    fun extract(source:InputStream, dest:File, korean:Boolean=false):Set<String> {
        val names = mutableSetOf<String>()
        val bytes = ByteArray(64*1024)
        var budget = if(korean) 1026*MIB else 384*MIB
        check(dest.isDirectory && dest.list()?.isEmpty()==true)
        ZipInputStream(source.buffered()).use { input ->
            while(true) {
                val entry = input.nextEntry ?: break
                val name = entry.name.removeSuffix("/")
                check(name.length in 1..240 && '\\' !in name && name.none { it.code<32 } &&
                    name.split('/').none { it.isEmpty() || it==".." || it=="." } &&
                    names.size < (if(korean) 102 else 256) && names.add(name)) {str(R.string.fk_invalid_or_duplicate_archive_path)}
                val limit = when {
                    entry.isDirectory && !korean -> 0L
                    korean && name=="fieldkit-ko.tsv" -> MIB
                    korean && name=="fieldkit-info.tsv" -> 1024L
                    korean && koPart.matches(name) -> 512*MIB
                    korean -> error(str(R.string.fk_select_a_fieldkit_ko_pack))
                    name.substringAfterLast('/')=="meta.json" -> 64*1024L
                    else -> 192*MIB
                }
                val f = File(dest,name)
                if(entry.isDirectory) {
                    check(input.read()==-1) { str(R.string.fk_directory_entry_contains_data) }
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
                        check(n<=limit && budget>=0) { str(R.string.fk_extracted_files_exceed_the_size_limit) }
                        output.write(bytes,0,count)
                    }
                }
            }
        }
        check(names.isNotEmpty()) { str(R.string.fk_empty_or_unreadable_archive) }
        return names
    }

    data class Driver(val folder:File,val library:String,val meta:JsonObj,val api:Int)

    fun driver(root:File,names:Set<String>,api:Int):Driver {
        val android = names.filter { "linux" !in it.lowercase().split('/') }
        val metaFile = android.filter { it.substringAfterLast('/')=="meta.json" }
            .minByOrNull { when { it=="meta.json" -> 0; "android" in it.lowercase().split('/') -> 1; else -> 2 } }
        val info = if(metaFile==null) JsonObj() else MiniJson.parseObject(File(root,metaFile).readText().removePrefix("\uFEFF"))
        val fallback = android.filter { it.endsWith(".so") && "vulkan" in it.substringAfterLast('/') }
        val file = metaFile ?: fallback.singleOrNull() ?: error(str(R.string.fk_check_meta_json_and_the_vulkan))
        val folder = File(root,file).parentFile!!
        val main = info.str("libraryName").ifEmpty { fallback.filter { File(root,it).parentFile==folder }
            .singleOrNull()?.substringAfterLast('/') ?: error(str(R.string.fk_cannot_identify_the_vulkan_library)) }
        check(lib.matches(main) && !main.startsWith('.')) { str(R.string.fk_invalid_library_name) }
        val minApi = info.map["minApi"]?.toString()?.let { it.toIntOrNull() ?: error(str(R.string.fk_invalid_android_api_level)) } ?: 0
        check(minApi in 0..api) { str(R.string.fk_this_driver_requires_android_api_or, minApi) }
        val so=File(folder,main)
        check(so.isFile && so.length()>=64) { str(R.string.fk_missing_or_damaged_driver) }
        val h=ByteArray(20)
        so.inputStream().use { java.io.DataInputStream(it).readFully(h) }
        check(h.copyOfRange(0,7).contentEquals(byteArrayOf(127,69,76,70,2,1,1)) &&
              h.copyOfRange(16,20).contentEquals(byteArrayOf(3,0,183.toByte(),0))) { str(R.string.fk_an_android_arm64_shared_library_is) }
        return Driver(folder,main,info,minApi)
    }
}
