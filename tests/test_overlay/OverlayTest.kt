// PC test of the in-game overlay's model (OverlayModel.kt): the sections and what stands in each, what needs a
// restart, the choices of the upscaler, frame generation and HUD selects, the panel's own settings and their keys, the two-tap confirmation, the swipe that shuts
// the sheet, the implementations of the game's MetalFX upscaler (MtlfxUpscaler.kt) and when they are offered
// (MetalFxProbe.kt). Compiled with those files by run_overlay_test.py; no Android class is involved.
package kr.fieldkit.h3.mac

import java.io.File
import kotlin.system.exitProcess

private var failed = 0
private var passed = 0

private fun check(ok: Boolean, what: String) {
    if (ok) passed++ else {
        failed++
        println("FAIL: $what")
    }
}

private fun <T> eq(got: T, want: T, what: String) = check(got == want, "$what: got $got, want $want")

private val OTHER = OverlayFacts(profileId = "hitman")
private fun testCatalogue() {
    val f=OverlayFacts(profileId="hitman",mfxUpscaler=true)
    eq(OverlayModel.sections(f), listOf(OverlaySection.GAME, OverlaySection.HUD, OverlaySection.PICTURE,
        OverlaySection.PERFORMANCE, OverlaySection.CONTROLS), "H3 sections")
    eq(OverlayModel.title(OverlaySection.GAME),"FieldKit","English title")
    val ids=OverlayModel.ITEMS.map { it.id }
    eq(ids.toSet().size, ids.size, "unique item ids")
    check(ids.none { it in setOf("record","gfx_groups","log_tail","population","thermal") }, "no general launcher settings")
    check(OverlayModel.items(OverlaySection.PICTURE,f).any { it.id=="frame_gen" }, "FSR 3.1 with MetalFX")
    check(OverlayModel.items(OverlaySection.PICTURE,OTHER).none { it.id=="frame_gen" }, "no unsupported frame generation")
}

private const val perf = "FKH3 stage=performance check="
private const val frame = "${perf}frame span=30s secs=30 fps=17.1 out_fps=34.2 avg_ms=58.35 p50_ms=57.8 p95_ms=69.9 p99_ms=78.2 max_ms=79.4 low1_fps=12.7 frames=515 gaps=0 limit=120 held_by=gpu"
private const val gpu = "${perf}gpu span=30s busy_pct=96 busy_ms=39.06 basis=timestamps submits=2.2 draws=2989 dispatches=106 passes=41.8 passes_split=1.4 clock=unsupported"
private const val thermal = "${perf}thermal span=30s status=moderate headroom=0.95 cap=30 period_ms=33.3"
private const val sync = "${perf}gpu_sync span=30s cuts=0.00 uncut=0.02 joined=0.00 stood=0.00 held_ms=0.00 barriers=110.5 wide=39.8 compute_joined=0.03 passes_joined=0.0 gap_ms=unsupported cut_ms=unsupported outside_ms=unsupported"
private const val barriers = "${perf}gpu_barriers span=30s compute=55.00 compute_in=9.00 finish=20.00 start=8.00 copy_in=4.00 copies=2.00 layout=6.00 init=1.00 host=0.00 spared=0.00"
private const val joins = "${perf}gpu_joins span=30s apart=20.00 other=16.50 ready=1.20 clears=0.10 undefined=0.10 dropped=0.10 shape=0.00 special=0.00 joined=0.00 parted=0.00 empty=0.00 clear_only=1.00 clear_folds=0.50"
private const val depth = "${perf}gpu_depth span=30s passes=6.00 draws=900.0 kverts=1500.0 unread_draws=700.0 unread_kverts=1200.0 unread_outputs=2.50 trimmed=0"
private const val queue = "${perf}gpu_queue span=30s busy_ms=24.70 screen_ms=3.50 screen_submits=1.00"
private const val stores = "${perf}gpu_stores span=30s basis=attachments unnamed=56.2 kept=40.0 dropped=10.0 unit=MiB"
private const val bandwidth = "${perf}bandwidth span=30s basis=attachments load=219.6 clear=120.8 store=340.4 dropped=0.0 store_unnamed=139.0 copies=0.3 sampled=unsupported counters=unsupported unit=MiB"
private const val pacing = "${perf}pacing span=30s limit_ms=0.00 gpu_wait_ms=41.47 image_wait_ms=0.04 late_start_ms=0.00 even_pct=26 out_even_pct=26"
private const val pass = "${perf}gpu_pass span=30s "
private const val total = "${pass}basis=timestamps every=16 frames=30 span_ms=39.00 shadow=3.01"
private const val part = "${pass}part=2 post=1.23 between=4.56"
private const val top = "${pass}top=1 class=post ms=1.21 times=1.0 size=1920x1080 colours=4 depth=1 draws=14 id=123456abcdff"
private const val samples = "${perf}gpu_samples span=30s every=16 frames=30 partial=0 flat=0 late=0 units=0 slots=0 unread=0"
private const val compute = "${perf}gpu_compute span=30s frames=30 encoders=12.00 concurrent=3.00 dispatches=84.00 start=3.00 pass=7.00 copy=1.00 cut=0.00 other=0.00 empty=1.00 copies_open=0.00 missed=0.00 joined=0.00 repeats=4.00"

private fun testSummary() {
    val old="MACHLATOR_RENDER_CHECK=60\nMACHLATOR_TOP_MIP_MARK=1\nMACHLATOR_SHARED_EVENT_ORDER=1\nMACHLATOR_LIGHT_CHECK=30\nMACHLATOR_EMPTY_FRAGMENT=1"
    check(FieldRun.scriptEnvironment(old.lines()).isEmpty(),"strip legacy diagnostics")
    val base=FieldRun.environment(-1,11084,GpuTrial.BASE).toSet()
    eq(base, setOf("MACHLATOR_SHARED_EVENT_ORDER=1","MACHLATOR_TEXTURE_MAX=512","MACHLATOR_H3_COMPLETE_DRAWS=1","MACHLATOR_UPLOAD_SNAPSHOT=commit"), "no inherited debug flags")
    eq(FieldRun.environment(-1,11084,GpuTrial.TIMING).toSet()-base,setOf("MACHLATOR_GPU_PASS_CHECK=1"),"timing is opt-in")
    check("MACHLATOR_TEXTURE_MAX=0" in FieldRun.environment(0,11084,GpuTrial.BASE),"explicit texture size")

    val text=SessionSummary.format(sequenceOf(
        "private player details",
        frame, gpu, total, part, top.replace("1.21","16.5"),
        top.replace("top=1","top=2").replace("class=post","class=private"),
        "FKH3 stage=memory check=residency unit=MiB run_gpu=3548 run_available_min=928"))
    check("17.1 FPS" in text && "34.2 FPS" in text,"rendered and displayed rates are distinct")
    check("private" !in text && "16.5 ms" in text && "3548 MiB" in text,"only approved fields")
}

private fun testHudPlace() {
    fun x(share: Int, card: Int) = HudPlace.at(share, 2400, card, 28)
    eq((0..5).map { HudPlace.ofCorner(it) }, listOf(0 to 0, 500 to 0, 1000 to 0, 0 to 1000, 500 to 1000, 1000 to 1000), "the six old places")
    eq(HudPlace.ofCorner(9), 1000 to 1000, "a stored place that never was")
    eq(listOf(0, 500, 1000).map { x(it, 400) }, listOf(28, 1000, 1972), "left, middle and right")
    for (card in listOf(1, 400, 1200, 2300, 2400, 3000)) for (share in 0..1000 step 50) {
        val at = x(share, card)
        check(at >= 28 && (card > 2400 - 56 || at + card <= 2400 - 28), "a card of $card at $share is on the screen whole")
        if (card <= 1200) eq(HudPlace.share(at, 2400, card, 28), share, "a card of $card stands where its share says")
    }
    eq(HudPlace.share(500, 2400, 2400, 28), 0, "no room: no share")
    eq(HudPlace.share(-50, 2400, 400, 28), 0, "beyond the edge")
    eq(listOf(0, 30, 36, 480, 530, 540, 970).map { HudPlace.settle(it, middle = true) }, listOf(0, 0, 36, 500, 500, 540, 1000), "the edges and the middle draw it")
    eq(HudPlace.settle(480, middle = false), 480, "the middle of the height does not")
    // The panel at the right takes 1400..2400, at the left 0..1000.
    fun clear(at: Int, from: Int, to: Int) = HudPlace.clear(at, 2400, 400, 28, from, to)
    eq(clear(1972, 0, 0), 1972, "no panel")
    eq(clear(28, 1400, 2400), 28, "clear of the panel already")
    eq(clear(1972, 1400, 2400), 972, "out from under a panel at the right")
    eq(clear(990, 1400, 2400), 972, "and not close against it")
    eq(clear(28, 0, 1000), 1028, "out from under a panel at the left")
    eq(HudPlace.clear(28, 2400, 1600, 28, 0, 1000), 800, "no room beside it: at the screen's edge")
    // Its menu, 600 x 460.
    fun menu(l: Int, t: Int, r: Int, b: Int) = HudPlace.beside(l, t, r, b, 600, 460, 2400, 1080, 20, 16)
    eq(menu(28, 16, 428, 100), 20 to 116, "under a card at the top")
    eq(menu(1972, 980, 2372, 1064), 1780 to 504, "over a card at the foot")
    eq(menu(1000, 460, 1400, 600), 1416 to 300, "beside a card in the middle")
    eq(menu(1900, 460, 2372, 600), 1284 to 300, "on its other side at the screen's edge")
}

/** The window beside the card never lies on it where there is room for both. */
private fun testHudApart() {
    val w = 1600; val h = 840; val sw = 2400; val sh = 1080
    for (cw in listOf(300, 640, 2100)) for (ch in listOf(90, 160)) for (l in 28..(sw - cw - 28) step 97) for (t in 16..(sh - ch - 16) step 61) {
        val a = HudPlace.apart(l, t, cw, ch, w, h, sw, sh, 20, 16)
        val free = a.x >= a.cardX + cw || a.x + w <= a.cardX || a.y >= a.cardY + ch || a.y + h <= a.cardY
        check(free, "a card $cw x $ch at $l, $t: window ${a.x}, ${a.y}, card ${a.cardX}, ${a.cardY}")
        check(a.x >= 20 && a.x + w <= sw - 20 && a.y >= 20 && a.y + h <= sh - 20, "the window is on the screen ($cw x $ch at $l, $t)")
        check(a.cardX >= 0 && a.cardX + cw <= sw && a.cardY >= 0 && a.cardY + ch <= sh, "the card is on the screen ($cw x $ch at $l, $t)")
    }
    val stays = HudPlace.apart(28, 16, 300, 90, w, h, sw, sh, 20, 16)
    eq(listOf(stays.cardX, stays.cardY), listOf(28, 16), "a card in the corner stays")
}

/** What the HUD says (HudItems.kt). */
private fun testHudItems() {
    val all = HudItem.values().toSet()
    eq(all.map { it.key }.toSet().size, all.size, "every figure has its own key")
    check(HudLook().line, "one line unless the player asks for a column")
    for (i in all) eq(HudGroup.values().count { g -> g.runs.any { i in it.items } }, 1, "$i stands in one place")
    eq(HudItem.read(HudItem.write(all)), all, "all of them, kept and read")
    eq(HudItem.read("ms,cpu,somethingnew"), setOf(HudItem.FRAME_TIME, HudItem.CPU_LOAD), "a name this version does not know")
    eq(HudItem.read(null), null, "nothing stored")
    eq(HudItem.read(""), null, "nothing in it")
    eq(HudItem.ofMode(0), HudItem.USUAL, "the old HUD that was off comes back as the usual one")
    eq(HudItem.ofMode(1), setOf(HudItem.FPS, HudItem.FRAME_TIME, HudItem.GENERATED), "the old compact one")
    check(HudItem.ofMode(2).containsAll(listOf(HudItem.CPU_LOAD, HudItem.GPU_TEMP, HudItem.RAM, HudItem.NET)) && HudItem.CLOCK !in HudItem.ofMode(2), "the old detailed one")
    val gb = 1L shl 30
    eq(HudItem.share(79 * gb / 10, 11 * gb), "72%", "memory in per cent")
    eq(HudItem.share(gb / 1000, 11 * gb), "1%", "never nothing while there is something")
    eq(HudItem.share(12 * gb, 11 * gb), "100%", "nor more than all of it")
    eq(HudItem.share(0, 11 * gb), null, "not read")
    eq(HudItem.share(gb, 0), null, "the phone's memory is not known")
    val usualGame = HudItem.offered(false, false)
    eq(HudItem.switched(setOf(HudItem.FPS), HudItem.FPS, false, usualGame), setOf(HudItem.FPS), "the last one stays")
    eq(HudItem.switched(setOf(HudItem.FPS), HudItem.RAM, true, usualGame), setOf(HudItem.FPS, HudItem.RAM), "one more")
    // One set for all games: what this one has nothing of is kept for the others and does not count as the last one here.
    val fromPc = setOf(HudItem.NET, HudItem.FPS)
    eq(HudItem.here(fromPc, usualGame), setOf(HudItem.FPS), "the PC's row is not in a game of the phone")
    eq(HudItem.switched(fromPc, HudItem.FPS, false, usualGame), fromPc, "the last one of this game stays")
    eq(HudItem.switched(fromPc, HudItem.CLOCK, true, usualGame), fromPc + HudItem.CLOCK, "the PC's row stays chosen")
    eq(HudItem.switched(fromPc, HudItem.FPS, false, HudItem.offered(true, false)), setOf(HudItem.NET), "the PC's row alone in a game from it")
    eq(HudItem.here(setOf(HudItem.NET), usualGame), setOf(HudItem.FPS), "never an empty card")
    eq(HudItem.switched(setOf(HudItem.NET), HudItem.CLOCK, true, usualGame), setOf(HudItem.NET, HudItem.FPS, HudItem.CLOCK), "what is shown is what is switched")
    eq(HudItem.switched(setOf(HudItem.NET), HudItem.FPS, false, usualGame), setOf(HudItem.NET), "and it cannot be emptied either")
    check(HudItem.NET !in HudItem.offered(false, true) && HudItem.FSR4 in HudItem.offered(false, true), "no PC, no row of it")
    check(HudItem.NET in HudItem.offered(true, false) && HudItem.FSR4 !in HudItem.offered(true, false), "no FSR 4 Lite, no row of it")
    val some = setOf(HudItem.CPU_TEMP, HudItem.THREAD, HudItem.FRAME_TIME)
    eq(HudGroup.CPU.shown { it in some }, listOf(HudLabel.CPU to listOf(HudItem.CPU_TEMP), HudLabel.THREAD to listOf(HudItem.THREAD)), "a temperature without the load")
    eq(HudGroup.GPU.shown { it in some }, emptyList(), "nothing of the GPU")
    eq(HudGroup.FRAMES.shown { it in some }, listOf(HudLabel.NONE to listOf(HudItem.FRAME_TIME)), "the frame time alone")
}

/** One HUD for all games (HudSettings.kt). */
private fun testHudSettings() {
    fun folder(vararg games: Pair<String, String>): File {
        val dir = java.nio.file.Files.createTempDirectory("hud").toFile()
        dir.deleteOnExit()
        games.forEachIndexed { i, (id, text) ->
            val f = if (id.isEmpty()) File(dir, "live_settings.properties") else File(dir, "games/$id/live_settings.properties")
            f.parentFile.mkdirs()
            f.writeText(text)
            f.setLastModified(1_700_000_000_000L + i * 60_000L)
        }
        return dir
    }
    val all = HudItem.values().toList()
    val new = HudSettings.load(folder())
    check(new.on && new.line && new.items == HudItem.USUAL && !new.moved, "a fresh installation has the usual HUD")

    // The first start with one HUD: the one arranged last, whatever game was changed since.
    val dir = folder("a" to "hud_on=true\nhud_items=fps,clock\nhud_scale=130\nhud_x=400\nhud_y=20\n",
        "b" to "hud_items=fps,gpu\nhud_opacity=60\nhud_one_line=false\npad_scale=80\n", "c" to "hud_on=true\nhud_items=fps,generated,ms\npad_scale=120\n", "d" to "fps_limit=60\n")
    val taken = HudSettings.load(dir)
    eq(listOf(taken.items, taken.opacity, taken.line, taken.scale), listOf(setOf(HudItem.FPS, HudItem.GPU_LOAD), 60, false, 100), "the HUD arranged last is everybody's")
    check(File(dir, "games/b/live_settings.properties").readText().contains("pad_scale=80"), "a game's own file is left as it is")
    File(dir, "games/a/live_settings.properties").setLastModified(1_800_000_000_000L)
    eq(HudSettings.load(dir).opacity, 60, "taken over once: a game's old value does not come back")

    val old = HudSettings.load(folder("" to "hud_mode=2\nhud_pos=5\n"))
    check(old.items == HudItem.DETAILED && old.x == HudPlace.ofCorner(5).first && old.y == HudPlace.ofCorner(5).second, "the detailed HUD of old builds in its corner")
    check(!HudSettings.load(folder("g" to "hud_mode=0\n")).on, "switched off in old builds")

    // The launcher and the game, each with its own copy.
    val launcher = HudSettings.load(dir)
    val game = HudSettings.load(dir)
    game.x = 700; game.y = 300; game.save(dir)
    launcher.scale = 140; launcher.save(dir)
    val next = HudSettings.load(dir)
    eq(listOf(next.x, next.y, next.scale, next.opacity), listOf(700, 300, 140, 60), "what one changed is not put back by the other")
    val before = File(dir, "hud_settings.properties").readText()
    launcher.save(dir)
    eq(File(dir, "hud_settings.properties").readText(), before, "nothing changed, nothing written")
    game.items = setOf(HudItem.NET); game.save(dir)
    eq(HudSettings.load(dir).items, setOf(HudItem.NET), "chosen in a game from the PC")
    eq(HudSettings.load(dir).look(HudItem.offered(false, false)).items, setOf(HudItem.FPS), "a game with nothing of that shows the frame rate")
    val every = HudSettings.load(dir)
    every.on = false; every.items = all.toSet(); every.line = true; every.background = false; every.locked = true; every.pipelines = true
    every.save(dir)
    val back = HudSettings.load(dir)
    check(!back.on && back.items == all.toSet() && back.line && !back.background && back.locked && back.pipelines, "every value is kept")
    File(dir, "hud_settings.properties").writeText("hud_scale=9000\nhud_opacity=abc\nhud_x=-5\nhud_items=what\n")
    val odd = HudSettings.load(dir)
    eq(listOf(odd.scale, odd.opacity, odd.x, odd.items), listOf(HudPlace.SCALE_MAX, HudSettings.OPACITY_USUAL, 0, HudItem.USUAL), "values that make no sense")
    dir.deleteRecursively()
}

/** The HUD's watts (HudPower.kt). */
private fun testHudPower() {
    fun near(got: PowerShown?, kind: PowerKind, watts: Double, what: String) =
        check(got != null && got.kind == kind && kotlin.math.abs(got.watts - watts) < 0.06, "$what: $got, want $kind $watts")
    fun on(raw: Long?, volts: Long = 4000, level: Int = 60, charge: Long = 0, capacity: Double = 0.0) =
        BatteryLook(false, BatteryState.DISCHARGING, level, raw, volts, charge, capacity)
    fun plug(raw: Long?, state: BatteryState = BatteryState.CHARGING, volts: Long = 4000, level: Int = 60, input: Double? = null) =
        BatteryLook(true, state, level, raw, volts, input = input)
    fun PowerMeter.several(b: BatteryLook, n: Int = 4): PowerShown? { var r: PowerShown? = null; repeat(n) { r = look(b) }; return r }

    // On the battery: whatever the unit and the sign.
    for ((raw, what) in listOf(-1_500_000L to "uA, minus", 1_500_000L to "uA, plus", -1500L to "mA, minus", 1500L to "mA, plus"))
        near(PowerMeter().several(on(raw)), PowerKind.USE, 6.0, "on the battery, $what")
    eq(PowerMeter().look(on(-1500)), null, "a small number is not taken for mA at once")
    eq(PowerMeter().several(on(null)), null, "a phone that gives no current")
    near(PowerMeter().several(on(-1_500_000, volts = 0)), PowerKind.USE, 5.8, "no voltage: the usual one")
    near(PowerMeter().several(on(-1_500_000, volts = 4_000_000)), PowerKind.USE, 6.0, "voltage in uV")
    eq(PowerMeter().several(on(-40_000_000)), null, "160 W out of a battery is no reading")
    val mean = PowerMeter()
    for (a in listOf(-9_000_000L, -1_000_000L, -2_000_000L, -3_000_000L)) mean.look(on(a))
    near(mean.look(on(-1_000_000)), PowerKind.USE, 8.0, "the mean of the last three")

    // The plug: what went in is not taken for consumption, and the other way round.
    for (out in listOf(-1L, 1L)) {
        val m = PowerMeter()
        m.several(on(out * 1_500_000))
        eq(m.look(plug(out * 1_500_000)), null, "right after the plug the gauge still has the old current")
        near(m.several(plug(-out * 4_000_000)), PowerKind.CHARGING, 16.0, "charging, sign $out")
        near(m.several(plug(out * 500_000)), PowerKind.HELPING, 2.0, "a weak charger, sign $out, Android says charging")
        near(m.several(plug(1_000, BatteryState.NOT_CHARGING)), PowerKind.BYPASS, 0.0, "bypass, sign $out")
        near(m.several(plug(0, BatteryState.CHARGING)), PowerKind.BYPASS, 0.0, "bypass that Android calls charging, sign $out")
        near(m.several(plug(0, BatteryState.FULL, level = 100)), PowerKind.MAINS, 0.0, "a full battery, sign $out")
        eq(m.look(on(-out * 4_000_000)), null, "right after the plug is pulled")
        near(m.several(on(out * 1_500_000)), PowerKind.USE, 6.0, "and on the battery again, sign $out")
        eq(m.habits.outSign, out.toInt(), "the sign is known")
    }
    val fresh = PowerMeter()
    near(fresh.several(plug(4_000_000)), PowerKind.CHARGING, 16.0, "started on the charger, plus")
    near(PowerMeter().several(plug(-4_000_000)), PowerKind.CHARGING, 16.0, "started on the charger, minus")
    near(PowerMeter().several(plug(3000)), PowerKind.CHARGING, 12.0, "started on the charger, mA")
    near(PowerMeter().several(plug(976, BatteryState.NOT_CHARGING)), PowerKind.BYPASS, 0.0, "started in bypass, uA")
    val swings = PowerMeter(BatteryHabits(false, 1, true))
    for ((raw, kind) in listOf(1548L to PowerKind.HELPING, -910L to PowerKind.HELPING, -580L to PowerKind.HELPING, 1480L to PowerKind.CHARGING, -950L to PowerKind.CHARGING))
        eq(swings.look(plug(raw))?.kind, kind, "a charger that is just enough, $raw mA: never bypass")
    val unsigned = PowerMeter()
    unsigned.several(on(1_500_000))
    near(unsigned.several(plug(4_000_000)), PowerKind.CHARGING, 16.0, "a phone whose current has no sign")

    // The charger's side, where the phone gives it: consumption again.
    near(PowerMeter().several(plug(3_000_000, input = 20.0)), PowerKind.USE, 8.0, "charging: the charger's watts less the battery's")
    near(PowerMeter().several(plug(0, BatteryState.NOT_CHARGING, input = 7.5)), PowerKind.USE, 7.5, "bypass with the charger's watts")
    val weak = PowerMeter()
    weak.several(on(-1_500_000))
    near(weak.several(plug(-500_000, input = 5.0)), PowerKind.USE, 7.0, "a weak charger: both together")
    near(PowerMeter().several(plug(5_000_000, input = 10.0)), PowerKind.CHARGING, 20.0, "a charger's figure that cannot be is passed over")

    // Two batteries.
    eq(PowerMeter.cellsByCharge(50, 1_250_000, 5000.0), 2, "the gauge knows half of the charge")
    eq(PowerMeter.cellsByCharge(50, 2_500_000, 5000.0), 1, "the gauge knows all of it")
    eq(PowerMeter.cellsByCharge(80, 3200, 5000.0), 1, "in mAh, a worn battery")
    eq(PowerMeter.cellsByCharge(80, 2_880_000, 5000.0), 1, "a very worn one is still one")
    eq(listOf(PowerMeter.cellsByCharge(5, 125_000, 5000.0), PowerMeter.cellsByCharge(50, 0, 5000.0), PowerMeter.cellsByCharge(50, 1_250_000, 0.0),
        PowerMeter.cellsByCharge(50, 100_000, 5000.0)), listOf(0, 0, 0, 0), "nothing to tell it by")
    val half = on(-750_000, level = 50, charge = 1_250_000, capacity = 5000.0)
    near(PowerMeter().several(half), PowerKind.USE, 6.0, "two batteries, one reported")
    near(PowerMeter().apply { batteries = 1 }.several(half), PowerKind.USE, 3.0, "the player says one")
    near(PowerMeter().apply { batteries = 2 }.several(on(-750_000)), PowerKind.USE, 6.0, "the player says two")
    near(PowerMeter().apply { batteries = 2 }.several(on(-750_000, volts = 8000)), PowerKind.USE, 6.0, "two in a row with the voltage of both: nothing to double")
    val two = PowerMeter()
    two.several(half)
    near(two.several(plug(2_000_000)), PowerKind.CHARGING, 16.0, "two batteries on the charger")

    for (h in listOf(BatteryHabits(), BatteryHabits(true, -1, true), BatteryHabits(false, 1, false))) eq(BatteryHabits.read(h.write()), h, "kept and read: $h")
    eq(listOf(BatteryHabits.read(null), BatteryHabits.read("x y=z out=9")), listOf(BatteryHabits(), BatteryHabits()), "nothing usable kept")
    near(PowerMeter(BatteryHabits(true, 1, true)).several(plug(-20_000)), PowerKind.BYPASS, 0.0, "a known phone at rest, from the first look")
    eq(listOf(6.44, 0.0, 120.0).map { PowerMeter.figure(it) }, listOf("6.4", "0.0", "120"), "written")
    check(HudItem.POWER !in HudItem.DETAILED && HudGroup.of(HudItem.POWER) == HudGroup.BATTERY, "the watts stand with the battery")
}

private fun testMtlfxUpscaler() {
    eq(MtlfxUpscaler.choices().map { MtlfxUpscaler.label(it) }, listOf("FSR 3.1", "SGSR 2", "FSR 4 Lite", "Off"), "FSR 3.1 first, Off last, no old FSR 4")
    // The stored ids are the runtime's and stay what they were.
    eq(listOf(MtlfxUpscaler.SGSR2, MtlfxUpscaler.FSR3, MtlfxUpscaler.FSR4), listOf(1, 2, 3), "the runtime's ids")
    eq(MtlfxUpscaler.stored(null), MtlfxUpscaler.FSR3, "nothing stored: FSR 3.1")
    eq(MtlfxUpscaler.stored(0), MtlfxUpscaler.FSR3, "the port's own upscaler, no longer offered: FSR 3.1")
    eq(MtlfxUpscaler.stored(1), MtlfxUpscaler.SGSR2, "a stored SGSR 2 stays")
    eq(MtlfxUpscaler.stored(9), MtlfxUpscaler.FSR3, "an unknown id: FSR 3.1")
    eq(MtlfxUpscaler.inUse(MtlfxUpscaler.FSR4), MtlfxUpscaler.FSR3, "an old FSR 4 runs as FSR 3.1")
    eq(MtlfxUpscaler.stored(3), MtlfxUpscaler.FSR3, "a stored old FSR 4: FSR 3.1")
    eq(MtlfxUpscaler.OFF, 7, "the runtime's id of Off")
    eq(listOf(MtlfxUpscaler.FSR4_LITE, MtlfxUpscaler.FSR4_LITE_NPU), listOf(5, 6), "the runtime's ids of FSR 4 Lite")
    eq(listOf(4, 5, 6, 7, 8).map { MtlfxUpscaler.stored(it) }, listOf(2, 5, 6, 7, 2), "FSR 4 Lite and Off stay as stored, the ids around them do not")
    for (saved in -1..9) {
        val runs = MtlfxUpscaler.inUse(MtlfxUpscaler.stored(saved))
        val at = MtlfxUpscaler.choices()[MtlfxUpscaler.indexIn(MtlfxUpscaler.choices(), runs)]
        check(at == runs || (runs == 6 && at == 5), "what runs ($saved) is a choice on screen")
    }
    eq(MtlfxUpscaler.liteLine(1, 5900, 0, "", false), "GPU 5.9 ms", "the Lite on the GPU")
    eq(MtlfxUpscaler.liteLine(1, 5900, 0, "compiling", true), "GPU 5.9 ms, the NPU is being prepared", "the NPU is not ready yet")
    eq(MtlfxUpscaler.liteLine(1, 0, 0, "no skel", true), "GPU, no NPU: no skel", "the NPU cannot")
    eq(MtlfxUpscaler.liteLine(2, 3700, 5400, "ready", true), "GPU 3.7 ms + NPU 5.4 ms", "the Lite on the NPU")
    eq(MtlfxUpscaler.liteLine(4, 0, 0, "no depth", false), "not possible, FSR 3.1 runs: no depth", "the Lite cannot run")
}

private fun testMetalFxRun() {
    val dir = java.io.File(System.getProperty("java.io.tmpdir"), "mlr_metalfx_${System.nanoTime()}")
    check(!MetalFxProbe.hasRun(dir), "a game without a data folder has not run MetalFX")
    MetalFxProbe.noteRun(dir)
    check(MetalFxProbe.hasRun(dir), "the first run is kept")
    MetalFxProbe.noteRun(dir)
    check(MetalFxProbe.hasRun(dir), "a second note changes nothing")
    dir.deleteRecursively()
    // The names in the files are searched across the read buffer's borders.
    val text = ByteArray((4 shl 20) + 64) { 'x'.code.toByte() }
    val name = "MTLFXTemporalScaler".toByteArray()
    System.arraycopy(name, 0, text, (4 shl 20) + 10, name.size)
    eq(MetalFxProbe.search(text.inputStream(), true, true), true to false, "the scaler's name, and no interpolator")
}

private fun testApply() {
    fun apply(id: String, f: OverlayFacts) = OverlayModel.ITEMS.first { it.id == id }.apply(f)
    eq(apply("upscaler", OTHER), OverlayApply.LIVE, "the upscaler switches while the game runs")
    eq(apply("widescreen", OTHER), OverlayApply.LIVE, "full screen switches while the game runs")
    eq(ScreenShape.forFullScreen(true, ScreenShape.RATIO_4_3), ScreenShape.SCREEN, "full screen on")
    eq(ScreenShape.forFullScreen(false, ScreenShape.RATIO_4_3), ScreenShape.RATIO_4_3, "off: the launcher's ratio")
    eq(ScreenShape.forFullScreen(false, ScreenShape.SCREEN), ScreenShape.RATIO_16_9, "off without one: 16:9")
    eq(ScreenShape.fill(ScreenShape.SCREEN, false), ScreenShape.FILL_CROP, "full screen keeps the proportions")
    eq(ScreenShape.fill(ScreenShape.SCREEN, true), ScreenShape.FILL_STRETCH, "or stretches when asked")
    eq(ScreenShape.fill(ScreenShape.RATIO_4_3, true), ScreenShape.FILL_BARS, "another shape has bars")
    eq(ScreenShape.ORDER.first(), ScreenShape.SCREEN, "the launcher's list begins with the screen")
    eq(ScreenShape.ORDER.sorted(), listOf(0, 1, 2, 3, 4), "and has every stored mode once")
    eq(apply("screen_rate", OTHER), OverlayApply.NEXT_START, "the game reads its screen's rate at its start")
    eq(apply("frame_gen", OTHER), OverlayApply.LIVE, "and without one too: the built-in FSR 3.1 engine needs no file")
    eq(apply("frame_gen", OverlayFacts(warmupRun = true)), OverlayApply.NEXT_START, "the warm-up run shows no game")
    eq(OverlayModel.applyLabel(OverlayApply.LIVE), "", "a live setting carries no mark")
    for (a in listOf(OverlayApply.MAYBE_NEXT_START, OverlayApply.NEXT_START)) {
        check(OverlayModel.applyLabel(a).isNotEmpty(), "$a is marked")
        check(OverlayModel.applyLabel(a).contains("restart"), "$a says restart")
    }
}

private fun testPrefs() {
    // A settings file from before the overlay had settings: the old behaviour (no pause, the right edge).
    val old = OverlayPrefs().apply { read { null } }
    check(!old.pauseOnOpen && !old.leftSide, "without keys: no pause, the panel at the right")
    val p = OverlayPrefs()
    p.pauseOnOpen = true
    p.leftSide = true
    val file = HashMap<String, String>()
    p.write { k, v -> file[k] = v }
    eq(file[OverlayPrefs.K_PAUSE], "true", "the pause is written under its key")
    eq(file[OverlayPrefs.K_SIDE], "left", "the side is written under its key")
    eq(file.size, 2, "two keys and no more")
    val back = OverlayPrefs().apply { read { file[it] } }
    check(back.pauseOnOpen && back.leftSide, "written and read back")
    val odd = OverlayPrefs().apply { read { if (it == OverlayPrefs.K_SIDE) " LEFT " else "yes" } }
    check(!odd.pauseOnOpen && !odd.leftSide, "values this build does not know read as the defaults")
    check(OverlayPrefs.K_PAUSE.startsWith("overlay_") && OverlayPrefs.K_SIDE.startsWith("overlay_"), "the keys cannot meet another setting's")
}

private fun testState() {
    val all = OverlayModel.sections(OTHER)
    val few = all - OverlaySection.PICTURE
    val s = OverlayState()
    eq(s.current(all), OverlaySection.GAME, "a new game starts on the game page")
    eq(s.select(OverlaySection.PICTURE, all), OverlaySection.PICTURE, "a section is chosen")
    eq(s.current(all), OverlaySection.PICTURE, "and remembered")
    eq(s.current(few), OverlaySection.GAME, "a section this run does not have falls back to the first")
    eq(s.select(OverlaySection.PICTURE, few), OverlaySection.GAME, "and cannot be chosen")
    eq(s.select(OverlaySection.CONTROLS, few), OverlaySection.CONTROLS, "another one can")
    eq(s.current(emptyList()), OverlaySection.GAME, "no sections at all: still an answer")
    check("frame_probe" !in s.unfolded, "debug blocks start folded")
    s.fold("frame_probe", true)
    s.fold("upscaler", true)
    check("frame_probe" in s.unfolded && "upscaler" in s.unfolded, "what was unfolded is remembered")
    s.fold("frame_probe", false)
    check("frame_probe" !in s.unfolded && "upscaler" in s.unfolded, "and what was folded again")
}

private fun testConfirm() {
    val c = ConfirmTap(3000L)
    check(!c.armed(0L), "not armed at first")
    check(!c.tap(1000L), "the first tap only arms")
    check(c.armed(2000L), "armed for a while")
    check(c.tap(3999L), "a second tap in time confirms")
    check(!c.armed(4000L), "and disarms")
    check(!c.tap(5000L), "armed again")
    check(!c.armed(8000L), "the arming runs out")
    check(!c.tap(8000L), "a late second tap only arms again")
    check(c.tap(8001L), "and the next one confirms")
    val r = ConfirmTap(3000L)
    check(!r.tap(100L), "armed")
    r.reset()
    check(!r.armed(200L) && !r.tap(300L), "a reset disarms: the next tap only arms")
    // A clock that went backwards (never on elapsedRealtime, but the rule must not confirm by accident).
    check(!c.tap(9000L), "armed")
    check(!c.tap(100L), "a tap from before the arming does not confirm")
}

private fun testGesture() {
    val slop = 24f
    // The sheet at the right edge leaves to the right.
    check(!OverlayGesture.starts(40f, 0f, slop, 1f), "a small move is not a drag yet (a slider gets to take its own)")
    check(OverlayGesture.starts(60f, 10f, slop, 1f), "a clear move towards the edge starts the drag")
    check(!OverlayGesture.starts(-60f, 0f, slop, 1f), "a move away from the edge does not")
    check(!OverlayGesture.starts(60f, 50f, slop, 1f), "a diagonal move is the page's scroll")
    check(OverlayGesture.starts(-60f, 5f, slop, -1f), "a sheet at the left edge leaves to the left")
    check(!OverlayGesture.starts(60f, 5f, slop, -1f), "and not to the right")
    eq(OverlayGesture.offset(120f, 1f, 800f), 120f, "the sheet follows the finger")
    eq(OverlayGesture.offset(-50f, 1f, 800f), 0f, "never inwards of its open place")
    eq(OverlayGesture.offset(2000f, 1f, 800f), 800f, "never past its closed place")
    eq(OverlayGesture.offset(-120f, -1f, 800f), 120f, "the same at the left edge")
    val fling = 2000f
    check(!OverlayGesture.closes(100f, 0f, 800f, fling), "let go near its place: it springs back")
    check(OverlayGesture.closes(300f, 0f, 800f, fling), "let go a third out: it shuts")
    check(OverlayGesture.closes(40f, 2500f, 800f, fling), "a flick towards the edge shuts it from anywhere")
    check(!OverlayGesture.closes(500f, -2500f, 800f, fling), "a flick back keeps it open however far out it was")
    // The sheet leaves the game in view: never the whole screen of a phone held sideways.
    for (w in listOf(640, 720, 800, 854, 915, 1000, 1280)) {
        val sheet = OverlayGesture.sheetWidthDp(w)
        check(sheet <= w * 0.56f, "a $w dp wide screen keeps the game in view (sheet $sheet dp)")
        check(sheet >= 300, "and the sheet is wide enough to use ($sheet dp)")
    }
    eq(OverlayGesture.sheetWidthDp(1280), 704, "a tablet gets a wider sheet, room for two columns")
    check(OverlayGesture.sheetWidthDp(1280) - 96 >= OverlayModel.TWO_COLUMNS_DP, "and its page splits in two")
    check(OverlayGesture.sheetWidthDp(915) < OverlayModel.TWO_COLUMNS_DP, "a phone's page stays one column")
    eq(OverlayGesture.sheetWidthDp(280), 280, "a tiny screen: no wider than the screen")
}

private fun testHudRows() {
    val visible = mutableSetOf(HudItem.FPS, HudItem.FRAME_TIME)
    val cache = HudRows { it in visible }
    val rows = cache.get(HudGroup.FRAMES)
    eq(rows, HudGroup.FRAMES.shown { it in visible }, "initial frame rows")
    cache.presenceChanged(HudItem.FRAME_TIME)
    check(cache.get(HudGroup.FRAMES) === rows, "fixed item changes reuse the same layout")
    visible.add(HudItem.GENERATED)
    cache.presenceChanged(HudItem.GENERATED)
    eq(cache.get(HudGroup.FRAMES), HudGroup.FRAMES.shown { it in visible }, "generation starts")
    visible.remove(HudItem.GENERATED)
    cache.presenceChanged(HudItem.GENERATED)
    eq(cache.get(HudGroup.FRAMES), rows, "generation stops")
    visible.clear()
    cache.reset()
    check(cache.get(HudGroup.FRAMES).isEmpty(), "turn HUD off")
    for (item in HudItem.entries) check(HudGroup.of(item).runs.any { item in it.items }, "item group $item")
}

private fun testGraphicsAutosave() {
    // The previous run used the same resolution with a 60 FPS cap.
    val start = GraphicsSelection(540,512,GpuTrial.Settings(GpuTrial.BASE,60,0,0))
    val changes = mutableListOf<GraphicsSelection>()
    var fail = false
    val editor = GraphicsSelection.Editor(start) {
        if (!fail) changes.add(it)
        !fail
    }
    check(editor.save(start) && changes.isEmpty(),"initial spinner callbacks leave the file alone")
    val preset = FieldPreset.BATTERY
    val battery = start.copy(height=preset.height,options=start.options.copy(fps=preset.fps))
    check(editor.save(battery),"battery preset without a separate save button")
    check(editor.save(battery) && editor.save(battery),"spinner callback and immediate tab exit")
    eq(changes,listOf(start.copy(options=start.options.copy(fps=30))),"540p 60 to 540p 30 in a single edit")
    val manual = battery.copy(options=battery.options.copy(fps=0))
    val hd = manual.copy(height=720)
    val adaptive = hd.copy(options=hd.options.copy(floor=540))
    val texture = adaptive.copy(textureMax=1024)
    val timing = texture.copy(options=GpuTrial.TIMING.settings(GpuTrial.Save.CURRENT,0,540,0))
    for (edit in listOf(manual,hd,adaptive,texture,timing)) {
        check(editor.save(edit) && changes.last()==edit,"manual graphics edit $edit")
    }
    eq(timing.options,GpuTrial.Settings(GpuTrial.TIMING,0,0,0),"comparison saves fixed resolution")
    fail=true
    check(!editor.save(start),"failure is visible to the launcher")
    fail=false
    check(editor.save(start) && changes.last()==start,"retry after a failed write")
    val before = changes.size
    check(editor.save(start,explicit=true) && changes.size==before+1,"explicit baseline still applies")

    val dir = java.nio.file.Files.createTempDirectory("fieldkit-graphics").toFile()
    try {
        val file = File(dir,"live_settings.properties")
        file.writeText("fps_limit=60\npad_scale=80\n")
        val known = SettingsFile.read(file)
        val next = SettingsFile.read(file).apply { setProperty("fps_limit",battery.options.fps.toString()) }
        check(SettingsFile.merge(file,next,known),"replace existing settings")
        eq(SettingsFile.read(file).getProperty("fps_limit"),"30","game process reopens the new cap")
        eq(SettingsFile.read(file).getProperty("pad_scale"),"80","control settings survive")
        val blocked = File(dir,"blocked").apply { mkdir() }
        check(!SettingsFile.merge(blocked,next,known) && blocked.isDirectory,"failed rename preserves destination")
    } finally {
        dir.deleteRecursively()
    }
}

private fun testFieldGraphics() {
    eq(FieldPreset.entries.map { it.height to it.fps },
        listOf(540 to 30, 720 to 30, 720 to 60, 1080 to 30), "graphics profiles")
    for(p in FieldPreset.entries) eq(FieldPreset.match(p.height,p.fps),p,"preset selection")
    eq(FieldPreset.match(900,60),null,"manual choice")
    eq(GpuTrial.read(null,true),GpuTrial.TIMING,"migrate timing preference")
    eq(GpuTrial.read("BASE",true),GpuTrial.BASE,"explicit choice wins")
    eq(GpuTrial.read("TU_DEBUG=gmem",true),GpuTrial.BASE,"invalid trial")
    val debug="TU_DEBUG=gmem\nMACHLATOR_GPU_PASS_CHECK=1\nMACHLATOR_JOIN_PASSES=1"
    check(FieldRun.scriptEnvironment(debug.lines()+listOf("MACHLATOR_SPARE_BARRIERS=1","TU_AUTOTUNE_ALGO=profiled","KEEP=1")) == listOf("KEEP=1"),"clear script conflicts")
    val base = FieldRun.environment(512,11084,GpuTrial.BASE).toList()
    val overrides = GpuTrial.entries.mapNotNull { it.env?.substringBefore('=') }
    eq(overrides.distinct().size,GpuTrial.entries.size-1,"one unique override per non-baseline choice")
    check(base.none { it.substringBefore('=') in overrides },"no comparison override in A")
    for (t in GpuTrial.entries) {
        eq(FieldRun.environment(512,11084,t).toList(),base+listOfNotNull(t.env),"isolated trial $t")
    }
    check(FieldAdaptive.create(1080,0)==null && FieldAdaptive.create(720,720)==null &&
        FieldAdaptive.create(900,720,540)==null && FieldAdaptive.create(540,540)==null,"disabled and invalid floors")
    fun FieldAdaptive.tick(t:Int,h:Int=1080,fps:Long=210,gpu:Int=96,free:Long=3000,heat:Int=0,
                           w:Int=h*16/9,frames:Long=20L*t+1,active:Boolean=true,draws:Long=45000) =
        sample(t*1000L,active,frames,fps,draws,30,gpu,free,false,heat,w,h)
    val a=FieldAdaptive.create(1080,540)!!
    for(t in 0..5) eq(a.tick(t),null,"wait for sustained pressure")
    val down=FieldAdaptive.Change(FieldAdaptive.Status.REQUEST,1080,900,FieldAdaptive.Cause.GPU)
    eq(a.tick(6),down,"request one step")
    eq(a.tick(7,900),down.copy(status=FieldAdaptive.Status.APPLIED),"wait for drawable")
    for(t in 8..38) eq(a.tick(t,900,300,45),null,"cooldown and recovery")
    eq(a.tick(39,900,300,45),FieldAdaptive.Change(FieldAdaptive.Status.REQUEST,900,1080,FieldAdaptive.Cause.RECOVER),"recover")
    val ignored=FieldAdaptive.create(1080,720)!!
    for(t in 0..6) ignored.tick(t)
    for(t in 7..13) eq(ignored.tick(t,900,w=1200),null,"wrong aspect never acknowledged")
    eq(ignored.tick(14),down.copy(status=FieldAdaptive.Status.ROLLBACK),"timeout")
    check(ignored.stopped && !ignored.awaitingSize,"stop after timeout")
    for(t in 15..24) eq(ignored.tick(t),null,"no retry")
    val pause=FieldAdaptive.create(1080,720)!!
    for(t in 0..6) pause.tick(t)
    eq(pause.tick(7,active=false)?.status,FieldAdaptive.Status.ROLLBACK,"cancel on pause")
    val steady=FieldAdaptive.create(1080,720,720)!!
    for(t in 0..10) eq(steady.tick(t,720),null,"floor respected")
    for(case in listOf("menu","stale","thermal","low","hot","memory")) {
        val policy=FieldAdaptive.create(1080,720)!!
        val changes=(0..8).mapNotNull {
            when(case) {
                "menu" -> policy.tick(it,draws=10)
                "stale" -> policy.tick(it,frames=1)
                "thermal" -> policy.tick(it,heat=3)
                "low" -> policy.tick(it,free=700)
                "hot" -> policy.tick(it,heat=2)
                else -> policy.tick(it,gpu=70,free=1000)
            }
        }
        eq(changes.map { it.cause },when(case) {
            "hot" -> listOf(FieldAdaptive.Cause.THERMAL)
            "memory" -> listOf(FieldAdaptive.Cause.MEMORY)
            else -> emptyList()
        },"adaptive guard $case")
    }
    eq(FieldAdaptive.parse(down.log()),down,"adaptive log")
    eq(FieldAdaptive.parse(down.copy(to=540).log()),null,"reject skipped step")
    val report=SessionSummary.collect(sequenceOf(
        down.log(), frame, gpu,
        "FKH3 stage=performance check=upscale span=30s kind=none drawable=1920x1080",
        sync, bandwidth, total, part, top,
        "${pass}top=2 class=compute ms=2.32 times=1.0 size=unsupported draws=0 id=many",
        top.replace("top=1","top=9"),
        top.replace("top=1","top=3").replace("id=123456abcdff","id=private")))
    check("GPU timestamps" in report.text && "basis=timestamps" in report.gpu && "Drawable  1920x1080" in report.text, "timed run")
    check("Requested" in report.text && "110.5" in report.text && "340.4" in report.text,"resolution, sync and attachments")
    check("shadow 3.01" in report.text && "between 4.56" in report.text && "1.21 ms" in report.text,"pass continuation")
    check("gap_ms=unsupported" in report.gpu && "part=2" in report.gpu && "top=1" in report.gpu && "top=2" in report.gpu &&
        "top=9" !in report.gpu && "private" !in report.gpu+report.text,"bounded safe copy")
    val stale=SessionSummary.collect(sequenceOf(frame, "${pass}basis=unsupported", part, top, samples, compute))
    eq(stale.gpu,"$frame\n${pass}basis=unsupported","ignore orphan parts and unsupported samples")
    check("unsupported" in stale.text && "1.21 ms" !in stale.text,"unsupported timing")
}

private fun testSixty() {
    for (trial in GpuTrial.entries) {
        eq(trial.settings(GpuTrial.Save.BASELINE_60,30,540,2),GpuTrial.Settings(GpuTrial.BASE,60,0,0),
            "60 FPS A clears every comparison, scaling and generation from $trial")
    }
    eq(GpuTrial.BASE.settings(GpuTrial.Save.CURRENT,30,540,2),GpuTrial.Settings(GpuTrial.BASE,30,540,2),
        "ordinary save keeps frame cap, scaling and generation")
    val header = frame.replace("limit=120","limit=60").replace("out_fps=34.2","out_fps=17.1")
    val cpu = "${perf}cpu span=30s thread_ms=12.12 cores=2.73 top=private top_pct=43 lock_ms=0.002 locks=5 wait_done_ms=0.10 wait_done=3"
    val budget = "${perf}frame_budget span=30s target=60 frames=515 ge25=510 ge50=435 ge100=0 wake1=5 capped=0 changed=0 generated=0"
    val cool = thermal.replace("cap=30","cap=off")
    val lines = listOf(header,cpu,gpu,cool,sync,bandwidth,pacing,budget)
    val report = SessionSummary.collect(lines.asSequence())
    eq(report.gpu,lines.joinToString("\n").replace(" top=private",""),"drop CPU thread name before sharing")
    check("12.12 ms" in report.text && "515 rendered" in report.text && "Incomplete" !in report.text &&
        "private" !in report.text && "Exclude" !in report.text,"60 FPS intervals and CPU")
    eq(SessionSummary.collect(report.gpu.lineSequence()).gpu,report.gpu,"sanitized CPU row round trip")
    for (bad in listOf(budget.replace("target=60","target=30"),budget.replace("515","516"),budget.replace("510","516"),
        budget.replace("435","511"),budget.replace("ge100=0","ge100=436"),budget.replace("wake1=5","wake1=NaN"),
        budget.replace("changed=0","changed=2"),budget.dropLast(1),budget+" token=private",cpu+" path=private",
        cpu.replace("locks=5","locks=-1"),cpu.replace("12.12","private"))) {
        eq(SessionSummary.collect(sequenceOf(header,bad)).gpu,header,"drop invalid 60 FPS row")
    }
    eq(SessionSummary.collect(sequenceOf(frame,budget)).gpu,frame,"budget cannot cross 60 FPS boundary")
    val four = (1..4).flatMap { id -> lines.map { it.replace("wake1=5","wake1=$id") } }
    val recent = SessionSummary.collect(four.asSequence()).gpu
    eq(recent.split("\n\n"),(2..4).map { report.gpu.replace("wake1=5","wake1=$it") },"keep CPU and budget in their own windows")
    val missing = SessionSummary.collect((lines + header).asSequence()).text.substringBefore("\n\n")
    check("frame_budget" in missing && "12.12" !in missing && "515 rendered" !in missing,"no stale samples")
    for (flag in listOf("capped","changed","generated")) {
        val text = SessionSummary.collect(sequenceOf(header,cool,budget.replace("$flag=0","$flag=1"))).text
        check("Exclude" in text,"skip $flag when comparing performance")
    }
    stringsLanguage = "ko"
    val ko = SessionSummary.collect((listOf(GpuTrial.TIMING.record())+lines).asSequence())
    check("렌더링 간격 515건" in ko.text && "FPS를 비교에서 제외" in ko.text && "43%" in ko.text, "Korean timing run")
    eq(ko.gpu,report.gpu,"same counters in either language")
    stringsLanguage = "en"
}

private fun testGpuCandidates() {
    val trial = GpuTrial.EMPTY_FRAGMENT
    val flag = "MACHLATOR_EMPTY_FRAGMENT=1"
    eq(trial.ordinal,GpuTrial.SPARE.ordinal+1,"new trial appended after existing choices")
    eq(trial.env,flag,"empty fragment opt-in")
    eq(trial.label,"Reduce shadow vertex work","English comparison name")
    check("unverified" in trial.hint && "back to A" in trial.hint,"English warning and rollback")
    eq(GpuTrial.read(null,false),GpuTrial.BASE,"no trial on first launch")
    val base = FieldRun.environment(512,11084,GpuTrial.BASE)
    eq(FieldRun.applied(base + flag),trial,"recognise applied empty fragment flag")
    eq(FieldRun.applied(base + flag + "MACHLATOR_GPU_PASS_CHECK=1"),null,"reject empty fragment with D")
    eq(GpuTrial.read(trial.name,true),trial,"explicit comparison wins over legacy timing")
    val record = "${perf}gpu_options trial=EMPTY_FRAGMENT shared=1 complete=1 spare=unset"
    eq(trial.record(),record,"record empty fragment trial")
    check(flag in SessionSummary.collect(sequenceOf(record)).applied.orEmpty(),"recognise applied empty fragment trial")
    val baseline = trial.settings(GpuTrial.Save.BASELINE,60,540,2)
    val clean = FieldRun.scriptEnvironment(GpuTrial.entries.mapNotNull { it.env } + "MACHLATOR_SHADER_MATH=old") +
        FieldRun.environment(512,11084,baseline.trial)
    eq(clean,base.toList(),"A strips inherited comparisons")
    check(flag !in clean && FieldRun.applied(clean.toTypedArray()) == GpuTrial.BASE,"A clears empty fragment")

    val estimate = gpu.replace("timestamps","queue").replace("39.06","24.70")
    val legacy = listOf(frame,estimate,thermal,sync,bandwidth,pacing)
    val previous = SessionSummary.collect(legacy.asSequence())
    eq(previous.gpu,legacy.joinToString("\n"),"legacy A remains intact")
    check("Incomplete" !in previous.text,"candidate counters optional on older cores")
    val a = listOf(frame,estimate,thermal,sync,joins,depth,queue,bandwidth,stores,pacing)
    val windows = (1..4).map { i -> a.map { it.replace("ready=1.20","ready=$i.20") } }
    val recent = SessionSummary.collect(windows.flatten().asSequence())
    eq(recent.gpu,windows.takeLast(3).joinToString("\n\n") { it.joinToString("\n") },"three complete A windows")
    check("Incomplete" !in recent.text,"A rows do not imply D")
    val next = SessionSummary.collect((a+legacy).asSequence())
    eq(next.gpu.substringAfterLast("\n\n"),previous.gpu,"legacy window inherits no candidate counters")
    val unordered = listOf(frame,estimate,thermal,sync,stores,queue,bandwidth,depth,joins,pacing)
    eq(SessionSummary.collect(unordered.asSequence()).gpu,a.joinToString("\n"),"A rows in native order")
    val unavailable = queue.replace("24.70","unsupported")
    val trimmed = depth.replace("trimmed=0","trimmed=1")
    eq(SessionSummary.collect(sequenceOf(frame,trimmed,unavailable)).gpu,"$frame\n$trimmed\n$unavailable",
        "keep fractional draws, enabled trimming and unavailable queue time")

    for (line in listOf(joins,depth,queue,stores)) {
        for (bad in listOf(line.dropLast(1),line.substringBeforeLast(' '),line+" shader=private",
            line+" "+line.substringAfterLast(' '),line.substringBeforeLast('=')+"=private",line.replace("30s","10min"))) {
            val dropped = SessionSummary.collect(sequenceOf(frame,bad))
            eq(dropped.gpu,frame,"discard malformed ${bad.take(41)}")
            check("private" !in dropped.text,"no arbitrary candidate text")
        }
    }
    for (bad in listOf(joins.replace("1.20","1.2"),joins.replace("1.20","-1.20"),
        depth.replace("6.00","6.0"),depth.replace("900.0","900"),depth.replace("900.0","900.00"),
        depth.replace("700.0","NaN"),depth.replace("1200.0","unsupported"),depth.replace("trimmed=0","trimmed=2"),
        queue.replace("24.70","24.7"),queue.replace("3.50","unsupported"),queue.replace("1.00","1e2"),
        stores.replace("attachments","queue"),stores.replace("MiB","bytes"),stores.replace("40.0","40.00"),
        gpu.replace("2989","2989.0"))) {
        eq(SessionSummary.collect(sequenceOf(frame,bad)).gpu,frame,"reject invalid native field $bad")
    }
    stringsLanguage = "ko"
    eq(trial.label,"그림자 정점 계산 줄이기","Korean comparison name")
    check("효과 미확인" in trial.hint && "A로 돌아가" in trial.hint,"Korean warning and rollback")
    val ko = SessionSummary.collect(a.asSequence())
    check("화면 대기 포함, 최대 3.50 ms" in ko.text && "24.70 ms" in ko.text && "21.20 ms" !in ko.text,
        "screen submissions bound possible waiting without subtracting GPU work")
    check("후보" in ko.text && "1200.0" in ko.text && "1.20" in ko.text,"show candidate counts")
    check("화면 대기" !in SessionSummary.format(sequenceOf(frame,gpu,queue)),"no queue caveat on timestamps")
    stringsLanguage = "en"
}

private fun testGpuWindows() {
    val all = listOf(frame,gpu,thermal,sync,barriers,bandwidth,pacing,total,part) +
        (1..8).map { top.replace("top=1","top=$it") } + listOf(samples,compute)
    val one = all.joinToString("\n")
    val d = GpuTrial.TIMING.record()
    val report = SessionSummary.collect((listOf(d)+all).asSequence())
    eq(report.gpu,one,"all GPU and pacing lines in order, including all eight passes")
    check("Incomplete" !in report.text && "exclude this window" in report.text,"complete but thermally capped")
    check("MACHLATOR_GPU_PASS_CHECK=1" in report.applied.orEmpty(),"record applied D")
    val file = File.createTempFile("field-gpu", ".log")
    try {
        val current = one.replace(bandwidth,"$joins\n$depth\n$queue\n$bandwidth\n$stores")
        val windows = (1..4).map { current.replace("fps=17.1", "fps=$it.0") }
        file.bufferedWriter().use { out ->
            for (w in windows) {
                out.append(w).append("\r\n")
                out.append("private".repeat(360000)).append(frame).append("\n")
                out.append(frame.replace("span=30s","span=10min")).append("\n")
            }
        }
        eq(SessionSummary.read(file).gpu,windows.takeLast(3).joinToString("\n\n"),"three intact reports beyond the last 2 MiB")
    } finally { file.delete() }
    val next = SessionSummary.collect((all+listOf(frame,gpu)).asSequence())
    eq(next.gpu.substringAfterLast("\n\n"),"$frame\n$gpu","previous details cleared at next frame")
    val partialFile = SessionSummary.collect(sequenceOf(total,part,top,samples,compute))
    eq(partialFile.gpu,listOf(total,part,top,samples,compute).joinToString("\n"),"recover a log starting at GPU totals")
    check("Missing frame" in partialFile.text,"flag missing frame header")
    val cut = SessionSummary.collect(sequenceOf(frame,gpu,frame.dropLast(5),samples))
    eq(cut.gpu,"$frame\n$gpu\n\n$samples","truncated frame boundary cannot contaminate a previous window")
    val zero = SessionSummary.collect(sequenceOf(frame,barriers,"${pass}basis=timestamps every=16 frames=0",
        samples.replace("frames=30","frames=0"),compute,top))
    check("No frames measured" in zero.text && "gpu_samples" in zero.gpu && "gpu_compute" !in zero.gpu &&
        "span_ms" !in zero.gpu && "top=" !in zero.gpu,"no phantom timing on zero samples")
    for (p in 0..4) {
        val partial = SessionSummary.collect(sequenceOf(frame,total,part,samples.replace("partial=0","partial=$p")))
        eq("Some frames excluded" in partial.text,p>0,"partial $p")
        eq("Do not draw conclusions" in partial.text,p>3,"strict 10% threshold $p")
    }
    for (line in listOf(barriers,samples,compute)) {
        for (bad in listOf(line.dropLast(1),line.substringBeforeLast(' '),line+" account=private",line+" frames=30",
            line.substringBeforeLast('=')+"=-1",line.substringBeforeLast('=')+"=NaN",line.substringBeforeLast('=')+"=1e2",
            line.substringBeforeLast('=')+"=1000000000.00",line.substringBeforeLast('=')+"=1.2")) {
            eq(SessionSummary.collect(sequenceOf(frame,bad)).gpu,frame,"discard malformed ${bad.take(41)}")
        }
    }
    val privacy = SessionSummary.collect(sequenceOf(frame, total,part,
        top.replace("123456abcdff","private"),top+" shader=private",d+" private",
        samples.replace("every=16","every=1.6"),compute.replace("frames=30","frames=31"),"account=private"))
    eq(privacy.gpu,"$frame\n$total\n$part","only known rows and matching sample counts")
    check(privacy.applied==null && "private" !in privacy.text,"no arbitrary option text")
    for (t in GpuTrial.entries) {
        val env = FieldRun.environment(512,11084,t)
        eq(FieldRun.applied(env),t,"actual trial $t")
        eq(t.settings(GpuTrial.Save.BASELINE,30,540,2),GpuTrial.Settings(GpuTrial.BASE,30,0,0),"reset $t to A")
        if (t != GpuTrial.BASE) eq(FieldRun.applied(env+"MACHLATOR_JOIN_PASSES=1"),null,"extra setting rejected")
        eq(FieldRun.applied(env+"PRIVATE=extra"),null,"non-trial settings rejected")
    }
    eq(GpuTrial.TIMING.settings(GpuTrial.Save.CURRENT,60,540,2),GpuTrial.Settings(GpuTrial.TIMING,60,0,0),"fixed resolution D")
    eq(FieldRun.environment(512,11084,GpuTrial.SPARE).toList(),
        FieldRun.environment(512,11084,GpuTrial.BASE).toList()+"MACHLATOR_SPARE_BARRIERS=1","spare opt-in only")
    check("MACHLATOR_SPARE_BARRIERS=1" in SessionSummary.collect(sequenceOf(GpuTrial.SPARE.record())).applied.orEmpty(),"spare recorded")
}

fun main() {
    testKoreanPatch()
    testGpuWindows()
    testGpuCandidates()
    testSixty()
    testHudRows()
    testGraphicsAutosave()
    testFieldGraphics()
    testCatalogue()
    testApply()
    testSummary()
    testHudPlace()
    testHudItems()
    testHudSettings()
    testHudPower()
    testHudApart()
    testMtlfxUpscaler()
    testMetalFxRun()
    testPrefs()
    testState()
    testConfirm()
    testGesture()
    println("overlay test: $passed checks passed, $failed failed")
    if (failed > 0) exitProcess(1)
}
