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
        private val headerKeys = setOf("frames","timing","dispatches","kinds","left_out")
        private val dispatchKeys = "top id times ms group threads same waves images tables".split(' ').toSet()
        private val imageKeys = setOf("id","part","list")
        private val kernelId = Regex("[0-9a-f]{12}")
        private val grid = Regex("[0-9]{1,10}x[0-9]{1,10}x[0-9]{1,10}")
        private val imagePart = Regex("[1-3]/[1-3]")
        private val image = Regex("""(r|w|rw|bound)/[0-9]+x[0-9]+/[A-Za-z0-9_.]{1,24}/m[0-9]+\+[0-9]+/l[0-9]+\+[0-9]+/(s|t|st|none)/(compressed|plain|unknown)""")
        private val rowKeys = "row work id variants group threads times timed ms pct".split(' ')
        private val bindKeys = "row id air images direct table empty gone unread open listed lists writes compared repeats".split(' ')
        private val sourceKeys = "row id part listed list".split(' ')
        private val listedImages = Regex("[1-9][0-9]{0,8}/[1-9][0-9]{0,8}")
        private val source = Regex("""(?:r|w|rw|bound)/[0-9]{1,10}x[0-9]{1,10}/(?!0[xX])[A-Za-z0-9_.]{1,24}/(?:output|unseen|cs_[0-9a-f]{12}|${classes.dropLast(1).joinToString("|")})(?:\*([1-9][0-9]{0,8}))?""")

        private fun percent(value: String) = value == "unsupported" || (tenths.matches(value) && value.toDouble() <= 100)
        private fun count(value: String, max: Int) = integer.matches(value) && value[0] != '0' && value.toInt() <= max
        private fun measured(value: String) = value == "unsupported" || fixed.matches(value)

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
            "limiter" to "sleeps timerfd fallback late_ms",
            "slow_frame" to "wall_ms cpu_ms limit_ms late_ms gpu_wait_ms image_wait_ms",
            "memory_window" to "samples available_min rss_max swap_max trims unit",
            "gpu_samples" to "every frames partial flat late units slots unread",
            "gpu_compute" to "frames encoders concurrent dispatches start pass copy cut other empty copies_open missed joined repeats",
            "gpu_memory_access" to "draws kverts cached_kverts cached_index_kverts pulled_kverts depth_kverts depth_cached_kverts",
            "gpu_memory_large" to "min_mib large_kverts large_pct depth_large_kverts depth_large_pct indexed_kverts large_index_kverts large_index_pct",
            "gpu_waves" to "state free_fragment kept_fragment free_compute kept_compute",
            "gpu_memory_options" to "mip_storage mip_plain mip_plain_mib mip_left mip_left_mib shared_buffers shared_cached shared_cached_mib shared_uncached shared_uncached_mib"
        ).mapValues { it.value.split(' ') }
        // A long memory report splits exactly at shared_buffers. Validate both halves
        // before combining them. The merged record goes through the ordinary checks too.
        fun memoryHalf(f: Map<String, String>, first: Boolean): Map<String, String>? {
            val keys = fields.getValue("gpu_memory_options")
            val expected = if (first) keys.take(5) else keys.drop(5)
            if (f["part"] != (if (first) "1/2" else "2/2") || f.keys.toList() != listOf("part") + expected) return null
            if (!expected.all { valid("gpu_memory_options", it, f.getValue(it)) }) return null
            return f - "part"
        }

        private val ordinary = listOf("frame", "gpu", "thermal", "gpu_sync", "bandwidth", "pacing")
        private val topFields = "top class ms times size draws id".split(' ')
        private val causes = setOf("limit","gpu","cpu_thread","display","gpu_wait","mixed","unknown")
        private val temperatures = setOf("none","light","moderate","severe","critical","emergency","shutdown","unsupported")

        private fun valid(check: String, key: String, value: String): Boolean = when {
            check == "limiter" -> if (key == "late_ms") value == "unsupported" || fixed.matches(value)
                else integer.matches(value)
            check == "slow_frame" -> (key == "cpu_ms" && value == "unsupported") || fixed.matches(value)
            check == "memory_window" -> when (key) {
                "unit" -> value == "MiB"
                "samples" -> integer.matches(value) && value.toInt() > 0
                "trims" -> integer.matches(value)
                else -> integer.matches(value) || value == "unsupported"
            }
            check == "frame_budget" -> when (key) {
                "target" -> value == "60"
                "changed", "capped" -> value == "0" || value == "1"
                else -> integer.matches(value)
            }
            check == "cpu" && key in listOf("locks","wait_done") -> integer.matches(value)
            check == "gpu_samples" -> integer.matches(value) && (key != "every" || value.toInt() > 0)
            check == "gpu_compute" && key == "frames" -> integer.matches(value) && value.toInt() > 0
            check == "gpu_compute" || check == "gpu_barriers" || check == "gpu_joins" -> fixed.matches(value)
            check == "gpu_memory_large" -> when {
                key == "min_mib" -> value == "1"
                key.endsWith("_pct") -> percent(value)
                else -> tenths.matches(value)
            }
            check == "gpu_waves" -> if (key == "state") value in listOf("off","on","one_size","unsupported")
                else integer.matches(value)
            check == "gpu_memory_options" -> when (key) {
                "mip_storage" -> value in listOf("plain","other","all")
                "shared_buffers" -> value in listOf("cached","uncached","uncached_large")
                else -> if (key.endsWith("_mib")) tenths.matches(value) else integer.matches(value)
            }
            // Both draw counts are averages per frame, unlike the integer in check=gpu.
            check == "gpu_memory_access" -> tenths.matches(value)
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
    private class Dispatch(val fields: Map<String, String>) {
        val parts = mutableListOf<Map<String, String>>()
        var listed = 0
    }
    // A row identifies one variant in this window. The kernel ID alone is ambiguous.
    private class ComputeRow(val fields: Map<String, String>) {
        var binds: Map<String, String>? = null
        val parts = sortedMapOf<Int, Map<String, String>>()
        private var listed = 0L

        fun addSources(f: Map<String, String>) {
            val binding = binds ?: return
            val part = f.getValue("part")
            if (!imagePart.matches(part) || part[0] > part[2]) return
            val index = part[0] - '0'
            if (index in parts) return
            val sizes = f.getValue("listed")
            if (!listedImages.matches(sizes) || sizes.substringAfter('/') != binding["images"]) return
            val expected = sizes.substringBefore('/').toLong()
            if (expected > binding.getValue("images").toLong()) return
            parts.values.firstOrNull()?.let {
                if (it["listed"] != sizes || it.getValue("part")[2] != part[2]) return
            }
            val list = f.getValue("list")
            if (list.length > 140) return
            var next = listed
            for (item in list.split(',')) {
                val match = source.matchEntire(item) ?: return
                next += match.groups[1]?.value?.toLong() ?: 1L
            }
            // Native listed counts all parts together, including *N duplicates.
            val missing = (part[2] - '0') - parts.size - 1
            if (next + missing > expected || (missing == 0 && next != expected)) return
            parts[index] = f
            listed = next
        }

        fun complete(): Boolean {
            val b = binds ?: return false
            return b["air"] == "decoded" && b["gone"] == "0" && b["unread"] == "0" && b["open"] == "0" &&
                listed == b.getValue("images").toLong()
        }
    }

    private val computeRows = sortedMapOf<Int, ComputeRow>()
    private var detail: Map<String, String>? = null
    private val dispatches = mutableListOf<Dispatch>()
    private var imageTarget: Dispatch? = null
    val hasData get() = computeRows.isNotEmpty() || rows.isNotEmpty() || total != null || detail != null || dispatches.isNotEmpty()
    private val ranks = sortedMapOf<Int, Map<String, String>>()
    private var total: Map<String, String>? = null
    private var part: Map<String, String>? = null
    private var drawable: String? = null
    private val unsupported get() = total?.get("basis") == "unsupported"

    fun accept(check: String, f: Map<String, String>) {
        when (check) {
            "upscale" -> { drawable = f["drawable"]?.takeIf(dimensions::matches); return }
            "gpu_pass" -> { pass(f); return }
            "gpu_compute_detail" -> { computeDetail(f); return }
            "gpu_compute_images" -> { computeImages(f); return }
            "gpu_compute_row","gpu_compute_binds","gpu_compute_sources" -> { computeRow(check, f); return }
        }
        val keys = fields[check] ?: return
        if (check == "gpu_memory_large" && f.keys.toList() != keys) return
        if (check in rows || f.size != keys.size || !keys.all { valid(check, it, f[it] ?: return) }) return
        if (check == "frame_budget") {
            val frame = rows["frame"] ?: return
            if (frame["limit"] != f["target"] || frame["frames"] != f["frames"]) return
            val counts = listOf("frames","ge25","ge50","ge100").map { f.getValue(it).toInt() }
            if (counts.first() == 0 || !counts.zipWithNext().all { (a,b) -> a >= b }) return
        }
        if (check == "limiter" || check == "slow_frame" || check == "memory_window") {
            val budget = rows["frame_budget"] ?: return
            if (check == "limiter") {
                val sleeps = f.getValue("sleeps").toInt()
                if (f.getValue("timerfd").toInt() + f.getValue("fallback").toInt() > sleeps) return
                if ((sleeps == 0) != (f["late_ms"] == "unsupported")) return
            }
            if (check == "slow_frame") {
                // A sub-second interval may round to 1000.00 ms in the native report.
                if (budget.getValue("ge50").toInt() == 0 || f.getValue("wall_ms").toDouble() !in 50.0..1000.0) return
            }
        }
        if (check == "gpu_samples" || check == "gpu_compute") {
            if (check == "gpu_samples" && rows["gpu_compute"]?.get("frames")?.let { it != f["frames"] } == true) return
            if (unsupported || total?.get("frames")?.let { it != f["frames"] } == true) return
            if (check == "gpu_samples" && total?.get("every")?.let { it != f["every"] } == true) return
            if (check == "gpu_compute" && rows["gpu_samples"]?.get("frames")?.let { it != f["frames"] } == true) return
        }
        rows[check] = f
    }

    fun endImages() { imageTarget = null }

    private fun computeDetail(f: Map<String, String>) {
        if (f.keys == headerKeys) {
            if (detail != null || dispatches.isNotEmpty()) return
            if (!integer.matches(f.getValue("frames")) || f.getValue("frames").toInt() == 0) return
            if (f["timing"] !in listOf("shared","split") || !fixed.matches(f.getValue("dispatches"))) return
            if (!integer.matches(f.getValue("kinds")) || !integer.matches(f.getValue("left_out"))) return
            detail = f
            return
        }
        if (f.keys != dispatchKeys) return
        val top = f.getValue("top")
        if (top != "10" && (top.length != 1 || top[0] !in '1'..'9')) return
        if (top.toInt() <= (dispatches.lastOrNull()?.fields?.get("top")?.toInt() ?: 0)) return
        if (!kernelId.matches(f.getValue("id")) || !grid.matches(f.getValue("group"))) return
        if (f["threads"] != "indirect" && !grid.matches(f.getValue("threads"))) return
        if (!fixed.matches(f.getValue("times")) || !fixed.matches(f.getValue("same"))) return
        if (f["ms"] != "unsupported" && !fixed.matches(f.getValue("ms"))) return
        if (f["waves"] !in listOf("fixed","driver") || f["tables"] !in listOf("0","1")) return
        if (!integer.matches(f.getValue("images"))) return
        val dispatch = Dispatch(f)
        dispatches.add(dispatch)
        imageTarget = dispatch
    }

    // A kernel can occupy several ranks with different grids. The ID checks
    // adjacency, it never identifies which dispatch owns these images.
    private fun computeImages(f: Map<String, String>) {
        val target = imageTarget ?: return
        endImages()
        if (f.keys != imageKeys || f["id"] != target.fields["id"]) return
        val part = f.getValue("part")
        if (!imagePart.matches(part) || part[0] > part[2] || part[0] - '1' != target.parts.size) return
        if (target.parts.isNotEmpty() && target.parts.first().getValue("part")[2] != part[2]) return
        val list = f.getValue("list")
        if (list.length > 150) return
        val items = list.split(',')
        if (!items.all(image::matches) || target.listed + items.size > target.fields.getValue("images").toInt()) return
        target.parts.add(f)
        target.listed += items.size
        // Native output stops after three parts even if more images were bound.
        if (part[0] < part[2]) imageTarget = target
    }

    private fun computeRow(check: String, f: Map<String, String>) {
        val row = f["row"]?.takeIf { count(it, 16) }?.toInt() ?: return
        val id = f["id"]?.takeIf(kernelId::matches) ?: return
        if (check == "gpu_compute_row") {
            if (row in computeRows || f.keys.toList() != rowKeys) return
            if (!count(f.getValue("work"), 128) || !count(f.getValue("variants"), 128)) return
            if (!grid.matches(f.getValue("group")) || (f["threads"] != "indirect" && !grid.matches(f.getValue("threads")))) return
            if (!fixed.matches(f.getValue("times")) || !fixed.matches(f.getValue("timed"))) return
            if (!measured(f.getValue("ms")) || !percent(f.getValue("pct"))) return
            computeRows[row] = ComputeRow(f)
            return
        }
        val target = computeRows[row] ?: return
        if (target.fields["id"] != id) return
        if (check == "gpu_compute_sources") {
            if (f.keys.toList() == sourceKeys) target.addSources(f)
            return
        }
        if (target.binds != null || f.keys.toList() != bindKeys) return
        if (f["air"] !in listOf("decoded", "missing") || f["writes"] !in listOf("0", "1", "unsupported")) return
        for (key in listOf("images","direct","table","empty","gone","unread","open"))
            if (!integer.matches(f.getValue(key))) return
        if (f["lists"] != "64+" && !integer.matches(f.getValue("lists"))) return
        if (!fixed.matches(f.getValue("listed")) || !fixed.matches(f.getValue("compared")) || !measured(f.getValue("repeats"))) return
        target.binds = f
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
            if (key == "gpu_memory_access") {
                emit("gpu_compute_detail",detail)
                for (dispatch in dispatches) {
                    emit("gpu_compute_detail",dispatch.fields)
                    dispatch.parts.forEach { emit("gpu_compute_images",it) }
                }
            }
            if (key == "gpu_memory_large") {
                for (row in computeRows.values) {
                    emit("gpu_compute_row", row.fields)
                    emit("gpu_compute_binds", row.binds)
                    row.parts.values.forEach { emit("gpu_compute_sources", it) }
                }
            }
            emit(key,rows[key])
        }
    }.joinToString("\n")

    val targets60 get() = rows["frame"]?.get("limit") == "60"
    private val measuring get() = total != null || part != null || ranks.isNotEmpty() ||
        "gpu_samples" in rows || "gpu_barriers" in rows ||
        "gpu_compute" in rows || detail != null || dispatches.isNotEmpty() ||
        computeRows.isNotEmpty() || "gpu_memory_large" in rows

    /** Basic log checks only. A matching scene, settings and warm-up still need human confirmation. */
    fun clean60(timing: Boolean): Boolean {
        val budget = rows["frame_budget"] ?: return false
        val frame = rows["frame"] ?: return false
        return targets60 && !timing && !measuring && ordinary.all { it in rows } && "cpu" in rows &&
            frame["secs"] == "30" && frame["gaps"] == "0" && frame["fps"] != "unsupported" &&
            rows["thermal"]?.get("cap") == "off" && budget["capped"] == "0" &&
            budget["changed"] == "0" && budget["generated"] == "0"
    }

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
        }
        if (timing || measuring)
            add(str(R.string.fk_60_timing))
        detail?.let {
            add(str(R.string.fk_dispatch_result, it["timing"], it["dispatches"], it["kinds"], it["left_out"]))
            if (it["timing"] == "split") add(str(R.string.fk_split_warning))
        }
        rows["gpu_memory_access"]?.let {
            add(str(R.string.fk_cached_vertices, it["cached_kverts"], it["depth_cached_kverts"]))
        }
        if (computeRows.isNotEmpty()) {
            val complete = computeRows.values.count { it.complete() }
            add(str(R.string.fk_confirmed_lists, complete, computeRows.size))
            if (complete < computeRows.size) add(str(R.string.fk_partial_images))
            if (latest) {
                for ((number, row) in computeRows) {
                    val b = row.binds
                    val known = str(if (row.complete()) R.string.fk_confirmed_images else R.string.fk_partial_images)
                    val repeats = b?.get("repeats")?.takeUnless { it == "unsupported" } ?: str(R.string.fk_unknown_measure)
                    add(str(R.string.fk_bind_info, number, row.fields["id"], row.fields["threads"], known, repeats))
                }
                add(str(R.string.fk_repeats_note))
            }
        }
        rows["gpu_memory_large"]?.let {
            fun share(key: String) = it.getValue(key).let { pct ->
                if (pct == "unsupported") str(R.string.fk_unknown_measure) else "$pct%"
            }
            add(str(R.string.fk_large_buffers, share("large_pct"), share("depth_large_pct"), share("large_index_pct")))
        }
        rows["gpu_waves"]?.let {
            val state = if (it["state"] == "one_size") str(R.string.fk_waves_unchanged) else it["state"]
            add(str(R.string.fk_waves_result, state, it["free_fragment"], it["free_compute"]))
        }
        rows["gpu_memory_options"]?.let {
            add(str(R.string.fk_memory_result, it["shared_buffers"], it["mip_storage"], it["mip_plain_mib"],
                it["mip_left_mib"], it["shared_cached_mib"], it["shared_uncached_mib"]))
        }
        rows["limiter"]?.let {
            if (it.getValue("sleeps").toInt() == 0) add(str(R.string.fk_limiter_idle))
            else add(str(R.string.fk_limiter, it["sleeps"], it["late_ms"], it["timerfd"], it["fallback"]))
        }
        rows["slow_frame"]?.let {
            add(str(R.string.fk_slow_frame, it["wall_ms"], it["cpu_ms"], it["limit_ms"], it["late_ms"],
                it["gpu_wait_ms"], it["image_wait_ms"]))
        }
        rows["memory_window"]?.let {
            add(str(R.string.fk_memory_window, it["available_min"], it["rss_max"], it["swap_max"], it["trims"]))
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
        for (dispatch in dispatches) {
            val f = dispatch.fields
            val ms = f.getValue("ms")
            val time = if (ms == "unsupported") ms else "$ms ms"
            add("${f["top"]}. ${f["id"]}  ·  ${f["threads"]}  ·  $time")
        }
    }.joinToString("\n")
}
