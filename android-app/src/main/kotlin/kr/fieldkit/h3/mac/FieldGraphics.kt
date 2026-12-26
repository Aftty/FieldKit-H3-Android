package kr.fieldkit.h3.mac

/** Presets set only the frame cap and the starting height. Never overwrite texture or driver choices. */
enum class FieldPreset(private val labelId: Int, val height: Int, val fps: Int) {
    BATTERY(R.string.fk_battery_saver, 540, 30),
    BALANCED(R.string.fk_balanced, 720, 30),
    PERFORMANCE(R.string.fk_performance, 720, 60),
    QUALITY(R.string.fk_quality, 1080, 30);

    val label get() = str(labelId)

    companion object {
        fun match(height: Int, fps: Int) = entries.firstOrNull { it.height == height && it.fps == fps }
    }
}

/** One launcher edit. A preset changes height and FPS together, even when only one differs. */
internal data class GraphicsSelection(val height: Int, val textureMax: Int, val options: GpuTrial.Settings) {
    /** Spinner binding, layout and tab changes can all report the same selection. */
    class Editor(initial: GraphicsSelection, private val write: (GraphicsSelection) -> Boolean) {
        private var saved: GraphicsSelection? = initial

        fun save(selection: GraphicsSelection, explicit: Boolean = false): Boolean {
            if (!explicit && selection == saved) return true
            if (!write(selection)) {
                saved = null // Retry even if the user switches back after a partial write.
                return false
            }
            saved = selection
            return true
        }
    }
}

/** Exactly one comparison per run. Never import driver overrides from arbitrary text. */
enum class GpuTrial(private val labelId: Int, val env: String?, private val hintId: Int) {
    BASE(R.string.fk_a_baseline, null, R.string.fk_apply_baseline_a_for_fixed_resolution),
    TIMING(R.string.fk_d_measure_gpu_pass_times, "MACHLATOR_GPU_PASS_CHECK=1",
        R.string.fk_timing_adds_overhead_use_the_pass),
    DRIVER(R.string.fk_turnip_driver_choice, "MACHLATOR_TURNIP_PASSES=driver",
        R.string.fk_turnip_only_return_to_a_if),
    JOIN(R.string.fk_merge_render_passes, "MACHLATOR_JOIN_PASSES=1",
        R.string.fk_check_smoke_glass_and_water_for),
    SUBMITS(R.string.fk_previous_submission_method, "MACHLATOR_JOIN_SUBMITS=0",
        R.string.fk_compare_if_lighting_flickers_or_the),
    COMPUTE(R.string.fk_serial_compute, "MACHLATOR_SERIAL_COMPUTE=1",
        R.string.fk_disables_compute_barrier_merging_for_comparison),
    SPARE(R.string.fk_spare_barriers, "MACHLATOR_SPARE_BARRIERS=1",
        R.string.fk_comparison_only_effect_unverified_check_shadows),
    EMPTY_FRAGMENT(R.string.fk_empty_fragment, "MACHLATOR_EMPTY_FRAGMENT=1",
        R.string.fk_empty_fragment_hint);

    val label get() = str(labelId)
    val hint get() = str(hintId)

    enum class Save { CURRENT, BASELINE, BASELINE_60 }
    data class Settings(val trial: GpuTrial, val fps: Int, val floor: Int, val frameGen: Int)

    fun settings(save: Save, fps: Int, floor: Int, frameGen: Int) = when (save) {
        Save.BASELINE_60 -> Settings(BASE, 60, 0, 0)
        Save.BASELINE -> Settings(BASE, fps, 0, 0)
        Save.CURRENT -> if (this == BASE) Settings(BASE, fps, floor, frameGen) else Settings(this, fps, 0, 0)
    }

    fun record() = "FKH3 stage=performance check=gpu_options trial=$name shared=1 complete=1 spare=" +
        if (this == SPARE) "1" else "unset"

    fun description() = str(R.string.fk_gpu_comparison_title, label) + listOfNotNull(env,
        if (this != SPARE) "MACHLATOR_SPARE_BARRIERS=unset" else null,
        "MACHLATOR_SHARED_EVENT_ORDER=1", "MACHLATOR_H3_COMPLETE_DRAWS=1").joinToString("\n")


    companion object {
        const val LAST = "fieldkit_last_gpu_trial"
        const val KEY = "fieldkit_gpu_trial"
        const val OLD_TIMING = "fieldkit_gpu_timing"
        fun read(saved: String?, timing: Boolean): GpuTrial =
            if (saved == null && timing) TIMING else entries.firstOrNull { it.name == saved } ?: BASE
    }
}
