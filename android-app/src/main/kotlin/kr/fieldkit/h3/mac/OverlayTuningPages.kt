package kr.fieldkit.h3.mac

// The overlay's pages that tune the picture and the speed of the running game. Every change goes to the runtime at
// once (FieldRuntime.nativeSet*) and into LiveSettings; the line under a row's title says what the runtime does with
// the setting right now, and is refreshed twice a second while the panel is open (OverlayHost.ticks).

/**
 * What the player is told when the chosen FSR 3.1 frame generation cannot work (FieldRuntime.nativeGetFsrFgHint): the
 * game gives no motion vectors (its MetalFX upscaler is off; LSFG stands in when it can), or the vectors arrive and no
 * frame is made (a fault of ours: the log is needed). Null for code 0. The panel's status line and the game screen's
 * notice (GameActivity) say the same (user, 2026-12-09).
 */
internal object FsrFgHint {
    const val NONE = 0
    const val NO_VECTORS_LSFG = 1
    const val NO_VECTORS = 2
    const val NO_FRAMES = 3

    fun text(code: Int): String? = when (code) {
        NO_VECTORS_LSFG -> str(R.string.fsr_3_1_frame_generation_needs)
        NO_VECTORS -> str(R.string.fsr_3_1_frame_generation_needs_2)
        NO_FRAMES -> str(R.string.fsr_3_1_frame_generation_gets)
        else -> null
    }
}

/** The picture: the upscaler, frame generation, the game's own frame generation, the frame limit, the screen's shape. */
internal object PicturePage {
    val builders: Map<String, OverlayBuilder> = mapOf(
        "upscaler" to ::upscaler, "frame_gen" to ::frameGen, "game_fg" to ::gameFg, "fps_limit" to ::fpsLimit,
        "screen_rate" to ::screenRate, "adaptive" to ::adaptive,
        "widescreen" to ::widescreen, "hdr" to ::hdr)

    /**
     * HDR output (user, 2026-12-12): off by default, switched here while the game runs. Off sends the swapchain back to
     * SDR at once; on gives HDR10 when the game asks for it, which a game may do only after it looks at the screen's
     * HDR again (its own HDR menu, or the next start).
     */
    @Suppress("UNUSED_PARAMETER")
    private fun hdr(h: OverlayHost, item: OverlayItem) {
        val live = h.live
        h.switchRow(str(R.string.hdr_output),
            str(R.string.hdr10_on_the_screen_when_the),
            live.hdrOutput) { on ->
            live.hdrOutput = on
            FieldRuntime.nativeSetHdrOutput(on && !h.facts.warmupRun)
            h.save()
        }
    }

    /** The upscaler select (user, 2026-12-10): MetalFX's implementation where the game runs it, else FSR 1 / SGSR 1. */
    private fun upscaler(h: OverlayHost, item: OverlayItem) {
        if (OverlayModel.spatialUpscalers(h.facts)) spatial(h) else metalFx(h, item)
    }

    /** The game's own MetalFX upscaler: which implementation runs it. */
    @Suppress("UNUSED_PARAMETER")
    private fun metalFx(h: OverlayHost, item: OverlayItem) {
        val live = h.live
        val st = IntArray(9)  // nativeGetMtlfxState: [0] active, [1] implementation, [2..5] sizes
        val lite = IntArray(3)  // nativeGetFsr4Lite
        val choices = MtlfxUpscaler.choices()
        fun chosen() = MtlfxUpscaler.indexIn(choices, live.upscalerInUse())
        lateinit var row: OverlayRow
        val npuInstalled = Components.npuPack(h.activity) != null
        var npuRow: OverlayRow? = null
        var npuSwitch: android.widget.Switch? = null
        // FSR 3.1's own options: shown while it is the one that runs the upscaler.
        val fsrRows = ArrayList<OverlayRow>()
        fun fsrOptions() = FieldRuntime.nativeSetFsr3Options(live.fsrSharpness, live.fsrDeviceFilter, live.fsrHalfFlow)
        fun refresh() {
            FieldRuntime.nativeGetMtlfxState(st)
            val active = st[0] != 0
            val impl = st[1]
            val inUse = live.upscalerInUse()
            val liteText = if (MtlfxUpscaler.isLite(inUse)) FieldRuntime.nativeGetFsr4Lite(lite) else ""
            val implName = MtlfxUpscaler.label(impl)
            val wanted = MtlfxUpscaler.label(inUse)
            val sizes = "${st[2]}×${st[3]} → ${st[4]}×${st[5]}"
            val text = when {
                !active -> str(R.string.works_when_metalfx_is_the_upscaler)
                inUse == MtlfxUpscaler.OFF -> str(R.string.now_no_upscaler_the_frame_is, sizes)
                MtlfxUpscaler.isLite(inUse) -> str(R.string.now_2, implName, sizes) +
                    "\nFSR 4 Lite: " + MtlfxUpscaler.liteLine(lite[0], lite[1], lite[2], liteText, inUse == MtlfxUpscaler.FSR4_LITE_NPU)
                impl != inUse && inUse != MtlfxUpscaler.OFF -> str(R.string.now_is_not_possible_here_see, implName, wanted, sizes)
                else -> str(R.string.now_2, implName, sizes)
            }
            row.sub(text, when {
                !active -> Ui.MUTED
                MtlfxUpscaler.isLite(inUse) -> if (lite[0] == MtlfxUpscaler.LITE_FAILED) Ui.WARN else Ui.MUTED
                impl != inUse && inUse != MtlfxUpscaler.OFF -> Ui.WARN
                else -> Ui.MUTED
            })
            val fsr = inUse == MtlfxUpscaler.FSR3
            fsrRows.forEach { it.shown = fsr }
            npuRow?.shown = MtlfxUpscaler.isLite(inUse) && npuInstalled
        }
        val select = h.selectRow(str(R.string.upscaler_2), "", choices.map { MtlfxUpscaler.label(it) }, chosen()) { i ->
            // The Lite starts where its switch below says, also after another upscaler was tried in between.
            live.mtlfxUpscaler = if (choices[i] == MtlfxUpscaler.FSR4_LITE && npuSwitch?.isChecked == true) MtlfxUpscaler.FSR4_LITE_NPU
                else choices[i]
            FieldRuntime.nativeSetMtlfxUpscaler(live.mtlfxUpscaler)
            h.save()
            refresh()
        }
        row = select.row
        // Offered once its files are installed (Components in the launcher), so a phone without them has no dead switch.
        val npu = h.switchRow(str(R.string.fsr_4_lite_on_the_npu_2),
            str(R.string.more_fps_slower_controls_the_picture_2),
            live.mtlfxUpscaler == MtlfxUpscaler.FSR4_LITE_NPU) { on ->
            if (MtlfxUpscaler.isLite(live.mtlfxUpscaler)) {
                live.mtlfxUpscaler = if (on) MtlfxUpscaler.FSR4_LITE_NPU else MtlfxUpscaler.FSR4_LITE
                FieldRuntime.nativeSetMtlfxUpscaler(live.mtlfxUpscaler)
                h.save()
                refresh()
            }
        }
        npuRow = npu.first
        npuSwitch = npu.second
        fsrRows += h.sliderRow(str(R.string.fsr_3_1_sharpness), "", 0, 100, live.fsrSharpness, 5, { "$it %" },
            onChange = { v ->
                live.fsrSharpness = v
                fsrOptions()
            },
            onDone = { h.save() }).first
        fsrRows += h.switchRow(str(R.string.gpu_filter_for_fsr_3_1),
            str(R.string.less_work_for_the_gpu_nearly), live.fsrDeviceFilter) { on ->
            live.fsrDeviceFilter = on
            fsrOptions()
            h.save()
        }.first
        h.ticks += { refresh() }
    }

    /**
     * A game that does not run a MetalFX upscaler: the present-time AMD FSR 1 or Qualcomm SGSR 1, real spatial upscalers in the
     * runtime (metal_runtime_present.inl). The surface then gets the screen's own size and the frame (the render size)
     * is enlarged into it; with "off" the phone stretches it as before.
     */
    private fun spatial(h: OverlayHost) {
        val live = h.live
        val f = h.facts
        // The size the frame is enlarged to: the screen's pixels at the game's aspect (GameActivity.surfaceSize).
        val b = h.activity.windowManager.currentWindowMetrics.bounds
        val sw = maxOf(b.width(), b.height())
        val sh = minOf(b.width(), b.height())
        val gw = f.renderWidth.coerceAtLeast(1)
        val gh = f.renderHeight.coerceAtLeast(1)
        var ow = sw
        var oh = (sw.toLong() * gh / gw).toInt()
        if (oh > sh) {
            oh = sh
            ow = (sh.toLong() * gw / gh).toInt()
        }
        ow = ow and 1.inv()
        oh = oh and 1.inv()
        val enlarges = ow > gw && oh > gh
        lateinit var sharp: OverlayRow
        lateinit var row: OverlayRow
        // The game's files have a MetalFX upscaler, but it has never run: where the other choices are.
        val later = if (!f.mfxNamed) "" else "\n" + str(R.string.fsr_3_1_and_sgsr_2)
        // What the frames on the screen really went through, as the runtime tells it.
        val state = IntArray(7)
        fun now(): String {
            FieldRuntime.nativeGetPictureState(state)
            return OverlayModel.pictureLine(state)?.let { "\n" + it } ?: ""
        }
        fun paint() {
            val on = live.spatialUpscaler != LiveSettings.SPATIAL_OFF
            sharp.shown = on && enlarges
            row.sub(when {
                f.warmupRun -> str(R.string.not_in_the_shader_warm_up)
                !enlarges -> str(R.string.the_render_size_already_fills_the, gw, gh)
                !on -> str(R.string.is_stretched_by_the_phone_fsr, gw, gh, ow, oh)
                live.spatialUpscaler == LiveSettings.SPATIAL_FSR1 ->
                    str(R.string.easu_edge_aware_scaling_then_rcas, gw, gh, ow, oh)
                else -> str(R.string.in_one_pass_made_for_phone, gw, gh, ow, oh)
            } + now() + later)
        }
        row = h.selectRow(str(R.string.upscaler_2), "", LiveSettings.SPATIAL_LABELS, live.spatialUpscaler,
            enabled = { i -> i == LiveSettings.SPATIAL_OFF || (enlarges && !f.warmupRun) },
            onDisabled = { h.toast(str(R.string.nothing_to_enlarge_in_this_run)) }) { i ->
            live.spatialUpscaler = i
            h.save()
            h.onUpscaler()
            paint()
        }.row
        sharp = h.sliderRow(str(R.string.sharpness), "", 0, 100, live.spatialSharpness, 5, { "$it %" },
            onChange = { v ->
                live.spatialSharpness = v
                h.onUpscaler()
            },
            onDone = { h.save() }).first
        paint()
        h.ticks += { paint() }
    }

    private fun frameGen(h: OverlayHost, item: OverlayItem) {
        val live = h.live
        h.switchRow("FSR 3.1 frame generation", "Generate an extra frame using MetalFX motion vectors.", live.frameGen != 0) { enabled ->
            live.fgEngine = LiveSettings.FG_ENGINE_FSR
            live.frameGen = if (enabled) 2 else 0
            FieldRuntime.nativeSetFrameGenEngine(live.fgEngine)
            FieldRuntime.nativeSetFrameGen(live.frameGen, live.fgFlow, live.fgPerformance)
            h.onAdaptive()
            h.save()
            h.rebuild()
        }
    }

    /** The game's own frame generation (its "Frame Generation: MetalFX" setting): what makes the generated frame. */
    @Suppress("UNUSED_PARAMETER")
    private fun gameFg(h: OverlayHost, item: OverlayItem) {
        val live = h.live
        lateinit var row: OverlayRow
        fun refresh() {
            val st = FieldRuntime.nativeGetGameFgStatus()
            // ". <engine>: <why>" = the chosen engine made no frame (game_fg_status_text, metal_runtime_mtlfx.inl).
            row.sub(st.ifEmpty { str(R.string.turned_on_in_the_game_graphics) },
                if (st.contains(". LSFG:") || st.contains(". FSR 3.1:")) Ui.WARN else Ui.MUTED)
        }
        row = h.selectRow(str(R.string.game_frame_generation), "", LiveSettings.GAME_FG_LABELS,
            LiveSettings.gameFgIndex(live.gameFgEngine)) { i ->
            live.gameFgEngine = LiveSettings.GAME_FG_CHOICES[i]
            FieldRuntime.nativeSetGameFg(live.gameFgEngine)
            h.save()
            refresh()
        }.row
        h.ticks += { refresh() }
    }

    /** The frame limit: one slider, off or 10 to 120 in steps of 5 (user, 2026-12-10; the first page's copy is gone). */
    @Suppress("UNUSED_PARAMETER")
    private fun fpsLimit(h: OverlayHost, item: OverlayItem) {
        val live = h.live
        h.sliderRow(str(R.string.frame_limit),
            str(R.string.an_even_pace_less_heat_and),
            LiveSettings.FPS_SLIDER_OFF, LiveSettings.FPS_LIMIT_MAX, LiveSettings.fpsToSlider(live.fpsLimit), LiveSettings.FPS_STEP,
            { LiveSettings.fpsSliderText(it) },
            onChange = { pos ->
                live.fpsLimit = LiveSettings.fpsFromSlider(pos)
                FieldRuntime.nativeSetFpsLimit(live.fpsLimit)
            },
            onDone = { h.save() })
    }

    @Suppress("UNUSED_PARAMETER")
    private fun adaptive(h: OverlayHost, item: OverlayItem) {
        val live = h.live
        val start = h.facts.initialHeight
        if (live.aspectMode != LiveSettings.ASPECT_16_9 || live.frameGen != 0) {
            h.row("Adaptive resolution", "Paused. Use 16:9 and disable frame generation to resume.")
            return
        }
        val floors = FieldAdaptive.floors(start)
        h.selectRow("Adaptive resolution", "Minimum resolution under load. Off keeps the current size until restart.",
            floors.map { if (it == 0) "Off" else "${it}p – ${start}p" },
            floors.indexOf(live.adaptiveFloor).coerceAtLeast(0),
            enabled = { floors[it] <= h.facts.renderHeight },
            onDisabled = { android.widget.Toast.makeText(h.activity, "Choose a minimum at or below the current size.", android.widget.Toast.LENGTH_SHORT).show() }
        ) { i ->
            live.adaptiveFloor = floors[i]
            h.onAdaptive()
            h.save()
        }
    }

    /** The screen rate the game is told, next to the limit (user, 2026-12-13: not found in the launcher alone). */
    private fun screenRate(h: OverlayHost, item: OverlayItem) {
        val live = h.live
        h.selectRow(str(R.string.screen_rate_for_the_game),
            str(R.string.what_the_game_takes_for_its_2),
            LiveSettings.SCREEN_RATE_LABELS, live.screenRate, tag = h.tagOf(item)) { i ->
            live.screenRate = i
            h.save()
        }
    }

    /** The whole screen or the launcher's ratio (user, 2026-12-19: the ratios themselves are the launcher's only). */
    @Suppress("UNUSED_PARAMETER")
    private fun widescreen(h: OverlayHost, item: OverlayItem) {
        val live = h.live
        h.switchRow(str(R.string.full_screen),
            str(R.string.no_black_bars_a_game_that),
            live.widescreen) { on ->
            live.aspectMode = ScreenShape.forFullScreen(on, h.facts.launchedAspect)
            h.onAspect(live.aspectMode)
            h.save()
            h.rebuild()  // the choice below, and the spatial upscaler's sizes, which follow the new shape
        }
        if (!live.widescreen) return
        h.selectRow(str(R.string.if_the_game_keeps_its_shape),
            str(R.string.cut_edges_right_proportions_but_the),
            listOf(str(R.string.cut_edges), str(R.string.stretch)),
            if (live.fullScreenStretch) 1 else 0) { i ->
            live.fullScreenStretch = i == 1
            FieldRuntime.nativeSetScreenFill(ScreenShape.fill(live.aspectMode, live.fullScreenStretch))
            h.save()
        }
    }
}

/** Speed and heat: the GPU's clock, Android's hints, latency, the thermal guard, the cores. */
internal object PerformancePage {
    val builders: Map<String, OverlayBuilder> = mapOf(
        "gpu_turbo" to ::gpuTurbo, "adpf" to ::adpf, "latency" to ::latency, "cpu_cores" to ::cpuCores)

    @Suppress("UNUSED_PARAMETER")
    private fun gpuTurbo(h: OverlayHost, item: OverlayItem) {
        val live = h.live
        lateinit var sel: OverlaySelect
        sel = h.selectRow("GPU Turbo", str(R.string.max_clock_the_highest_clock_heat),
            LiveSettings.TURBO_LABELS, live.gpuTurbo) { i ->
            if (FieldRuntime.nativeSetGpuTurbo(i)) {
                live.gpuTurbo = i
                h.save()
            } else {
                h.toast(str(R.string.the_kernel_refused_the_gpu_turbo))
                // What is in effect after a refusal (gpu_turbo.cpp): a refused "awake" leaves the previous mode, a
                // refused "max clock" leaves the GPU without a request.
                if (i == LiveSettings.TURBO_MAX_CLOCK) {
                    live.gpuTurbo = LiveSettings.TURBO_OFF
                    h.save()
                }
                sel.set(live.gpuTurbo)
            }
        }
    }

    @Suppress("UNUSED_PARAMETER")
    private fun adpf(h: OverlayHost, item: OverlayItem) {
        val live = h.live
        h.selectRow(str(R.string.android_performance_hints),
            str(R.string.android_lowers_cpu_clocks_while_the),
            LiveSettings.ADPF_LABELS, live.adpf) { i ->
            live.adpf = i
            FieldRuntime.nativeSetAdpf(i)
            h.save()
        }
    }

    @Suppress("UNUSED_PARAMETER")
    private fun latency(h: OverlayHost, item: OverlayItem) {
        val live = h.live
        h.switchRow(str(R.string.low_latency_2),
            str(R.string.a_faster_response_without_frame_generation),
            live.lowLatency) { on ->
            live.lowLatency = on
            FieldRuntime.nativeSetLowLatency(on)
            h.save()
        }
        h.switchRow(str(R.string.unlock_the_refresh_rate_cap),
            str(R.string.frames_go_to_the_screen_without),
            live.unlockRefresh) { on ->
            live.unlockRefresh = on
            FieldRuntime.nativeSetPresentUnlocked(on)
            h.save()
        }
    }

    @Suppress("UNUSED_PARAMETER")
    private fun cpuCores(h: OverlayHost, item: OverlayItem) {
        val live = h.live
        lateinit var row: OverlayRow
        fun say(refused: Int) {
            if (refused > 0) row.sub(str(R.string.the_system_refused_some_requests_threads, live.cpuSummary(), refused), Ui.WARN)
            else row.sub(str(R.string.available_to_the_game_applies_at, live.cpuSummary()))
        }
        lateinit var repaint: () -> Unit
        fun apply() {
            val refused = FieldRuntime.nativeSetCpuAffinity(live.effectiveCpuMask())
            h.save()
            say(refused)
        }
        val all = h.ui.ghost(str(R.string.all_3), Ui.ACCENT) {
            live.cpuMask = 0L
            apply()
            repaint()
        }
        row = h.row(str(R.string.cpu_cores_for_the_game), "", all)
        say(0)
        val (grid, rp) = h.ui.chips(LiveSettings.coreLabels(), 4, isOn = { live.coreEnabled(it) }) { i ->
            if (live.toggleCore(i)) apply()
            else h.toast(str(R.string.at_least_one_core_must_stay))
        }
        repaint = rp
        h.block(grid)
    }
}
