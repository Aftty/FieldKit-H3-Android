package kr.fieldkit.h3.mac

object ImageFs {
    class Item(
        /** Path relative to the bundle ("Contents/Info.plist"). */
        val path: String,
        val isDir: Boolean,
        val isSymlink: Boolean,
        /** Size of the contents (for a compressed file: unpacked). */
        val size: Long,
        /** Stored with transparent compression: its contents come from [unpack], not from [pieces]. */
        val packed: Boolean,
        val compressionType: Int,
        internal val ref: Any,
        /** A symbolic link's target as stored (relative to the link's folder, or absolute). */
        val linkTarget: String? = null,
        /** A further name of a file that is already listed (a hard link): the bundle-relative path of that file. */
        val aliasOf: String? = null,
    )
}

object BundleLinks {
    /** [path] is to become a copy of [target]; both relative to the bundle, [target] a real file or folder. */
    class Link(val path: String, val target: String)

    class Result(
        val links: List<Link>,
        /** "path -> target (why)" of every link that is not followed. */
        val skipped: List<String>,
        /** Bytes the copies take. */
        val bytes: Long,
    )

    private fun dirOf(path: String): String = if ('/' in path) path.substringBeforeLast('/') else ""

    fun resolve(items: List<ImageFs.Item>): Result {
        val real = HashMap<String, ImageFs.Item>()
        val raw = HashMap<String, String>()
        for (it in items) {
            if (it.isSymlink) raw[it.path] = it.linkTarget ?: "" else if (it.aliasOf == null) real[it.path] = it
        }

        /** [path] (bundle-relative; its components may be links, "." or "..") as a path of real folders and files. */
        fun follow(path: String, depth: Int): String? {
            if (depth > 16) return null
            var cur = ArrayList<String>()
            for (c in path.split('/')) {
                when (c) {
                    "", "." -> continue
                    ".." -> if (cur.isEmpty()) return null else cur.removeAt(cur.size - 1)
                    else -> cur.add(c)
                }
                val t = raw[cur.joinToString("/")] ?: continue
                if (t.isEmpty() || t.startsWith("/")) return null
                val r = follow((cur.dropLast(1) + t.split('/')).joinToString("/"), depth + 1) ?: return null
                cur = ArrayList(r.split('/').filter { it.isNotEmpty() })
            }
            return cur.joinToString("/")
        }

        val links = ArrayList<Link>()
        val skipped = ArrayList<String>()
        for ((p, t) in raw.entries.sortedBy { it.key }) {
            val why = when {
                t.isEmpty() -> "no target"
                t.startsWith("/") -> "absolute path"
                else -> {
                    val r = follow(listOf(dirOf(p), t).filter { it.isNotEmpty() }.joinToString("/"), 0)
                    when {
                        r == null -> "leads out of the bundle or loops"
                        r.isEmpty() || p == r || p.startsWith("$r/") -> "points at a folder it lies in"
                        real[r] == null -> "nothing there"
                        else -> {
                            links += Link(p, r)
                            null
                        }
                    }
                }
            }
            if (why != null) skipped += "$p -> $t ($why)"
        }
        for (it in items) if (it.aliasOf != null) links += Link(it.path, it.aliasOf)

        /** Bytes a copy of the real path [r] takes: the file, or everything in the folder, copies of links in it included. */
        fun bytesOf(r: String, depth: Int): Long {
            val item = real[r] ?: return 0
            if (!item.isDir) return item.size
            if (depth > 16) return 0
            val prefix = "$r/"
            return real.values.filter { !it.isDir && it.path.startsWith(prefix) }.sumOf { it.size } +
                links.filter { it.path.startsWith(prefix) }.sumOf { bytesOf(it.target, depth + 1) }
        }
        return Result(links, skipped, links.sumOf { bytesOf(it.target, 0) })
    }

    private fun copyFile(from: java.io.File, to: java.io.File) {
        to.parentFile?.mkdirs()
        java.io.FileInputStream(from).use { input ->
            java.io.FileOutputStream(to).use { output ->
                val buf = ByteArray(4 * 1024 * 1024)
                while (true) {
                    val n = input.read(buf)
                    if (n <= 0) break
                    output.write(buf, 0, n)
                }
                output.fd.sync()
            }
        }
    }

    private fun copyTree(from: java.io.File, to: java.io.File, depth: Int) {
        if (depth > 128) throw java.io.IOException("folders nested too deep under ${from.path}")
        if (from.isDirectory) {
            to.mkdirs()
            for (child in from.listFiles().orEmpty()) copyTree(child, java.io.File(to, child.name), depth + 1)
        } else {
            copyFile(from, to)
        }
    }

    /**
     * Makes the copies under [dest] (the installed bundle). A link whose target folder still waits for a link of its
     * own inside it is made after that one, so the copy is complete. Running it again makes every copy anew (an
     * interrupted run leaves nothing half-made behind). Returns the paths that could not be made.
     */
    fun materialize(dest: java.io.File, links: List<Link>): List<String> {
        val pending = ArrayList(links)
        var progress = true
        while (pending.isNotEmpty() && progress) {
            progress = false
            for (l in pending.toList()) {
                val from = java.io.File(dest, l.target)
                if (!from.exists()) continue
                if (pending.any { it !== l && (it.path == l.target || it.path.startsWith(l.target + "/")) }) continue
                val to = java.io.File(dest, l.path)
                if (to.exists()) to.deleteRecursively()
                copyTree(from, to, 0)
                pending.remove(l)
                progress = true
            }
        }
        return pending.map { it.path }
    }
}
