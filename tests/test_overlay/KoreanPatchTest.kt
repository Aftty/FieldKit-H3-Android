package kr.fieldkit.h3.mac

import java.io.File
import kotlin.io.path.createTempDirectory

fun testKoreanPatch() {
    check(FieldLanguage.read(null)==FieldLanguage.AUTO)
    check(FieldLanguage.read("invalid").resolve("ko")=="ko")
    check(FieldLanguage.AUTO.resolve("ja")=="en")
    check(FieldLanguage.EN.resolve("ko")=="en" && FieldLanguage.KO.resolve("en")=="ko")
    val root=createTempDirectory("fieldkit-ko").toFile()
    val initialLanguage=stringsLanguage
    try {
        stringsLanguage="en"
        check(GpuTrial.BASE.label=="A · Baseline" && PadButtons.actionName(PadButtons.B)=="Vault")
        val measurement="FKH3 stage=performance check=gpu_samples span=30s every=16 frames=30 partial=0 flat=0 late=0 units=0 slots=0 unread=0"
        val english=SessionSummary.collect(sequenceOf(measurement))
        stringsLanguage="ko"
        val korean=SessionSummary.collect(sequenceOf(measurement))
        check(english.gpu==measurement && korean.gpu==english.gpu)
        check("최근 30초" in korean.text && korean.text!=english.text)
        check(GpuTrial.BASE.label=="A · 기준 설정" && PadButtons.actionName(PadButtons.B)=="넘기")
        check(PadButtons.actionName(PadButtons.B, "Custom", "B")=="Custom")
        check(str(R.string.fk_settings)=="설정")
        testPack(root)
    } finally {
        stringsLanguage=initialLanguage
        root.deleteRecursively()
    }
}

private fun archive(vararg parts:Pair<String,ByteArray>):ByteArray {
    val raw=java.io.ByteArrayOutputStream()
    java.util.zip.ZipOutputStream(raw).use { zip ->
        for((name,b) in parts) {
            zip.putNextEntry(java.util.zip.ZipEntry(name))
            zip.write(b)
            zip.closeEntry()
        }
    }
    return raw.toByteArray()
}

private fun testPack(root:File) {
    val testRoot=File(root,"patch")
    val app=File(testRoot,"Hitman WOA.app")
    val ko=File(testRoot,"FieldKit-KO")
    val res=File(app,"Contents/Resources")
    val index=File(res,"packagedefinition.txt")
    val exe=File(app,"Contents/MacOS/Hitman WOA")
    val name="chunk0patch2.rpkg"
    val patch=File(ko,name)
    val manifest=File(ko,"fieldkit-ko.tsv")
    val pack=FieldPatch(app,File(testRoot,"backup"))
    val target=File(res,name)
    res.mkdirs()
    ko.mkdirs()
    exe.parentFile.mkdirs()
    exe.writeText("exe")
    index.writeText("@partition name=alpha patchlevel=1\r\n@partition name=beta patchlevel=0\r\n")
    patch.writeText("2KPR"+"ko".repeat(40))
    fun hash(f:File)=java.security.MessageDigest.getInstance("SHA-256").digest(f.readBytes()).joinToString(""){"%02x".format(it)}
    manifest.writeText("FKH3-KO-1\t"+hash(exe)+"\t"+hash(index)+"\n$name\t"+patch.length()+"\t"+hash(patch)+"\n")
    val initial=index.readBytes()
    val list=manifest.readText()
    val orig=patch.readBytes()
    fun refused() {
        check(runCatching { pack.install(ko) }.isFailure)
        check(!target.exists() && index.readBytes().contentEquals(initial) && pack.state()==FieldPatch.State.NONE)
    }
    val pc=File(ko,"chunk0patch70.rpkg")
    pc.writeBytes(orig)
    refused()
    pc.delete()
    manifest.writeText(list.replace(name,"../$name"))
    refused()
    manifest.writeText(list)
    val originalExe=exe.readBytes()
    exe.appendText("update")
    refused()
    exe.writeBytes(originalExe)
    patch.writeBytes(ByteArray(orig.size))
    refused()
    patch.writeBytes(orig)
    target.writeText("unrelated")
    check(runCatching { pack.install(ko) }.isFailure && target.readText()=="unrelated")
    target.delete()
    check(pack.install(ko)==1 && pack.state()==FieldPatch.State.ACTIVE)
    check(index.readText()==initial.toString(Charsets.UTF_8).replaceFirst("patchlevel=1","patchlevel=2"))
    check(target.readBytes().contentEquals(orig))
    pack.verify()
    target.writeBytes(ByteArray(orig.size))
    check(runCatching { pack.verify() }.isFailure && runCatching { pack.restore() }.isFailure && target.exists())
    target.writeBytes(orig)
    val edited=index.readBytes()
    index.appendText("other")
    check(pack.state()==FieldPatch.State.RECOVER && runCatching { pack.restore() }.isFailure && target.exists())
    index.writeBytes(edited)
    pack.restore()
    check(!target.exists() && index.readBytes().contentEquals(initial) && pack.state()==FieldPatch.State.NONE)
    pack.install(ko)
    target.delete()
    check(pack.state()==FieldPatch.State.RECOVER)
    pack.restore()
    check(index.readBytes().contentEquals(initial))
    val cache=File(testRoot,"archive-cache").apply { mkdirs() }
    val metadata=File(ko,"fieldkit-info.tsv")
    metadata.writeText(FieldPatch.Info(5,8,true).encode())
    check(pack.install(ko)==1)
    val saved=java.io.ByteArrayOutputStream().also { pack.exportPack(it) }.toByteArray()
    pack.restore()
    check(index.readBytes().contentEquals(initial) && pack.importPack(saved.inputStream(),cache)==1)
    pack.verify()
    check("텍스트 5 / 8개" in pack.description().orEmpty() && target.readBytes().contentEquals(orig))
    pack.restore()
    exe.appendText("changed")
    check(runCatching { pack.importPack(saved.inputStream(),cache) }.isFailure)
    exe.writeBytes(originalExe)
    for(bytes in listOf(archive("../$name" to orig), archive("game.exe" to orig),
        archive("fieldkit-ko.tsv" to list.toByteArray(),name to orig.clone().apply { this[0]=0 }),
        archive("fieldkit-ko.tsv" to list.toByteArray(),name to orig,"chunk99patch2.rpkg" to orig))) {
        check(runCatching { pack.importPack(bytes.inputStream(),cache) }.isFailure)
        check(index.readBytes().contentEquals(initial) && !target.exists() && cache.list()!!.isEmpty())
    }
    println("PASS .fkko round-trip, resource counters, build mismatch, invalid and unexpected files")
    println("PASS Korean pack install, refusal, verification, interruption and byte-exact rollback")
    // Optional synthetic pack emitted by the Rust unit test.
    System.getenv("FIELDKIT_TEST_OUT")?.let { path ->
        val data=File(path)
        val game=File(root,"converted")
        check(File(data,"Hitman WOA.app").copyRecursively(game))
        val packager=FieldPatch(game,File(root,"converted-backup"))
        val gameIndex=File(game,"Contents/Resources/packagedefinition.txt")
        val before=gameIndex.readBytes()
        check(packager.install(File(data,"FieldKit-KO"))==1)
        packager.verify()
        packager.restore()
        check(gameIndex.readBytes().contentEquals(before))
        println("PASS pack from Rust converter")
    }
    if (File.separatorChar!='/') return // The executable stub uses a POSIX shell.
    val stub=File(testRoot,"converter")
    stub.writeText("""#!/bin/sh
set -eu
mkdir "$3"
cp "$2/fieldkit-ko.tsv" "$2/chunk0patch2.rpkg" "$3/"
echo "Mac 파일 검사 · chunk0.rpkg"
echo "FKKO matched=5 total=8 font=1"
""")
    check(stub.setExecutable(true))
    val progress=mutableListOf<String>()
    stringsLanguage="en"
    val converter=FieldConverter(stub,cache)
    converter.convert(app,ko,pack) { progress.add(it) }
    check(progress.first()=="Checking Mac files · chunk0.rpkg" && pack.state()==FieldPatch.State.ACTIVE)
    pack.verify()
    pack.restore()
    stub.writeText("#!/bin/sh\nexit 1\n")
    check(runCatching { converter.convert(app,ko,pack) {} }.isFailure)
    check(index.readBytes().contentEquals(initial) && !target.exists() && cache.list()!!.isEmpty())
    println("PASS app language, custom labels, converter invocation and cleanup")
}
