package works.airos.summit.ui

import android.text.format.DateFormat
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.DatePicker
import androidx.compose.material3.DatePickerDialog
import androidx.compose.material3.ExperimentalMaterial3Api
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.SelectableDates
import androidx.compose.material3.Slider
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.material3.TimePicker
import androidx.compose.material3.rememberDatePickerState
import androidx.compose.material3.rememberTimePickerState
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.key
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.selected
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.unit.dp
import works.airos.summit.browser.Browser
import works.airos.summit.browser.FormPicker
import java.time.Instant
import java.time.LocalDate
import java.time.LocalTime
import java.time.ZoneOffset

/**
 * The picker for a date, time or colour field the person tapped (Browser.formPicker): Android's calendar and clock,
 * as Chrome shows. A date and time field asks for the date, then the time. Clear empties a field that may be empty.
 */
@Composable
internal fun FormPickerDialog(browser: Browser, picker: FormPicker) {
  key(picker) {
    val cancel = { browser.finishFormPicker(null) }
    val clear = if (!picker.required && picker.value.isNotEmpty()) ({ browser.finishFormPicker("") }) else null
    when (picker.type) {
      "color" -> ColourDialog(picker.value, onCancel = cancel) { browser.finishFormPicker(it) }
      "time" -> TimeDialog(picker.time, onCancel = cancel, onClear = clear) { browser.finishFormPicker(picker.format(null, it)) }
      "datetime-local" -> {
        var date by remember { mutableStateOf<LocalDate?>(null) }
        val picked = date
        if (picked == null) DateDialog(picker, onCancel = cancel, onClear = clear) { date = it }
        else TimeDialog(picker.time, onCancel = cancel, onClear = null) { browser.finishFormPicker(picker.format(picked, it)) }
      }
      else -> DateDialog(picker, onCancel = cancel, onClear = clear) { browser.finishFormPicker(picker.format(it, null)) }
    }
  }
}

private fun LocalDate.utcMillis() = atStartOfDay(ZoneOffset.UTC).toInstant().toEpochMilli()
private fun utcDate(millis: Long) = Instant.ofEpochMilli(millis).atZone(ZoneOffset.UTC).toLocalDate()

@Composable
private fun DialogButtons(onCancel: () -> Unit, onClear: (() -> Unit)?) {
  Row {
    if (onClear != null) TextButton(onClick = onClear) { Text("Clear") }
    TextButton(onClick = onCancel) { Text("Cancel") }
  }
}

@OptIn(ExperimentalMaterial3Api::class)
@Composable
private fun DateDialog(picker: FormPicker, onCancel: () -> Unit, onClear: (() -> Unit)?, onPick: (LocalDate) -> Unit) {
  val min = picker.minDate
  val max = picker.maxDate?.takeUnless { min != null && it.isBefore(min) }
  val initial = picker.date ?: LocalDate.now().let { today ->
    if (min != null && today.isBefore(min)) min else if (max != null && today.isAfter(max)) max else today
  }
  // The calendar's years: the field's range, and always the date it shows.
  val first = minOf(min?.year ?: 1900, initial.year)
  val last = maxOf(max?.year ?: 2100, initial.year, first)
  val state = rememberDatePickerState(
    initialSelectedDateMillis = picker.date?.utcMillis(),
    initialDisplayedMonthMillis = initial.utcMillis(),
    yearRange = first..last,
    selectableDates = remember(min, max) {
      object : SelectableDates {
        override fun isSelectableDate(utcTimeMillis: Long): Boolean {
          val day = utcDate(utcTimeMillis)
          return (min == null || !day.isBefore(min)) && (max == null || !day.isAfter(max))
        }
        override fun isSelectableYear(year: Int) = (min == null || year >= min.year) && (max == null || year <= max.year)
      }
    },
  )
  DatePickerDialog(
    onDismissRequest = onCancel,
    confirmButton = {
      TextButton(onClick = { state.selectedDateMillis?.let { onPick(utcDate(it)) } }, enabled = state.selectedDateMillis != null) {
        Text("OK")
      }
    },
    dismissButton = { DialogButtons(onCancel, onClear) },
  ) {
    DatePicker(state)
  }
}

@OptIn(ExperimentalMaterial3Api::class)
@Composable
private fun TimeDialog(time: LocalTime?, onCancel: () -> Unit, onClear: (() -> Unit)?, onPick: (LocalTime) -> Unit) {
  val context = LocalContext.current
  val initial = time ?: LocalTime.now()
  val state = rememberTimePickerState(initialHour = initial.hour, initialMinute = initial.minute, is24Hour = DateFormat.is24HourFormat(context))
  AlertDialog(
    onDismissRequest = onCancel,
    confirmButton = { TextButton(onClick = { onPick(LocalTime.of(state.hour, state.minute)) }) { Text("OK") } },
    dismissButton = { DialogButtons(onCancel, onClear) },
    text = { Box(Modifier.fillMaxWidth().verticalScroll(rememberScrollState()), contentAlignment = Alignment.Center) { TimePicker(state) } },
  )
}

// Material's palette, with greys, black and white: a colour field's usual choices, as Chrome's swatches.
private val SWATCHES = listOf(
  0xF44336, 0xE91E63, 0x9C27B0, 0x673AB7, 0x3F51B5, 0x2196F3, 0x03A9F4,
  0x00BCD4, 0x009688, 0x4CAF50, 0x8BC34A, 0xCDDC39, 0xFFEB3B, 0xFFC107,
  0xFF9800, 0xFF5722, 0x795548, 0x9E9E9E, 0x607D8B, 0x000000, 0xFFFFFF,
)

private fun hex(rgb: Int) = "#%06x".format(rgb and 0xFFFFFF)

@Composable
private fun ColourDialog(value: String, onCancel: () -> Unit, onPick: (String) -> Unit) {
  var rgb by remember { mutableIntStateOf(runCatching { value.removePrefix("#").toInt(16) }.getOrDefault(0)) }
  AlertDialog(
    onDismissRequest = onCancel,
    title = { Text("Colour") },
    confirmButton = { TextButton(onClick = { onPick(hex(rgb)) }) { Text("OK") } },
    dismissButton = { TextButton(onClick = onCancel) { Text("Cancel") } },
    text = {
      Column(Modifier.verticalScroll(rememberScrollState())) {
        Row(verticalAlignment = Alignment.CenterVertically) {
          Box(Modifier.size(width = 64.dp, height = 36.dp).background(Color(0xFF000000 or rgb.toLong()), RoundedCornerShape(8.dp))
            .border(1.dp, MaterialTheme.colorScheme.outline, RoundedCornerShape(8.dp)))
          Spacer(Modifier.width(16.dp))
          Text(hex(rgb), style = MaterialTheme.typography.titleMedium)
        }
        Spacer(Modifier.height(16.dp))
        for (row in SWATCHES.chunked(7)) {
          Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.SpaceBetween) {
            for (swatch in row) {
              val chosen = swatch == rgb
              Box(Modifier.padding(vertical = 4.dp).size(32.dp)
                .border(if (chosen) 3.dp else 1.dp, if (chosen) MaterialTheme.colorScheme.primary else MaterialTheme.colorScheme.outlineVariant, CircleShape)
                .padding(if (chosen) 5.dp else 1.dp)
                .background(Color(0xFF000000 or swatch.toLong()), CircleShape)
                .semantics { contentDescription = hex(swatch); selected = chosen }
                .clickable(role = Role.RadioButton) { rgb = swatch })
            }
          }
        }
        Spacer(Modifier.height(8.dp))
        for ((label, shift) in listOf("Red" to 16, "Green" to 8, "Blue" to 0)) {
          Row(verticalAlignment = Alignment.CenterVertically) {
            Text(label, Modifier.width(56.dp), style = MaterialTheme.typography.bodyMedium)
            Slider(value = ((rgb shr shift) and 0xFF).toFloat(), valueRange = 0f..255f,
              onValueChange = { rgb = (rgb and (0xFF shl shift).inv()) or (it.toInt().coerceIn(0, 255) shl shift) },
              modifier = Modifier.weight(1f).semantics { contentDescription = label })
          }
        }
      }
    },
  )
}
