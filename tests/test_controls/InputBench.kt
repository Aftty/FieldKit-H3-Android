// Desktop microbenchmark for syncPointers and pointerMove. Excludes Android, JNI and rendering.
package kr.fieldkit.h3.mac
import java.lang.management.ManagementFactory
object Capture : ControlSink {
    var checksum = 1
    override fun pad(buttons:Int,lx:Float,ly:Float,rx:Float,ry:Float,lt:Float,rt:Float) {checksum = 31*checksum+rx.toBits()+ry.toBits()+buttons}
    override fun key(code:Int, down:Boolean) {}
    override fun mouseButton(button:Int,down:Boolean) {}
    override fun mouseMove(dx:Float,dy:Float) {}
    override fun mouseMoveTo(nx:Float,ny:Float) {}
    override fun mousePointer(nx:Float,ny:Float,dnx:Float,dny:Float) {}
    override fun mouseScroll(dx:Float,dy:Float) {}
    override fun haptic(){}
    override fun service(bind:ControlElement.Bind){}
}
fun main() {
    bench(false)
    bench(true)
    benchSticks()
}
private fun bench(holdButton: Boolean) {
    val e=ControlsEngine(Capture)
    e.setProfile(ControlTemplates.fieldProfile("field2"))
    e.layout(2000f,900f,1f)
    e.menuMode=false
    e.pointerDown(1,1200f,396f,0)
    val bean=ManagementFactory.getThreadMXBean() as com.sun.management.ThreadMXBean
    check(bean.isThreadAllocatedMemorySupported)
    bean.isThreadAllocatedMemoryEnabled = true
    val id=Thread.currentThread().id
    val ids = if (holdButton) {
        val button = e.items.first { it.el.bind == ControlElement.Bind.PAD_BUTTON &&
            it.el.press == ControlElement.Press.HOLD && it.el.codes.firstOrNull() in 0..31 }
        e.pointerDown(2, button.cx, button.cy, 0)
        check(button.pressed && e.pointerCount == 2)
        intArrayOf(2, 1)
    } else intArrayOf(1)
    repeat(7){run->
        val allocated=bean.getThreadAllocatedBytes(id)
        val begin=System.nanoTime()
        for(i in 0 until 100000) {
            val now=run*100000L+i+1
            e.syncPointers(ids,now)
            e.pointerMove(1,1295f+(i%38),396f+(i%21),now)
        }
        val ns=(System.nanoTime()-begin)/100000
        val bytes=(bean.getThreadAllocatedBytes(id)-allocated)/100000.0
        println("pointers=${ids.size} run=$run bytes=$bytes ns=$ns checksum="+Capture.checksum)
    }
}

/** Deliver identical samples through each API. Compare the state visible after each MOVE. */
private fun benchSticks() {
    class Sticks : ControlSink by NoSink {
        var reports = 0
        var axes = 0L
        override fun pad(buttons: Int, lx: Float, ly: Float, rx: Float, ry: Float, lt: Float, rt: Float) {
            reports++
            axes = (ly.toBits().toLong() shl 32) or (rx.toBits().toLong() and 0xffffffffL)
        }
    }
    val events = 200_000
    val trace = LongArray(events)
    for (batch in listOf(false, true)) {
        val sink = Sticks()
        val engine = ControlsEngine(sink)
        engine.setProfile(ControlTemplates.fieldProfile("field2"))
        engine.layout(2000f, 900f, 1f)
        val left = engine.items.first { it.el.id == "move" }
        val ids = intArrayOf(2, 3)
        val x = floatArrayOf(left.cx, 1200f)
        val y = floatArrayOf(left.cy, 396f)
        for (i in ids.indices) engine.pointerDown(ids[i], x[i], y[i], i + 1L)
        sink.reports = 0
        repeat(events) { i ->
            val now = i + 100L
            y[0] = left.cy - 50f - i % 20
            x[1] = 1280f + i % 20
            if (batch) {
                engine.movePointers(ids, 2, now, { x[it] }, { y[it] })
                check(trace[i] == sink.axes) { "Stick axes changed at event $i" }
            } else {
                engine.syncPointers(ids, now, 2)
                for (j in ids.indices) engine.pointerMove(ids[j], x[j], y[j], now)
                trace[i] = sink.axes
            }
        }
        println("simultaneous sticks batch=$batch events=$events reports=${sink.reports}")
        check(sink.reports == if (batch) events else 2 * events)
    }
}
