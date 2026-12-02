// SPDX-License-Identifier: GPL-2.0-or-later

package org.dolphinemu.dolphinemu.features.update

import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.ExperimentalLayoutApi
import androidx.compose.foundation.layout.FlowRow
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.verticalScroll
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.filled.Close
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.Card
import androidx.compose.material3.CardDefaults
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.LinearProgressIndicator
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.unit.dp
import org.dolphinemu.dolphinemu.R

@OptIn(ExperimentalLayoutApi::class)
@Composable
fun UpdateBannerHost(manager: AppUpdateManager, modifier: Modifier = Modifier) {
    val state by manager.state.collectAsState()
    val hidden by manager.hidden.collectAsState()
    var showWhatsNew by remember { mutableStateOf(false) }

    if (state == UpdateState.None || hidden) return

    val release = when (val s = state) {
        UpdateState.None -> return
        is UpdateState.Available -> s.release
        is UpdateState.Downloading -> s.release
        is UpdateState.Verifying -> s.release
        is UpdateState.NeedsPermission -> s.release
        is UpdateState.Installing -> s.release
        is UpdateState.Failed -> s.release
    }

    val isError = state is UpdateState.Failed
    val containerColor = if (isError) {
        MaterialTheme.colorScheme.errorContainer
    } else {
        MaterialTheme.colorScheme.secondaryContainer
    }
    val contentColor = if (isError) {
        MaterialTheme.colorScheme.onErrorContainer
    } else {
        MaterialTheme.colorScheme.onSecondaryContainer
    }

    val title: String
    val subtitle: String?
    when (val s = state) {
        is UpdateState.Available -> {
            title = stringResource(R.string.app_update_available, s.release.tagName)
            subtitle = stringResource(
                R.string.app_update_current_version,
                manager.build.versionName,
                formatMegabytes(s.release.apkSize)
            )
        }
        is UpdateState.Downloading -> {
            title = stringResource(R.string.app_update_downloading, s.release.tagName)
            subtitle = formatProgressMegabytes(s.done, s.total)
        }
        is UpdateState.Verifying -> {
            title = stringResource(R.string.app_update_verifying)
            subtitle = null
        }
        is UpdateState.NeedsPermission -> {
            title = stringResource(R.string.app_update_needs_permission)
            subtitle = if (s.refused) {
                stringResource(R.string.app_update_permission_instructions)
            } else {
                null
            }
        }
        is UpdateState.Installing -> {
            title = stringResource(R.string.app_update_installing, s.release.tagName)
            subtitle = null
        }
        is UpdateState.Failed -> {
            title = when (s.reason) {
                UpdateFailure.Download -> stringResource(R.string.app_update_failed_download)
                UpdateFailure.NotThisApp -> stringResource(R.string.app_update_failed_verify)
                UpdateFailure.Installer -> stringResource(R.string.app_update_failed_installer)
            }
            subtitle = s.message
        }
        UpdateState.None -> return
    }

    val hideable = state is UpdateState.Available || state is UpdateState.Failed

    Card(
        modifier = modifier
            .fillMaxWidth()
            .padding(horizontal = 12.dp, vertical = 8.dp),
        colors = CardDefaults.cardColors(
            containerColor = containerColor,
            contentColor = contentColor
        )
    ) {
        Column(
            modifier = Modifier.padding(12.dp),
            verticalArrangement = Arrangement.spacedBy(8.dp)
        ) {
            Row(
                modifier = Modifier.fillMaxWidth(),
                verticalAlignment = Alignment.Top,
                horizontalArrangement = Arrangement.SpaceBetween
            ) {
                Column(
                    modifier = Modifier.weight(1f),
                    verticalArrangement = Arrangement.spacedBy(4.dp)
                ) {
                    Text(text = title, style = MaterialTheme.typography.titleSmall)
                    if (subtitle != null) {
                        Text(text = subtitle, style = MaterialTheme.typography.bodySmall)
                    }
                }
                if (hideable) {
                    IconButton(onClick = { manager.hide() }) {
                        Icon(
                            imageVector = Icons.Default.Close,
                            contentDescription = stringResource(R.string.app_update_action_close)
                        )
                    }
                }
            }

            if (state is UpdateState.Downloading) {
                val dl = state as UpdateState.Downloading
                if (dl.total > 0L) {
                    LinearProgressIndicator(
                        progress = { (dl.done.toFloat() / dl.total.toFloat()).coerceIn(0f, 1f) },
                        modifier = Modifier.fillMaxWidth()
                    )
                } else {
                    LinearProgressIndicator(modifier = Modifier.fillMaxWidth())
                }
            }

            FlowRow(
                horizontalArrangement = Arrangement.spacedBy(8.dp),
                verticalArrangement = Arrangement.spacedBy(4.dp)
            ) {
                when (state) {
                    is UpdateState.Available -> {
                        OutlinedButton(onClick = { manager.update() }) {
                            Text(stringResource(R.string.app_update_action_update))
                        }
                        TextButton(onClick = { showWhatsNew = true }) {
                            Text(stringResource(R.string.app_update_action_whats_new))
                        }
                        TextButton(onClick = { manager.skip() }) {
                            Text(stringResource(R.string.app_update_action_skip))
                        }
                    }
                    is UpdateState.Downloading,
                    is UpdateState.Verifying,
                    is UpdateState.Installing -> {
                        OutlinedButton(onClick = { manager.cancel() }) {
                            Text(stringResource(android.R.string.cancel))
                        }
                    }
                    is UpdateState.NeedsPermission -> {
                        OutlinedButton(onClick = { manager.openPermissionSettings() }) {
                            Text(stringResource(R.string.app_update_action_open_settings))
                        }
                    }
                    is UpdateState.Failed -> {
                        OutlinedButton(onClick = { manager.update() }) {
                            Text(stringResource(R.string.app_update_action_try_again))
                        }
                    }
                    UpdateState.None -> {}
                }
            }
        }
    }

    if (showWhatsNew) {
        AlertDialog(
            onDismissRequest = { showWhatsNew = false },
            title = { Text(stringResource(R.string.app_update_whats_new_title, release.tagName)) },
            text = {
                Column(modifier = Modifier.verticalScroll(rememberScrollState())) {
                    Text(
                        text = release.releaseNotes.ifBlank {
                            stringResource(R.string.app_update_no_notes)
                        },
                        style = MaterialTheme.typography.bodyMedium
                    )
                }
            },
            confirmButton = {
                TextButton(onClick = {
                    showWhatsNew = false
                    manager.update()
                }) {
                    Text(stringResource(R.string.app_update_action_update))
                }
            },
            dismissButton = {
                TextButton(onClick = { showWhatsNew = false }) {
                    Text(stringResource(R.string.app_update_action_close))
                }
            }
        )
    }
}

internal fun formatMegabytes(bytes: Long): String =
    "%.1f MB".format(bytes.toDouble() / (1024.0 * 1024.0))

internal fun formatProgressMegabytes(done: Long, total: Long): String {
    val mb = 1024L * 1024L
    return if (total > 0L) "${done / mb} of ${total / mb} MB" else "${done / mb} MB"
}
