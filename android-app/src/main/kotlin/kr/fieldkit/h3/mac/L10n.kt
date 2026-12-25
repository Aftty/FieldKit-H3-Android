package kr.fieldkit.h3.mac

import android.content.Context
import android.content.res.Configuration
import android.content.res.Resources
import android.os.LocaleList
import java.util.Locale

/** Interface language for the launcher and the in-game panel. */
object L10n {
    const val language = "en"
    const val russian = false
    const val ukrainian = false
    private lateinit var english: Resources
    fun attach(ctx: Context) = load(ctx)
    fun load(ctx: Context) {
        val config = Configuration(ctx.resources.configuration)
        config.setLocales(LocaleList(Locale.ENGLISH))
        english = ctx.createConfigurationContext(config).resources
    }
    fun resources() = english
}

fun str(id: Int): String = L10n.resources().getString(id)

/** A text with its %1$s, %2$s... filled in. */
fun str(id: Int, vararg args: Any?): String = L10n.resources().getString(id, *args)

/** A counted text (R.plurals.name): the form the language uses for [n]; its %1$d is [n] unless [args] are given. */
fun plural(id: Int, n: Int, vararg args: Any?): String =
    if (args.isEmpty()) L10n.resources().getQuantityString(id, n, n) else L10n.resources().getQuantityString(id, n, *args)
