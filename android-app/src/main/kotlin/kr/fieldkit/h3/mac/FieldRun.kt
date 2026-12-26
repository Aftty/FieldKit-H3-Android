package kr.fieldkit.h3.mac

import java.io.File

/** Small, process-independent checkpoint. Never persist native log lines, paths or credentials. */
class FieldRun(private val file: File, private val started: Long, private val pid: Int) {
    enum class Stage(private val labelId: Int) {
        REQUEST(R.string.fk_launch_requested),
        PROCESS(R.string.fk_game_process_started),
        STEAM(R.string.fk_connecting_to_steam),
        RETRY(R.string.fk_steam_connection_failed),
        CANCEL(R.string.fk_steam_sign_in_cancelled),
        STEAM_STOP(R.string.fk_stopped_after_steam_sign_in_failed),
        CONNECTED(R.string.fk_steam_host_connected),
        LAN_FAILED(R.string.fk_remote_connection_failed),
        NATIVE(R.string.fk_runtime_started),
        FRAME(R.string.fk_first_frame_drawn),
        QUIT(R.string.fk_exit_requested),
        RETURNED(R.string.fk_runtime_returned);

        val label get() = str(labelId)
    }

    data class Snapshot(val started: Long, val pid: Int, val stage: Stage, val frame: Boolean,
                        val result: Int?) {
        fun describe() = buildString {
            append(stage.label)
            if (result != null) append(str(R.string.fk_code, result))
            if (stage != Stage.FRAME) append(if (frame) str(R.string.fk_first_frame_drawn_detail) else str(R.string.fk_no_frame_data))
        }

        fun matchExit(processId: Int, timestamp: Long) =
            pid > 0 && pid == processId && timestamp >= started && stage !in terminal
    }

    companion object {
        /** Always construct a clean comparison. Never inherit old debug overrides. */
        fun environment(side: Int, ram: Int, trial: GpuTrial): Array<String> {
            val limit = when (side) {
                0, 1024, 512, 256 -> side
                else -> if (ram in 1..12288) 512 else 0
            }
            return buildList {
                add("MACHLATOR_TEXTURE_MAX=$limit")
                add("MACHLATOR_H3_COMPLETE_DRAWS=1")
                add("MACHLATOR_UPLOAD_SNAPSHOT=commit")
                add("MACHLATOR_SHARED_EVENT_ORDER=1")
                trial.env?.let { add(it) }
            }.toTypedArray()
        }

        private val controlledKeys = setOf("MACHLATOR_SHARED_EVENT_ORDER","MACHLATOR_EVENT_ORDER",
            "MACHLATOR_H3_COMPLETE_DRAWS","MACHLATOR_UPLOAD_SNAPSHOT","MACHLATOR_TEXTURE_MAX",
            "MACHLATOR_TOP_MIP_MARK","MACHLATOR_LIGHT_CHECK","MACHLATOR_RENDER_CHECK",
            "MACHLATOR_SHADER_MATH","MACHLATOR_PERF_LINES","TU_DEBUG","TU_AUTOTUNE_ALGO") +
            GpuTrial.entries.mapNotNull { it.env?.substringBefore('=') }

        fun scriptEnvironment(env: List<String>) = env.filterNot { it.substringBefore('=').trim() in controlledKeys }

        // Match the exact array passed to nativeSetUserEnv. Never persist a free-form environment.
        fun applied(env: Array<String>): GpuTrial? {
            val side = env.singleOrNull { it.startsWith("MACHLATOR_TEXTURE_MAX=") }
                ?.substringAfter('=')?.toIntOrNull() ?: return null
            return GpuTrial.entries.singleOrNull { env.contentEquals(environment(side, 0, it)) }
        }

        private val terminal = setOf(Stage.CANCEL, Stage.STEAM_STOP, Stage.LAN_FAILED, Stage.QUIT, Stage.RETURNED)

        fun path(dir: File) = File(dir, "fieldkit-local.run")

        fun read(file: File): Snapshot? = runCatching {
            require(file.length() in 1L..128L)
            val parts = file.readText().trim().split(" ")
            require(parts.size == 5)
            val (time, process, label, frame, result) = parts
            val stage = Stage.valueOf(label)
            require(time.toLong() > 0 && process.toInt() >= 0 && frame in listOf("0","1"))
            require((stage == Stage.RETURNED) == (result != "-"))
            Snapshot(time.toLong(), process.toInt(), stage, frame == "1",
                if (result == "-") null else result.toInt())
        }.getOrNull()
    }

    @Volatile private var last: Stage? = null
    @Volatile private var frame = false

    // Called by the existing HUD sampler. No per-frame disk access.
    fun observeFrames(count: Long) {
        if (count > 0 && !frame && last == Stage.NATIVE) mark(Stage.FRAME)
    }

    @Synchronized
    fun mark(stage: Stage, code: Int? = null) {
        if (stage == last || last in terminal || (stage == Stage.RETURNED) != (code != null)) return
        if (stage == Stage.FRAME && last != Stage.NATIVE) return
        if (stage == Stage.FRAME) frame = true
        last = stage
        // Same-directory rename so the launcher can only see complete checkpoints.
        runCatching {
            if (stage != Stage.REQUEST && read(file)?.started?.let { it != started } == true) return
            val tmp = File(file.parentFile, file.name + ".$pid.tmp")
            tmp.writeText("$started $pid ${stage.name} ${if (frame) 1 else 0} ${code ?: "-"}")
            if (!tmp.renameTo(file)) tmp.delete()
        }
    }
}
