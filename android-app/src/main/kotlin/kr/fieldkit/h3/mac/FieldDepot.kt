package kr.fieldkit.h3.mac

/** Check the actual Steam plan, including on resume. Never accept a metadata-only depot. */
object FieldDepot {
    const val APP_ID = 1659040
    const val MAC_ID = 1659042
    private const val bundle = "Hitman WOA.app"
    private const val exe = "$bundle/Contents/MacOS/Hitman WOA"

    fun appPath(items: Map<String,Long>): String? {
        val path = items.keys.singleOrNull { it == exe || it.endsWith("/$exe") } ?: return null
        if (items.keys.any { it.startsWith("/") || '\\' in it || ".." in it.split('/') }) return null
        val app = path.removeSuffix(exe) + bundle
        val base = "$app/Contents"
        return app.takeIf {
            listOf("Info.plist","MacOS/Hitman WOA","MacOS/libsteam_api.dylib",
                "Resources/packagedefinition.txt","Resources/steam_appid.txt","Resources/chunk0part1.rpkg")
                .all { (items["$base/$it"] ?: 0L) > 0L }
        }
    }
}
