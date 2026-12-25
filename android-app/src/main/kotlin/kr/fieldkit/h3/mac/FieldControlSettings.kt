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
        }.setNegativeButton("Cancel",null).show()
    }

    fun test(host:Activity, game:GameEntry?) {
        fun launch(template:String?) {
            host.startActivity(Intent(host,FieldPadTestActivity::class.java).apply {
                putExtra("game_id",game?.id)
                putExtra("template",template)
            })
        }
        if(game!=null) launch(null) else choose(host,"Choose layout to test",::launch)
    }

    fun edit(host: Activity,game: GameEntry,refresh:()->Unit) {
        if(GameRemoval.gameRunning(host) || GameLibrary.select(host,game.id)==null) {
            Toast.makeText(host,"Close the game first.",Toast.LENGTH_SHORT).show()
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
            return Spinner(host).apply {
                adapter=ArrayAdapter(host, android.R.layout.simple_spinner_dropdown_item,labels)
                setSelection(at.coerceAtLeast(0))
                body.addView(this,LinearLayout.LayoutParams(-1,dp(48)))
            }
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
        val layout=pick("Layout",profiles.map { it.name },profiles.indexOf(store.selected))
        val mode=pick("Controller input",listOf("Automatic","Gamepad","Mouse and keyboard"),live.padMode.ordinal)
        val enabled=toggle("Show touch controls",live.padEnabled)
        val names=toggle("Show action labels",live.showPadNames)
        val keys=toggle("Show button keys · A, B, X, Y, LT, RT",live.showPadKeys)
        val opacity=adjust("Button opacity",20,100,live.padOpacity)
        val size=adjust("Layout size",LiveSettings.PAD_SCALE_MIN,LiveSettings.PAD_SCALE_MAX,live.padScale)
        val camera=pick("Camera controls",ControlsEngine.Camera.entries.map { it.label },live.fieldCamera.ordinal)
        label("Swipe on the right to aim. Drag farther to keep turning. Release or return to the center to stop.")
        val turn=adjust("Turn speed",20,200,live.turnSensitivity)
        val look=adjust("Swipe sensitivity",20,300,live.lookSens)
        val aim=adjust("Aim sensitivity multiplier",20,300,live.aimSens)
        val gyro=pick("Gyro aiming",listOf("Off","While aiming","Always"),live.gyroMode)
        val sensitivity=adjust("Gyro sensitivity",20,300,live.gyroSens)
        val invert=toggle("Invert vertical gyro",live.gyroInvertY)
        label("Hold B for 0.55 seconds to lock. Tap again to release. Change this in Edit buttons → Action → Hold to lock.")
        val haptic=pick("Haptics",listOf("Off","Light","Strong"),live.padHaptics)
        AlertDialog.Builder(host).setTitle("Controls").setView(ScrollView(host).apply { addView(body) })
            .setNegativeButton("Cancel",null).setPositiveButton("Save") { _,_ ->
                if (GameRemoval.gameRunning(host) || GameLibrary.current?.id!=game.id || ControlStore.changedElsewhere(host)) {
                    Toast.makeText(host,"Settings changed. Open this screen again.",Toast.LENGTH_LONG).show()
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
