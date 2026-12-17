package works.airos.summit.browser

import org.json.JSONObject
import org.wpewebkit.wpeview.WebPage
import java.time.LocalDate
import java.time.LocalTime
import java.time.temporal.IsoFields

/**
 * A date, time or colour field the person tapped. WPE has no picker of its own for these: a date field took typed
 * digits from a hardware keyboard and nothing from a touch (no keyboard came up), and a colour field did nothing.
 * As Chrome does, a tap on one opens a picker (BrowserScreen's FormPickerDialog), which puts the value in the field
 * with input and change events.
 */
class FormPicker(val tab: Tab, val type: String, val value: String, val min: String, val max: String, val required: Boolean) {
  /** The field's value as a date, its time part for datetime-local; null when empty or malformed. */
  val date: LocalDate? get() = parseDate(type, value)
  val time: LocalTime? get() = parseTime(type, value)
  val minDate: LocalDate? get() = parseDate(type, min)
  val maxDate: LocalDate? get() = parseDate(type, max)

  /** The value the field takes for a date and a time, in its type's format (the HTML value formats). */
  fun format(date: LocalDate?, time: LocalTime?): String = when (type) {
    "date" -> date?.toString()
    "month" -> date?.let { "%04d-%02d".format(it.year, it.monthValue) }
    "week" -> date?.let { "%04d-W%02d".format(it.get(IsoFields.WEEK_BASED_YEAR), it.get(IsoFields.WEEK_OF_WEEK_BASED_YEAR)) }
    "time" -> time?.let { "%02d:%02d".format(it.hour, it.minute) }
    "datetime-local" -> if (date == null || time == null) null else "${date}T%02d:%02d".format(time.hour, time.minute)
    else -> null
  }.orEmpty()

  companion object {
    val TYPES = setOf("date", "time", "datetime-local", "month", "week", "color")

    private fun parseDate(type: String, value: String): LocalDate? = runCatching {
      when (type) {
        "date" -> LocalDate.parse(value)
        "datetime-local" -> LocalDate.parse(value.substringBefore('T'))
        "month" -> LocalDate.parse("$value-01")
        "week" -> {
          val (year, week) = value.split("-W").map(String::toInt)
          LocalDate.of(year, 1, 4).with(IsoFields.WEEK_OF_WEEK_BASED_YEAR, week.toLong()).with(java.time.DayOfWeek.MONDAY)
        }
        else -> null
      }
    }.getOrNull()

    private fun parseTime(type: String, value: String): LocalTime? = runCatching {
      when (type) {
        "time" -> LocalTime.parse(value)
        "datetime-local" -> LocalTime.parse(value.substringAfter('T'))
        else -> null
      }
    }.getOrNull()
  }
}

internal object FormPickers {
  // In Summit's world of the page (TextSelection.WORLD), which keeps the field for set(). The point is in the page
  // view's logical pixels (selection.js), the page's own coordinates differ by the pinch zoom and the viewport offset.
  private fun findScript(x: Float, y: Float) = """
    (() => {
      const v = window.visualViewport;
      const x = $x / (v ? v.scale : 1) + (v ? v.offsetLeft : 0), y = $y / (v ? v.scale : 1) + (v ? v.offsetTop : 0);
      const e = document.elementFromPoint(x, y);
      if (!e || e.localName !== 'input' || e.disabled || e.readOnly) return null;
      const type = (e.getAttribute('type') || '').toLowerCase();
      if (!${FormPicker.TYPES.joinToString(",", "[", "]") { "'$it'" }}.includes(type) || e.type !== type) return null;
      globalThis.summitPickerField = e;
      if (document.activeElement !== e) e.focus({ preventScroll: true });
      return { type, value: e.value, min: e.min, max: e.max, required: e.required };
    })()
  """.trimIndent()

  /** Looks for a field to pick a value for at a tap (the page view's logical pixels). */
  fun find(tab: Tab, page: WebPage, x: Float, y: Float, found: (FormPicker) -> Unit) {
    if (page.isDestroyed) return
    page.evaluateJavascriptInWorld(TextSelection.WORLD, findScript(x, y)) { json ->
      val field = runCatching { JSONObject(json) }.getOrNull() ?: return@evaluateJavascriptInWorld
      found(FormPicker(tab, field.optString("type"), field.optString("value"), field.optString("min"),
        field.optString("max"), field.optBoolean("required")))
    }
  }

  /**
   * Puts a value in the field, through the value setter of the element itself (not a page's own over it, so a
   * framework that tracks the value, as React does, sees the change in the input event), as a person would.
   */
  fun set(picker: FormPicker, value: String) {
    val page = picker.tab.page ?: return
    if (page.isDestroyed) return
    page.evaluateJavascriptInWorld(TextSelection.WORLD, """
      (() => {
        const e = globalThis.summitPickerField;
        if (!e || !e.isConnected || e.disabled || e.readOnly || e.type !== ${JSONObject.quote(picker.type)}) return false;
        Object.getOwnPropertyDescriptor(HTMLInputElement.prototype, 'value').set.call(e, ${JSONObject.quote(value)});
        e.dispatchEvent(new Event('input', { bubbles: true, composed: true }));
        e.dispatchEvent(new Event('change', { bubbles: true }));
        return true;
      })()
    """.trimIndent(), null)
  }
}
