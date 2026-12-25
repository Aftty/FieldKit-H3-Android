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
    }
    override fun onSaveInstanceState(out:Bundle) {
        out.putString("pending",pending?.name)
        out.putString("page",page.name)
        out.putString("selected",selected?.path)
        super.onSaveInstanceState(out)
    }
    override fun onDestroy() {
        preparation?.cancel()
        login.destroy()
        worker?.interrupt()
        super.onDestroy()
    }

    override fun onConfigurationChanged(config:android.content.res.Configuration) {
        super.onConfigurationChanged(config)
        login.turned()
    }
    override fun onPause() {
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
            if(action!=null) message="Allow file access in Android settings and try again."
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
                    message="The installation changed. Select the game folder again."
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
        if(Build.VERSION.SDK_INT<33) Toast.makeText(this,"Copied to clipboard.",Toast.LENGTH_SHORT).show()
    }

    private fun showDifferences(check:FieldCheck.Result) {
        val report=check.report()
        AlertDialog.Builder(this).setTitle("Compared with build ${FieldCheck.BUILD}")
            .setMessage(report).setPositiveButton("Close",null)
            .setNeutralButton("Copy list"){ _,_ -> copy(report) }.show()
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
    private val progress=Runnable { if(foreground) updateTransfer() }
    private val tick:()->Unit = { if(!handler.hasCallbacks(progress)) handler.postDelayed(progress,250) }
    private fun observe(on:Boolean) {
        val callback=refresh.takeIf { on }
        SteamStore.onChange=callback
        SteamRuntime.onChange=callback
        StoreJob.onChange=callback
        StoreJob.onLibraryChanged=callback
        StoreJob.onProgress=tick.takeIf { on }
        if(!on) handler.removeCallbacksAndMessages(null)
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
            j.stopping -> "Pausing"
            j.waitWifi -> "Waiting for Wi-Fi"
            state==StoreJob.State.FAILED -> "Installation stopped"
            state==StoreJob.State.PAUSED -> "Paused"
            state==StoreJob.State.QUEUED -> "Queued"
            state==StoreJob.State.PREPARING -> "Checking file list"
            checking -> "Checking existing files"
            verifying -> "Verifying files"
            j.note!=null -> "Waiting for Steam"
            else -> "Downloading for macOS"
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
                checking -> "Files $done / $total"
                verifying -> "Verified ${gib(done)} / ${gib(total)}"
                else -> "${gib(done)} / ${gib(total)}   ·   ${gib(left)} left"
            })
            when {
                j.waitWifi -> add("Resumes automatically on unmetered Wi-Fi.")
                state==StoreJob.State.FAILED -> add("Check storage and Steam access before resuming.")
                state==StoreJob.State.PAUSED && j.retryAt>System.currentTimeMillis() ->
                    add(SimpleDateFormat("HH:mm",Locale.US).format(Date(j.retryAt))+" until retry.")
                state==StoreJob.State.PAUSED -> add("Downloaded files will be kept.")
                running && !checking && !verifying && j.note==null && left>0 -> {
                    val speed=j.speed
                    val network=j.payloadSpeed
                    if(speed>0) {
                        val rate="Install %.1f MiB/s".format(Locale.US,speed/1048576.0)
                        add(if(network>0) "Network %.1f MiB/s   ·   ".format(Locale.US,network/1048576.0)+rate else rate)
                        add("${TransferRate.estimate(left,speed)} left, plus verification")
                    } else add("Measuring speed…")
                }
            }
        }.joinToString("\n")
    }

    private fun steamControls(game:GameEntry?) {
        val steam=steamStatus()
        val j=job()
        val status=card()
        text(status,"INSTALLATION",16,white,0,true)
        fun step(number:Int,label:String,value:String,done:Boolean) {
            text(status,"${if(done)"✓" else "0$number"}    $label    ·    $value",14,if(done)white else warn,8)
        }
        step(1,"Account",if(steam.account)"Login saved" else "Sign in",steam.account)
        step(2,"Client",when {
            steam.busy -> "Checking"
            steam.client -> "Installed"
            else -> "Download required"
        },steam.client && !steam.busy)
        val local=game!=null && !game.isNet && j==null
        step(3,"Game files",when {
            local -> "On device"
            j!=null -> "Installing"
            !steam.account -> "Sign in to check ownership"
            SteamStore.refreshing -> "Checking ownership"
            owned()!=null -> "In library"
            else -> "Check ownership"
        },local)
        if(!steam.account) {
            text(status,"Only approve sign-ins you requested in Steam Guard. QR sign-in requires a second device.",14,muted,10)
            if(SteamStore.auth==SteamStore.Auth.SIGNED_OUT) {
                button("Sign in with Steam",true){login.open()}
                button("Scan QR on another device"){login.openSteamQr()}
            } else button("Continue Steam sign-in",true){login.open()}
        }
        if(SteamRuntime.busy!=null) {
            text(status,SteamRuntime.busy.orEmpty()+"   ${(SteamRuntime.progress*100).toInt()}%",14,accent,6)
        } else {
            if(SteamRuntime.lastError!=null) text(status,"Could not download or verify the Steam client. Check your connection and try again.",14,warn,6)
            if(!steam.client || SteamRuntime.newer(this)!=null) {
                button(if(steam.client)"Update Steam client" else "Download Steam client · About 18 MB",steam.account) {
                    if(!GameRemoval.gameRunning(this)) SteamRuntime.download(this) else note("Close the game before downloading.")
                }
            } else button("Check for client updates") {
                SteamRuntime.check(this) { runOnUiThread {
                    if(foreground && SteamRuntime.lastError==null && SteamRuntime.newer(this)==null) note("Steam client is up to date.")
                } }
            }
        }
        if(steam.account && !SteamStore.refreshing && preparation==null && offer==null &&
            (j==null || j.state in setOf(StoreJob.State.FAILED,StoreJob.State.PAUSED))) {
            button("Sign out of Steam") {
                confirm("Sign out of Steam","Remove saved sign-in details from this device? Game files will be kept.","Sign out") {
                    if(!GameRemoval.gameRunning(this) && !SteamStore.refreshing && job()?.let { it.state!=StoreJob.State.PAUSED && it.state!=StoreJob.State.FAILED }!=true) {
                        SteamStore.signOut(this)
                        transferNote=""
                    } else note("Close the game and stop downloads first.")
                }
            }
        }

        if(game!=null && !game.isNet && j==null && preparation==null && offer==null)return
        val panel=card()
        text(panel,"Install on device",18,white,0,true)
        if(transferNote.isNotEmpty())text(panel,transferNote,14,warn,6)
        val p=offer
        when {
            j!=null -> {
                transferCard(panel)
                if(!j.stopping) {
                    if(j.state==StoreJob.State.PAUSED || j.state==StoreJob.State.FAILED) {
                        if(steam.account) button("Resume download",true) {select(Pick.RESUME)}
                        button("Remove from queue"){
                            confirm("Stop download","This clears the resume record and keeps downloaded files.","Remove"){
                                if(job()===j && (j.state==StoreJob.State.PAUSED || j.state==StoreJob.State.FAILED)){
                                    StoreJob.discard(this,j,deleteFiles=false)
                                    prefs.edit().remove("download").apply()
                                }
                            }
                        }
                    } else button("Pause download"){ StoreJob.pause(this,j) }
                }
            }
            preparation!=null -> {
                text(panel,"Checking the macOS executable and disk space…",14,accent,6)
                button("Cancel check"){preparation?.cancel(); preparation=null; draw()}
            }
            p!=null -> {
                val enough=p.remaining==0L || p.free>=p.room
                text(panel,"Steam macOS · ARM64 · ${p.plan.files.size} files",14,accent,6)
                text(panel,"Total ${gib(p.plan.bytes)}   ·   Remaining ${gib(p.remaining)}\nRequired ${gib(p.room)}   ·   Free ${gib(p.free)}\nDownload/FieldKit/Steam/${p.plan.dest.name}",14,muted,6)
                if(enough)button("Install over Wi-Fi",true){startDownload(p)}
                else text(panel,"Free up space and check again.",14,warn,6)
                button("Cancel"){offer=null;draw()}
            }
            else -> {
                text(panel,"The macOS game needs about 75.5 GiB on this device.",14,muted,6)
                val saved=if(access)installed() else null
                if(saved!=null) button("Connect installed game",true){scan(File(saved.appDir))}
                else if(!steam.account) text(panel,"Sign in to download the game.",14,muted,6)
                else if(SteamStore.refreshing) text(panel,"Checking your Steam library",14,accent,6)
                else {
                    if(owned()!=null) button("Check download size",true){select(Pick.DOWNLOAD)}
                    else if(SteamStore.error!=null || SteamStore.updatedAt>0)
                        text(panel,"Could not verify access to the macOS version. Check your account and connection.",14,warn,6)
                    button("Refresh ownership"){SteamStore.refresh(this)}
                }
            }
        }
    }

    private fun prepareDownload() {
        val game=owned() ?: return
        val parent=File(Environment.getExternalStoragePublicDirectory(Environment.DIRECTORY_DOWNLOADS),"FieldKit/Steam")
        if(!steamStatus().account || preparation!=null || job()!=null || installed()!=null)return
        if(!parent.isDirectory && !parent.mkdirs()) return note("Cannot create the download folder.")
        if(SteamDownload.depotsOf(game).first.none { it.depot.id==FieldDepot.MAC_ID })
            return note("Could not find the macOS game files on Steam.")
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
                    transferNote="Could not verify the macOS files and ARM64 executable. Check your connection and ownership."
                } else offer=ready
                if(foreground)draw()
            }
        }
    }
    private fun startDownload(p:SteamStore.Prepared) {
        if(active?.isNet==false)return note("A game is already connected.")
        if(offer!==p || job()!=null || !steamStatus().account || !Environment.isExternalStorageManager())return
        val app=FieldDepot.appPath(p.plan.files.associate { it.path to it.size }) ?: return
        if(StoreNet.metered(this)!=false)return note("Connect to unmetered Wi-Fi.")
        val dest=File(p.plan.dest,app)
        if(dest.exists() && p.remaining>0L) return note("This folder contains a game. Connect it or back it up first.")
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
        AlertDialog.Builder(this).setTitle(title).setMessage(message).setNegativeButton("Cancel",null)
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
        if(worker!=null) return note("Wait for this task to finish.")
        if(page!=FieldPage.HOME)go(FieldPage.HOME) else super.onBackPressed()
    }

    private fun draw() {
        shell.mark(page)
        box.removeAllViews()
        transferBar=null
        transferTitle=null
        transferProgress=null
        val game=active
        if(worker!=null) {
            val progress=card()
            text(progress,"Verifying game files…",17,white,0,true)
            add(progress,ProgressBar(this,null,android.R.attr.progressBarStyleHorizontal).apply {isIndeterminate=true},12)
            return
        }
        if(page!=FieldPage.HOME) {
            text(box,"FIELDKIT    /    H3     •     $appVersion",11,muted,0,true)
            val title=when(page){
                FieldPage.STORE -> "Steam"
                FieldPage.INPUT -> "Touch and controller"
                FieldPage.GPU -> "Graphics"
                else -> "Session status"
            }
            text(box,title,24,white,4,true)
        }
        when(page) {
            FieldPage.HOME -> home(game)
            FieldPage.STORE -> steamControls(game)
            FieldPage.INPUT -> inputs(game)
            FieldPage.GPU -> graphicsPage(game)
            FieldPage.LOG -> logPage(game)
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
        status("Steam",if(steam.account) "Connected" else "Sign in",FieldPage.STORE)
        status("Game files",when { job()!=null -> "Installing"; game==null -> "Set up"; else -> "On device" },FieldPage.STORE)
        status("Client",if(steam.client) "Installed" else "Set up",FieldPage.STORE)
        add(box,info,4)
        if(message.isNotBlank()) text(card(),message,14,warn)
        when {
            job()!=null -> button("Manage download",true){go(FieldPage.STORE)}
            steam.next!=FieldReady.Next.LAUNCH -> button(if(steam.account) "Set up Steam" else "Sign in to Steam",true){go(FieldPage.STORE)}
            game==null -> button("Download from Steam",true){go(FieldPage.STORE)}
            else -> button("Play",true){scan(File(game.appDir),true)}
        }
        if(summary.isNotBlank()) text(box,summary,13,muted,14)
        if(check?.differences?.isNotEmpty()==true) button("File differences"){showDifferences(check)}
        if(game!=null) button("Verify files"){scan(File(game.appDir))}
        if(job()==null) {
            if(game==null) text(box,"Already have the macOS game? Select Hitman WOA.app on this device. Android requires file access to load the game.",14,muted,20)
            button(if(game==null) "Choose game folder" else "Change game folder"){select(Pick.FOLDER)}
            if(game==null) button("Find in Downloads"){select(Pick.DEFAULT)}
        }
    }

    private fun inputs(game:GameEntry?) {
        val card=card()
        if(game!=null && !GameRemoval.gameRunning(this) && GameLibrary.select(this,game.id)!=null) {
            val live=LiveSettings.load(this)
            text(card,ControlStore.load(this).selected.name,18,white,0,true)
            text(card,"Opacity ${live.padOpacity}%   ·   Size ${live.padScale}%   ·   Gyro "+
                listOf("Off","While aiming","Always")[live.gyroMode],14,muted,6)
            if(!live.padEnabled)text(card,"On-screen controls are hidden.",14,warn,6)
            text(card,"Labels ${if(live.showPadNames)"On" else "Off"}   ·   Keys ${if(live.showPadKeys)"On" else "Off"}",14,muted,5)
            button("Layout and sensitivity",true){FieldControlSettings.edit(this,game){draw()}}
            button("Edit buttons"){
                if(GameRemoval.gameRunning(this))note("Close the game before editing.")
                else startActivity(Intent(this,LayoutEditActivity::class.java).putExtra(LayoutEditActivity.EXTRA_GAME_ID,game.id))
            }
        } else {
            text(card,"Preview",18,white,0,true)
            if(game==null && !GameRemoval.gameRunning(this)) {
                text(card,"You can edit the layout during installation. It will carry over when you connect the game.",14,muted,6)
                button("Edit buttons"){
                    FieldControlSettings.choose(this,"Choose layout") { id ->
                        startActivity(Intent(this,LayoutEditActivity::class.java).putExtra(LayoutEditActivity.EXTRA_DRAFT,id))
                    }
                }
            } else text(card,"Close the game to edit controls.",14,muted,6)
        }
        button("Test controls",game==null){
            if(GameRemoval.gameRunning(this))note("Close the game before testing.") else FieldControlSettings.test(this,game)
        }
        val tips=card()
        text(tips,"Touch controls",16,accent,0,true)
        text(tips,"Move with the left stick and swipe on the right to look around. Tap B for a single press. Hold B to lock it, then tap again to release.",14,white,8)
        text(tips,"Tap the hand to switch to direct touch. Use Esc to open the game menu.",14,muted,8)
    }

    private fun graphicsPage(game:GameEntry?) {
        if(game==null) { text(card(),"Connect the game first.",15); return }
        if(GameRemoval.gameRunning(this)) { text(card(),"Close the game to change graphics.",15); return }
        GameLibrary.select(this,game.id) ?: return
        val setup=GameSetup(this,game).apply { load() }
        val settings=setup.prefs()
        val live=setup.live
        val content=card()
        fun choice(title:String,items:List<String>,initial:Int):Spinner {
            text(content,title,14,muted,12,true)
            return Spinner(this).apply {
                adapter=ArrayAdapter(this@FieldActivity,android.R.layout.simple_spinner_dropdown_item,items)
                setSelection(initial.coerceAtLeast(0))
                add(content,this,6)
            }
        }
        val sizes=GameActivity.RESOLUTIONS
        val size=choice("Resolution",sizes.map{"${it.second} × ${it.third}"},sizes.indexOfFirst{it.third==setup.renderHeight})
        val rates=live.fieldFpsChoices()
        val fps=choice("Frame limit",rates.map{if(it==0)"Off" else "$it FPS"},rates.indexOf(live.fpsLimit))
        val sides=listOf(-1,0,1024,512,256)
        val side=choice("Texture limit",listOf("Automatic","Original","1024 px","512 px","256 px"),
            sides.indexOf(settings.getInt(LogStorage.KEY_TEXTURE_MAX,-1)))
        val timing=CheckBox(this).apply {
            text="Measure GPU pass times"
            isChecked=settings.getBoolean("fieldkit_gpu_timing",false)
            add(content,this,12)
        }
        text(content,"Timing adds overhead. Keep it off when comparing frame rates.",13,muted,6)
        button("Save settings",true){
            live.fpsLimit=rates[fps.selectedItemPosition]
            live.thermalGuard=true
            live.save(this)
            settings.edit().putInt(LogStorage.KEY_RENDER_HEIGHT,sizes[size.selectedItemPosition].third)
                .putInt(LogStorage.KEY_TEXTURE_MAX,sides[side.selectedItemPosition])
                .putBoolean("fieldkit_gpu_timing",timing.isChecked).apply()
            note("Settings saved")
        }
        text(box,"Vulkan driver",18,white,24,true)
        if(driverNote.isNotBlank())text(box,driverNote,14,warn,8)
        val drivers=listOf(null)+DriverStore.list(this)
        drivers.forEach { driver ->
            val selected=(driver?.id ?: DriverStore.SYSTEM_ID)==setup.driverId
            button((if(selected)"✓  " else "")+(driver?.name ?: "System driver")){setDriver(game,driver)}
        }
        button("Import driver ZIP"){
            startActivityForResult(Intent(Intent.ACTION_OPEN_DOCUMENT).apply {
                addCategory(Intent.CATEGORY_OPENABLE)
                type="*/*"
                putExtra(Intent.EXTRA_MIME_TYPES,arrayOf("application/zip","application/x-zip-compressed","application/octet-stream"))
            },84)
        }
    }

    private fun logPage(game:GameEntry?) {
        val device=card()
        text(device,"${Build.MODEL}  ·  Android ${Build.VERSION.RELEASE}",16,white,0,true)
        text(device,steamStatus().summary(),14,muted,6)
        if(game==null)return
        val status=FieldRun.read(FieldRun.path(GameLibrary.gameDir(this,game.id)))
        text(device,status?.describe() ?: "No recorded session",14,accent,8)
        val file=getSharedPreferences(GameLibrary.prefsName(game.id),MODE_PRIVATE).getString(LogStorage.KEY_LAST_LOG,null)?.let(::File) ?: return
        val details=TextView(this).apply { text="Reading session…"; setTextColor(muted) }
        add(card(),details,8)
        thread(name="session-summary") {
            val report=SessionSummary.read(file)
            runOnUiThread {
                if(!isDestroyed && page==FieldPage.LOG && details.isAttachedToWindow) {
                    details.text=report
                    button("Copy session summary"){copy(report)}
                }
            }
        }
    }

    private fun setDriver(game:GameEntry,d:DriverStore.Driver?) {
        if(GameRemoval.gameRunning(this) || active?.id!=game.id)return note("Close the game and try again.")
        val id=d?.id ?: DriverStore.SYSTEM_ID
        if(d!=null && (d.minApi>Build.VERSION.SDK_INT || !File(d.dir,d.libraryName).isFile))
            return note("Check the driver and its minimum Android version.")
        getSharedPreferences(GameLibrary.prefsName(game.id),MODE_PRIVATE).edit()
            .putString(LogStorage.KEY_VK_DRIVER,id).apply()
        driverNote=""
        scroll.scrollTo(0,0)
        draw()
    }

    private fun importDriver(uri:Uri) {
        if(worker!=null || GameRemoval.gameRunning(this))return note("Close the game and try again.")
        val progress=AlertDialog.Builder(this).setMessage("Checking driver package…").setCancelable(false).show()
        thread(name="fieldkit-driver") {
            val result=runCatching { DriverStore.install(this,uri,Components.displayName(this,uri)) }
            runOnUiThread {
                if(isDestroyed || isFinishing)return@runOnUiThread
                progress.dismiss()
                driverNote=result.fold({ "Installed ${it.name}. Select it below to use it." },
                    { if(it is IllegalStateException)it.message?:"Installation failed" else "Installation failed. Select an Android Vulkan driver ZIP." })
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
                message="Allow FieldKit H3 to access files in Android settings."
                draw()
            }
            return
        }
        when(action) {
            Pick.DEFAULT -> scan(File(Environment.getExternalStoragePublicDirectory(Environment.DIRECTORY_DOWNLOADS),FieldCheck.DEFAULT_FOLDER))
            Pick.DOWNLOAD -> prepareDownload()
            Pick.RESUME -> job()?.let { if(steamStatus().account) StoreJob.resume(this,it) }
            Pick.FOLDER -> runCatching { startActivityForResult(Intent(Intent.ACTION_OPEN_DOCUMENT_TREE),81) }
                .onFailure {message="The folder picker is unavailable.";draw()}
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
        if(requestCode!=81)return
        val path=runCatching {
            val id=DocumentsContract.getTreeDocumentId(uri)
            StorageVolumes.resolve(this,id,folder=true).path
        }.getOrNull()
        if(path==null) {
            message="Choose Hitman WOA.app on internal storage."
            draw()
        } else scan(File(path))
    }

    private fun open(game:GameEntry) {
        if(!foreground || active?.id!=game.id || worker!=null || game.isNet)return
        if(!Environment.isExternalStorageManager())return select(Pick.FOLDER)
        if(steamStatus().next!=FieldReady.Next.LAUNCH || job()!=null || SteamRuntime.busy!=null){go(FieldPage.STORE);return}
        if(GameRemoval.gameRunning(this))return note("The game is already running.")
        launchH3(game)
    }

    private fun scan(folder:File,launch:Boolean=false) {
        if(worker!=null)return
        preparation?.cancel()
        preparation=null
        offer=null
        selected=folder
        active=null
        inspection=null
        message=""
        summary=""
        scroll.scrollTo(0,0)
        worker=thread(start=false,name="fieldkit-bundle") {
            var report:FieldCheck.Result?=null
            val result=runCatching {
                val app=FieldCheck.locate(folder)?:error("Check Download/${FieldCheck.DEFAULT_FOLDER} or choose the .app folder.")
                val ref=assets.open("h3-files.tsv").bufferedReader().use { FieldCheck.manifest(it.readLines()) }
                val check=FieldCheck.inspect(app,ref)
                report=check
                check.error()?.let { error(it) }
                val bundle=FieldCheck.inspectBundle(app)
                if(Thread.currentThread().isInterrupted) throw InterruptedException()
                check(StoreJob.changing(applicationContext,app.absolutePath)==null) { "Wait for the download to finish." }
                val entry=GameLibrary.add(applicationContext,bundle)
                entry
            }
            runOnUiThread {
                if(isDestroyed||isFinishing)return@runOnUiThread
                worker=null
                access=Environment.isExternalStorageManager()
                if(!access) {
                    message="Check access to game files."
                    draw()
                    return@runOnUiThread
                }
                inspection=report
                summary=inspection?.counts().orEmpty()
                val game=result.getOrNull()
                if(game==null) {
                    val error=result.exceptionOrNull()
                    message=if(error is IllegalStateException || error is IllegalArgumentException)
                        error.message?:"Verification failed" else "Cannot read the game files. Check storage and the installation."
                    draw()
                    return@runOnUiThread
                }
                selected=File(game.appDir)
                prefs.edit().putString("last",game.id).putString("folder",game.appDir).apply()
                active=game
                summary+="\nmacOS ARM64  ·  ${game.version}"
                draw()
                if(launch && foreground) {
                    if(inspection?.changed.isNullOrEmpty()) open(game)
                    else AlertDialog.Builder(this)
                        .setTitle("File sizes differ from the reference build")
                        .setMessage("The game may have been updated or the copy may be incomplete. Check the files before starting.")
                        .setNegativeButton("Cancel",null)
                        .setNeutralButton("Review files"){_,_->inspection?.let { showDifferences(it) }}
                        .setPositiveButton("Continue"){_,_->open(game)}.show()
                }
            }
        }
        draw()
        worker?.start()
    }
}
