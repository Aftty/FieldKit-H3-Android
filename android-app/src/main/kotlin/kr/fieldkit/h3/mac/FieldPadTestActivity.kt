package kr.fieldkit.h3.mac

import android.app.Activity
import android.graphics.*
import android.os.Bundle
import android.view.*
import android.widget.*

/** Uses the game's touch engine and sensor mapping, with no connection to the runtime or Steam. */
class FieldPadTestActivity : Activity() {
    private lateinit var pad: ControlsView
    private lateinit var sensor: GyroAim
    private lateinit var monitor: TextView
    private var latest = ""
    private var gyro = false
    private val ticker = object : Runnable {
        override fun run() {
            val active = pad.engine.items.filter { it.pressed || it.latched }.joinToString("  ") { it.el.shownLabel }
            val info = when {
                pad.engine.items.any { it.el.isEscapeButton && it.engaged } -> str(R.string.fk_esc_game_menu_save_load)
                pad.engine.escapeMenu -> pad.engine.menuKeys().ifEmpty { str(R.string.fk_esc_navigation) }
                pad.engine.directTouch -> str(R.string.fk_direct_touch_tap_drag_or_scroll)
                pad.engine.isKbm -> active.ifBlank { str(R.string.fk_keyboard_and_mouse) }
                else -> latest
            }
            val state = listOfNotNull(
                if (pad.engine.items.any { it.latched && it.pressAs == ControlElement.Press.LONG_LOCK })
                    str(R.string.fk_b_locked_tap_again_to_release) else null,
                if (pad.engine.items.any { it.turning && it.pointer >= 0 }) str(R.string.fk_continuous_turn) else null
            ).joinToString("   /   ")
            val hint = state.ifEmpty { str(R.string.fk_touches_tap_settings_to_close, pad.engine.pointerCount) }
            monitor.text = str(R.string.fk_controls_n_n, pad.profile?.name, info, hint)
            monitor.postDelayed(this,80)
        }
    }

    override fun onCreate(state: Bundle?) {
        LauncherTheme.applyOverGame(this)
        super.onCreate(state)
        L10n.load(this)
        val id = intent.getStringExtra("game_id")
        val game = id?.let { GameLibrary.select(this,it) }
        val live = if (game == null) LiveSettings() else LiveSettings.load(this)
        val chosen = if (game == null) {
            ControlStore.draft(this).apply { select(intent.getStringExtra("template") ?: selectedId) }.selected
        } else ControlStore.load(this).selected
        val layout = FrameLayout(this)
        layout.addView(EditorBackdrop(this,null),FrameLayout.LayoutParams(-1,-1))
        monitor = TextView(this).apply {
            setTextColor(Color.WHITE)
            gravity = Gravity.CENTER
            textSize = 13f
            typeface = Typeface.MONOSPACE
            setLineSpacing(3f,1f)
        }
        layout.addView(monitor,FrameLayout.LayoutParams(-2,-2,Gravity.CENTER))
        pad = ControlsView(this,offline=true).apply {
            applyPadLabels(live)
            testOutput = PadOutput { keys,lx,ly,rx,ry,lt,rt ->
                val buttons = PadButtons.ALL.filter { (key,_) ->
                    when (key) {
                        PadButtons.LT -> lt > 0f
                        PadButtons.RT -> rt > 0f
                        else -> (keys and (1 shl key)) != 0
                    }
                }.joinToString("   ") { (code, _) -> "${PadButtons.sign(code)} ${PadButtons.actionName(code)}" }
                latest = "L  ${(lx*100).toInt()}  ${(ly*100).toInt()}     R  ${(rx*100).toInt()}  ${(ry*100).toInt()}\n$buttons"
            }
            profile = chosen
            // Simulate an unlocked menu when testing the pad's touch switch.
            engine.changeMode(!engine.isKbm)
            autoHideMs = 0L
            baseAlpha = live.padOpacity / 100f
            scale = live.padScale / 100f
            hapticLevel = live.padHaptics
            lookSens = live.lookSens
            engine.aimSens = live.aimSens
            engine.camera = live.fieldCamera
            engine.turnSensitivity = live.turnSensitivity
            engine.turnReach = live.turnReach
            engine.turnCurve = live.turnCurve
            setGyro(live.gyroMode,live.gyroSens,live.gyroInvertX,live.gyroInvertY)
            onGearTap = { finish() }
            onKeyboardTap = { finish() }
            onSwitchLayout = { finish() }
        }
        layout.addView(pad,FrameLayout.LayoutParams(-1,-1))
        sensor = GyroAim(this) { x,y,dt -> pad.gyro(x,y,dt) }
        gyro = live.gyroMode != ControlsEngine.GYRO_OFF
        setContentView(layout)
        window.insetsController?.let {
            it.hide(WindowInsets.Type.systemBars())
            it.systemBarsBehavior = WindowInsetsController.BEHAVIOR_SHOW_TRANSIENT_BARS_BY_SWIPE
        }
    }
    override fun onResume() {
        super.onResume()
        pad.active = true
        if (gyro) sensor.start()
        monitor.post(ticker)
    }
    override fun onPause() {
        monitor.removeCallbacks(ticker)
        sensor.stop()
        pad.active = false
        super.onPause()
    }
}
