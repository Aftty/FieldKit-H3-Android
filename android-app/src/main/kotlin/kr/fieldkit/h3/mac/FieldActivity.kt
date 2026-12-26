package kr.fieldkit.h3.mac

import android.app.Activity
import android.app.AlertDialog
import android.content.*
import android.graphics.Color
import android.graphics.Typeface
import android.graphics.drawable.GradientDrawable
import android.net.Uri
import android.os.*
import android.provider.DocumentsContract
import android.provider.Settings
import android.view.*
import android.widget.*
import java.io.File
import java.text.SimpleDateFormat
import java.util.Date
import java.util.Locale
import kotlin.concurrent.thread

/** FieldKit entry screen. Only the explicit user selection is inspected. */
class FieldActivity : Activity() {
    private val accent = Color.rgb(255,105,119)
    private val red = Color.rgb(204,25,51)
    private val white = Color.rgb(242,246,248)
    private val muted = Color.rgb(179,195,207)
    private val ink = Color.rgb(19,19,23)
    private val panel = Color.rgb(32,32,39)
    private val warn = Color.rgb(255,205,127)
    private lateinit var box:LinearLayout
    private val prefs by lazy { getSharedPreferences("fieldkit",MODE_PRIVATE) }
    // A system language change can recreate the activity while a pack is being installed.
    // A new scan waits on its worker so the launcher never sees half-installed files.
    private companion object {
        @Volatile var patchThread: Thread? = null
    }
    private var worker: Thread? = null
    private var active:GameEntry? = null
    private var message=""
    private var summary=""
    private enum class Pick { DEFAULT, FOLDER, DOWNLOAD, RESUME }
    private var pending:Pick?=null
    private var selected:File?=null
    private var inspection:FieldCheck.Result?=null
    private var foreground=false
    private var page=FieldPage.HOME
    private var driverNote=""
    // A spinner can have a new selection before Android delivers onItemSelected.
    private var flushGraphics: (() -> Unit)? = null
    private lateinit var shell:FieldShell
    private lateinit var scroll:ScrollView
    private var access=false
    private val appVersion by lazy { packageManager.getPackageInfo(packageName,0).versionName.orEmpty() }
    private fun dp(n:Int)=(resources.displayMetrics.density*n+.5f).toInt()
    private fun shape(c:Int,r:Int)=GradientDrawable().apply {
        setColor(c)
        cornerRadius=dp(r).toFloat()
    }
    private fun add(parent:LinearLayout,view:View,margin:Int) {
        parent.addView(view, LinearLayout.LayoutParams(-1,-2).apply { topMargin=dp(margin) })
    }
    private fun text(parent:LinearLayout,str:String,size:Int,color:Int=white,top:Int=0,bold:Boolean=false) {
        add(parent,TextView(this).apply {
            text=str
            textSize=size.toFloat()
            setTextColor(color)
            setLineSpacing(dp(2).toFloat(),1f)
            if(bold) typeface=Typeface.DEFAULT_BOLD
        },top)
    }
    private fun button(title:String,primary:Boolean=false,action:()->Unit) {
        add(box,Button(this).apply {
            text=title
            isAllCaps=false
            setTextColor(white)
            typeface=Typeface.DEFAULT_BOLD
            textSize=16f
            minHeight=dp(52)
            background=android.graphics.drawable.RippleDrawable(
                android.content.res.ColorStateList.valueOf(0x33ffffff),shape(if(primary) red else Color.rgb(43,43,51),10),null)
            setOnClickListener { action() }
        },10)
    }
    private fun card():LinearLayout = LinearLayout(this).apply {
        orientation=LinearLayout.VERTICAL
        background=shape(panel,18)
        setPadding(dp(18),dp(18),dp(18),dp(18))
        add(box,this,16)
    }
    override fun onCreate(state: Bundle?) {
        LauncherTheme.applyOverGame(this)
        super.onCreate(state)
        L10n.load(this)
        StoreLog.init(this)
        SteamStore.load(this)
        StoreJob.load(this)
        scroll=ScrollView(this).apply {
            setBackgroundColor(ink)
            isFillViewport=true
        }
        box=LinearLayout(this).apply {
            orientation=LinearLayout.VERTICAL
            setPadding(dp(20),dp(22),dp(20),dp(28))
        }
        scroll.addView(box, FrameLayout.LayoutParams(-1,-2,Gravity.CENTER_HORIZONTAL))
        scroll.addOnLayoutChangeListener { v,_,_,_,_,_,_,_,_ ->
            val target = (v.width-v.paddingLeft-v.paddingRight).coerceIn(1,dp(740))
            if (box.layoutParams.width!=target) box.layoutParams=box.layoutParams.apply { width=target }
        }
        page=FieldPage.entries.firstOrNull { it.name==state?.getString("page") } ?: FieldPage.HOME
        shell=FieldShell(this,scroll,::go)
        setContentView(shell)
        pending=Pick.entries.firstOrNull { it.name==state?.getString("pending") }
        selected=state?.getString("selected")?.let(::File)
        documentGame=state?.getString("patchGame")
    }
    override fun onSaveInstanceState(out:Bundle) {
        out.putString("pending",pending?.name)
        out.putString("page",page.name)
        out.putString("patchGame",documentGame)
        out.putString("selected",selected?.path)
        super.onSaveInstanceState(out)
    }
    override fun onDestroy() {
        preparation?.cancel()
        login.destroy()
        if(!patchBusy) worker?.interrupt()
        super.onDestroy()
    }

    override fun onConfigurationChanged(config:android.content.res.Configuration) {
        super.onConfigurationChanged(config)
        login.turned()
    }
    override fun onPause() {
        flushGraphics?.invoke()
        foreground=false
        observe(false)
        super.onPause()
    }

    private fun steamStatus()=FieldReady(
        SteamStore.auth==SteamStore.Auth.SIGNED_IN && SteamHost.signedIn(this), SteamRuntime.installedVersion(this)!=null, SteamRuntime.busy!=null
    )

    override fun onResume() {
        super.onResume()
        foreground=true
        observe(true)
        login.update()
        if(!GameRemoval.gameRunning(this))StoreJob.resumeAfterGame(this)
        access=Environment.isExternalStorageManager()
        reconnectDownload()
        val action=pending
        pending=null
        if(!access) {
            active=null
            offer=null
            preparation?.cancel()
            preparation=null
            inspection=null
            summary=""
            if(action!=null) message=str(R.string.fk_allow_file_access_in_android_settings)
        } else if(action==null && worker==null && message.isEmpty()) {
            if(active==null) {
                val folder=selected ?: prefs.getString("folder",null)?.let(::File)
                if(folder!=null) scan(folder)
            } else {
                // The library may have changed while its Steam or settings page was open.
                val fresh=GameLibrary.find(this,active?.id)
                if(fresh==null || fresh.appDir!=active?.appDir || fresh.isNet!=active?.isNet) {
                    active=null
                    selected=null
                    inspection=null
                    summary=""
                    prefs.edit().remove("folder").remove("last").apply()
                    message=str(R.string.fk_the_installation_changed_select_the_game)
                } else {
                    active=fresh
                }
            }
        }
        draw()
        if(access && action!=null) select(action)
    }

    private fun copy(report:String) {
        getSystemService(ClipboardManager::class.java).setPrimaryClip(ClipData.newPlainText("FieldKit H3",report))
        if(Build.VERSION.SDK_INT<33) Toast.makeText(this,str(R.string.fk_copied_to_clipboard),Toast.LENGTH_SHORT).show()
    }

    private fun showDifferences(check:FieldCheck.Result) {
        val report=check.report()
        AlertDialog.Builder(this).setTitle(str(R.string.fk_compared_with_build, FieldCheck.BUILD))
            .setMessage(report).setPositiveButton(str(R.string.fk_close),null)
            .setNeutralButton(str(R.string.fk_copy_list)){ _,_ -> copy(report) }.show()
    }

    private val login by lazy { SignInUi(this,UiKit(this,oncePerPress=true)) }
    private var preparation:StorePrep?=null
    private var offer:SteamStore.Prepared?=null
    private var transferNote=""
    private var transferTitle:TextView?=null
    private var transferProgress:TextView?=null
    private var transferBar:ProgressBar?=null
    private fun job()=StoreJob.find("steam",FieldCheck.ID)
    private fun owned()=SteamStore.games.firstOrNull { it.appId==FieldDepot.APP_ID }
    private fun gib(n:Long)="%.2f GiB".format(Locale.US,n/1073741824.0)
    private fun installed()=GameLibrary.load(this).lastOrNull {
        !it.isNet && it.installedBy=="steam" && it.storeAppId==FieldCheck.ID && File(it.appDir).isDirectory
    }
    private val handler=Handler(Looper.getMainLooper())
    private val redraw=Runnable {
        if(foreground && !isFinishing && !isDestroyed) {
            login.update()
            reconnectDownload()
            draw()
        }
    }
    private val refresh:()->Unit = {
        if(!handler.hasCallbacks(redraw))handler.postDelayed(redraw,80)
    }
    // Thousands of chunk events can arrive on worker threads. Queue one UI update at most.
    private val progressQueued=java.util.concurrent.atomic.AtomicBoolean()
    private val progress=Runnable {
        progressQueued.set(false)
        if(foreground && transferProgress!=null) updateTransfer()
    }
    private val tick:()->Unit = {
        if(progressQueued.compareAndSet(false,true) && !handler.postDelayed(progress,250)) progressQueued.set(false)
    }
    private fun observe(on:Boolean) {
        val callback=refresh.takeIf { on }
        SteamStore.onChange=callback
        SteamRuntime.onChange=callback
        StoreJob.onChange=callback
        StoreJob.onLibraryChanged=callback
        StoreJob.onProgress=tick.takeIf { on }
        if(!on) {
            handler.removeCallbacksAndMessages(null)
            progressQueued.set(false)
        }
    }

    private fun reconnectDownload() {
        if(!access || worker!=null || job()!=null) return
        val expected=prefs.getString("download",null) ?: return
        val game=installed()?.takeIf { it.appDir==expected } ?: return
        prefs.edit().remove("download").apply()
        transferNote=""
        page=FieldPage.HOME
        scan(File(game.appDir))
    }

    private fun transferCard(parent:LinearLayout) {
        transferTitle=TextView(this).apply {
            textSize=17f
            typeface=Typeface.DEFAULT_BOLD
            setTextColor(white)
            add(parent,this,8)
        }
        transferBar=ProgressBar(this,null,android.R.attr.progressBarStyleHorizontal).apply {
            max=1000
            progressTintList=android.content.res.ColorStateList.valueOf(accent)
            indeterminateTintList=progressTintList
            add(parent,this,8)
        }
        transferProgress=TextView(this).apply {
            textSize=14f
            setTextColor(muted)
            setLineSpacing(dp(3).toFloat(),1f)
            add(parent,this,6)
        }
        updateTransfer()
    }

    private fun updateTransfer() {
        val j=job() ?: return
        val checking=j.phase==StoreDownload.PHASE_ADOPT
        val verifying=j.phase==StoreDownload.PHASE_VERIFY
        val total=if(checking) j.checkTotal else j.total
        val done=if(checking) j.checkDone else j.done
        val left=(total-done).coerceAtLeast(0L)
        val state=j.state
        val running=state==StoreJob.State.RUNNING && !j.stopping && !j.waitWifi
        val phase=when {
            j.stopping -> str(R.string.fk_pausing)
            j.waitWifi -> str(R.string.fk_waiting_for_wi_fi)
            state==StoreJob.State.FAILED -> str(R.string.fk_installation_stopped)
            state==StoreJob.State.PAUSED -> str(R.string.fk_paused)
            state==StoreJob.State.QUEUED -> str(R.string.fk_queued)
            state==StoreJob.State.PREPARING -> str(R.string.fk_checking_file_list)
            checking -> str(R.string.fk_checking_existing_files)
            verifying -> str(R.string.fk_verifying_files)
            j.note!=null -> str(R.string.fk_waiting_for_steam)
            else -> str(R.string.fk_downloading_for_macos)
        }
        val measured=total>0 && state!=StoreJob.State.PREPARING
        val pct=if(measured) (done*100.0/total).coerceIn(0.0,if(left>0)99.9 else 100.0) else 0.0
        transferTitle?.text=if(measured) "%s   ·   %.1f%%".format(Locale.US,phase,pct) else phase
        transferBar?.apply {
            isIndeterminate=!measured && (running || state==StoreJob.State.PREPARING)
            progress=(pct*10).toInt()
        }
        transferProgress?.text=buildList {
            if(measured) add(when {
                checking -> str(R.string.fk_files, done, total)
                verifying -> str(R.string.fk_verified, gib(done), gib(total))
                else -> str(R.string.fk_download_left, gib(done), gib(total), gib(left))
            })
            when {
                j.waitWifi -> add(str(R.string.fk_resumes_automatically_on_unmetered_wi_fi))
                state==StoreJob.State.FAILED -> add(j.issue.help)
                state==StoreJob.State.PAUSED && j.retryAt>System.currentTimeMillis() ->
                    add(str(R.string.fk_retry_time, SimpleDateFormat("HH:mm",Locale.US).format(Date(j.retryAt))))
                state==StoreJob.State.PAUSED -> add(str(R.string.fk_downloaded_files_will_be_kept))
                running && !checking && !verifying && j.note==null && left>0 -> {
                    val speed=j.speed
                    val network=j.payloadSpeed
                    if(speed>0) {
                        val rate=str(R.string.fk_install_f_mib_s).format(Locale.US,speed/1048576.0)
                        add(if(network>0) str(R.string.fk_network_f_mib_s).format(Locale.US,network/1048576.0)+rate else rate)
                        add(str(R.string.fk_left_plus_verification, TransferRate.estimate(left,speed)))
                    } else add(str(R.string.fk_measuring_speed))
                }
            }
        }.joinToString("\n")
    }

    private fun steamControls(game:GameEntry?) {
        val steam=steamStatus()
        val j=job()
        val status=card()
        text(status,str(R.string.fk_installation),16,white,0,true)
        fun step(number:Int,label:String,value:String,done:Boolean) {
            text(status,"${if(done)"✓" else "0$number"}    $label    ·    $value",14,if(done)white else warn,8)
        }
        step(1,str(R.string.fk_account),if(steam.account) str(R.string.fk_login_saved_detail) else when(SteamStore.auth) {
            SteamStore.Auth.WAIT_APP -> str(R.string.fk_waiting_for_steam_guard_approval)
            SteamStore.Auth.NEED_CODE -> str(R.string.fk_enter_your_steam_guard_code)
            SteamStore.Auth.QR -> str(R.string.fk_scan_the_qr_code_with_steam)
            SteamStore.Auth.BUSY -> str(R.string.fk_signing_in)
            else -> str(R.string.fk_sign_in)
        },steam.account)
        step(2,str(R.string.fk_client),when {
            steam.busy -> str(R.string.fk_checking)
            steam.client -> str(R.string.fk_installed)
            else -> str(R.string.fk_download_required)
        },steam.client && !steam.busy)
        val local=game!=null && !game.isNet && j==null
        step(3,str(R.string.fk_game_files),when {
            local -> str(R.string.fk_on_device)
            j?.state==StoreJob.State.PAUSED -> str(R.string.fk_paused)
            j?.state==StoreJob.State.FAILED -> str(R.string.fk_check_download_details)
            j!=null -> str(R.string.fk_installing)
            !steam.account -> str(R.string.fk_sign_in_to_check_ownership)
            SteamStore.refreshing -> str(R.string.fk_checking_ownership)
            owned()!=null -> str(R.string.fk_in_library)
            else -> str(R.string.fk_check_ownership)
        },local)
        if(!steam.account) {
            text(status,str(R.string.fk_only_approve_sign_ins_you_requested),14,muted,10)
            if(SteamStore.auth==SteamStore.Auth.SIGNED_OUT) {
                button(str(R.string.fk_sign_in_with_steam),true){login.open()}
                button(str(R.string.fk_scan_qr_on_another_device)){login.openSteamQr()}
            } else button(str(R.string.fk_continue_steam_sign_in),true){login.open()}
        }
        if(SteamRuntime.busy!=null) {
            text(status,SteamRuntime.busy.orEmpty()+"   ${(SteamRuntime.progress*100).toInt()}%",14,accent,6)
        } else {
            if(SteamRuntime.lastError!=null) text(status,str(R.string.fk_could_not_download_or_verify_the),14,warn,6)
            if(!steam.client || SteamRuntime.newer(this)!=null) {
                button(if(steam.client)str(R.string.fk_update_steam_client) else str(R.string.fk_download_steam_client_about_mb),steam.account) {
                    if(!GameRemoval.gameRunning(this)) SteamRuntime.download(this) else note(str(R.string.fk_close_the_game_before_downloading))
                }
            } else button(str(R.string.fk_check_for_client_updates)) {
                SteamRuntime.check(this) { runOnUiThread {
                    if(foreground && SteamRuntime.lastError==null && SteamRuntime.newer(this)==null) note(str(R.string.fk_steam_client_is_up_to_date))
                } }
            }
        }
        if(steam.account && !SteamStore.refreshing && preparation==null && offer==null &&
            (j==null || j.state in setOf(StoreJob.State.FAILED,StoreJob.State.PAUSED))) {
            button(str(R.string.fk_sign_out_of_steam)) {
                confirm(str(R.string.fk_sign_out_of_steam),str(R.string.fk_remove_saved_sign_in_details_from),str(R.string.fk_sign_out)) {
                    if(!GameRemoval.gameRunning(this) && !SteamStore.refreshing && job()?.let { it.state!=StoreJob.State.PAUSED && it.state!=StoreJob.State.FAILED }!=true) {
                        SteamStore.signOut(this)
                        transferNote=""
                    } else note(str(R.string.fk_close_the_game_and_stop_downloads))
                }
            }
        }

        if(game!=null && !game.isNet && j==null && preparation==null && offer==null)return
        val panel=card()
        text(panel,str(R.string.fk_install_on_device),18,white,0,true)
        if(transferNote.isNotEmpty())text(panel,transferNote,14,warn,6)
        val p=offer
        when {
            j!=null -> {
                transferCard(panel)
                if(!j.stopping) {
                    if(j.state==StoreJob.State.PAUSED || j.state==StoreJob.State.FAILED) {
                        if(steam.account) button(str(R.string.fk_resume_download),true) {select(Pick.RESUME)}
                        button(str(R.string.fk_remove_from_queue)){
                            confirm(str(R.string.fk_stop_download),str(R.string.fk_this_clears_the_resume_record_and),str(R.string.fk_remove)){
                                if(job()===j && (j.state==StoreJob.State.PAUSED || j.state==StoreJob.State.FAILED)){
                                    StoreJob.discard(this,j,deleteFiles=false)
                                    prefs.edit().remove("download").apply()
                                }
                            }
                        }
                    } else button(str(R.string.fk_pause_download)){ StoreJob.pause(this,j) }
                }
            }
            preparation!=null -> {
                text(panel,str(R.string.fk_checking_the_macos_executable_and_disk),14,accent,6)
                button(str(R.string.fk_cancel_check)){preparation?.cancel(); preparation=null; draw()}
            }
            p!=null -> {
                val free=steamFreeBytes(p.plan.dest)
                val missing=p.storage.shortage(free)
                text(panel,str(R.string.fk_steam_macos_arm64_files, p.plan.files.size),14,accent,6)
                text(panel,str(R.string.fk_download_summary, gib(p.plan.bytes), gib(p.remaining), gib(p.storage.room), gib(free), p.plan.dest.name),14,muted,6)
                if(missing==0L) button(str(R.string.fk_install_over_wi_fi),true){startDownload(p)}
                else {
                    text(panel,str(R.string.fk_free_at_least_mib_more_to, (missing-1)/1048576+1),14,warn,6)
                    button(str(R.string.fk_storage_settings)) {
                        runCatching { startActivity(Intent(Settings.ACTION_INTERNAL_STORAGE_SETTINGS)) }
                            .onFailure { note(str(R.string.fk_open_storage_in_android_settings)) }
                    }
                    button(str(R.string.fk_recheck_space)){draw()}
                }
                button(str(R.string.fk_cancel)){offer=null;draw()}
            }
            else -> {
                text(panel,str(R.string.fk_the_macos_game_needs_about_gib),14,muted,6)
                val saved=if(access)installed() else null
                if(saved!=null) button(str(R.string.fk_connect_installed_game),true){scan(File(saved.appDir))}
                else if(!steam.account) text(panel,str(R.string.fk_sign_in_to_download_the_game),14,muted,6)
                else if(SteamStore.refreshing) text(panel,str(R.string.fk_checking_your_steam_library),14,accent,6)
                else {
                    if(owned()!=null) button(str(R.string.fk_check_download_size),true){select(Pick.DOWNLOAD)}
                    else if(SteamStore.error!=null || SteamStore.updatedAt>0)
                        text(panel,str(R.string.fk_could_not_verify_access_to_the),14,warn,6)
                    button(str(R.string.fk_refresh_ownership)){SteamStore.refresh(this)}
                }
            }
        }
    }

    private fun prepareDownload() {
        val game=owned() ?: return
        val parent=File(Environment.getExternalStoragePublicDirectory(Environment.DIRECTORY_DOWNLOADS),"FieldKit/Steam")
        if(!steamStatus().account || preparation!=null || job()!=null || installed()!=null)return
        if(!parent.isDirectory && !parent.mkdirs()) return note(str(R.string.fk_cannot_create_the_download_folder))
        if(SteamDownload.depotsOf(game).first.none { it.depot.id==FieldDepot.MAC_ID })
            return note(str(R.string.fk_could_not_find_the_macos_game))
        val req=StorePrep()
        preparation=req
        transferNote=""
        draw()
        SteamStore.prepare(this,game,parent,req,SteamSession.PUBLIC) { ready,_ ->
            runOnUiThread {
                if(isDestroyed || isFinishing || preparation!==req)return@runOnUiThread
                preparation=null
                if(ready==null || ready.exe?.info?.hasArm64!=true || ready.wrapper!=null ||
                    ready.plan.dest.canonicalFile.parentFile!=parent.canonicalFile) {
                    transferNote=str(R.string.fk_could_not_verify_the_macos_files)
                } else offer=ready
                if(foreground)draw()
            }
        }
    }
    private fun startDownload(p:SteamStore.Prepared) {
        if(active?.isNet==false)return note(str(R.string.fk_a_game_is_already_connected))
        if(offer!==p || job()!=null || !steamStatus().account || !Environment.isExternalStorageManager())return
        val app=FieldDepot.appPath(p.plan.files.associate { it.path to it.size }) ?: return
        if(p.storage.shortage(steamFreeBytes(p.plan.dest))>0L) {
            draw()
            return note(str(R.string.fk_free_more_space_before_installing))
        }
        if(StoreNet.metered(this)!=false)return note(str(R.string.fk_connect_to_unmetered_wi_fi))
        val dest=File(p.plan.dest,app)
        if(dest.exists() && p.remaining>0L) return note(str(R.string.fk_this_folder_contains_a_game_connect))
        StoreNet.setAllowMobile(this,false)
        prefs.edit().putString("download",dest.absolutePath).apply()
        offer=null
        SteamStore.start(this,p)
        if(Build.VERSION.SDK_INT>=33 && checkSelfPermission(android.Manifest.permission.POST_NOTIFICATIONS)!=android.content.pm.PackageManager.PERMISSION_GRANTED)
            requestPermissions(arrayOf(android.Manifest.permission.POST_NOTIFICATIONS),83)
        draw()
    }
    private fun note(s:String) { Toast.makeText(this,s,Toast.LENGTH_LONG).show() }
    private fun confirm(title:String,message:String,ok:String,action:()->Unit) {
        AlertDialog.Builder(this).setTitle(title).setMessage(message).setNegativeButton(str(R.string.fk_cancel),null)
            .setPositiveButton(ok){_,_->action()}.show()
    }

    private fun go(next:FieldPage) {
        if (worker!=null) return
        page=next
        scroll.scrollTo(0,0)
        draw()
    }

    @Suppress("DEPRECATION")
    @Deprecated("Deprecated in Java")
    override fun onBackPressed() {
        if(DropDown.close() || Sheet.close())return
        if(worker!=null) return note(str(R.string.fk_wait_for_this_task_to_finish))
        if(page!=FieldPage.HOME)go(FieldPage.HOME) else super.onBackPressed()
    }

    private fun draw() {
        flushGraphics?.invoke()
        flushGraphics=null
        shell.mark(page)
        box.removeAllViews()
        transferBar=null
        transferTitle=null
        transferProgress=null
        val game=active
        if(worker!=null) {
            val progress=card()
            text(progress,if(patchBusy) patchStatus else str(R.string.fk_verifying_game_files),17,white,0,true)
            add(progress,ProgressBar(this,null,android.R.attr.progressBarStyleHorizontal).apply {isIndeterminate=true},12)
            return
        }
        if(page!=FieldPage.HOME) {
            text(box,"FIELDKIT    /    H3     •     $appVersion",11,muted,0,true)
            val title=when(page){
                FieldPage.STORE -> str(R.string.fk_steam)
                FieldPage.INPUT -> str(R.string.fk_touch_and_controller)
                FieldPage.GPU -> str(R.string.fk_graphics)
                FieldPage.SETTINGS -> str(R.string.fk_settings)
                else -> str(R.string.fk_session_status)
            }
            text(box,title,24,white,4,true)
        }
        when(page) {
            FieldPage.HOME -> home(game)
            FieldPage.STORE -> steamControls(game)
            FieldPage.INPUT -> inputs(game)
            FieldPage.GPU -> graphicsPage(game)
            FieldPage.LOG -> logPage(game)
            FieldPage.SETTINGS -> settingsPage(game)
        }
    }

    private fun home(game:GameEntry?) {
        val steam=steamStatus()
        val check=inspection
        val title=FieldCover(this).apply {
            setPadding(dp(21),dp(16),dp(10),dp(18))
        }
        text(title,"FIELDKIT  /  H3   •   $appVersion",11,accent,0,true)
        title.addView(TextView(this).apply {
            text="HITMAN"
            letterSpacing=.1f
            typeface=Typeface.create("sans-serif-black",Typeface.NORMAL)
            textSize=if(resources.configuration.screenWidthDp<420) 30f else 39f
            setTextColor(white)
            setSingleLine()
        })
        text(title,"WORLD OF ASSASSINATION",11,white,1,true)
        add(box,title,0)
        if(job()!=null) transferCard(box)
        val info=LinearLayout(this).apply {
            orientation=LinearLayout.HORIZONTAL
            setPadding(0,dp(14),0,dp(6))
        }
        fun status(name:String,value:String,link:FieldPage) {
            val column=LinearLayout(this).apply {
                orientation=LinearLayout.VERTICAL
                setPadding(dp(9),0,dp(4),0)
                minimumHeight=dp(46)
                setOnClickListener { go(link) }
            }
            text(column,name,11,muted)
            text(column,value,14,white,3,true)
            info.addView(column,LinearLayout.LayoutParams(0,-2,1f))
        }
        status(str(R.string.fk_steam),if(steam.account) str(R.string.fk_connected) else str(R.string.fk_sign_in),FieldPage.STORE)
        status(str(R.string.fk_game_files),when { job()!=null -> str(R.string.fk_installing); game==null -> str(R.string.fk_set_up); else -> str(R.string.fk_on_device) },FieldPage.STORE)
        status(str(R.string.fk_client),if(steam.client) str(R.string.fk_installed) else str(R.string.fk_set_up),FieldPage.STORE)
        add(box,info,4)
        if(message.isNotBlank()) text(card(),message,14,warn)
        when {
            job()!=null -> button(str(R.string.fk_manage_download),true){go(FieldPage.STORE)}
            steam.next!=FieldReady.Next.LAUNCH -> button(if(steam.account) str(R.string.fk_set_up_steam) else str(R.string.fk_sign_in_to_steam),true){go(FieldPage.STORE)}
            game==null -> button(str(R.string.fk_download_from_steam),true){go(FieldPage.STORE)}
            patchProblem || patch(game).state()==FieldPatch.State.RECOVER ->
                button(str(R.string.fk_check_korean_patch_recovery),true){go(FieldPage.SETTINGS)}
            else -> button(str(R.string.fk_start_game),true){scan(File(game.appDir),true)}
        }
        if(summary.isNotBlank()) text(box,summary,13,muted,14)
        if(check?.differences?.isNotEmpty()==true) button(str(R.string.fk_file_differences)){showDifferences(check)}
        if(game!=null) button(str(R.string.fk_verify_files)){scan(File(game.appDir))}
        if(job()==null) {
            if(game==null) text(box,str(R.string.fk_already_have_the_macos_game_select),14,muted,20)
            button(if(game==null) str(R.string.fk_choose_game_folder) else str(R.string.fk_change_game_folder)){select(Pick.FOLDER)}
            if(game==null) button(str(R.string.fk_find_in_downloads)){select(Pick.DEFAULT)}
        }
    }

    private fun inputs(game:GameEntry?) {
        val card=card()
        if(game!=null && !GameRemoval.gameRunning(this) && GameLibrary.select(this,game.id)!=null) {
            val live=LiveSettings.load(this)
            text(card,ControlStore.load(this).selected.name,18,white,0,true)
            text(card,str(R.string.fk_pad_appearance, live.padOpacity, live.padScale)+
                listOf(str(R.string.fk_off),str(R.string.fk_while_aiming),str(R.string.fk_always))[live.gyroMode],14,muted,6)
            if(!live.padEnabled)text(card,str(R.string.fk_on_screen_controls_are_hidden),14,warn,6)
            text(card,str(R.string.fk_labels_keys, if(live.showPadNames)str(R.string.fk_on) else str(R.string.fk_off), if(live.showPadKeys)str(R.string.fk_on) else str(R.string.fk_off)),14,muted,5)
            button(str(R.string.fk_layout_and_sensitivity),true){FieldControlSettings.edit(this,game){draw()}}
            button(str(R.string.fk_edit_buttons)){
                if(GameRemoval.gameRunning(this))note(str(R.string.fk_close_the_game_before_editing))
                else startActivity(Intent(this,LayoutEditActivity::class.java).putExtra(LayoutEditActivity.EXTRA_GAME_ID,game.id))
            }
        } else {
            text(card,str(R.string.fk_preview),18,white,0,true)
            if(game==null && !GameRemoval.gameRunning(this)) {
                text(card,str(R.string.fk_you_can_edit_the_layout_during),14,muted,6)
                button(str(R.string.fk_edit_buttons)){
                    FieldControlSettings.choose(this,str(R.string.fk_choose_layout)) { id ->
                        startActivity(Intent(this,LayoutEditActivity::class.java).putExtra(LayoutEditActivity.EXTRA_DRAFT,id))
                    }
                }
            } else text(card,str(R.string.fk_close_the_game_to_edit_controls),14,muted,6)
        }
        button(str(R.string.fk_test_controls),game==null){
            if(GameRemoval.gameRunning(this))note(str(R.string.fk_close_the_game_before_testing)) else FieldControlSettings.test(this,game)
        }
        val tips=card()
        text(tips,str(R.string.fk_touch_controls),16,accent,0,true)
        text(tips,str(R.string.fk_move_with_the_left_stick_and),14,white,8)
        text(tips,str(R.string.fk_tap_the_hand_to_switch_to),14,muted,8)
    }

    private fun graphicsPage(game:GameEntry?) {
        if(game==null) { text(card(),str(R.string.fk_connect_the_game_first),15); return }
        if(GameRemoval.gameRunning(this)) { text(card(),str(R.string.fk_close_the_game_to_change_graphics),15); return }
        GameLibrary.select(this,game.id) ?: return
        val setup=GameSetup(this,game).apply { load() }
        val settings=setup.prefs()
        val live=setup.live
        val content=card()
        fun choice(title:String,items:List<String>,initial:Int):FieldChoice {
            text(content,title,14,muted,12,true)
            return FieldChoice(this,items,initial).also { add(content,it,6) }
        }
        val sizes=GameActivity.RESOLUTIONS
        val rates=live.fieldFpsChoices()
        text(content,str(R.string.fk_graphics_presets),18,white,0,true)
        text(content,str(R.string.fk_graphics_auto_save),14,muted,5)
        val grid = GridLayout(this).apply { columnCount=2 }
        add(content,grid,12)
        val sustained=TextView(this).apply { setTextColor(muted); textSize=14f }
        add(content,sustained,6)
        val size=choice(str(R.string.fk_resolution),sizes.map{"${it.second} × ${it.third}"},sizes.indexOfFirst{it.third==setup.renderHeight})
        val fps=choice(str(R.string.fk_frame_limit),rates.map{if(it==0)str(R.string.fk_off) else "$it FPS"},rates.indexOf(live.fpsLimit))
        val floor=choice(str(R.string.fk_adaptive_resolution_minimum),listOf(str(R.string.fk_off)),0)
        val info=TextView(this).apply { setTextColor(muted); textSize=14f }
        add(content,info,4)
        val shortcuts = FieldPreset.entries.associateWith { preset ->
            Button(this).apply {
                isAllCaps=false
                textSize=14f
                text="${preset.label}\n${preset.height}p  ·  ${preset.fps} FPS"
                setPadding(dp(4),dp(8),dp(4),dp(8))
                minHeight=dp(68)
                grid.addView(this,GridLayout.LayoutParams().apply {
                    val span=if(preset==FieldPreset.SUSTAINED) 2 else 1
                    columnSpec=GridLayout.spec(GridLayout.UNDEFINED,span,1f)
                    width=0
                    setMargins(dp(3),dp(3),dp(3),dp(3))
                })
            }
        }
        val sides=listOf(-1,0,1024,512,256)
        val side=choice(str(R.string.fk_texture_limit),listOf(str(R.string.fk_automatic),str(R.string.fk_original),"1024 px","512 px","256 px"),
            sides.indexOf(settings.getInt(LogStorage.KEY_TEXTURE_MAX,-1)))
        val saved=GpuTrial.read(settings.getString(GpuTrial.KEY,null),settings.getBoolean(GpuTrial.OLD_TIMING,false))
        val trial=choice(str(R.string.fk_gpu_comparison_experimental),GpuTrial.entries.map { it.label },saved.ordinal)
        val warning=TextView(this).apply { text=saved.hint; setTextColor(muted); textSize=14f }
        add(content,warning,6)
        text(content,str(R.string.fk_apply_baseline_a_resets_all_comparisons),14,muted,8)
        var options=emptyList<Int>()
        var preferred=live.adaptiveFloor
        fun refreshChoices() {
            val height=sizes[size.selectedItemPosition].third
            val selected=FieldPreset.match(height,rates[fps.selectedItemPosition])
            sustained.visibility=if(selected==FieldPreset.SUSTAINED) View.VISIBLE else View.GONE
            sustained.text=str(R.string.fk_sustained_hint)
            for ((preset,btn) in shortcuts) {
                btn.isSelected=preset==selected
                btn.setTextColor(if(btn.isSelected) white else muted)
                btn.background=android.graphics.drawable.RippleDrawable(android.content.res.ColorStateList.valueOf(0x33ffffff),
                    shape(if(btn.isSelected) red else Color.rgb(48,48,59),12),null)
            }
            val comparison=GpuTrial.entries[trial.selectedItemPosition]
            warning.text=if(comparison==GpuTrial.TIMERFD && rates[fps.selectedItemPosition]!=60)
                str(R.string.fk_timerfd_inactive) else comparison.hint
            val canScale=live.aspectMode==LiveSettings.ASPECT_16_9 && live.frameGen==0
            val next=if(canScale && comparison==GpuTrial.BASE) FieldAdaptive.floors(height) else listOf(0)
            if(next!=options) {
                if(options.size>1) preferred=options.getOrNull(floor.selectedItemPosition) ?: 0
                options=next
                floor.setItems(options.map { if(it==0) str(R.string.fk_off_fixed_resolution) else "${it}p" },
                    options.indexOf(preferred))
                floor.isEnabled=options.size>1
            }
            if(comparison!=GpuTrial.BASE) preferred=0
            info.text=when {
                comparison!=GpuTrial.BASE -> str(R.string.fk_fixed_during_comparison)
                !canScale -> str(R.string.fk_for_adaptive_resolution_use_and_turn)
                !floor.isEnabled -> str(R.string.fk_adaptive_resolution_is_available_at_p)
                else -> str(R.string.fk_under_sustained_load_fieldkit_can_request)
            }
        }
        fun selection(save: GpuTrial.Save) = GraphicsSelection(
            sizes[size.selectedItemPosition].third, sides[side.selectedItemPosition],
            GpuTrial.entries[trial.selectedItemPosition].settings(save,rates[fps.selectedItemPosition],
                options.getOrNull(floor.selectedItemPosition) ?: 0,live.frameGen))
        refreshChoices()
        val editor=GraphicsSelection.Editor(selection(GpuTrial.Save.CURRENT)) { change ->
            if(GameRemoval.gameRunning(this) || active?.id!=game.id || GameLibrary.current?.id!=game.id) {
                note(str(R.string.fk_close_the_game_and_try_again))
                return@Editor false
            }
            val selected=change.options
            live.setFieldFps(selected.fps)
            live.adaptiveFloor=selected.floor
            live.frameGen=selected.frameGen
            live.thermalGuard=true
            val ok=live.saveGame(this) && settings.edit()
                .putInt(LogStorage.KEY_RENDER_HEIGHT,change.height)
                .putInt(LogStorage.KEY_TEXTURE_MAX,change.textureMax)
                .putString(GpuTrial.KEY,selected.trial.name)
                .remove(GpuTrial.OLD_TIMING).remove("fieldkit_render").commit()
            if(!ok) note(str(R.string.fk_graphics_save_failed))
            ok
        }
        var updating=false
        fun applySelection(preset:FieldPreset?=null, save:GpuTrial.Save?=null) {
            if(updating || !content.isAttachedToWindow) return
            updating=true
            try {
                if(preset!=null) {
                    size.setSelection(sizes.indexOfFirst { it.third==preset.height })
                    fps.setSelection(rates.indexOf(preset.fps))
                }
                refreshChoices()
                if(!editor.save(selection(save ?: GpuTrial.Save.CURRENT),explicit=save!=null)) return
                if(save==null) return
                // Rebuilding after a baseline reset must not re-save the old widgets.
                flushGraphics=null
                draw()
                note(str(when(save) {
                    GpuTrial.Save.CURRENT -> R.string.fk_settings_saved
                    GpuTrial.Save.BASELINE -> R.string.fk_baseline_a_saved
                    GpuTrial.Save.BASELINE_60 -> R.string.fk_baseline_60_saved
                }))
            } finally {
                updating=false
            }
        }
        for((preset,btn) in shortcuts) btn.setOnClickListener { applySelection(preset) }
        val changes=object:AdapterView.OnItemSelectedListener {
            override fun onNothingSelected(parent:AdapterView<*>?) {}
            override fun onItemSelected(parent:AdapterView<*>?,v:View?,pos:Int,id:Long) = applySelection()
        }
        for(choice in listOf(size,fps,floor,side,trial)) choice.onItemSelectedListener=changes
        flushGraphics={ applySelection() }
        button(str(R.string.fk_save_settings),true){ applySelection(save=GpuTrial.Save.CURRENT) }
        button(str(R.string.fk_apply_baseline_a)){ applySelection(save=GpuTrial.Save.BASELINE) }
        button(str(R.string.fk_apply_baseline_60)){ applySelection(save=GpuTrial.Save.BASELINE_60) }
        text(box,str(R.string.fk_baseline_60_hint),14,muted,6)
        text(box,str(R.string.fk_vulkan_driver),18,white,24,true)
        if(driverNote.isNotBlank())text(box,driverNote,14,warn,8)
        val drivers=listOf(null)+DriverStore.list(this)
        drivers.forEach { driver ->
            val selected=(driver?.id ?: DriverStore.SYSTEM_ID)==setup.driverId
            button((if(selected)"✓  " else "")+(driver?.name ?: str(R.string.fk_system_driver))){setDriver(game,driver)}
        }
        button(str(R.string.fk_import_driver_zip)){
            startActivityForResult(Intent(Intent.ACTION_OPEN_DOCUMENT).apply {
                addCategory(Intent.CATEGORY_OPENABLE)
                type="*/*"
                putExtra(Intent.EXTRA_MIME_TYPES,arrayOf("application/zip","application/x-zip-compressed","application/octet-stream"))
            },84)
        }
    }

    private var documentGame:String?=null
    private fun settingsPage(game:GameEntry?) {
        val languages=listOf(str(R.string.fk_auto), "한국어", "English")
        val current=L10n.choice(this)
        val panel=card()
        text(panel,str(R.string.fk_app_language),18,white,0,true)
        text(panel,str(R.string.fk_automatic_follows_the_primary_phone_language),14,muted,6)
        val suffix=if(current==FieldLanguage.AUTO) {
            if(L10n.language=="ko") "  ·  한국어" else "  ·  English"
        } else ""
        button(languages[current.ordinal]+suffix) {
            AlertDialog.Builder(this).setTitle(str(R.string.fk_app_language))
                .setSingleChoiceItems(languages.toTypedArray(),current.ordinal) { dialog, index ->
                    dialog.dismiss()
                    if (current != FieldLanguage.entries[index]) {
                        L10n.select(this,FieldLanguage.entries[index])
                        recreate()
                    }
                }.setNegativeButton(str(R.string.fk_cancel),null).show()
        }
        koreanPage(game)
    }

    private fun canPatch(game:GameEntry) = !game.isNet && worker==null && patchThread?.isAlive!=true && active?.id==game.id &&
        active?.appDir==game.appDir && Environment.isExternalStorageManager() &&
        job()==null && preparation==null && offer==null && !GameRemoval.gameRunning(this)

    private fun selectPatchFolder(game:GameEntry) {
        documentGame=game.id
        runCatching { startActivityForResult(Intent(Intent.ACTION_OPEN_DOCUMENT_TREE),87) }
            .onFailure { note(str(R.string.fk_the_folder_picker_is_unavailable)) }
    }

    private val converter by lazy { FieldConverter(File(applicationInfo.nativeLibraryDir,"libfieldkitko.so"),cacheDir) }
    private var patchStatus=""
    private var patchBusy=false
    private var patchNote=""
    private var patchProblem=false
    private fun patch(game:GameEntry)=FieldPatch.forGame(File(game.appDir),GameLibrary.gameDir(this,game.id))
    private fun changePatch(game:GameEntry,source:File?) {
        if(!canPatch(game))return note(str(R.string.fk_close_the_game_and_finish_downloads))
        if (source!=null) {
            val insideGame=runCatching {
                source.canonicalFile.toPath().startsWith(File(game.appDir).canonicalFile.toPath())
            }.getOrElse { return note(str(R.string.fk_choose_a_patch_folder_on_this)) }
            if (insideGame) return note(str(R.string.fk_choose_a_patch_folder_outside_the))
        }
        val direct=source!=null && !File(source,"fieldkit-ko.tsv").isFile
        confirm(if(source==null)str(R.string.fk_restore_original_game_files) else if(direct)str(R.string.fk_convert_and_apply_korean_patch) else str(R.string.fk_apply_korean_patch),
            if(source==null)str(R.string.fk_fieldkit_will_check_the_files_it)
            else if(direct) str(R.string.fk_select_a_trusted_standard_patch_folder)
            else str(R.string.fk_use_a_trusted_pack_made_for),
            if(source==null)str(R.string.fk_restore_original) else str(R.string.fk_apply)) {
            if (!canPatch(game)) return@confirm note(str(R.string.fk_try_again_after_closing_the_game))
            val installer=patch(game)
            patchStatus=if(direct)str(R.string.fk_reading_the_korean_patch_folder) else str(R.string.fk_processing_korean_patch)
            patchBusy=true
            patchNote=""
            worker=thread(start=false,name="fieldkit-ko") {
                val result=runCatching {
                    if(source!=null && direct) {
                        converter.convert(File(game.appDir),source,installer) { status ->
                            runOnUiThread {
                                if(!isFinishing && !isDestroyed && patchBusy) {
                                    patchStatus=status
                                    if(foreground)draw()
                                }
                            }
                        }
                    } else if(source!=null) {
                        val count=installer.install(source)
                        str(R.string.fk_installed_korean_patch_files_set_the, count)
                    } else {installer.restore(); str(R.string.fk_original_settings_restored)}
                }
                runOnUiThread {
                    if(isFinishing || isDestroyed)return@runOnUiThread
                    patchBusy=false
                    worker=null
                    if(result.isSuccess)patchProblem=false
                    patchNote=result.getOrElse { if(it is IllegalStateException)it.message.orEmpty() else str(R.string.fk_check_file_access_and_free_space) }
                    if(foreground)draw()
                }
            }
            draw()
            patchThread=worker
            worker?.start()
        }
    }

    private fun koreanPage(game:GameEntry?) {
        val ko=card()
        text(ko,str(R.string.fk_korean_game_patch),18,white,0,true)
        text(ko,str(R.string.fk_independent_of_the_app_language_translation),14,muted,8)
        if(game==null || game.isNet) {
            text(ko,str(R.string.fk_install_the_game_or_connect_its),15,white)
            button(str(R.string.fk_connect_game_folder),true){go(FieldPage.HOME)}
            return
        }
        val installer=patch(game)
        val state=installer.state()
        if (state!=FieldPatch.State.NONE) text(ko,str(R.string.fk_restore_warning),14,warn,8)
        when(state) {
            FieldPatch.State.NONE -> {
                text(ko,str(R.string.fk_choose_a_patch_source),18,white,0,true)
                text(ko,str(R.string.fk_a_fkko_made_for_this_mac),14,muted,8)
            }
            FieldPatch.State.ACTIVE -> {
                text(ko,str(R.string.fk_korean_active_english_slot),17,white,0,true)
                installer.description()?.let { text(ko,it,14,muted,6) }
            }
            FieldPatch.State.RECOVER -> text(ko,str(R.string.fk_patch_interrupted_or_original_files_changed),14,warn)
        }
        if(patchNote.isNotBlank())text(ko,patchNote,14,warn,8)
        if(!canPatch(game)) {
            text(ko,str(R.string.fk_close_the_game_and_finish_downloads_detail),14,warn,8)
            return
        }
        if(state==FieldPatch.State.NONE) {
            button(str(R.string.fk_open_fkko_pack),true){packFile(game,false)}
            button(if(converter.available)str(R.string.fk_choose_korean_patch_or_converted_pack) else str(R.string.fk_choose_fieldkit_ko_folder)){selectPatchFolder(game)}
            if(converter.available)text(box,str(R.string.fk_for_first_use_extract_the_patch),14,muted,12)
        } else {
            if(state==FieldPatch.State.ACTIVE && !patchProblem)
                button(str(R.string.fk_export_fkko_pack),true){packFile(game,true)}
            button(str(R.string.fk_remove_korean_patch_and_restore_originals)){changePatch(game,null)}
            if (state==FieldPatch.State.ACTIVE) text(box,str(R.string.fk_set_the_in_game_language_to),14,muted,12)
        }
    }

    private fun packFile(game:GameEntry,save:Boolean) {
        documentGame=game.id
        val intent=Intent(if(save) Intent.ACTION_CREATE_DOCUMENT else Intent.ACTION_OPEN_DOCUMENT).apply {
            addCategory(Intent.CATEGORY_OPENABLE)
            type=if(save)"application/octet-stream" else "*/*"
            if(save)putExtra(Intent.EXTRA_TITLE,"FieldKit-KO.fkko")
        }
        runCatching { startActivityForResult(intent,if(save) 86 else 85) }.onFailure { note(str(R.string.fk_cannot_open_the_file_picker)) }
    }

    private fun processPack(game:GameEntry,uri:Uri,save:Boolean) {
        if(!canPatch(game))return note(str(R.string.fk_try_again_after_closing_the_game))
        val installer=patch(game)
        patchBusy=true
        patchStatus=if(save)str(R.string.fk_checking_and_saving_fieldkit_ko) else str(R.string.fk_checking_and_installing_korean_pack)
        worker=thread(start=false,name="fieldkit-pack") {
            val result=runCatching {
                if(save) {
                    checkNotNull(contentResolver.openOutputStream(uri,"wt")).use { installer.exportPack(it) }
                    str(R.string.fk_personal_fkko_file_saved)
                } else {
                    val count=checkNotNull(contentResolver.openInputStream(uri)).use { installer.importPack(it,cacheDir) }
                    str(R.string.fk_installed_patch_files_set_the_in, count)
                }
            }
            runOnUiThread {
                if(isFinishing || isDestroyed)return@runOnUiThread
                patchBusy=false
                worker=null
                if(result.isSuccess)patchProblem=false
                patchNote=result.getOrElse { if(it is IllegalStateException)it.message?:str(R.string.fk_pack_error) else str(R.string.fk_check_the_korean_pack_format_file) }
                if(foreground)draw()
            }
        }
        draw()
        patchThread=worker
        worker?.start()
    }

    private fun logPage(game:GameEntry?) {
        val device=card()
        text(device,"${Build.MODEL}  ·  Android ${Build.VERSION.RELEASE}",16,white,0,true)
        text(device,steamStatus().let {
            val login=if(it.account) R.string.fk_login_saved else R.string.fk_login_needed
            val client=when { it.client -> R.string.fk_client_ready; it.busy -> R.string.fk_client_busy; else -> R.string.fk_client_needed }
            str(login)+"  ·  "+str(client)
        },14,muted,6)
        if(game==null)return
        val status=FieldRun.read(FieldRun.path(GameLibrary.gameDir(this,game.id)))
        text(device,status?.describe() ?: str(R.string.fk_no_recorded_session),14,accent,8)
        val settings=getSharedPreferences(GameLibrary.prefsName(game.id),MODE_PRIVATE)
        val file=settings.getString(LogStorage.KEY_LAST_LOG,null)?.let(::File) ?: return
        val trial=GpuTrial.entries.firstOrNull { it.name==settings.getString(GpuTrial.LAST,null) }
        val details=TextView(this).apply { text=str(R.string.fk_reading_session); setTextColor(muted) }
        add(card(),details,8)
        thread(name="session-summary") {
            val session=SessionSummary.read(file)
            val header=(session.applied ?: trial?.let { str(R.string.fk_gpu_comparison_requested, it.label) })
                ?.let { "$it\n\n" }.orEmpty()
            val report=header+session.text
            runOnUiThread {
                if(!isDestroyed && page==FieldPage.LOG && details.isAttachedToWindow) {
                    details.text=report
                    button(str(R.string.fk_copy_session_summary)){copy(report)}
                    if(session.gpu.isNotEmpty()) button(str(R.string.fk_copy_gpu_counters_up_to_s)){copy(header+session.gpu)}
                }
            }
        }
    }

    private fun setDriver(game:GameEntry,d:DriverStore.Driver?) {
        if(GameRemoval.gameRunning(this) || active?.id!=game.id)return note(str(R.string.fk_close_the_game_and_try_again))
        val id=d?.id ?: DriverStore.SYSTEM_ID
        if(d!=null && (d.minApi>Build.VERSION.SDK_INT || !File(d.dir,d.libraryName).isFile))
            return note(str(R.string.fk_check_the_driver_and_its_minimum))
        getSharedPreferences(GameLibrary.prefsName(game.id),MODE_PRIVATE).edit()
            .putString(LogStorage.KEY_VK_DRIVER,id).apply()
        driverNote=""
        scroll.scrollTo(0,0)
        draw()
    }

    private fun importDriver(uri:Uri) {
        if(worker!=null || GameRemoval.gameRunning(this))return note(str(R.string.fk_close_the_game_and_try_again))
        val progress=AlertDialog.Builder(this).setMessage(str(R.string.fk_checking_driver_package)).setCancelable(false).show()
        thread(name="fieldkit-driver") {
            val result=runCatching { DriverStore.install(this,uri,Components.displayName(this,uri)) }
            runOnUiThread {
                if(isDestroyed || isFinishing)return@runOnUiThread
                progress.dismiss()
                driverNote=result.fold({ str(R.string.fk_installed_select_it_below_to_use, it.name) },
                    { if(it is IllegalStateException)it.message?:str(R.string.fk_installation_failed) else str(R.string.fk_installation_failed_select_an_android_vulkan) })
                if(foreground)draw()
            }
        }
    }

    private fun select(action:Pick) {
        if(!Environment.isExternalStorageManager()) {
            pending=action
            runCatching {
                startActivity(Intent(Settings.ACTION_MANAGE_APP_ALL_FILES_ACCESS_PERMISSION,Uri.parse("package:$packageName")))
            }.onFailure {
                pending=null
                message=str(R.string.fk_allow_fieldkit_h3_to_access_files)
                draw()
            }
            return
        }
        when(action) {
            Pick.DEFAULT -> scan(File(Environment.getExternalStoragePublicDirectory(Environment.DIRECTORY_DOWNLOADS),FieldCheck.DEFAULT_FOLDER))
            Pick.DOWNLOAD -> prepareDownload()
            Pick.RESUME -> job()?.let { if(steamStatus().account) StoreJob.resume(this,it) }
            Pick.FOLDER -> runCatching { startActivityForResult(Intent(Intent.ACTION_OPEN_DOCUMENT_TREE),81) }
                .onFailure {message=str(R.string.fk_the_folder_picker_is_unavailable);draw()}
        }
    }

    override fun onActivityResult(requestCode:Int,resultCode:Int,data:Intent?) {
        super.onActivityResult(requestCode,resultCode,data)
        if(resultCode!=RESULT_OK)return
        val uri=data?.data?:return
        if(requestCode==84) {
            importDriver(uri)
            return
        }
        if(requestCode in 85..87) {
            val game=GameLibrary.find(this,documentGame)
            documentGame=null
            if(game==null || game.appDir!=selected?.absolutePath ||
                (active!=null && active?.id!=game.id)) return note(str(R.string.fk_reconnect_the_game_folder))
            if(active==null) active=game
            if(!canPatch(game))return note(str(R.string.fk_try_again_after_closing_the_game))
            when(requestCode) {
                85 -> confirm(str(R.string.fk_apply_korean_patch),str(R.string.fk_use_a_trusted_fkko_made_for),str(R.string.fk_apply)) {
                    processPack(game,uri,false)
                }
                86 -> processPack(game,uri,true)
                87 -> {
                    val path=runCatching {
                        require(uri.authority=="com.android.externalstorage.documents")
                        StorageVolumes.resolve(this,DocumentsContract.getTreeDocumentId(uri),folder=true).path
                    }.getOrNull()
                    if(path==null) note(str(R.string.fk_choose_a_patch_folder_on_this))
                    else changePatch(game,File(path))
                }
            }
            return
        }
        if(requestCode!=81)return
        val path=runCatching {
            val id=DocumentsContract.getTreeDocumentId(uri)
            StorageVolumes.resolve(this,id,folder=true).path
        }.getOrNull()
        if(path==null) {
            message=str(R.string.fk_choose_hitman_woa_app_on_internal)
            draw()
        } else scan(File(path))
    }

    private fun open(game:GameEntry) {
        if(!foreground || active?.id!=game.id || worker!=null || patchThread?.isAlive==true || game.isNet)return
        if(patchProblem || patch(game).state()==FieldPatch.State.RECOVER) return go(FieldPage.SETTINGS)
        if(!Environment.isExternalStorageManager())return select(Pick.FOLDER)
        if(steamStatus().next!=FieldReady.Next.LAUNCH || job()!=null || SteamRuntime.busy!=null){go(FieldPage.STORE);return}
        if(GameRemoval.gameRunning(this))return note(str(R.string.fk_the_game_is_already_running))
        launchH3(game)
    }

    private fun scan(folder:File,launch:Boolean=false) {
        if(worker!=null)return
        preparation?.cancel()
        preparation=null
        offer=null
        patchProblem=false
        patchNote=""
        selected=folder
        active=null
        inspection=null
        message=""
        summary=""
        scroll.scrollTo(0,0)
        worker=thread(start=false,name="fieldkit-bundle") {
            var report:FieldCheck.Result?=null
            var invalidPatch=false
            val result=runCatching {
                patchThread?.join()
                val app=FieldCheck.locate(folder)?:error(str(R.string.fk_check_download_or_choose_the_app, FieldCheck.DEFAULT_FOLDER))
                val ref=assets.open("h3-files.tsv").bufferedReader().use { FieldCheck.manifest(it.readLines()) }
                val check=FieldCheck.inspect(app,ref)
                report=check
                check.error()?.let { error(it) }
                val bundle=FieldCheck.inspectBundle(app)
                if(Thread.currentThread().isInterrupted) throw InterruptedException()
                check(StoreJob.changing(applicationContext,app.absolutePath)==null) { str(R.string.fk_wait_for_the_download_to_finish) }
                val entry=GameLibrary.add(applicationContext,bundle)
                invalidPatch=runCatching { patch(entry).verify() }.isFailure
                entry
            }
            runOnUiThread {
                if(isDestroyed||isFinishing)return@runOnUiThread
                worker=null
                access=Environment.isExternalStorageManager()
                if(!access) {
                    message=str(R.string.fk_check_access_to_game_files)
                    draw()
                    return@runOnUiThread
                }
                inspection=report
                summary=inspection?.counts().orEmpty()
                val game=result.getOrNull()
                if(game==null) {
                    val error=result.exceptionOrNull()
                    message=if(error is IllegalStateException || error is IllegalArgumentException)
                        error.message?:str(R.string.fk_verification_failed) else str(R.string.fk_cannot_read_the_game_files_check)
                    draw()
                    return@runOnUiThread
                }
                selected=File(game.appDir)
                prefs.edit().putString("last",game.id).putString("folder",game.appDir).apply()
                active=game
                patchProblem=invalidPatch
                if(invalidPatch) patchNote=str(R.string.fk_the_korean_pack_or_game_changed)
                summary+="\nmacOS ARM64  ·  ${game.version}"
                draw()
                if(launch && foreground && !invalidPatch) {
                    if(inspection?.changed.isNullOrEmpty()) open(game)
                    else AlertDialog.Builder(this)
                        .setTitle(str(R.string.fk_file_sizes_differ_from_the_reference))
                        .setMessage(str(R.string.fk_the_game_may_have_been_updated))
                        .setNegativeButton(str(R.string.fk_cancel),null)
                        .setNeutralButton(str(R.string.fk_review_files)){_,_->inspection?.let { showDifferences(it) }}
                        .setPositiveButton(str(R.string.fk_continue)){_,_->open(game)}.show()
                }
            }
        }
        draw()
        worker?.start()
    }
}
