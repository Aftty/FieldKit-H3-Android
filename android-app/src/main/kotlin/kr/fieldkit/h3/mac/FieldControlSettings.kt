package kr.fieldkit.h3.mac

import android.app.Activity
import android.app.AlertDialog
import android.content.Intent
import android.widget.*

object FieldControlSettings {
    fun choose(host:Activity, title:String, launch:(String)->Unit) {
        val templates=ControlTemplates.fieldTemplates
        AlertDialog.Builder(host).setTitle(title).setItems(templates.values.toTypedArray()) { _,n ->
            launch(templates.keys.elementAt(n))
        }.setNegativeButton(str(R.string.fk_cancel),null).show()
    }

    fun test(host:Activity, game:GameEntry?) {
        fun launch(template:String?) {
            host.startActivity(Intent(host,FieldPadTestActivity::class.java).apply {
                putExtra("game_id",game?.id)
                putExtra("template",template)
            })
        }
        if(game!=null) launch(null) else choose(host,str(R.string.fk_choose_layout_to_test),::launch)
    }

    fun edit(host: Activity,game: GameEntry,refresh:()->Unit) {
        if(GameRemoval.gameRunning(host) || GameLibrary.select(host,game.id)==null) {
            Toast.makeText(host,str(R.string.fk_close_the_game_first),Toast.LENGTH_SHORT).show()
            return
        }
        val live=LiveSettings.load(host)
        val store=ControlStore.load(host)
        val profiles=store.profiles.sortedBy {
            ControlTemplates.fieldTemplates.keys.indexOf(it.id).let { n -> if(n<0) 100 else n }
        }
        fun dp(n:Int)=(n*host.resources.displayMetrics.density+.5f).toInt()
        val body=LinearLayout(host).apply {
            orientation=LinearLayout.VERTICAL
            setPadding(dp(24),dp(4),dp(24),dp(12))
        }
        fun label(value:String) = TextView(host).apply {
            text=value
            textSize=15f
            setPadding(0,dp(14),0,dp(3))
            body.addView(this)
        }
        fun toggle(value:String,enabled:Boolean) = CheckBox(host).apply {
            text=value
            isChecked=enabled
            body.addView(this)
        }
        fun pick(title:String, labels:List<String>, at:Int):Spinner {
            label(title)
            return FieldChoice(host,labels,at).also { body.addView(it,LinearLayout.LayoutParams(-1,-2)) }
        }
        fun adjust(title:String,lo:Int,hi:Int,now:Int):SeekBar {
            val caption=label("$title   $now%")
            return SeekBar(host).apply {
                min=lo
                max=hi
                progress=now
                setOnSeekBarChangeListener(object:SeekBar.OnSeekBarChangeListener {
                    override fun onProgressChanged(bar:SeekBar,pos:Int,user:Boolean){ caption.text="$title   $pos%" }
                    override fun onStartTrackingTouch(bar:SeekBar) {}
                    override fun onStopTrackingTouch(bar:SeekBar) {}
                })
                body.addView(this,LinearLayout.LayoutParams(-1,dp(40)))
            }
        }
        val layout=pick(str(R.string.fk_layout),profiles.map { it.name },profiles.indexOf(store.selected))
        val mode=pick(str(R.string.fk_controller_input),listOf(str(R.string.fk_automatic),str(R.string.fk_gamepad),str(R.string.fk_mouse_and_keyboard)),live.padMode.ordinal)
        val enabled=toggle(str(R.string.fk_show_touch_controls),live.padEnabled)
        val names=toggle(str(R.string.fk_show_action_labels),live.showPadNames)
        val keys=toggle(str(R.string.fk_show_button_keys_a_b_x),live.showPadKeys)
        val opacity=adjust(str(R.string.fk_button_opacity),20,100,live.padOpacity)
        val size=adjust(str(R.string.fk_layout_size),LiveSettings.PAD_SCALE_MIN,LiveSettings.PAD_SCALE_MAX,live.padScale)
        val camera=pick(str(R.string.fk_camera_controls),ControlsEngine.Camera.entries.map { it.label },live.fieldCamera.ordinal)
        label(str(R.string.fk_swipe_on_the_right_to_aim))
        val turn=adjust(str(R.string.fk_turn_speed),20,200,live.turnSensitivity)
        val reach=adjust(str(R.string.fk_turn_distance),60,150,live.turnReach)
        val curve=adjust(str(R.string.fk_turn_acceleration),100,240,live.turnCurve)
        label(str(R.string.fk_shorter_distance_needs_less_thumb_travel))
        val look=adjust(str(R.string.fk_swipe_sensitivity),20,300,live.lookSens)
        val aim=adjust(str(R.string.fk_aim_sensitivity_multiplier),20,300,live.aimSens)
        val gyro=pick(str(R.string.fk_gyro_aiming),listOf(str(R.string.fk_off),str(R.string.fk_while_aiming),str(R.string.fk_always)),live.gyroMode)
        val sensitivity=adjust(str(R.string.fk_gyro_sensitivity),20,300,live.gyroSens)
        val invert=toggle(str(R.string.fk_invert_vertical_gyro),live.gyroInvertY)
        label(str(R.string.fk_hold_b_for_seconds_to_lock))
        val haptic=pick(str(R.string.fk_haptics),listOf(str(R.string.fk_off),str(R.string.fk_light),str(R.string.fk_strong)),live.padHaptics)
        AlertDialog.Builder(host).setTitle(str(R.string.fk_controls)).setView(ScrollView(host).apply { addView(body) })
            .setNegativeButton(str(R.string.fk_cancel),null).setPositiveButton(str(R.string.fk_save)) { _,_ ->
                if (GameRemoval.gameRunning(host) || GameLibrary.current?.id!=game.id || ControlStore.changedElsewhere(host)) {
                    Toast.makeText(host,str(R.string.fk_settings_changed_open_this_screen_again),Toast.LENGTH_LONG).show()
                    return@setPositiveButton
                }
                store.select(profiles[layout.selectedItemPosition].id)
                live.padMode=PadMode.values()[mode.selectedItemPosition]
                live.padEnabled=enabled.isChecked
                live.showPadNames=names.isChecked
                live.showPadKeys=keys.isChecked
                live.padOpacity=opacity.progress
                live.padScale=size.progress
                live.fieldCamera=ControlsEngine.Camera.entries[camera.selectedItemPosition]
                live.turnSensitivity=turn.progress
                live.turnReach=reach.progress
                live.turnCurve=curve.progress
                live.lookSens=look.progress
                live.aimSens=aim.progress
                live.gyroMode=gyro.selectedItemPosition
                live.gyroSens=sensitivity.progress
                live.gyroInvertY=invert.isChecked
                live.padHaptics=haptic.selectedItemPosition
                live.controlScheme=if(store.selected.type==ControlProfile.Type.KBM) LiveSettings.SCHEME_TOUCH else LiveSettings.SCHEME_PAD
                ControlStore.save(host,store)
                live.save(host)
                refresh()
            }.show()
    }
}
