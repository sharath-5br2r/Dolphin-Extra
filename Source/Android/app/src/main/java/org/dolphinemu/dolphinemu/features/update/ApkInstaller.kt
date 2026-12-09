// SPDX-License-Identifier: GPL-2.0-or-later

package org.dolphinemu.dolphinemu.features.update

import android.app.PendingIntent
import android.content.BroadcastReceiver
import android.content.Context
import android.content.Intent
import android.content.IntentFilter
import android.content.pm.PackageInstaller
import android.net.Uri
import android.os.Build
import android.provider.Settings
import androidx.core.content.ContextCompat
import kotlinx.coroutines.CancellationException
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.suspendCancellableCoroutine
import kotlinx.coroutines.withContext
import java.io.File
import java.io.IOException
import kotlin.coroutines.resume

sealed interface InstallOutcome {
    data object Installed : InstallOutcome
    data object Aborted : InstallOutcome
    data class Failed(val message: String) : InstallOutcome
}

interface InstallerApi {
    fun canInstall(): Boolean
    fun openPermissionSettings()
    suspend fun install(apk: File, ask: (show: () -> Unit) -> Unit): InstallOutcome
}

class ApkInstaller(
    private val context: Context,
    private val startActivity: (Intent) -> Unit
) : InstallerApi {

    override fun canInstall(): Boolean =
        Build.VERSION.SDK_INT < Build.VERSION_CODES.O || context.packageManager.canRequestPackageInstalls()

    override fun openPermissionSettings() {
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.O) {
            startActivity(
                Intent(
                    Settings.ACTION_MANAGE_UNKNOWN_APP_SOURCES,
                    Uri.parse("package:${context.packageName}")
                )
            )
        }
    }

    override suspend fun install(
        apk: File,
        ask: (show: () -> Unit) -> Unit
    ): InstallOutcome {
        val installer = context.packageManager.packageInstaller
        var sessionId = NO_SESSION
        val session = try {
            withContext(Dispatchers.IO) {
                val params = PackageInstaller.SessionParams(
                    PackageInstaller.SessionParams.MODE_FULL_INSTALL
                )
                params.setAppPackageName(context.packageName)
                sessionId = installer.createSession(params)
                installer.openSession(sessionId).also { s ->
                    s.openWrite("update.apk", 0, apk.length()).use { out ->
                        apk.inputStream().use { it.copyTo(out) }
                        s.fsync(out)
                    }
                }
            }
        } catch (e: CancellationException) {
            abandon(installer, sessionId)
            throw e
        } catch (e: IOException) {
            abandon(installer, sessionId)
            return InstallOutcome.Failed(e.message ?: "Failed to stage update APK.")
        } catch (e: RuntimeException) {
            abandon(installer, sessionId)
            return InstallOutcome.Failed(e.message ?: e.javaClass.simpleName)
        }

        return suspendCancellableCoroutine { continuation ->
            val action = "${context.packageName}.INSTALL_STATUS.${System.nanoTime()}"
            val receiver = object : BroadcastReceiver() {
                override fun onReceive(received: Context, intent: Intent) {
                    val status = intent.getIntExtra(
                        PackageInstaller.EXTRA_STATUS,
                        PackageInstaller.STATUS_FAILURE
                    )
                    val outcome = when (status) {
                        PackageInstaller.STATUS_PENDING_USER_ACTION -> {
                            userActionIntent(intent)?.let { prompt ->
                                ask { startActivity(prompt) }
                            }
                            return
                        }
                        PackageInstaller.STATUS_SUCCESS -> InstallOutcome.Installed
                        PackageInstaller.STATUS_FAILURE_ABORTED -> InstallOutcome.Aborted
                        else -> InstallOutcome.Failed(
                            intent.getStringExtra(PackageInstaller.EXTRA_STATUS_MESSAGE)
                                ?: "Installer failed (status $status)"
                        )
                    }
                    runCatching { context.unregisterReceiver(this) }
                    if (continuation.isActive) continuation.resume(outcome)
                }
            }

            ContextCompat.registerReceiver(
                context,
                receiver,
                IntentFilter(action),
                ContextCompat.RECEIVER_NOT_EXPORTED
            )
            continuation.invokeOnCancellation {
                runCatching { context.unregisterReceiver(receiver) }
                runCatching { session.abandon() }
            }

            val pendingFlags = PendingIntent.FLAG_UPDATE_CURRENT or
                if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.S) PendingIntent.FLAG_MUTABLE else 0
            val pending = PendingIntent.getBroadcast(
                context,
                0,
                Intent(action).setPackage(context.packageName),
                pendingFlags
            )

            try {
                session.commit(pending.intentSender)
                session.close()
            } catch (e: RuntimeException) {
                runCatching { context.unregisterReceiver(receiver) }
                runCatching { session.abandon() }
                if (continuation.isActive) {
                    continuation.resume(InstallOutcome.Failed(e.message ?: e.javaClass.simpleName))
                }
            }
        }
    }

    private fun abandon(installer: PackageInstaller, sessionId: Int) {
        if (sessionId != NO_SESSION) runCatching { installer.abandonSession(sessionId) }
    }

    private fun userActionIntent(intent: Intent): Intent? =
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.TIRAMISU) {
            intent.getParcelableExtra(Intent.EXTRA_INTENT, Intent::class.java)
        } else {
            @Suppress("DEPRECATION")
            intent.getParcelableExtra(Intent.EXTRA_INTENT)
        }

    private companion object {
        const val NO_SESSION = -1
    }
}
