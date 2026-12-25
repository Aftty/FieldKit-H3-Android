package kr.fieldkit.h3.mac

import android.content.Context
import android.net.Uri
import android.provider.OpenableColumns

object Components {
    fun displayName(ctx: Context, uri: Uri): String {
        ctx.contentResolver.query(uri, arrayOf(OpenableColumns.DISPLAY_NAME), null, null, null)?.use { c ->
            if (c.moveToFirst()) c.getString(0)?.let { return it }
        }
        return uri.lastPathSegment?.substringAfterLast('/') ?: "file"
    }

    fun npuArch(): String? = NpuFiles.archOf(SocNames.model)
    fun npuPack(ctx: Context): NpuPacks.Pack? = NpuPacks.active(ctx.filesDir, npuArch())
}
