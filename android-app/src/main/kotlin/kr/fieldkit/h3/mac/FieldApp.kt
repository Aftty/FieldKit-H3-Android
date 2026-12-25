package kr.fieldkit.h3.mac

import android.app.Application
import android.content.Context

/**
 * The application of every process (launcher, ":game", ":steam"). It only hands its context to [L10n] before any
 * activity, service or provider runs, so a text (str) is in the interface language wherever it is asked for.
 */
class FieldApp : Application() {
    override fun attachBaseContext(base: Context) {
        super.attachBaseContext(base)
        L10n.attach(base)
    }
}
