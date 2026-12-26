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
    val e=ControlsEngine(Capture)
    e.setProfile(ControlTemplates.fieldProfile("field2"))
    e.layout(2000f,900f,1f)
    e.menuMode=false
    e.pointerDown(1,1200f,396f,0)
    val bean=ManagementFactory.getThreadMXBean() as com.sun.management.ThreadMXBean
    check(bean.isThreadAllocatedMemorySupported)
    bean.isThreadAllocatedMemoryEnabled = true
    val id=Thread.currentThread().id
    val ids=intArrayOf(1)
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
        println("run=$run bytes=$bytes ns=$ns checksum="+Capture.checksum)
    }
}
