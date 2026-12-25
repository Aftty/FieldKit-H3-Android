package kr.fieldkit.h3.mac

import java.io.File
import java.io.RandomAccessFile

/** Keep only numeric fields from runtime events. Never copy an entire log line. */
object SessionSummary {
    private val number = Regex("""[0-9]{1,9}(?:\.[0-9]{1,4})?""")
    fun format(lines: Sequence<String>): String {
        val result=linkedMapOf<String,String>()
        for(line in lines) {
            val event=line.substringAfter("FKH3 stage=","")
            if(event.isEmpty() || event.length>1024) continue
            val fields=event.split(' ').associate { it.substringBefore('=') to it.substringAfter('=') }
            fun value(key:String)=fields[key]?.takeIf(number::matches) ?: "—"
            when(event.substringBefore(" span=").substringBefore(" unit=")) {
                "performance check=frame" -> if(fields["span"]=="30s") result["frame"]=
                    "Last 30 seconds\nRender ${value("fps")} FPS  ·  Output ${value("out_fps")} FPS\n1% low ${value("low1_fps")} FPS  ·  P95 ${value("p95_ms")} ms"
                "performance check=gpu" -> if(fields["span"]=="30s") result["gpu"]=
                    "GPU queue estimate  ${value("busy_pct")}%  ·  ${value("busy_ms")} ms"
                "performance check=thermal" -> if(fields["span"]=="30s" && fields["cap"]!="off") result["cap"]="Thermal limit  ${value("cap")} FPS"
                    else if(fields["span"]=="30s") result.remove("cap")
                "performance check=gpu_pass" -> if(fields["span"]=="30s") {
                    val top=fields["top"]?.toIntOrNull()
                    if(top==null && fields["part"]==null) {
                        result.keys.removeAll { it.startsWith("pass") }
                        result["pass"]=if(fields["basis"]=="unsupported") "GPU timing unsupported" else "GPU pass estimates"
                    } else if(top!=null && top in 1..8) {
                        val kind=fields["class"]?.takeIf { it in setOf("shadow","depth","gbuffer","scene","screen","post","ui","compute","post_compute","copy","upscale","present","between") } ?: continue
                        result["pass$top"]="$top. $kind  ${value("ms")} ms"
                    }
                }
                "memory check=residency" -> result["memory"]="Peak GPU allocation  ${value("run_gpu")} MiB\nMinimum free RAM  ${value("run_available_min")} MiB"
            }
        }
        return result.values.joinToString("\n\n").ifEmpty { "No performance samples yet." }
    }

    fun read(file:File)=runCatching {
        RandomAccessFile(file,"r").use { log ->
            val tail=ByteArray(minOf(log.length(),2097152L).toInt())
            log.seek(log.length()-tail.size)
            log.readFully(tail)
            format(tail.decodeToString().lineSequence())
        }
    }.getOrDefault("No session data available.")
}
