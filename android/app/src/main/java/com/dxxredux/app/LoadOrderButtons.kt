package com.dxxredux.app

import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.PaddingValues
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.filled.KeyboardArrowDown
import androidx.compose.material.icons.filled.KeyboardArrowUp
import androidx.compose.material3.Checkbox
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.unit.Dp
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp

/** Neighbor indices refer to the displayed group, which may be a subset of the saved list */
@Composable
internal fun LoadOrderButtons(
    index: Int,
    total: Int,
    onMove: (Int) -> Unit,
    onRemove: () -> Unit,
    enabled: Boolean = true,
    removeLabel: String = "\u2717",
) {
    if (index > 0) {
        IconButton(enabled = enabled, onClick = { onMove(index - 1) }, modifier = Modifier.size(24.dp)) {
            Icon(Icons.Filled.KeyboardArrowUp, "Move up", modifier = Modifier.size(16.dp))
        }
    } else {
        Spacer(modifier = Modifier.size(24.dp))
    }
    if (index < total - 1) {
        IconButton(enabled = enabled, onClick = { onMove(index + 1) }, modifier = Modifier.size(24.dp)) {
            Icon(Icons.Filled.KeyboardArrowDown, "Move down", modifier = Modifier.size(16.dp))
        }
    } else {
        Spacer(modifier = Modifier.size(24.dp))
    }
    TextButton(
        enabled = enabled,
        onClick = onRemove,
        contentPadding = PaddingValues(horizontal = 4.dp, vertical = 0.dp),
        modifier = Modifier.height(24.dp),
    ) {
        Text(removeLabel, fontSize = 12.sp, color = Color(0xFFFF5252))
    }
}

@Composable
internal fun AudioSourceRow(
    src: AudioSourceManager.AudioSource,
    index: Int,
    total: Int,
    onToggle: (Boolean) -> Unit,
    onMove: (Int) -> Unit,
    onRemove: () -> Unit,
    onInfo: (() -> Unit)? = null,
    enabled: Boolean = true,
    removeLabel: String = "\u2717",
    startPadding: Dp = 4.dp,
) {
    Row(
        modifier =
            Modifier
                .fillMaxWidth()
                .padding(start = startPadding, bottom = 4.dp),
        verticalAlignment = Alignment.CenterVertically,
    ) {
        Checkbox(
            checked = src.enabled,
            enabled = enabled,
            onCheckedChange = onToggle,
            modifier = Modifier.size(20.dp).tvFocusBorder(),
        )
        Spacer(modifier = Modifier.width(6.dp))
        Text(
            text = "${src.discLabel} (${src.audioTrackCount} tracks)",
            fontSize = 12.sp,
            color =
                if (src.enabled) {
                    MaterialTheme.colorScheme.onSurface
                } else {
                    MaterialTheme.colorScheme.onSurfaceVariant
                },
            modifier = Modifier.weight(1f).then(if (onInfo != null) Modifier.clickable(onClick = onInfo) else Modifier),
        )
        LoadOrderButtons(index, total, onMove, onRemove, enabled, removeLabel)
    }
}
