package kr.fieldkit.h3.mac

import android.content.ClipData
import android.content.ClipboardManager
import android.content.Context
import java.io.File

/**
 * The file of a game's control layouts (files/games/<id>/controls.json). The layouts themselves, their text form and
 * the reading of older versions are ControlModel.kt (ControlProfiles, ControlProfile, ControlElement).
 *
 * The file is written by the game process (editor, in-game panel) and by the launcher; each side loads it when it
 * needs it and replaces it atomically (write + rename).
 */
object ControlStore {
    private fun file(ctx: Context): File = File(GameLibrary.currentDir(ctx), "controls.json")

    // Layouts can be edited during the first download, before the game has an id.
    private fun draftFile(ctx: Context) = File(ctx.filesDir, "field-draft.json")

    fun draft(ctx: Context): ControlProfiles {
        val saved = runCatching { ControlProfiles.parse(draftFile(ctx).readText()) }.getOrNull()
        val result = saved ?: ControlProfiles(mutableListOf(), "field2")
        for (id in ControlTemplates.fieldTemplates.keys) {
            if (result.profiles.none { it.id == id }) result.profiles += ControlTemplates.fieldProfile(id)
        }
        return result
    }

    fun saveDraft(ctx: Context, profiles: ControlProfiles): Boolean {
        val target = draftFile(ctx)
        val tmp = File(ctx.filesDir, "field-draft.tmp")
        return try {
            tmp.writeText(profiles.serialize())
            tmp.renameTo(target)
        } catch (_: Exception) {
            false
        } finally {
            tmp.delete()
        }
    }

    /** The file as this process last read or wrote it. */
    private var seen = 0L

    /** The other side (launcher / game) has written the file since this process read it. */
    fun changedElsewhere(ctx: Context): Boolean = file(ctx).lastModified() != seen

    /** Keep saved layouts, including any custom layouts, when upgrading. */
    fun load(ctx: Context): ControlProfiles {
        PadButtons.nintendo = false
        val f=file(ctx)
        seen=f.lastModified()
        if (!f.isFile) return draft(ctx)
        val text=runCatching { f.readText() }.getOrNull()
        val parsed=text?.let { ControlProfiles.parse(it) }
        if (parsed==null) {
            if (!text.isNullOrBlank()) runCatching { File(f.parentFile,"controls.broken.json").writeText(text) }
            return draft(ctx)
        }
        for (id in ControlTemplates.fieldTemplates.keys) {
            if (parsed.profiles.none { it.id==id }) parsed.profiles += ControlTemplates.fieldProfile(id)
        }
        return parsed
    }

    fun save(ctx: Context, profiles: ControlProfiles) {
        val target = file(ctx)
        // The file this list was read from had another format: keep it once, under its version.
        if (profiles.loadedVersion != ControlProfiles.VERSION && target.isFile) {
            val backup = File(target.parentFile, "controls.v${profiles.loadedVersion}.json")
            if (!backup.exists()) runCatching { target.copyTo(backup) }
        }
        val tmp = File(target.parentFile, target.name + ".tmp")
        try {
            tmp.writeText(profiles.serialize())
            if (!tmp.renameTo(target)) {
                target.delete()
                tmp.renameTo(target)
            }
            profiles.loadedVersion = ControlProfiles.VERSION
            seen = target.lastModified()
        } catch (_: Exception) {
            tmp.delete()
        }
    }

    /** One layout as JSON text on the clipboard (to paste into another game, or to send to someone). */
    fun copyToClipboard(ctx: Context, profiles: ControlProfiles, p: ControlProfile) {
        val cm = ctx.getSystemService(Context.CLIPBOARD_SERVICE) as ClipboardManager
        cm.setPrimaryClip(ClipData.newPlainText("FieldKit H3 layout", profiles.exportText(p)))
    }

    /** The clipboard's text ("" when it holds none). */
    fun clipboardText(ctx: Context): String {
        val cm = ctx.getSystemService(Context.CLIPBOARD_SERVICE) as ClipboardManager
        val clip = try { cm.primaryClip } catch (_: Exception) { null } ?: return ""
        if (clip.itemCount == 0) return ""
        return clip.getItemAt(0).coerceToText(ctx)?.toString() ?: ""
    }
}
