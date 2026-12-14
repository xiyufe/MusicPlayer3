// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 xiyufe

package com.musicplayer3.ui

import androidx.compose.foundation.Canvas
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.clickable
import androidx.compose.foundation.gestures.detectVerticalDragGestures
import androidx.compose.foundation.horizontalScroll
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.PaddingValues
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.offset
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.LazyListScope
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Slider
import androidx.compose.material3.Tab
import androidx.compose.material3.TabRow
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateListOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.geometry.Size
import androidx.compose.ui.graphics.PathEffect
import androidx.compose.ui.graphics.StrokeCap
import androidx.compose.ui.graphics.drawscope.Stroke
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.Dp
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import kotlin.math.cos
import kotlin.math.roundToInt
import kotlin.math.sin

/**
 * The equaliser, effects and reverb screen.
 *
 * Three pages share one destination because the bottom bar has one door for them
 * (`Destination.Equalizer`); giving each its own destination would spend three of
 * the bar's five slots on one subject.  The tabs are the same three the reference
 * layout has, in the same order, so the screen still reads as that design.
 *
 * **Nothing here changes the sound.**  `core/` has no DSP graph -- there is no
 * equaliser, no reverb, no tempo shifter in the C++ side -- so every value on this
 * screen lives in a `remember` owned by the screen, changes what is drawn, and is
 * read by nobody else.  The banner at the top says that out loud: a control that
 * looks like it shapes the audio while it does not is worse than no control.
 * When the engine grows a DSP graph the state moves into a ViewModel and the
 * setters call it; the layout itself should not have to move.
 *
 * Sizes come from the reference screenshots behind `docs/AndroidUI.md` §11
 * (faders 32 x 62 dp, chips 36 dp tall, knobs 69 / 86 / 103 / 115 / 122 / 152
 * dp), but only the shapes: that reference's brown-and-peach palette belongs to
 * someone else's app, and this app is Material 3 purple, so every colour below
 * is a `colorScheme` role.
 */
@Composable
fun EqualizerScreen(modifier: Modifier = Modifier) {
    // The whole page state is one object so the tab functions do not have to
    // thread twenty parameters through each other.  It is deliberately not
    // saveable: there is no store to save to yet, and a value that survives
    // rotation but not a restart would be a worse promise than none.
    val state = remember { EqualizerUiState() }

    Column(modifier = modifier.fillMaxSize()) {
        TabRow(
            selectedTabIndex = state.tab,
            containerColor = MaterialTheme.colorScheme.surface,
            contentColor = MaterialTheme.colorScheme.primary,
        ) {
            TabLabels.forEachIndexed { index, label ->
                Tab(
                    selected = state.tab == index,
                    onClick = { state.tab = index },
                    text = { Text(label, fontSize = 13.sp) },
                )
            }
        }

        // Read the tab here rather than inside the LazyColumn builder: that
        // builder is not a composable scope, so a read inside it would be
        // observed by this screen's scope anyway, and saying so explicitly
        // keeps the intent clear.
        val tab = state.tab
        LazyColumn(
            modifier = Modifier.weight(1f),
            contentPadding = PaddingValues(start = 24.dp, end = 24.dp, top = 12.dp, bottom = 28.dp),
            verticalArrangement = Arrangement.spacedBy(18.dp),
        ) {
            item { EngineNotice() }
            when (tab) {
                0 -> equalizerTab(state)
                1 -> effectsTab(state)
                else -> reverbTab(state)
            }
        }
    }
}

// --- state -----------------------------------------------------------------

private val TabLabels = listOf("均衡器", "效果", "混响")

/** The ten bands the reference layout shows, low to high. */
private val BandHz = listOf(16, 20, 25, 32, 40, 50, 63, 80, 100, 125)

/** Reverb parameters, in the reference layout's 3 x 2 reading order. */
private val ReverbLabels = listOf("潮湿混响", "过滤器", "淡入淡出", "预延时", "预延时混合", "大小")

private val PresetNames = listOf("自定义", "流行", "摇滚", "爵士", "古典", "人声")

/**
 * Everything the three tabs edit.
 *
 * Floats are normalised 0..1 (or -1..1 where the parameter is signed) rather
 * than in the units the labels print, because the knob gesture produces a
 * fraction and every unit conversion then happens in one place: the formatter.
 */
private class EqualizerUiState {
    var tab by mutableStateOf(0)

    var eqEnabled by mutableStateOf(true)
    var preset by mutableStateOf("自定义")
    var preamp by mutableStateOf(0f)
    var tone by mutableStateOf(false)
    var limiter by mutableStateOf(false)
    var bass by mutableStateOf(0f)
    var treble by mutableStateOf(0f)

    var balance by mutableStateOf(0f)
    var widen by mutableStateOf(0.35f)
    var tempo by mutableStateOf(1f)
    var mono by mutableStateOf(false)
    var volume by mutableStateOf(0.7f)

    val gains = mutableStateListOf<Float>().apply { repeat(BandHz.size) { add(0f) } }
    val reverb = mutableStateListOf<Float>().apply { repeat(ReverbLabels.size) { add(0.35f) } }
    var mix by mutableStateOf(0.3f)
    var reverbOn by mutableStateOf(true)
    var carMode by mutableStateOf(false)
}

// --- tab 1: equaliser ------------------------------------------------------

private fun LazyListScope.equalizerTab(state: EqualizerUiState) {
    item { SectionTitle("十段均衡 · Hz") }
    item {
        // Ten 40 dp columns do not fit a 360 dp phone (400 dp of track), so the
        // strip scrolls sideways instead of shrinking the faders below a
        // fingertip.  The page keeps its 24 dp edges; only the strip scrolls.
        Row(
            modifier = Modifier.fillMaxWidth().horizontalScroll(rememberScrollState()),
            horizontalArrangement = Arrangement.spacedBy(4.dp),
        ) {
            BandHz.forEachIndexed { index, hz ->
                BandFader(
                    hz = hz,
                    gain = state.gains[index],
                    onGain = { state.gains[index] = it },
                )
            }
        }
    }
    item {
        // Preamp is a slider rather than a knob: it is a single value on a row
        // that already has a label and a number, and a 69 dp knob beside them
        // would leave the slider no room to be dragged on a narrow phone.
        Row(
            modifier = Modifier.fillMaxWidth(),
            verticalAlignment = Alignment.CenterVertically,
        ) {
            Column(modifier = Modifier.width(64.dp)) {
                Text("增益", fontSize = 13.sp, color = MaterialTheme.colorScheme.onSurface)
                Text(
                    text = formatSigned(state.preamp),
                    fontSize = 13.sp,
                    color = MaterialTheme.colorScheme.onSurfaceVariant,
                )
            }
            Slider(
                value = state.preamp,
                onValueChange = { state.preamp = it },
                valueRange = -12f..12f,
                modifier = Modifier.weight(1f),
            )
        }
    }
    item {
        Column(verticalArrangement = Arrangement.spacedBy(10.dp)) {
            Row(
                modifier = Modifier.fillMaxWidth().horizontalScroll(rememberScrollState()),
                horizontalArrangement = Arrangement.spacedBy(10.dp),
            ) {
                EqChip(
                    label = if (state.eqEnabled) "已开启" else "已关闭",
                    selected = state.eqEnabled,
                    onClick = { state.eqEnabled = !state.eqEnabled },
                )
                PresetNames.forEach { name ->
                    EqChip(
                        label = name,
                        selected = state.preset == name,
                        onClick = {
                            state.preset = name
                            presetCurve(name).forEachIndexed { index, db ->
                                state.gains[index] = db
                            }
                        },
                    )
                }
            }
            Row(horizontalArrangement = Arrangement.spacedBy(10.dp)) {
                EqChip("音调", state.tone) { state.tone = !state.tone }
                EqChip("压限器", state.limiter) { state.limiter = !state.limiter }
            }
        }
    }
    item {
        Row(
            modifier = Modifier.fillMaxWidth(),
            horizontalArrangement = Arrangement.SpaceEvenly,
            verticalAlignment = Alignment.Top,
        ) {
            // 69 dp is the reference size for the two-tone pair; it is also the
            // largest knob that fits beside a label inside a 360 dp page.
            LabeledKnob(
                label = "低音",
                value = formatSigned(state.bass),
                fraction = (state.bass + 1f) / 2f,
                diameter = 69.dp,
                onFraction = { state.bass = it * 2f - 1f },
            )
            LabeledKnob(
                label = "高音",
                value = formatSigned(state.treble),
                fraction = (state.treble + 1f) / 2f,
                diameter = 69.dp,
                onFraction = { state.treble = it * 2f - 1f },
            )
        }
    }
}

/**
 * A canned gain curve per preset, in dB.
 *
 * Cosmetic on purpose, and the comment says so rather than the UI: the presets
 * are here because a preset row with nothing behind it is a row of dead buttons,
 * and moving the faders is the only visible effect a preset can have while the
 * engine ignores them.  When the engine lands, these arrays become the values
 * the DSP graph is asked for, not a drawing.
 */
private fun presetCurve(name: String): FloatArray {
    val flat = FloatArray(BandHz.size)
    return when (name) {
        "流行" -> floatArrayOf(2f, 3f, 3f, 1f, 0f, -1f, -1f, 1f, 3f, 4f)
        "摇滚" -> floatArrayOf(4f, 3f, 1f, -1f, -2f, -1f, 1f, 3f, 4f, 5f)
        "爵士" -> floatArrayOf(3f, 2f, 1f, 2f, -1f, -1f, 0f, 1f, 2f, 2f)
        "古典" -> floatArrayOf(4f, 3f, 2f, 1f, 0f, 0f, -1f, -2f, -2f, -1f)
        "人声" -> floatArrayOf(-3f, -2f, -1f, 1f, 4f, 4f, 3f, 1f, 0f, -1f)
        else -> flat
    }
}

// --- tab 2: effects --------------------------------------------------------

private fun LazyListScope.effectsTab(state: EqualizerUiState) {
    item { SectionTitle("平衡与声场") }
    item {
        Row(
            modifier = Modifier.fillMaxWidth(),
            horizontalArrangement = Arrangement.SpaceBetween,
            verticalAlignment = Alignment.Top,
        ) {
            LabeledKnob(
                label = "平衡",
                value = "%+.2f".format(state.balance),
                fraction = (state.balance + 1f) / 2f,
                diameter = 103.dp,
                onFraction = { state.balance = it * 2f - 1f },
            )
            LabeledKnob(
                label = "扩展立体声",
                value = percent(state.widen),
                fraction = state.widen,
                diameter = 103.dp,
                onFraction = { state.widen = it },
            )
        }
    }
    item { SectionTitle("变速") }
    item {
        Row(
            modifier = Modifier.fillMaxWidth(),
            horizontalArrangement = Arrangement.SpaceBetween,
            verticalAlignment = Alignment.CenterVertically,
        ) {
            EqChip("变速", state.tempo != 1f) { state.tempo = 1f }
            Column(horizontalAlignment = Alignment.CenterHorizontally) {
                LabeledKnob(
                    label = "速度",
                    value = "%.2fx".format(state.tempo),
                    fraction = (state.tempo - 0.5f) / 1.5f,
                    diameter = 115.dp,
                    onFraction = { state.tempo = 0.5f + it * 1.5f },
                )
            }
            // + on top, - underneath, both 52 x 40 dp with a 20 dp radius: the
            // reference has them stacked, and stacking keeps them inside the
            // page width next to a 115 dp knob.
            Column(verticalArrangement = Arrangement.spacedBy(6.dp)) {
                StepButton("+") { state.tempo = (state.tempo + 0.05f).coerceAtMost(2f) }
                StepButton("−") { state.tempo = (state.tempo - 0.05f).coerceAtLeast(0.5f) }
            }
        }
    }
    item {
        Row(
            modifier = Modifier.fillMaxWidth(),
            horizontalArrangement = Arrangement.SpaceBetween,
        ) {
            EqChip("单声道", state.mono) { state.mono = !state.mono }
            EqChip("重置") {
                state.balance = 0f
                state.widen = 0.35f
                state.tempo = 1f
                state.mono = false
                state.volume = 0.7f
            }
        }
    }
    item { SectionTitle("音量") }
    item {
        Box(modifier = Modifier.fillMaxWidth(), contentAlignment = Alignment.Center) {
            LabeledKnob(
                label = "音量",
                value = percent(state.volume),
                fraction = state.volume,
                diameter = 152.dp,
                onFraction = { state.volume = it },
            )
        }
    }
}

// --- tab 3: reverb ---------------------------------------------------------

private fun LazyListScope.reverbTab(state: EqualizerUiState) {
    item { SectionTitle("混响参数") }
    item {
        // 3 x 2 of 86 dp knobs: 258 dp of knob plus the page's 48 dp of edges is
        // 306 dp, which is the widest fixed row that still fits a 320 dp phone
        // without scrolling.
        Column(verticalArrangement = Arrangement.spacedBy(14.dp)) {
            for (row in 0 until 2) {
                Row(
                    modifier = Modifier.fillMaxWidth(),
                    horizontalArrangement = Arrangement.SpaceBetween,
                ) {
                    for (column in 0 until 3) {
                        val index = row * 3 + column
                        LabeledKnob(
                            label = ReverbLabels[index],
                            value = "%.2f".format(state.reverb[index]),
                            fraction = state.reverb[index],
                            diameter = 86.dp,
                            onFraction = { state.reverb[index] = it },
                        )
                    }
                }
            }
        }
    }
    item {
        Row(
            modifier = Modifier.fillMaxWidth().horizontalScroll(rememberScrollState()),
            horizontalArrangement = Arrangement.spacedBy(10.dp),
        ) {
            EqChip("混响", state.reverbOn) { state.reverbOn = !state.reverbOn }
            EqChip("车载", state.carMode) { state.carMode = !state.carMode }
            EqChip("保存") { /* No store yet; the chip exists so the row matches the design. */ }
            EqChip("重置") { state.reverb.indices.forEach { state.reverb[it] = 0.35f } }
        }
    }
    item {
        Row(
            modifier = Modifier.fillMaxWidth(),
            horizontalArrangement = Arrangement.SpaceBetween,
            verticalAlignment = Alignment.CenterVertically,
        ) {
            Column {
                Text(
                    text = "混合",
                    fontSize = 13.sp,
                    color = MaterialTheme.colorScheme.onSurface,
                )
                Text(
                    text = "%.2f".format(state.mix),
                    fontSize = 13.sp,
                    color = MaterialTheme.colorScheme.onSurfaceVariant,
                )
            }
            LabeledKnob(
                label = "干湿比",
                value = "%.2f".format(state.mix),
                fraction = state.mix,
                diameter = 122.dp,
                onFraction = { state.mix = it },
            )
        }
    }
}

// --- pieces ----------------------------------------------------------------

/**
 * The one thing this screen must not hide.
 *
 * It is a banner and not a line of caption text because the failure mode it
 * guards against is a user turning a knob, hearing nothing, and concluding the
 * app is broken rather than the feature absent.
 */
@Composable
private fun EngineNotice() {
    Box(
        modifier = Modifier
            .fillMaxWidth()
            .clip(RoundedCornerShape(12.dp))
            .background(MaterialTheme.colorScheme.surfaceContainerHigh)
            .padding(horizontal = 14.dp, vertical = 8.dp),
    ) {
        Text(
            text = "参数尚未接入音频引擎，改动不会影响播放",
            fontSize = 12.sp,
            color = MaterialTheme.colorScheme.onSurfaceVariant,
        )
    }
}

@Composable
private fun SectionTitle(text: String) {
    Text(
        text = text,
        fontSize = 15.sp,
        fontWeight = FontWeight.Medium,
        color = MaterialTheme.colorScheme.onSurface,
    )
}

/**
 * One frequency band.
 *
 * The whole pill travels inside the track rather than a handle sliding inside a
 * fixed pill: that is the correction the reference design asked for, and it also
 * makes the drag map to a single dimension (where the finger is), which is what
 * `detectVerticalDragGestures` is good at.
 */
@Composable
private fun BandFader(hz: Int, gain: Float, onGain: (Float) -> Unit) {
    val pillWidth = 32.dp
    val pillHeight = 62.dp
    val trackHeight = 200.dp
    val travel = (trackHeight - pillHeight) / 2f
    val fraction = ((gain + 15f) / 30f).coerceIn(0f, 1f)

    val guideColor = MaterialTheme.colorScheme.outlineVariant
    val pillColor = MaterialTheme.colorScheme.primaryContainer
    val handleColor = MaterialTheme.colorScheme.onPrimaryContainer

    Column(
        modifier = Modifier.width(40.dp),
        horizontalAlignment = Alignment.CenterHorizontally,
    ) {
        Box(
            modifier = Modifier
                .width(pillWidth)
                .height(trackHeight)
                .pointerInput(Unit) {
                    val pillPx = pillHeight.toPx()
                    val trackPx = trackHeight.toPx()
                    // The gesture is read by position, not by accumulated delta,
                    // so a finger that lands on the strip jumps to that value --
                    // the same behaviour as the platform slider.
                    fun applyAt(y: Float) {
                        val f = 1f - (y - pillPx / 2f) / (trackPx - pillPx)
                        onGain(f.coerceIn(0f, 1f) * 30f - 15f)
                    }
                    detectVerticalDragGestures(
                        onDragStart = { applyAt(it.y) },
                    ) { change, _ ->
                        change.consume()
                        applyAt(change.position.y)
                    }
                },
            // Centre-anchored, so `offset` is a signed displacement from the
            // middle: +travel at the bottom, -travel at the top.  Anchoring at
            // the top instead would spend only half the track on the travel.
            contentAlignment = Alignment.Center,
        ) {
            Canvas(modifier = Modifier.fillMaxSize()) {
                val dash = PathEffect.dashPathEffect(floatArrayOf(3.dp.toPx(), 6.dp.toPx()))
                val inset = 32.dp.toPx()
                listOf(inset, size.height - inset).forEach { y ->
                    drawLine(
                        color = guideColor,
                        start = Offset(0f, y),
                        end = Offset(size.width, y),
                        strokeWidth = 1.dp.toPx(),
                        pathEffect = dash,
                    )
                }
            }
            Box(
                modifier = Modifier
                    .offset(y = travel * (1f - fraction))
                    .width(pillWidth)
                    .height(pillHeight)
                    .clip(RoundedCornerShape(50))
                    .background(pillColor),
                contentAlignment = Alignment.Center,
            ) {
                // The 11 x 4 dp handle is the only mark on the pill, so a
                // selected band is readable at a glance without a second colour.
                Box(
                    modifier = Modifier
                        .width(11.dp)
                        .height(4.dp)
                        .clip(CircleShape)
                        .background(handleColor),
                )
            }
        }
        Spacer(Modifier.height(8.dp))
        Text(text = hz.toString(), fontSize = 13.sp, color = MaterialTheme.colorScheme.onSurfaceVariant)
        Text(text = "%+.1f".format(gain), fontSize = 13.sp, color = MaterialTheme.colorScheme.onSurfaceVariant)
    }
}

/**
 * A round knob with a label and a readout.
 *
 * Drag is vertical and absolute: `fraction = 1 - y / height`, which is the
 * mapping the reference spec lists and the one a thumb expects on a phone.
 * There is no rotation gesture on purpose -- at 69-152 dp a rotary drag
 * misfires far more often than a vertical one, which every platform slider has
 * already trained the user for.
 */
@Composable
private fun LabeledKnob(
    label: String,
    value: String,
    fraction: Float,
    diameter: Dp,
    onFraction: (Float) -> Unit,
) {
    val trackColor = MaterialTheme.colorScheme.surfaceContainerHighest
    val arcColor = MaterialTheme.colorScheme.primary
    val dotColor = MaterialTheme.colorScheme.onPrimary

    Column(horizontalAlignment = Alignment.CenterHorizontally) {
        Canvas(
            modifier = Modifier
                .size(diameter)
                .pointerInput(diameter) {
                    val heightPx = size.height.toFloat().coerceAtLeast(1f)
                    fun applyAt(y: Float) = onFraction((1f - y / heightPx).coerceIn(0f, 1f))
                    detectVerticalDragGestures(
                        onDragStart = { applyAt(it.y) },
                    ) { change, _ ->
                        change.consume()
                        applyAt(change.position.y)
                    }
                },
        ) {
            val radius = size.minDimension / 2f
            drawCircle(color = trackColor, radius = radius)

            // The arc starts at the lower left and sweeps clockwise, so the gap
            // sits at the bottom where a knob's "off" position reads naturally.
            val stroke = 3.dp.toPx()
            drawArc(
                color = arcColor,
                startAngle = 135f,
                sweepAngle = 270f * fraction.coerceIn(0f, 1f),
                useCenter = false,
                topLeft = Offset(stroke, stroke),
                size = Size(size.width - stroke * 2f, size.height - stroke * 2f),
                style = Stroke(width = stroke, cap = StrokeCap.Round),
            )

            // One line instead of a tick ring: the value is already printed
            // under the knob, so the line only has to say which way is up.
            val radians = Math.toRadians((-135.0 + 270.0 * fraction.coerceIn(0f, 1f)))
            val direction = Offset(sin(radians).toFloat(), -cos(radians).toFloat())
            drawLine(
                color = dotColor,
                start = center + direction * (radius * 0.30f),
                end = center + direction * (radius * 0.74f),
                strokeWidth = 3.dp.toPx(),
                cap = StrokeCap.Round,
            )
        }
        Spacer(Modifier.height(8.dp))
        Text(text = label, fontSize = 12.sp, color = MaterialTheme.colorScheme.onSurface)
        Spacer(Modifier.height(2.dp))
        Text(text = value, fontSize = 13.sp, color = MaterialTheme.colorScheme.onSurfaceVariant)
    }
}

/**
 * A chip, 36 dp tall with a full-round corner.
 *
 * Hand-rolled rather than `FilterChip` because the reference row is a set of
 * pills of arbitrary width with a 1 dp hairline; `FilterChip` brings a 32 dp
 * minimum height, its own container and a check icon, and fighting all three
 * would be more code than this.
 */
@Composable
private fun EqChip(
    label: String,
    selected: Boolean = false,
    onClick: () -> Unit,
) {
    val shape = RoundedCornerShape(18.dp)
    val borderColor = if (selected) {
        MaterialTheme.colorScheme.primary
    } else {
        MaterialTheme.colorScheme.outlineVariant
    }
    val textColor = if (selected) {
        MaterialTheme.colorScheme.onSurface
    } else {
        MaterialTheme.colorScheme.onSurfaceVariant
    }

    Box(
        modifier = Modifier
            .height(36.dp)
            .clip(shape)
            .border(1.dp, borderColor, shape)
            .clickable(onClick = onClick)
            .padding(horizontal = 18.dp),
        contentAlignment = Alignment.Center,
    ) {
        Text(
            text = label,
            fontSize = 13.sp,
            fontWeight = if (selected) FontWeight.Medium else FontWeight.Normal,
            color = textColor,
        )
    }
}

/** A 52 x 40 dp stepper, used by 变速 for its two 0.05 steps. */
@Composable
private fun StepButton(symbol: String, onClick: () -> Unit) {
    val shape = RoundedCornerShape(20.dp)
    Box(
        modifier = Modifier
            .width(52.dp)
            .height(40.dp)
            .clip(shape)
            .border(1.dp, MaterialTheme.colorScheme.outlineVariant, shape)
            .clickable(onClick = onClick),
        contentAlignment = Alignment.Center,
    ) {
        Text(text = symbol, fontSize = 16.sp, color = MaterialTheme.colorScheme.primary)
    }
}

// --- formatting ------------------------------------------------------------

/** `+0.42` / `-0.10`: signed, two decimals, for the pan and tone knobs. */
private fun formatSigned(value: Float): String = "%+.2f".format(value)

/** `35 %`: the knobs whose parameter is naturally a percentage. */
private fun percent(value: Float): String = "${(value * 100f).roundToInt()} %"
