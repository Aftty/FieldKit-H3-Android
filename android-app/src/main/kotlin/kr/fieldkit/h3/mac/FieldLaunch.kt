package kr.fieldkit.h3.mac

import android.content.Intent
import java.io.File
import java.text.SimpleDateFormat
import java.util.Date
import java.util.Locale

/** Launch only a verified local macOS installation. The game process completes Steam sign-in. */
internal fun FieldActivity.launchH3(game: GameEntry) {
    if (game.isNet || GameLibrary.select(this,game.id)==null) return
    LauncherTheme.load(this,game.id)
    val setup=GameSetup(this,game).apply { load() }
    val settings=setup.prefs()
    val driver=DriverStore.find(this,setup.driverId)
    val trial=GpuTrial.read(settings.getString(GpuTrial.KEY,null),settings.getBoolean(GpuTrial.OLD_TIMING,false))
    val env=FieldRun.environment(settings.getInt(LogStorage.KEY_TEXTURE_MAX,-1),GameSetup.DEVICE_RAM_MB,trial)
    val start=System.currentTimeMillis()
    val stamp=SimpleDateFormat("yyyyMMdd_HHmmss",Locale.US).format(Date(start))
    val log=File(LogStorage.getLogsDir(this).apply { mkdirs() },"machlator_$stamp.log")
    settings.edit().putString(LogStorage.KEY_LAST_LOG,log.absolutePath).putString(GpuTrial.LAST,trial.name).apply()
    StoreJob.pauseForGame(this)
    GameLibrary.notePlayed(this,game.id)
    FieldRun(FieldRun.path(GameLibrary.gameDir(this,game.id)),start,0).mark(FieldRun.Stage.REQUEST)
    val intent=Intent(this,GameActivity::class.java).apply {
        putExtra(GameActivity.EXTRA_FIELD_START,start)
        putExtra(GameActivity.EXTRA_STEAM_APP_ID,FieldDepot.APP_ID)
        putExtra(GameActivity.EXTRA_STEAM_CLOUD_SAVES,false)
        putExtra(GameActivity.EXTRA_GAME_ROOT,game.dataRoot.trim())
        putExtra(GameActivity.EXTRA_GAME_ID,game.id)
        putExtra(GameActivity.EXTRA_PROFILE_ID,game.profileId)
        putExtra(GameActivity.EXTRA_APP_BUNDLE,game.appDir)
        putExtra(GameActivity.EXTRA_EXE_PATH,setup.exe().absolutePath)
        putExtra(GameActivity.EXTRA_DATA_DIR,setup.dataDir().apply{mkdirs()}.absolutePath)
        putExtra(GameActivity.EXTRA_LOG_PATH,log.absolutePath)
        val (_,width,height)=GameActivity.resolutionForHeight(setup.renderHeight)
        putExtra(GameActivity.EXTRA_RENDER_WIDTH,width)
        putExtra(GameActivity.EXTRA_RENDER_HEIGHT,height)
        putExtra(GameActivity.EXTRA_FIELD_FPS,setup.live.fpsLimit)
        putExtra(GameActivity.EXTRA_VK_DRIVER_DIR,driver?.dir?.absolutePath.orEmpty())
        putExtra(GameActivity.EXTRA_VK_DRIVER_LIB,driver?.libraryName.orEmpty())
        putExtra(GameActivity.EXTRA_ENV_VARS,env)
        putExtra(GameActivity.EXTRA_GPU_TURBO,setup.live.gpuTurbo)
        putExtra(GameActivity.EXTRA_GAME_RAM_MB,GameSetup.fieldRamMb(settings,setup.gameRamMb))
    }
    startActivity(intent)
}
