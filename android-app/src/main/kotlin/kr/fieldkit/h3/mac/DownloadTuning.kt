package kr.fieldkit.h3.mac

/** Per run, with no extra probes. Measure useful bytes and include the cost of writing them. */
internal class DownloadTuning(private val ceiling:Int, start:Long, initial:Long) {
    companion object {
        const val MAX = 16
        private const val SECOND = 1_000_000_000L
    }
    private val base = minOf(8,ceiling)
    @Volatile var workers=base
        private set
    private var since=start
    private var bytes=initial
    private var previous=0.0
    private var nextTrial=start
    private var penalized=false
    private var rates=DoubleArray(0)
    private var turn=0
    private var samples=0

    @Synchronized fun resetServers() {
        rates=DoubleArray(0)
        turn=0
        samples=0
        penalized=true
    }

    // The caller reserves the chosen slot under the same lock as the in-flight counts.
    @Synchronized fun pick(n:Int, busy:(Int)->Int, resting:(Int)->Boolean):Int? {
        if (n<=0) return null
        if (rates.size!=n) rates=DoubleArray(n)
        val cap=maxOf(StoreDownload.PER_SERVER,(base+n-1)/n)
        val explore=samples%24==0
        var best:Int?=null
        var score=-1.0
        for (i in 0 until n) {
            val s=(turn+i)%n
            val active=busy(s)
            if(active>=cap || resting(s)) continue
            // Sample untried hosts once before returning to the best measured ones.
            val value=when {
                explore -> 1.0/(active+1)
                rates[s]==0.0 && active==0 -> Double.MAX_VALUE
                else -> rates[s]/(active+1)
            }
            if(value>score) { score=value; best=s }
        }
        if(best!=null) { samples++; turn=(best+1)%n }
        return best
    }

    @Synchronized fun success(server:Int, size:Int, ns:Long) {
        if(server !in rates.indices || ns<=0 || size<64*1024) return
        val speed=size.toDouble()/ns
        rates[server]=if(rates[server]==0.0) speed else rates[server]*0.75+speed*0.25
    }

    @Synchronized fun pressure() { penalized=true }

    @Synchronized fun sample(now:Long, done:Long, servers:Int) {
        val elapsed=now-since
        if(!penalized && elapsed<8*SECOND) return
        val capacity=minOf(ceiling,maxOf(base,servers*StoreDownload.PER_SERVER))
        val rate=(done-bytes).toDouble()/elapsed.coerceAtLeast(1)
        when {
            penalized || rate<=0 || workers>capacity -> {
                workers=base
                previous=0.0
                nextTrial=now+60*SECOND
            }
            previous>0 && rate<previous*1.05 -> {
                workers=maxOf(base,workers-4)
                previous=0.0
                nextTrial=now+60*SECOND
            }
            now>=nextTrial && workers+4<=capacity -> {
                previous=rate
                workers+=4
            }
            else -> previous=0.0
        }
        penalized=false
        since=now
        bytes=done
    }
}

/** The denominator of the ETA is installed bytes/s. A fresh phase or resume gets a fresh baseline. */
internal class TransferRate {
    private var at=0L
    private var bytes=-1L
    private var packed=0L
    var speed=0L
        private set
    var payload=0L
        private set
    fun update(now:Long, done:Long, transferred:Long) {
        if(bytes<0 || done<bytes || transferred<packed) {
            speed=0; payload=0
        } else {
            val elapsed=now-at
            if(elapsed<1_000_000_000L) return
            fun smooth(old:Long,delta:Long):Long {
                val rate=(delta*1e9/elapsed).toLong()
                return if(old==0L || delta==0L)rate else (old*0.65+rate*0.35).toLong()
            }
            speed=smooth(speed,done-bytes)
            payload=smooth(payload,transferred-packed)
        }
        at=now; bytes=done; packed=transferred
    }
    companion object {
        fun estimate(left:Long,speed:Long):String {
            if(left<=0 || speed<=0) return ""
            val seconds=1+(left-1)/speed
            val minutes=(seconds+59)/60
            return when {
                seconds<60 -> "Under a minute"
                minutes<60 -> "About $minutes min"
                minutes%60==0L -> "About ${minutes/60} hr"
                else -> "About ${minutes/60} hr ${minutes%60} min"
            }
        }
    }
}
