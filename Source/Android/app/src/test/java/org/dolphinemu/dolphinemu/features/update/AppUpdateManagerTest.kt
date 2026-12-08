// SPDX-License-Identifier: GPL-2.0-or-later

package org.dolphinemu.dolphinemu.features.update

import kotlinx.coroutines.CoroutineDispatcher
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.SupervisorJob
import kotlinx.coroutines.runBlocking
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test
import java.io.File
import java.nio.file.Files
import java.util.concurrent.CountDownLatch
import java.util.concurrent.TimeUnit
import kotlin.coroutines.CoroutineContext

class AppUpdateManagerTest {
    private val sampleRelease = ForkRelease(
        tagName = "2606-fork-15",
        publishedAt = "2026-11-30T00:00:00Z",
        releaseNotes = "Fixes",
        releaseUrl = "https://github.com/ilyalissoboi/dolphin/releases/tag/2606-fork-15",
        assetName = "dolphin-2606-fork-15-arm64-v8a.apk",
        apkUrl = "https://github.com/ilyalissoboi/dolphin/releases/download/2606-fork-15/dolphin-2606-fork-15-arm64-v8a.apk",
        apkSize = 1024L,
        expectedSha256 = null
    )

    private val own = PackageFacts(
        packageName = "org.dolphinemu.dolphinemu",
        versionCode = 100L,
        versionName = "2606-fork-14",
        signers = setOf("cert1")
    )

    private class FakePrefs(
        private var auto: Boolean = true,
        private var skipped: String? = null
    ) : UpdatePrefsApi {
        override fun isAutoCheckEnabled(): Boolean = auto
        override fun setAutoCheckEnabled(enabled: Boolean) {
            auto = enabled
        }

        override fun skippedTag(): String? = skipped
        override fun skipTag(tag: String) {
            skipped = tag
        }
    }

    private class FakeSource(
        var checkResult: CheckResult,
        var downloadResult: DownloadResult = DownloadResult.Done
    ) : UpdateSourceApi {
        override fun check(ownVersionName: String): CheckResult = checkResult
        override fun download(
            release: ForkRelease,
            file: File,
            onProgress: (Long, Long) -> Boolean
        ): DownloadResult {
            file.parentFile?.mkdirs()
            file.writeBytes(ByteArray(16))
            onProgress(release.apkSize, release.apkSize)
            return downloadResult
        }
    }

    private class FakeInstaller(
        var allowed: Boolean = true,
        var outcome: InstallOutcome = InstallOutcome.Installed
    ) : InstallerApi {
        var installCalls = 0
        override fun canInstall(): Boolean = allowed
        override fun openPermissionSettings() {}
        override suspend fun install(apk: File, ask: (show: () -> Unit) -> Unit): InstallOutcome {
            installCalls++
            return outcome
        }
    }

    @Test
    fun startupSkipsPreviouslySkippedTagWhileCheckNowOffersIt() = runBlocking {
        val dir = Files.createTempDirectory("dolphin-update-test").toFile()
        try {
            val prefs = FakePrefs(auto = true, skipped = "2606-fork-15")
            val manager = AppUpdateManager(
                scope = CoroutineScope(SupervisorJob() + Dispatchers.Unconfined),
                io = Dispatchers.Unconfined,
                source = FakeSource(CheckResult.Newer(sampleRelease)),
                prefs = prefs,
                apkFolder = dir,
                ownFacts = { own },
                archiveFacts = { own.copy(versionCode = 102L, versionName = "2606-fork-15") },
                installer = FakeInstaller(),
                build = UpdateBuildInfo(canUpdate = true, versionName = "2606-fork-14")
            )

            manager.startupCheck()
            assertEquals(UpdateState.None, manager.state.value)

            manager.checkNow()
            assertEquals(UpdateState.Available(sampleRelease), manager.state.value)
            assertFalse(manager.hidden.value)
        } finally {
            dir.deleteRecursively()
        }
    }

    @Test
    fun updateVerifiesAndDefersInstallUntilLibraryVisible() = runBlocking {
        val dir = Files.createTempDirectory("dolphin-update-test").toFile()
        try {
            val installer = FakeInstaller(allowed = true, outcome = InstallOutcome.Installed)
            val manager = AppUpdateManager(
                scope = CoroutineScope(SupervisorJob() + Dispatchers.Unconfined),
                io = Dispatchers.Unconfined,
                source = FakeSource(CheckResult.Newer(sampleRelease)),
                prefs = FakePrefs(),
                apkFolder = dir,
                ownFacts = { own },
                archiveFacts = { own.copy(versionCode = 102L, versionName = "2606-fork-15") },
                installer = installer,
                build = UpdateBuildInfo(canUpdate = true, versionName = "2606-fork-14")
            )

            manager.startupCheck()
            assertEquals(UpdateState.Available(sampleRelease), manager.state.value)

            // Library not yet visible -> install is deferred until visible.
            manager.update()
            assertEquals(0, installer.installCalls)

            manager.onLibraryVisibilityChanged(true)
            assertEquals(1, installer.installCalls)
            assertEquals(UpdateState.None, manager.state.value)
        } finally {
            dir.deleteRecursively()
        }
    }

    @Test
    fun updateFailsWhenApkVerificationFails() = runBlocking {
        val dir = Files.createTempDirectory("dolphin-update-test").toFile()
        try {
            val installer = FakeInstaller()
            val manager = AppUpdateManager(
                scope = CoroutineScope(SupervisorJob() + Dispatchers.Unconfined),
                io = Dispatchers.Unconfined,
                source = FakeSource(CheckResult.Newer(sampleRelease)),
                prefs = FakePrefs(),
                apkFolder = dir,
                ownFacts = { own },
                archiveFacts = { own.copy(signers = setOf("wrong-cert"), versionCode = 102L, versionName = "2606-fork-15") },
                installer = installer,
                build = UpdateBuildInfo(canUpdate = true, versionName = "2606-fork-14")
            )
            manager.onLibraryVisibilityChanged(true)
            manager.startupCheck()
            manager.update()

            assertEquals(0, installer.installCalls)
            val state = manager.state.value
            assertTrue(state is UpdateState.Failed && state.reason == UpdateFailure.NotThisApp)
        } finally {
            dir.deleteRecursively()
        }
    }

    private class QueuedDispatcher : CoroutineDispatcher() {
        private val queue = ArrayDeque<Runnable>()

        override fun dispatch(context: CoroutineContext, block: Runnable) {
            synchronized(queue) { queue.addLast(block) }
        }

        fun drain() {
            while (true) {
                val next = synchronized(queue) { queue.removeFirstOrNull() } ?: return
                next.run()
            }
        }
    }

    @Test
    fun downloadProgressDoesNotOverwriteCancelState() {
        val dir = Files.createTempDirectory("dolphin-update-test").toFile()
        try {
            val main = QueuedDispatcher()
            val progressEnqueued = CountDownLatch(1)
            val allowFinish = CountDownLatch(1)
            val downloadReturned = CountDownLatch(1)
            val source = object : UpdateSourceApi {
                override fun check(ownVersionName: String): CheckResult =
                    CheckResult.Newer(sampleRelease)

                override fun download(
                    release: ForkRelease,
                    file: File,
                    onProgress: (Long, Long) -> Boolean
                ): DownloadResult {
                    val keepGoing = onProgress(512L, release.apkSize)
                    assertTrue(keepGoing)
                    progressEnqueued.countDown()
                    allowFinish.await(5, TimeUnit.SECONDS)
                    return try {
                        if (onProgress(512L, release.apkSize)) {
                            DownloadResult.Done
                        } else {
                            DownloadResult.Cancelled
                        }
                    } finally {
                        downloadReturned.countDown()
                    }
                }
            }

            val manager = AppUpdateManager(
                scope = CoroutineScope(SupervisorJob() + main),
                io = Dispatchers.IO,
                source = source,
                prefs = FakePrefs(),
                apkFolder = dir,
                ownFacts = { own },
                archiveFacts = { own.copy(versionCode = 102L, versionName = "2606-fork-15") },
                installer = FakeInstaller(),
                build = UpdateBuildInfo(canUpdate = true, versionName = "2606-fork-14")
            )

            manager.startupCheck()
            val checkDeadline = System.nanoTime() + TimeUnit.SECONDS.toNanos(5)
            while (manager.state.value == UpdateState.None && System.nanoTime() < checkDeadline) {
                main.drain()
                Thread.sleep(5)
            }
            assertEquals(UpdateState.Available(sampleRelease), manager.state.value)

            manager.update()
            main.drain()
            assertTrue(progressEnqueued.await(5, TimeUnit.SECONDS))

            // Cancel on the main thread before the queued progress update runs.
            manager.cancel()
            assertEquals(UpdateState.Available(sampleRelease), manager.state.value)

            // Running the queued progress callback must not overwrite Available with Downloading.
            main.drain()
            assertEquals(UpdateState.Available(sampleRelease), manager.state.value)

            allowFinish.countDown()
            assertTrue(downloadReturned.await(5, TimeUnit.SECONDS))
            main.drain()
            assertEquals(UpdateState.Available(sampleRelease), manager.state.value)
        } finally {
            dir.deleteRecursively()
        }
    }
}
