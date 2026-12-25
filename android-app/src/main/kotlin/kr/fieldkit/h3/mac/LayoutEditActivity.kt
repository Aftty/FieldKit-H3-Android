package kr.fieldkit.h3.mac

import android.app.Activity
import android.content.Context
import android.graphics.Bitmap
import android.graphics.Canvas
import android.graphics.LinearGradient
import android.graphics.Paint
import android.graphics.Rect
import android.graphics.Shader
import android.os.Bundle
import android.view.View
import android.view.WindowInsets
import android.view.WindowInsetsController
import android.view.WindowManager
import android.widget.FrameLayout

/**
 * The editor of a game's on-screen layout with no game running, opened from the game's page: the screen on its side, the
 * game's artwork darkened, the layout in use as large as in the game. The layouts are the same file the game reads.
 */
class LayoutEditActivity : Activity() {
    companion object {
        const val EXTRA_GAME_ID = "game_id"
        const val EXTRA_DRAFT = "field_draft"
    }

    private val draft by lazy { intent.getStringExtra(EXTRA_DRAFT)?.takeIf { it in ControlTemplates.fieldTemplates } }
    private lateinit var controls: ControlProfiles
    private lateinit var view: ControlsView
    private lateinit var editor: ControlsEditor

    override fun onCreate(savedInstanceState: Bundle?) {
        LauncherTheme.applyOverGame(this)
        super.onCreate(savedInstanceState)
        L10n.load(this)
        val game = if (draft != null) null else GameLibrary.select(this, intent.getStringExtra(EXTRA_GAME_ID) ?: GameLibrary.lastGameId(this))
        if (game == null && draft == null) {
            finish()
            return
        }
        LauncherTheme.load(this, game?.id, overGame = true)
        UiKit(this).fadeBetweenScreens(this)
        controls = if (game != null) ControlStore.load(this) else ControlStore.draft(this).apply { select(requireNotNull(draft)) }
        view = ControlsView(this, offline = true)
        val live = if (game != null) LiveSettings.load(this) else LiveSettings()
        view.scale = live.padScale / 100f
        view.applyPadLabels(live)
        view.profile = controls.selected
        editor = ControlsEditor(this) { finish() }
        val whole = FrameLayout.LayoutParams.MATCH_PARENT
        setContentView(FrameLayout(this).apply {
            addView(EditorBackdrop(context, null), FrameLayout.LayoutParams(whole, whole))
            addView(view, FrameLayout.LayoutParams(whole, whole))
            addView(editor.root, FrameLayout.LayoutParams(whole, whole))
        })
        window.attributes = window.attributes.apply { layoutInDisplayCutoutMode = WindowManager.LayoutParams.LAYOUT_IN_DISPLAY_CUTOUT_MODE_ALWAYS }
        window.setSoftInputMode(WindowManager.LayoutParams.SOFT_INPUT_ADJUST_NOTHING or WindowManager.LayoutParams.SOFT_INPUT_STATE_HIDDEN)
        window.insetsController?.let {
            it.hide(WindowInsets.Type.systemBars())
            it.systemBarsBehavior = WindowInsetsController.BEHAVIOR_SHOW_TRANSIENT_BARS_BY_SWIPE
        }
        view.editing = true
        editor.show(view, controls)
    }

    /** Kept even if the app is closed from the background; leaving without saving has put the old elements back before this. */
    override fun onPause() {
        super.onPause()
        if (!::controls.isInitialized) return
        if (draft == null) ControlStore.save(this, controls)
        else if (!ControlStore.saveDraft(this, controls)) {
            android.widget.Toast.makeText(this,"Could not save layout.",android.widget.Toast.LENGTH_SHORT).show()
        }
    }

    @Deprecated("Deprecated in Java")
    override fun onBackPressed() {
        if (DropDown.close() || Sheet.close()) return
        if (::editor.isInitialized) editor.back() else finish()
    }
}

/** What lies under a layout that is edited without its game: the game's artwork, dark enough for the controls to stand out. */
class EditorBackdrop(ctx: Context, private val art: Bitmap?) : View(ctx) {
    private val paint = Paint(Paint.ANTI_ALIAS_FLAG or Paint.FILTER_BITMAP_FLAG)
    private val shade = Paint()

    override fun onSizeChanged(w: Int, h: Int, oldw: Int, oldh: Int) {
        shade.shader = LinearGradient(0f, 0f, 0f, h.toFloat(), if (art == null) 0xFF2A303D.toInt() else 0x99101319.toInt(),
            if (art == null) 0xFF12151B.toInt() else 0xD9101319.toInt(), Shader.TileMode.CLAMP)
    }

    override fun onDraw(canvas: Canvas) {
        if (art != null) {
            // The whole screen is covered; what hangs over is cut off at both sides alike.
            val k = minOf(art.width / width.toFloat(), art.height / height.toFloat())
            val w = (width * k).toInt()
            val h = (height * k).toInt()
            val x = (art.width - w) / 2
            val y = (art.height - h) / 2
            canvas.drawBitmap(art, Rect(x, y, x + w, y + h), Rect(0, 0, width, height), paint)
        }
        canvas.drawPaint(shade)
    }
}
