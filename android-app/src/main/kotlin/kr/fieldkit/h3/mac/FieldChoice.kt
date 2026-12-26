package kr.fieldkit.h3.mac

import android.content.Context
import android.widget.ArrayAdapter
import android.widget.Spinner

/** FieldKit uses dark surfaces even if the system spinner theme expects a light background. */
internal class FieldChoice(context: Context, items: List<String>, initial: Int) :
    Spinner(context, MODE_DROPDOWN) {

    init {
        backgroundTintList = null
        setBackgroundResource(R.drawable.field_choice_background)
        setPadding(0, 0, 0, 0)
        setPopupBackgroundResource(R.color.field_choice_popup)
        setItems(items, initial)
    }

    fun setItems(labels: List<String>, index: Int) {
        adapter = ArrayAdapter(context, R.layout.field_choice, labels).apply {
            setDropDownViewResource(R.layout.field_choice_option)
        }
        setSelection(index.coerceAtLeast(0))
    }
}
