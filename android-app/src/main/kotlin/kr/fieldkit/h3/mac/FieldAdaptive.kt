package kr.fieldkit.h3.mac

/**
 * Optional 16:9 display requests. Only the drawable can acknowledge a request. Changing
 * the Android surface first would hide a game that ignored the resize. UI thread only.
 */
class FieldAdaptive private constructor(private val ceiling: Int, private val floor: Int) {
    enum class Cause(private val labelId: Int) {
        GPU(R.string.fk_gpu_load), MEMORY(R.string.fk_free_ram), THERMAL(R.string.fk_thermal_load), RECOVER(R.string.fk_load_decreased);

        val label get() = str(labelId)
    }
    enum class Status(private val labelId: Int) {
        REQUEST(R.string.fk_requested), APPLIED(R.string.fk_confirmed), ROLLBACK(R.string.fk_cancelled);

        val label get() = str(labelId)
    }
    data class Change(val status: Status, val from: Int, val to: Int, val cause: Cause) {
        fun log() = "FKH3 stage=performance check=adaptive status=${status.name.lowercase()} from=$from to=$to cause=${cause.name.lowercase()}"
        fun label() = str(R.string.fk_resolution_change, from, to, status.label, cause.label)
    }
    companion object {
        private val steps = listOf(540, 720, 900, 1080)
        fun floors(height: Int): List<Int> = when (height) {
            720 -> listOf(0, 540)
            900, 1080 -> listOf(0, 540, 720)
            else -> listOf(0)
        }

        fun create(height: Int, floor: Int, current: Int = height): FieldAdaptive? =
            if (floor != 0 && floor in floors(height) && current in steps && current in floor..height)
                FieldAdaptive(height, floor).also { it.height = current }
            else null

        private val pattern = Regex("""FKH3 stage=performance check=adaptive status=(request|applied|rollback) from=(540|720|900|1080) to=(540|720|900|1080) cause=(gpu|memory|thermal|recover)""")
        fun parse(line: String): Change? {
            val (status, from, to, cause) = pattern.matchEntire(line)?.destructured ?: return null
            val delta = steps.indexOf(to.toInt()) - steps.indexOf(from.toInt())
            if (delta != (if (cause == "recover") 1 else -1)) return null
            return Change(Status.valueOf(status.uppercase()), from.toInt(), to.toInt(), Cause.valueOf(cause.uppercase()))
        }
    }

    private var height = ceiling
    private var pending: Change? = null
    val awaitingSize get() = pending != null
    private var deadline = 0L
    private var cooldown = 0L
    private var lastTime = -1L
    private var lastFrames = 0L
    private var reason: Cause? = null
    private var since = 0L
    var stopped = false
        private set

    fun sample(now: Long, active: Boolean, frames: Long, fps10: Long, drawsPerSec: Long, target: Int,
               gpu: Int, available: Long, low: Boolean, thermal: Int, width: Int, drawable: Int): Change? {
        if (stopped) return null
        val fresh = frames > lastFrames && now > lastTime
        val continuous = lastTime >= 0 && now - lastTime in 500L..2500L
        lastFrames = frames
        lastTime = now
        val safe = active && !low && available >= 768 && thermal in 0..2
        pending?.let { request ->
            // If the game already changed size, keep its surface in sync even if conditions changed.
            if (fresh && drawable == request.to && width * 9 == drawable * 16) {
                height = drawable
                pending = null
                cooldown = now + 12_000
                return request.copy(status = Status.APPLIED)
            }
            if (!safe || now >= deadline) {
                pending = null
                stopped = true
                return request.copy(status = Status.ROLLBACK)
            }
            return null
        }

        // Ignore loading screens, menus with few draws, pauses, video and stale stats.
        if (!safe || !fresh || !continuous || now < cooldown || fps10 <= 0 || drawsPerSec < fps10 * 6 ||
            drawable != height || width * 9 != height * 16 || gpu !in 1..100) {
            reason = null
            return null
        }
        // A 30 FPS thermal hold can already be active at Android LIGHT. Do not chase a
        // higher target by dropping resolution when the frame rate is sitting at that cap.
        val goal = if (target > 0) target else 60
        val nearHold = thermal == 1 && goal > 30 && fps10 in 290L..310L
        // Conservative pixel-cost estimate for the NEXT size. At 540p, 60% GPU load
        // could become 107% at 720p and immediately trigger another downshift.
        val nextHeight = steps.getOrNull(steps.indexOf(height) + 1) ?: height
        val roomToGrow = gpu * nextHeight * nextHeight <= 85 * height * height
        val cause = when {
            available < 1200 -> Cause.MEMORY
            thermal == 2 -> if (gpu >= 80) Cause.THERMAL else null
            !nearHold && gpu >= 88 && fps10 < goal * 9 -> Cause.GPU
            thermal == 0 && available >= 2048 && gpu <= 60 && roomToGrow && fps10 >= goal * 9.5 -> Cause.RECOVER
            else -> null
        }
        if (cause != reason) {
            reason = cause
            since = now
        }
        if (cause == null) return null
        val up = cause == Cause.RECOVER
        if (now - since < (if (up) 20_000L else 5_000L)) return null
        if (if (up) height >= ceiling else height <= floor) return null
        val next = steps[steps.indexOf(height) + if (up) 1 else -1]
        reason = null
        deadline = now + 8_000
        return Change(Status.REQUEST, height, next, cause).also { pending = it }
    }
}
