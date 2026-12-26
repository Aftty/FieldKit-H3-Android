package kr.fieldkit.h3.mac

import android.content.Context
import android.content.res.Configuration
import android.content.res.Resources
import android.os.LocaleList
import java.util.Locale

/** Interface language for the launcher and the in-game panel. */
object L10n {
    private const val KEY = "app_language"
    private fun prefs(ctx: Context) = ctx.getSharedPreferences("fieldkit", Context.MODE_PRIVATE)
    fun choice(ctx: Context) = FieldLanguage.read(prefs(ctx).getString(KEY, null))
    fun select(ctx: Context, choice: FieldLanguage) {
        prefs(ctx).edit().putString(KEY, choice.name).apply()
        load(ctx)
    }

    const val russian = false
    const val ukrainian = false
    @Volatile private lateinit var localized: Resources
    val language get() = localized.configuration.locales[0].language
    fun attach(ctx: Context) = load(ctx)
    fun load(ctx: Context) {
        val config = Configuration(ctx.resources.configuration)
        val lang = choice(ctx).resolve(config.locales[0].language)
        config.setLocales(LocaleList(if (lang == "ko") Locale.KOREAN else Locale.ENGLISH))
        localized = ctx.createConfigurationContext(config).resources
    }
    fun resources() = localized
}

fun str(id: Int): String = L10n.resources().getString(id)

/** A text with its %1$s, %2$s... filled in. */
fun str(id: Int, vararg args: Any?): String = L10n.resources().getString(id, *args)

/** A counted text (R.plurals.name): the form the language uses for [n]; its %1$d is [n] unless [args] are given. */
fun plural(id: Int, n: Int, vararg args: Any?): String =
    if (args.isEmpty()) L10n.resources().getQuantityString(id, n, n) else L10n.resources().getQuantityString(id, n, *args)
