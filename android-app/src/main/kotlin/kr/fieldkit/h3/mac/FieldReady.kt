package kr.fieldkit.h3.mac

/** Account material stays in SteamHost. A stored login never proves ownership or connectivity. */
data class FieldReady(val account: Boolean, val client: Boolean, val busy: Boolean) {
    enum class Next { ACCOUNT, CLIENT, WAIT, LAUNCH }
    val next: Next get() = when {
        !account -> Next.ACCOUNT
        !client && busy -> Next.WAIT
        !client -> Next.CLIENT
        else -> Next.LAUNCH
    }

    fun summary() = listOf(
        if (account) "Login saved" else "Sign in",
        when { client -> "Client installed"; busy -> "Checking client"; else -> "Client needed" }
    ).joinToString("  ·  ")
}
