// SPDX-License-Identifier: GPL-2.0-or-later

package org.dolphinemu.dolphinemu.features.update

import android.content.Context
import android.content.Intent
import kotlinx.coroutines.CoroutineDispatcher
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.Job
import kotlinx.coroutines.SupervisorJob
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.coroutines.isActive
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import org.dolphinemu.dolphinemu.BuildConfig
import org.dolphinemu.dolphinemu.DolphinApplication
import java.io.File
import java.io.IOException
import java.util.concurrent.atomic.AtomicBoolean
import java.util.concurrent.atomic.AtomicLong

enum class UpdateFailure { Download, NotThisApp, Installer }

sealed interface UpdateState {
    data object None : UpdateState
    data class Available(val release: ForkRelease) : UpdateState
    data class Downloading(val release: ForkRelease, val done: Long, val total: Long) : UpdateState
    data class Verifying(val release: ForkRelease) : UpdateState
    data class NeedsPermission(val release: ForkRelease, val refused: Boolean) : UpdateState
    data class Installing(val release: ForkRelease) : UpdateState
    data class Failed(
        val release: ForkRelease,
        val reason: UpdateFailure,
        val message: String? = null
    ) : UpdateState
}

sealed interface CheckNowState {
    data object Idle : CheckNowState
    data object Checking : CheckNowState
    data class Done(val result: CheckResult) : CheckNowState
}

data class UpdateBuildInfo(
    val canUpdate: Boolean,
    val versionName: String
)

/**
 * Coordinates GitHub Releases update checks, APK downloads, signature/version verification, and
 * PackageInstaller hand-off across the app's lifecycle.
 */
class AppUpdateManager(
    private val scope: CoroutineScope,
    private val io: CoroutineDispatcher,
    private val source: UpdateSourceApi,
    val prefs: UpdatePrefsApi,
    private val apkFolder: File,
    private val ownFacts: () -> PackageFacts,
    private val archiveFacts: (File) -> PackageFacts?,
    private val installer: InstallerApi,
    val build: UpdateBuildInfo
) {
    private val _state = MutableStateFlow<UpdateState>(UpdateState.None)
    val state: StateFlow<UpdateState> = _state.asStateFlow()

    private val _hidden = MutableStateFlow(false)
    val hidden: StateFlow<Boolean> = _hidden.asStateFlow()

    private val _checkNowState = MutableStateFlow<CheckNowState>(CheckNowState.Idle)
    val checkNowState: StateFlow<CheckNowState> = _checkNowState.asStateFlow()

    private var startupAsked = false
    private var shownOnLibrary = false
    private var installingJob: Job? = null
    private var pendingQuestion: (() -> Unit)? = null
    private var installDue: Pair<ForkRelease, File>? = null
    private var askedPermission = false
    private var attempt = 0
    private var cancelAttempt: AtomicBoolean? = null
    private var stagedApk: File? = null

    init {
        apkFolder.listFiles()?.forEach { it.delete() }
    }

    fun startupCheck() {
        if (!build.canUpdate || !prefs.isAutoCheckEnabled() || startupAsked) return
        startupAsked = true
        scope.launch {
            val result = withContext(io) { source.check(build.versionName) }
            if (result is CheckResult.Newer &&
                result.release.tagName != prefs.skippedTag() &&
                offerable()
            ) {
                _state.value = UpdateState.Available(result.release)
                _hidden.value = false
            }
        }
    }

    fun checkNow(onFinished: ((CheckResult) -> Unit)? = null) {
        if (!build.canUpdate || _checkNowState.value == CheckNowState.Checking) return
        _checkNowState.value = CheckNowState.Checking
        scope.launch {
            val result = withContext(io) { source.check(build.versionName) }
            _checkNowState.value = CheckNowState.Done(result)
            if (result is CheckResult.Newer && offerable()) {
                _state.value = UpdateState.Available(result.release)
                _hidden.value = false
            }
            onFinished?.invoke(result)
        }
    }

    fun update() {
        val release = when (val s = _state.value) {
            is UpdateState.Available -> s.release
            is UpdateState.Failed -> s.release
            else -> return
        }
        dropApk()
        val mine = ++attempt
        val cancel = AtomicBoolean(false).also { cancelAttempt = it }
        val file = File(apkFolder, "update-$mine.apk")
        _state.value = UpdateState.Downloading(release, 0L, release.apkSize)

        val latestDone = AtomicLong(0L)
        val latestTotal = AtomicLong(release.apkSize)
        val progressScheduled = AtomicBoolean(false)

        scope.launch {
            val result = try {
                withContext(io) {
                    source.download(release, file) { done, total ->
                        if (!cancel.get()) {
                            latestDone.set(done)
                            latestTotal.set(total)
                            if (progressScheduled.compareAndSet(false, true)) {
                                scope.launch {
                                    progressScheduled.set(false)
                                    if (mine == attempt &&
                                        !cancel.get() &&
                                        _state.value is UpdateState.Downloading
                                    ) {
                                        _state.value = UpdateState.Downloading(
                                            release,
                                            latestDone.get(),
                                            latestTotal.get()
                                        )
                                    }
                                }
                            }
                        }
                        !cancel.get()
                    }
                }
            } catch (_: IOException) {
                withContext(io) { file.delete() }
                DownloadResult.Failed
            }

            if (mine != attempt || cancel.get()) {
                withContext(io) { file.delete() }
                return@launch
            }

            when (result) {
                DownloadResult.Cancelled -> _state.value = UpdateState.Available(release)
                DownloadResult.Failed ->
                    _state.value = UpdateState.Failed(release, UpdateFailure.Download)
                DownloadResult.Done -> {
                    _state.value = UpdateState.Verifying(release)
                    val valid = withContext(io) {
                        ApkCheck.verdict(ownFacts(), archiveFacts(file), release.tagName)
                    }
                    if (mine != attempt || cancel.get()) {
                        withContext(io) { file.delete() }
                    } else if (!valid) {
                        withContext(io) { file.delete() }
                        _state.value = UpdateState.Failed(release, UpdateFailure.NotThisApp)
                    } else {
                        stagedApk = file
                        installOrDefer(release, file)
                    }
                }
            }
        }
    }

    fun cancel() {
        val release = when (val s = _state.value) {
            is UpdateState.Downloading -> s.release
            is UpdateState.Verifying -> s.release
            is UpdateState.Installing -> s.release
            else -> return
        }
        cancelAttempt?.set(true)
        installingJob?.cancel()
        installingJob = null
        pendingQuestion = null
        installDue = null
        dropApk()
        _state.value = UpdateState.Available(release)
    }

    fun skip() {
        val release = when (val s = _state.value) {
            is UpdateState.Available -> s.release
            is UpdateState.Failed -> s.release
            else -> return
        }
        prefs.skipTag(release.tagName)
        _state.value = UpdateState.None
    }

    fun hide() {
        if (_state.value is UpdateState.Available || _state.value is UpdateState.Failed) {
            _hidden.value = true
        }
    }

    fun openPermissionSettings() {
        if (_state.value !is UpdateState.NeedsPermission) return
        askedPermission = true
        installer.openPermissionSettings()
    }

    fun onLibraryVisibilityChanged(visible: Boolean) {
        shownOnLibrary = visible
        if (!visible) return
        when (val s = _state.value) {
            is UpdateState.NeedsPermission -> stagedApk?.let { installOrDefer(s.release, it) }
            is UpdateState.Installing -> showPendingQuestion()
            else -> runInstallDue()
        }
    }

    private fun offerable(): Boolean =
        _state.value == UpdateState.None ||
            _state.value is UpdateState.Available ||
            _state.value is UpdateState.Failed

    private fun dropApk() {
        val file = stagedApk ?: return
        stagedApk = null
        scope.launch { withContext(io) { file.delete() } }
    }

    private fun installOrDefer(release: ForkRelease, file: File) {
        if (!shownOnLibrary) {
            installDue = release to file
        } else {
            runInstall(release, file)
        }
    }

    private fun runInstallDue() {
        val (release, file) = installDue ?: return
        installDue = null
        runInstall(release, file)
    }

    private fun runInstall(release: ForkRelease, file: File) {
        if (!installer.canInstall()) {
            _state.value = UpdateState.NeedsPermission(release, refused = askedPermission)
            return
        }
        _state.value = UpdateState.Installing(release)
        installingJob = scope.launch {
            val outcome = installer.install(file) { show ->
                pendingQuestion = show
                if (shownOnLibrary) showPendingQuestion()
            }
            if (!isActive) return@launch
            dropApk()
            when (outcome) {
                InstallOutcome.Installed -> _state.value = UpdateState.None
                InstallOutcome.Aborted -> _state.value = UpdateState.Available(release)
                is InstallOutcome.Failed ->
                    _state.value = UpdateState.Failed(
                        release,
                        UpdateFailure.Installer,
                        outcome.message
                    )
            }
        }
    }

    private fun showPendingQuestion() {
        val show = pendingQuestion ?: return
        pendingQuestion = null
        show()
    }

    companion object {
        @Volatile
        private var instance: AppUpdateManager? = null

        fun getInstance(context: Context): AppUpdateManager =
            instance ?: synchronized(this) {
                instance ?: create(context.applicationContext).also { instance = it }
            }

        private fun create(appContext: Context): AppUpdateManager {
            val startActivity: (Intent) -> Unit = { intent ->
                val activity = DolphinApplication.getAppActivity()
                if (activity != null) {
                    activity.startActivity(intent)
                } else {
                    intent.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK)
                    appContext.startActivity(intent)
                }
            }
            return AppUpdateManager(
                scope = CoroutineScope(SupervisorJob() + Dispatchers.Main.immediate),
                io = Dispatchers.IO,
                source = UpdateSource(),
                prefs = UpdatePrefs(appContext),
                apkFolder = File(appContext.cacheDir, "updates"),
                ownFacts = { ApkCheck.own(appContext) },
                archiveFacts = { file -> ApkCheck.ofArchive(appContext, file) },
                installer = ApkInstaller(appContext, startActivity),
                build = UpdateBuildInfo(
                    canUpdate = BuildConfig.CAN_SELF_UPDATE,
                    versionName = BuildConfig.VERSION_NAME
                )
            )
        }
    }
}
