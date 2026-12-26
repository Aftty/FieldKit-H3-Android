package kr.fieldkit.h3.mac

import java.io.File
import java.io.InputStream
import java.io.OutputStream
import java.util.zip.ZipEntry
import java.util.zip.ZipOutputStream
import java.nio.file.Files
import java.nio.file.StandardCopyOption
import java.security.MessageDigest

/** A FieldKit pack is data only. Keep the recovery journal private, and touch the index last. */
class FieldPatch(app:File, private val backup:File) {
    companion object {
        fun forGame(app:File,privateDir:File):FieldPatch {
            val key=java.util.UUID.nameUUIDFromBytes(app.absolutePath.toByteArray())
            return FieldPatch(app,File(privateDir,"ko-$key"))
        }
    }
    enum class State { NONE, ACTIVE, RECOVER }
    private val resources=File(app,"Contents/Resources")
    private val index=File(resources,"packagedefinition.txt")
    private val exe=File(app,"Contents/MacOS/Hitman WOA")
    private val journal=File(backup,"pack.tsv")
    private val original=File(backup,"original")
    private val details=File(backup,"info.tsv")
    data class Info(val matched:Int,val total:Int,val font:Boolean) {
        init { check(matched in 1..total && total<=10000000) { str(R.string.fk_invalid_korean_pack_text_count) } }
        fun summary()=str(R.string.fk_text, matched, total)+if(font)str(R.string.fk_korean_font_included) else str(R.string.fk_font_missing_characters_may_appear_as)
        fun encode()="FKKO-INFO-1\t$matched\t$total\t"+(if(font)"1" else "0")
    }
    private fun info(file:File):Info? {
        if(!file.exists())return null
        val fields=readSmall(file).toString(Charsets.UTF_8).trimEnd().split('\t')
        check(fields.size==4 && fields[0]=="FKKO-INFO-1" && fields[3] in listOf("0","1")) { str(R.string.fk_invalid_korean_pack_metadata) }
        return Info(fields[1].toInt(),fields[2].toInt(),fields[3]=="1")
    }
    fun description():String? = runCatching {
        val pack=readPack(journal)
        listOfNotNull(str(R.string.fk_build_files, pack.exe.take(10), pack.parts.size),info(details)?.summary()).joinToString("\n")
    }.getOrNull()

    private val filePattern=FieldArchive.koPart
    private val digestPattern=Regex("[0-9a-f]{64}")
    private data class Part(val name:String,val chunk:Int,val size:Long,val hash:String)
    private data class Pack(val manifest:ByteArray,val exe:String,val original:String,val parts:List<Part>)

    private fun readSmall(f:File):ByteArray {
        check(f.isFile && f.length() in 1..1048576L) { str(R.string.fk_check_the_game_settings_file_or) }
        return f.inputStream().use { input ->
            val n=input.channel.size()
            check(n in 1..1048576L)
            ByteArray(n.toInt()).also { java.io.DataInputStream(input).readFully(it) }
        }
    }
    private fun readPack(f:File):Pack {
        check(f.isFile){str(R.string.fk_select_the_folder_containing_fieldkit_ko)}
        val data=readSmall(f)
        val lines=data.toString(Charsets.UTF_8).trimEnd().lines()
        val header=lines.first().split('\t')
        check(header.size==3 && header[0]=="FKH3-KO-1" && header.drop(1).all(digestPattern::matches)){str(R.string.fk_unsupported_korean_pack_format)}
        check(lines.size in 2..101){str(R.string.fk_no_patch_files_in_this_pack)}
        val parts=lines.drop(1).map { line->
            val cols=line.split('\t')
            val chunk=filePattern.matchEntire(cols.first())?.groupValues?.get(1)?.toInt()
            val size=cols.getOrNull(1)?.toLongOrNull() ?: 0
            check(chunk!=null && cols.size==3 && size in 32L..536870912L && digestPattern.matches(cols[2])){str(R.string.fk_invalid_file_list_in_korean_pack)}
            Part(cols[0],chunk,size,cols[2])
        }
        check(parts.distinctBy { it.chunk }.size==parts.size && parts.sumOf{it.size}<=1073741824L){str(R.string.fk_duplicate_or_oversized_korean_pack)}
        return Pack(data,header[1],header[2],parts)
    }
    private fun hash(file:File):String {
        val digest=MessageDigest.getInstance("SHA-256")
        file.inputStream().buffered().use {
            val buf=ByteArray(131072)
            while(true) {
                val n=it.read(buf)
                if(n<0)break
                digest.update(buf,0,n)
            }
        }
        return digest.digest().joinToString(""){"%02x".format(it)}
    }
    // Preserve every byte other than the target partition's single patch level digit.
    private fun patched(pack:Pack):ByteArray {
        check(hash(original)==pack.original){str(R.string.fk_the_original_backup_has_changed)}
        val remaining=pack.parts.map { it.chunk }.toMutableSet()
        var id=-1
        val level=Regex("""\bpatchlevel=(\d+)\b""")
        val data=readSmall(original).toString(Charsets.ISO_8859_1).split('\n').joinToString("\n") { line->
            if(!line.startsWith("@partition") || !remaining.remove(++id))line
            else {
                val value=level.findAll(line).singleOrNull()?.groups?.get(1)
                check(value!=null && value.value in listOf("0","1")){str(R.string.fk_game_settings_already_modified_or_unsupported)}
                line.replaceRange(value.range,"2")
            }
        }
        check(remaining.isEmpty()){str(R.string.fk_game_partitions_do_not_match)}
        return data.toByteArray(Charsets.ISO_8859_1)
    }
    private fun replace(file:File,data:ByteArray) {
        val tmp=File.createTempFile(".fkh3-", ".tmp",file.parentFile)
        try {
            tmp.outputStream().use { it.write(data); it.fd.sync() }
            Files.move(tmp.toPath(),file.toPath(),StandardCopyOption.ATOMIC_MOVE,StandardCopyOption.REPLACE_EXISTING)
        } finally { tmp.delete() }
    }
    private fun target(p:Part)=File(resources,p.name)
    private fun valid(f:File,p:Part)= f.isFile && f.length()==p.size && hash(f)==p.hash
    fun state():State {
        if(!journal.exists())return State.NONE
        return runCatching {
            val pack=readPack(journal)
            if(readSmall(index).contentEquals(patched(pack)) && pack.parts.all { target(it).length()==it.size })State.ACTIVE else State.RECOVER
        }.getOrDefault(State.RECOVER)
    }

    fun verify() {
        if(!journal.exists())return
        val pack=readPack(journal)
        check(state()==State.ACTIVE && hash(exe)==pack.exe && pack.parts.all { valid(target(it),it) }) {
            str(R.string.fk_the_korean_pack_or_game_has)
        }
    }

    // A .fkko contains a build-bound manifest, optional resource counts, and only patch2 files.
    fun exportPack(output:OutputStream) = synchronized(FieldPatch::class.java) {
        check(journal.isFile) {str(R.string.fk_apply_the_korean_pack_first)}
        verify()
        val pack=readPack(journal)
        ZipOutputStream(output.buffered()).use { zip ->
            zip.setLevel(1)
            fun entry(name:String, file:File) {
                zip.putNextEntry(ZipEntry(name))
                file.inputStream().use { it.copyTo(zip,131072) }
                zip.closeEntry()
            }
            entry("fieldkit-ko.tsv",journal)
            if(info(details)!=null) entry("fieldkit-info.tsv",details)
            for(part in pack.parts) entry(part.name,target(part))
        }
    }

    fun importPack(input:InputStream, cache:File):Int {
        val temp=Files.createTempDirectory(cache.toPath(),"fkko-").toFile()
        try {
            val names=FieldArchive.extract(input,temp,true)
            val pack=readPack(File(temp,"fieldkit-ko.tsv"))
            check(names.filter(FieldArchive.koPart::matches).toSet()==pack.parts.map { it.name }.toSet()) {
                str(R.string.fk_the_archive_and_manifest_do_not)
            }
            return install(temp)
        } finally { temp.deleteRecursively() }
    }

    fun install(source:File):Int = synchronized(FieldPatch::class.java) {
        check(!journal.exists()){str(R.string.fk_restore_the_existing_patch_first)}
        check(source.list()?.none { it.endsWith("patch70.rpkg",true) }==true){str(R.string.fk_keep_source_and_converted_patches_in)}
        val pack=readPack(File(source,"fieldkit-ko.tsv"))
        val counts=info(File(source,"fieldkit-info.tsv"))
        check(hash(exe)==pack.exe && hash(index)==pack.original){str(R.string.fk_the_mac_build_differs_or_the)}
        check(pack.parts.none { target(it).exists() }){str(R.string.fk_an_existing_patch2_file_prevents_installation)}
        check(resources.usableSpace>pack.parts.sumOf{it.size}+1048576L){str(R.string.fk_free_up_storage_space)}
        backup.mkdirs()
        replace(original,readSmall(index))
        val edited=patched(pack)
        val staged=mutableListOf<Pair<File,Part>>()
        try {
            for(p in pack.parts) {
                val from=File(source,p.name)
                check(from.isFile && from.length()==p.size){str(R.string.fk_a_patch_file_is_missing_or)}
                val tmp=File.createTempFile(".fkh3-", ".tmp",resources)
                staged+=tmp to p
                from.inputStream().use { input ->tmp.outputStream().use { out ->input.copyTo(out); out.fd.sync()} }
                check(valid(tmp,p) && tmp.inputStream().use { java.io.DataInputStream(it).readInt()==0x324b5052 }){str(R.string.fk_patch_file_verification_failed)}
            }
            if(counts!=null)replace(details,counts.encode().toByteArray()) else Files.deleteIfExists(details.toPath())
            replace(journal,pack.manifest)
            try {
                for((tmp,p) in staged) Files.move(tmp.toPath(),target(p).toPath())
                check(hash(index)==pack.original){str(R.string.fk_game_settings_changed_during_installation)}
                replace(index,edited)
            } catch(e:Exception) {
                runCatching { restore() }
                throw e
            }
        } finally { staged.forEach { it.first.delete() } }
        pack.parts.size
    }
    fun restore() = synchronized(FieldPatch::class.java) {
        val pack=readPack(journal)
        val changed=patched(pack)
        val current=readSmall(index)
        val old=readSmall(original)
        check(current.contentEquals(changed) || current.contentEquals(old)){str(R.string.fk_game_settings_changed_externally_no_overwrite)}
        check(pack.parts.all { !target(it).exists() || valid(target(it),it) }){str(R.string.fk_a_patch_file_changed_after_installation)}
        if(!current.contentEquals(old))replace(index,old)
        pack.parts.forEach { Files.deleteIfExists(target(it).toPath()) }
        Files.delete(journal.toPath())
        original.delete()
        details.delete()
        Unit
    }
}
