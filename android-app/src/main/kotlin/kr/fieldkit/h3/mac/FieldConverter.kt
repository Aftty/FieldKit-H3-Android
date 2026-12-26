package kr.fieldkit.h3.mac

import java.io.File
import java.nio.file.Files

/** Only the converter shipped in the APK is executed. Selected folders are read as data. */
class FieldConverter(private val binary:File, private val cache:File) {
    val available get()=binary.isFile && binary.canExecute()
    fun convert(app:File, source:File, installer:FieldPatch, progress:(String)->Unit):String {
        check(available) {str(R.string.fk_converter_unavailable_choose_a_fieldkit_ko)}
        check(source.isDirectory && source.name!="n판") {str(R.string.fk_choose_inside_the_extracted_patch_folder)}
        val temp=Files.createTempDirectory(cache.toPath(),"fkh3-ko-").toFile()
        try {
            val out=File(temp,"pack")
            val process=ProcessBuilder(binary.absolutePath,app.absolutePath,source.absolutePath,out.absolutePath)
                .redirectErrorStream(true).start()
            var result:FieldPatch.Info?=null
            var error=str(R.string.fk_check_the_patch_edition_mac_build)
            val reading=Regex("Mac 파일 검사 · chunk[0-9]+(?:(?:patch|part)[0-9]+)?[.]rpkg")
            val matched=Regex("FKKO matched=([1-9][0-9]*) total=([1-9][0-9]*) font=([01])")
            try {
                process.inputStream.bufferedReader(Charsets.UTF_8).useLines { lines ->
                    for(line in lines) {
                        when {
                            reading.matches(line) -> progress(str(R.string.fk_scanning, line.substringAfter(" · ")))
                            line.startsWith("처리 실패 · 일치하는 고유") ->
                                error=str(R.string.fk_no_unambiguous_text_matches_the_game)
                            line.startsWith("처리 실패 · Mac 패치 레벨") ->
                                error=str(R.string.fk_a_patch_is_already_present_or)
                            line.startsWith("처리 실패 · chunkNpatch70") ->
                                error=str(R.string.fk_select_the_standard_patch_folder)
                            else -> matched.matchEntire(line)?.destructured?.let { (count,total,font) ->
                                result=FieldPatch.Info(count.toInt(),total.toInt(),font=="1")
                            }
                        }
                    }
                }
                check(process.waitFor()==0 && result!=null) {error}
            } finally {
                if(process.isAlive)process.destroyForcibly()
            }
            progress(str(R.string.fk_checking_and_installing_korean_pack))
            val counts=checkNotNull(result)
            File(out,"fieldkit-info.tsv").writeText(counts.encode())
            val parts=installer.install(out)
            return str(R.string.fk_pack_conversion_complete, counts.summary(), parts)
        } finally {
            temp.deleteRecursively()
        }
    }
}
