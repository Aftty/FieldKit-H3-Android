package kr.fieldkit.h3.mac

/** One native 30-second report. Keep each part and rank separately, in native output order. */
internal class FieldGpuTrace {
    companion object {
        private val integer = Regex("[0-9]{1,9}")
        private val tenths = Regex("""[0-9]{1,9}\.[0-9]""")
        private val fixed = Regex("""[0-9]{1,9}\.[0-9]{2}""")
        private val number = Regex("""[0-9]{1,9}(?:\.[0-9]{1,4})?""")
        private val id = Regex("[0-9a-f]{12}|many|none")
        val dimensions = Regex("[1-9][0-9]{0,4}x[1-9][0-9]{0,4}")
        private val classes = "shadow depth gbuffer scene screen post ui compute post_compute copy upscale present between".split(' ')
        private val fields = mapOf(
            "frame" to "secs fps out_fps avg_ms p50_ms p95_ms p99_ms max_ms low1_fps frames gaps limit held_by",
            "cpu" to "thread_ms cores top_pct lock_ms locks wait_done_ms wait_done",
            "gpu" to "busy_pct busy_ms basis submits draws dispatches passes passes_split clock",
            "thermal" to "status headroom cap period_ms",
            "gpu_sync" to "cuts uncut joined stood held_ms barriers wide compute_joined passes_joined gap_ms cut_ms outside_ms",
            "gpu_barriers" to "compute compute_in finish start copy_in copies layout init host spared",
            "gpu_joins" to "apart other ready clears undefined dropped shape special joined parted empty clear_only clear_folds",
            "gpu_depth" to "passes draws kverts unread_draws unread_kverts unread_outputs trimmed",
            "gpu_queue" to "busy_ms screen_ms screen_submits",
            "bandwidth" to "basis load clear store dropped store_unnamed copies sampled counters unit",
            "gpu_stores" to "basis unnamed kept dropped unit",
            "pacing" to "limit_ms gpu_wait_ms image_wait_ms late_start_ms even_pct out_even_pct",
            "frame_budget" to "target frames ge25 ge50 ge100 wake1 capped changed generated",
            "gpu_samples" to "every frames partial flat late units slots unread",
            "gpu_compute" to "frames encoders concurrent dispatches start pass copy cut other empty copies_open missed joined repeats"
        ).mapValues { it.value.split(' ') }
        private val ordinary = listOf("frame", "gpu", "thermal", "gpu_sync", "bandwidth", "pacing")
        private val topFields = "top class ms times size draws id".split(' ')
        private val causes = setOf("limit","gpu","cpu_thread","display","gpu_wait","mixed","unknown")
        private val temperatures = setOf("none","light","moderate","severe","critical","emergency","shutdown","unsupported")

        private fun valid(check: String, key: String, value: String): Boolean = when {
            check == "frame_budget" -> when (key) {
                "target" -> value == "60"
                "changed", "capped" -> value == "0" || value == "1"
                else -> integer.matches(value)
            }
            check == "cpu" && key in listOf("locks","wait_done") -> integer.matches(value)
            check == "gpu_samples" -> integer.matches(value) && (key != "every" || value.toInt() > 0)
            check == "gpu_compute" && key == "frames" -> integer.matches(value) && value.toInt() > 0
            check == "gpu_compute" || check == "gpu_barriers" || check == "gpu_joins" -> fixed.matches(value)
            // Depth-only draws are averages per frame, unlike the integer count in check=gpu.
            check == "gpu_depth" -> when (key) {
                "trimmed" -> value == "0" || value == "1"
                "passes", "unread_outputs" -> fixed.matches(value)
                else -> tenths.matches(value)
            }
            check == "gpu_queue" -> fixed.matches(value) || (key == "busy_ms" && value == "unsupported")
            key == "basis" -> if (check == "gpu") value in listOf("none","queue","timestamps") else value == "attachments"
            key == "held_by" -> value in causes
            key == "status" -> value in temperatures
            key == "limit" -> value == "none" || integer.matches(value)
            key == "cap" -> value == "off" || integer.matches(value)
            key == "unit" -> value == "MiB"
            check == "gpu_stores" -> tenths.matches(value)
            key in listOf("sampled","counters","clock") -> value == "unsupported"
            key in listOf("secs","frames","gaps","draws","dispatches") -> integer.matches(value)
            else -> value == "unsupported" || number.matches(value)
        }
    }

    private val rows = linkedMapOf<String, Map<String, String>>()
    val hasData get() = rows.isNotEmpty() || total != null
    private val ranks = sortedMapOf<Int, Map<String, String>>()
    private var total: Map<String, String>? = null
    private var part: Map<String, String>? = null
    private var drawable: String? = null
    private val unsupported get() = total?.get("basis") == "unsupported"

    fun accept(check: String, f: Map<String, String>) {
        when (check) {
            "upscale" -> { drawable = f["drawable"]?.takeIf(dimensions::matches); return }
            "gpu_pass" -> { pass(f); return }
        }
        val keys = fields[check] ?: return
        if (check in rows || f.size != keys.size || !keys.all { valid(check, it, f[it] ?: return) }) return
        if (check == "frame_budget") {
            val frame = rows["frame"] ?: return
            if (frame["limit"] != f["target"] || frame["frames"] != f["frames"]) return
            val counts = listOf("frames","ge25","ge50","ge100").map { f.getValue(it).toInt() }
            if (counts.first() == 0 || !counts.zipWithNext().all { (a,b) -> a >= b }) return
        }
        if (check == "gpu_samples" || check == "gpu_compute") {
            if (check == "gpu_samples" && rows["gpu_compute"]?.get("frames")?.let { it != f["frames"] } == true) return
            if (unsupported || total?.get("frames")?.let { it != f["frames"] } == true) return
            if (check == "gpu_samples" && total?.get("every")?.let { it != f["every"] } == true) return
            if (check == "gpu_compute" && rows["gpu_samples"]?.get("frames")?.let { it != f["frames"] } == true) return
        }
        rows[check] = f
    }

    private fun pass(f: Map<String, String>) {
        if ("basis" in f) {
            if (total != null) return
            if (f["basis"] == "unsupported" && f.size == 1) {
                total = f
                rows.remove("gpu_samples")
                rows.remove("gpu_compute")
                return
            }
            if (f["basis"] != "timestamps" || !integer.matches(f["every"].orEmpty()) ||
                f.getValue("every").toInt() == 0 || !integer.matches(f["frames"].orEmpty())) return
            if (rows["gpu_samples"]?.get("every")?.let { it != f["every"] } == true) return
            if (listOf("gpu_samples","gpu_compute").any { rows[it]?.get("frames")?.let { n -> n != f["frames"] } == true }) return
            if (f.getValue("frames").toInt() == 0) {
                if (f.size == 3) total = f
                return
            }
            if (!number.matches(f["span_ms"].orEmpty())) return
            if (f.all { (key,v) -> key in listOf("basis","every","frames","span_ms") ||
                        (key in classes && number.matches(v)) }) total = f
            return
        }
        val first = total ?: return
        if ("span_ms" !in first) return
        if ("part" in f) {
            if (part == null && "between" !in first && f["part"] == "2" && "between" in f &&
                f.all { (key,v) -> key == "part" || (key in classes && key !in first && number.matches(v)) }) part = f
            return
        }
        val rank = f["top"]?.takeIf { it.length == 1 && it[0] in '1'..'8' }?.toInt() ?: return
        if (!f.keys.containsAll(topFields) || f.keys.any { it !in topFields && it != "colours" && it != "depth" }) return
        if (f["class"] !in classes || f["class"] == "between" || !id.matches(f.getValue("id"))) return
        if (!number.matches(f.getValue("ms")) || !number.matches(f.getValue("times"))) return
        if (f["size"] != "unsupported" && !dimensions.matches(f.getValue("size"))) return
        if (f["draws"] != "unsupported" && !integer.matches(f.getValue("draws"))) return
        if ("colours" in f && f["colours"] !in (0..8).map(Int::toString)) return
        if ("depth" in f && f["depth"] !in listOf("0","1")) return
        ranks.putIfAbsent(rank,f)
    }

    fun copy(): String = buildList {
        fun emit(check: String, f: Map<String,String>?) {
            if (f != null) add("FKH3 stage=performance check=$check span=30s " +
                f.entries.joinToString(" ") { "${it.key}=${it.value}" })
        }
        for (key in fields.keys) {
            if (key == "gpu_samples") {
                emit("gpu_pass",total)
                emit("gpu_pass",part)
                ranks.values.forEach { emit("gpu_pass",it) }
            }
            emit(key,rows[key])
        }
    }.joinToString("\n")

    fun summary(latest: Boolean, timing: Boolean): String = buildList {
        rows["frame"]?.let {
            add(str(R.string.fk_frame_rates, it["fps"], it["out_fps"], it["low1_fps"], it["p95_ms"]))
        }
        rows["thermal"]?.let {
            add(str(R.string.fk_thermal_limit, it["status"], if (it["cap"] == "off") str(R.string.fk_off) else str(R.string.fk_exclude_window, it["cap"])))
        }
        rows["gpu"]?.let {
            val label = when (it["basis"]) {
                "timestamps" -> str(R.string.fk_gpu_timestamps)
                "queue" -> str(R.string.fk_gpu_queue_estimate)
                else -> "GPU"
            }
            // Submissions waiting on a screen image may also execute GPU work.
            val screen = if (it["basis"] == "queue") rows["gpu_queue"]?.get("screen_ms") else null
            val bound = screen?.let { ms -> "  ·  " + str(R.string.fk_gpu_screen_bound, ms) }.orEmpty()
            add("$label  ${it["busy_pct"]}%  ·  ${it["busy_ms"]} ms$bound")
        }
        rows["gpu_depth"]?.let { add(str(R.string.fk_gpu_depth_candidates, it["unread_kverts"])) }
        rows["gpu_joins"]?.let { add(str(R.string.fk_gpu_join_candidates, it["ready"])) }
        rows["cpu"]?.let {
            add(str(R.string.fk_cpu_summary, it["thread_ms"], it["cores"], it["top_pct"]))
        }
        rows["frame_budget"]?.let {
            add(str(R.string.fk_60_intervals, it["frames"], it["ge25"], it["ge50"], it["ge100"]))
            add(str(R.string.fk_60_wake, it["wake1"], it["generated"]))
            if (it["capped"] == "1" && rows["thermal"]?.get("cap") == "off") add(str(R.string.fk_60_capped))
            if (it["changed"] == "1" || it["generated"] != "0" || rows["frame"]?.get("gaps") != "0")
                add(str(R.string.fk_60_mixed))
            if (timing || total != null || "gpu_barriers" in rows) add(str(R.string.fk_60_timing))
        }
        val samples = rows["gpu_samples"]
        val frames = (samples ?: total)?.get("frames")?.toLongOrNull()
        if (unsupported) add(str(R.string.fk_gpu_timing_unsupported))
        if (frames == 0L) add(str(R.string.fk_no_frames_measured))
        if (samples != null && frames != null) {
            val partial = samples.getValue("partial").toLong()
            add(str(R.string.fk_measured_excluded_flat, frames, partial, samples["flat"]))
            if (partial > 0) add(str(R.string.fk_some_frames_excluded_late_units_slots, samples["late"], samples["units"], samples["slots"], samples["unread"]))
            if (partial * 10 > frames) add(str(R.string.fk_exclusions_exceed_of_measured_frames_do))
        }
        rows["gpu_compute"]?.let { add(str(R.string.fk_compute_per_frame_empty_repeats, it["empty"], it["repeats"])) }
        rows["gpu_barriers"]?.let { add(str(R.string.fk_barriers_per_frame_compute_spared, it["compute"], it["spared"])) }
        val missing = ordinary.filter { it !in rows }.toMutableList()
        if (rows["frame"]?.get("limit") == "60") {
            if ("cpu" !in rows) missing.add("cpu")
            if ("frame_budget" !in rows) missing.add("frame_budget")
        }
        if (timing || total != null || "gpu_barriers" in rows || samples != null || "gpu_compute" in rows) {
            if ("gpu_barriers" !in rows) missing.add("gpu_barriers")
            if (total == null) missing.add("gpu_pass")
            if (!unsupported && samples == null) missing.add("gpu_samples")
            if (frames != null && frames > 0) {
                if ("gpu_compute" !in rows) missing.add("gpu_compute")
                if (part == null && total?.containsKey("between") != true) missing.add(str(R.string.fk_pass_continuation))
                for (rank in 1..(ranks.keys.lastOrNull() ?: 0)) if (rank !in ranks) missing.add("top $rank")
            }
        }
        if (missing.isNotEmpty()) add(str(R.string.fk_incomplete_window_missing, missing.joinToString(", ")))
        if (!latest) return@buildList
        drawable?.let { add(str(R.string.fk_drawable, it)) }
        rows["gpu_sync"]?.let { add(str(R.string.fk_per_frame_barriers_broad_compute_merges, it["barriers"], it["wide"], it["compute_joined"], it["passes_joined"])) }
        rows["bandwidth"]?.let { add(str(R.string.fk_attachment_estimates, it["load"], it["clear"], it["store"])) }
        total?.get("span_ms")?.let { add(str(R.string.fk_gpu_pass_estimates_ms_span, it)) }
        for (f in listOfNotNull(total,part)) {
            val parts = classes.mapNotNull { key -> f[key]?.let { "$key $it" } }
            if (parts.isNotEmpty()) add(parts.joinToString("  ·  "))
        }
        for ((rank,f) in ranks) add("$rank. ${f["class"]}  ${f["ms"]} ms")
    }.joinToString("\n")
}
