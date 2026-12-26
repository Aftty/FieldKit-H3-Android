package kr.fieldkit.h3.mac

import android.content.Context
import android.content.res.ColorStateList
import android.graphics.*
import android.graphics.drawable.GradientDrawable
import android.graphics.drawable.RippleDrawable
import android.view.*
import android.widget.*

enum class FieldPage(val title: Int) {
    HOME(R.string.fk_play), STORE(R.string.fk_steam), INPUT(R.string.fk_controls),
    GPU(R.string.fk_graphics), LOG(R.string.fk_status), SETTINGS(R.string.fk_settings)
}

/** Fixed navigation while the selected page scrolls. Supports narrow multi-window displays. */
class FieldShell(ctx: Context, val content: ScrollView, private val select: (FieldPage)->Unit) : LinearLayout(ctx) {
    private val nav = LinearLayout(ctx)
    private val rail = ScrollView(ctx)
    private val row = HorizontalScrollView(ctx).apply {
        // Let the six buttons share the full width, but keep their touch targets
        // scrollable in split screen and when large fonts need extra room.
        isFillViewport = true
        isHorizontalScrollBarEnabled = false
    }
    private var wide: Boolean? = null
    private val tabs = mutableMapOf<FieldPage,TextView>()
    private var page = FieldPage.HOME
    private fun dp(n: Int) = (n*resources.displayMetrics.density+0.5f).toInt()

    init {
        setBackgroundColor(0xff101013.toInt())
        setOnApplyWindowInsetsListener { _,ins ->
            val safe = ins.getInsets(WindowInsets.Type.systemBars() or WindowInsets.Type.displayCutout())
            setPadding(safe.left,safe.top,safe.right,safe.bottom)
            ins
        }
    }

    override fun onSizeChanged(w:Int,h:Int,ow:Int,oh:Int) {
        val horizontal = w-paddingLeft-paddingRight >= dp(590) && w>h
        if (horizontal == wide) return
        wide = horizontal
        // Layout changes are applied outside measure/layout, including a window resize.
        post { if (wide == horizontal) arrange(horizontal) }
    }

    private fun arrange(horizontal:Boolean) {
        removeAllViews()
        rail.removeAllViews()
        row.removeAllViews()
        nav.removeAllViews()
        tabs.clear()
        orientation = if(horizontal) HORIZONTAL else VERTICAL
        nav.orientation = if(horizontal) VERTICAL else HORIZONTAL
        val compact = height-paddingTop-paddingBottom < dp(386)
        val tall = if(compact) 47 else 53
        if (horizontal) {
            rail.isVerticalScrollBarEnabled=false
            rail.addView(nav,FrameLayout.LayoutParams(-1,-2))
            addView(rail,LayoutParams(dp(140),-1))
            addView(content,LayoutParams(0,-1,1f))
            nav.setPadding(dp(8),dp(if(compact) 0 else 13),dp(8),dp(6))
            nav.addView(TextView(context).apply {
                text="FIELDKIT"
                letterSpacing=.12f
                textSize=14f
                typeface=Typeface.DEFAULT_BOLD
                gravity=Gravity.CENTER_VERTICAL
                setTextColor(Color.WHITE)
                setPadding(dp(9),0,dp(9),0)
                setCompoundDrawablesWithIntrinsicBounds(R.drawable.field_mark,0,0,0)
                compoundDrawablePadding=dp(7)
            },LayoutParams(-1,dp(if(compact) 46 else 53)))
        } else {
            addView(content,LayoutParams(-1,0,1f))
            row.addView(nav,FrameLayout.LayoutParams(-2,-2))
            addView(row,LayoutParams(-1,-2))
            nav.setPadding(dp(6),dp(6),dp(6),dp(6))
        }
        for (key in FieldPage.entries) {
            val button=TextView(context).apply {
                text=str(key.title)
                typeface=Typeface.DEFAULT_BOLD
                val icon = when(key) {
                    FieldPage.HOME -> R.drawable.field_play
                    FieldPage.STORE -> R.drawable.field_download
                    FieldPage.INPUT -> R.drawable.field_controls
                    FieldPage.GPU -> R.drawable.field_screen
                    FieldPage.LOG -> R.drawable.field_pulse
                    FieldPage.SETTINGS -> R.drawable.field_settings
                }
                if (horizontal) {
                    gravity=Gravity.CENTER_VERTICAL
                    setPadding(dp(13),0,dp(13),0)
                    textSize=15f
                    setCompoundDrawablesWithIntrinsicBounds(icon,0,0,0)
                    compoundDrawablePadding=dp(10)
                } else {
                    gravity=Gravity.CENTER
                    setPadding(dp(3),dp(7),dp(3),dp(7))
                    minWidth=dp(48)
                    minHeight=dp(52)
                    textSize=12f
                    setSingleLine()
                    setCompoundDrawablesWithIntrinsicBounds(0,icon,0,0)
                    compoundDrawablePadding=dp(4)
                }
                isFocusable=true
                setOnClickListener { select(key) }
            }
            nav.addView(button,if(horizontal) LayoutParams(-1,dp(tall)) else LayoutParams(-2,-2,1f))
            tabs[key]=button
        }
        mark(page)
    }

    fun mark(selected: FieldPage) {
        val reveal = page != selected || tabs[selected]?.isSelected == false
        page=selected
        for ((k,v) in tabs) {
            v.text = str(k.title)
            val on = k==selected
            v.isSelected=on
            v.setTextColor(if(on) Color.WHITE else 0xffb6b6bf.toInt())
            v.compoundDrawableTintList=ColorStateList.valueOf(if(on) 0xffff5362.toInt() else 0xffa4a4ae.toInt())
            v.background=RippleDrawable(ColorStateList.valueOf(0x26ffffff),GradientDrawable().apply {
                setColor(if(on) 0xff352127.toInt() else Color.TRANSPARENT)
                cornerRadius=dp(9).toFloat()
            },null)
        }
        if (reveal && wide == false) {
            row.post {
                val tab = tabs[page] ?: return@post
                if (wide == false) row.smoothScrollTo((tab.left + tab.right - row.width) / 2, 0)
            }
        }
    }
}

/** Original city silhouette. Does not depend on extracting, loading or distributing game artwork. */
class FieldCover(ctx: Context) : LinearLayout(ctx) {
    init {
        // Size the skyline from its text. A separate match-parent View can take
        // the whole viewport when the enclosing ScrollView measures its content.
        orientation = VERTICAL
        setWillNotDraw(false)
    }

    private val paint=Paint(Paint.ANTI_ALIAS_FLAG)
    private val city = Path()
    private var sky:Shader?=null
    private var vignette:Shader?=null
    private val clip=Path()
    override fun onSizeChanged(w:Int,h:Int,oldw:Int,oldh:Int) {
        if(w<=0 || h<=0) return
        val x=w.toFloat()
        val y=h.toFloat()
        clip.reset()
        val r=14*resources.displayMetrics.density
        clip.addRoundRect(0f,0f,x,y,r,r,Path.Direction.CW)
        sky=LinearGradient(0f,0f,0f,y, intArrayOf(0xff371321.toInt(),0xffb72439.toInt(),0xff481726.toInt()),null,Shader.TileMode.CLAMP)
        vignette=LinearGradient(0f,0f,x,0f,intArrayOf(0xff151519.toInt(),0xf01a161b.toInt(),0x00111111),floatArrayOf(0f,.36f,.8f),Shader.TileMode.CLAMP)
        city.reset()
        val rng=java.util.Random(36L)
        var l=x*.35f
        while (l<x) {
            val b=y*(.03f+rng.nextFloat()*.083f)
            val t=y*(.52f+rng.nextFloat()*.37f)
            city.addRect(l,t,l+b,y,Path.Direction.CW)
            if (rng.nextBoolean()) city.addRect(l+b*.3f,t-y*.05f,l+b*.7f,t,Path.Direction.CW)
            l+=b+2
        }
        city.moveTo(x*.795f,y*.18f)
        city.lineTo(x*.799f,y*.35f)
        city.lineTo(x*.816f,y*.41f)
        city.lineTo(x*.823f,y)
        city.lineTo(x*.767f,y)
        city.lineTo(x*.774f,y*.41f)
        city.lineTo(x*.791f,y*.35f)
        city.close()
    }
    override fun onDraw(c:Canvas) {
        val w=width.toFloat()
        val h=height.toFloat()
        c.save()
        c.clipPath(clip)
        paint.shader=sky
        c.drawRect(0f,0f,w,h,paint)
        paint.shader=null
        paint.color=0xffff6059.toInt()
        c.drawCircle(w*.79f,h*.5f,minOf(w*.17f,h*.425f),paint)
        paint.color=0x37ffb7a1
        for (i in 1..6) c.drawRect(w*.48f,h*(.31f+.06f*i),w,h*(.314f+.06f*i),paint)
        paint.color=0xff21161e.toInt()
        c.drawPath(city,paint)
        paint.color=0xff121216.toInt()
        for(i in 0..13) {
            val left=w*(.41f+i*.048f)
            c.drawRect(left,h*(.71f+(i*11%7)*.033f),left+w*.047f,h,paint)
        }
        paint.shader=vignette
        c.drawRect(0f,0f,w,h,paint)
        paint.shader=null
        c.restore()
    }
}
