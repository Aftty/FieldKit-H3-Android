package kr.fieldkit.h3.mac

object NpuFiles {
    fun archOf(socModel: String): String? = when (socModel.uppercase().take(6)) {
        "SM8550", "QCS855", "SM8635", "SM8735" -> "73"
        "SM8650" -> "75"
        "SM8750", "CQ8725" -> "79"
        "SM8845", "SM8850" -> "81"
        else -> null
    }
}
