package kr.fieldkit.h3.mac

/** Only the launcher and overlay follow this setting. Game data is managed separately. */
enum class FieldLanguage {
    AUTO, KO, EN;

    fun resolve(device: String) = if (this == KO || this == AUTO && device == "ko") "ko" else "en"

    companion object {
        fun read(value: String?) = entries.firstOrNull { it.name == value } ?: AUTO
    }
}
