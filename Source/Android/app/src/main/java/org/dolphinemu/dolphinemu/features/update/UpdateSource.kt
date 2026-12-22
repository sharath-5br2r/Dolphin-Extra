// SPDX-License-Identifier: GPL-2.0-or-later

package org.dolphinemu.dolphinemu.features.update

import org.dolphinemu.dolphinemu.BuildConfig
import java.io.File
import java.io.IOException
import java.net.HttpURLConnection
import java.net.URL
import java.security.MessageDigest

sealed interface CheckResult {
    data class Newer(val release: ForkRelease) : CheckResult
    data object UpToDate : CheckResult
    data object NoRelease : CheckResult
    data object NoAndroidBuild : CheckResult
    data object Unreachable : CheckResult
    data class Unreadable(val status: Int?) : CheckResult
}

sealed interface DownloadResult {
    data object Done : DownloadResult
    data object Cancelled : DownloadResult
    data object Failed : DownloadResult
}

interface UpdateSourceApi {
    fun check(ownVersionName: String): CheckResult
    fun download(
        release: ForkRelease,
        file: File,
        onProgress: (done: Long, total: Long) -> Boolean
    ): DownloadResult
}

class UpdateSource(
    private val apiBaseUrl: String = BuildConfig.UPDATE_API,
    private val userAgent: String = "Dolphin/${BuildConfig.VERSION_NAME} (Android)",
    private val timeoutMs: Int = TIMEOUT_MS,
    private val allowNonGitHubUrls: Boolean = false
) : UpdateSourceApi {

    override fun check(ownVersionName: String): CheckResult {
        val url = "${apiBaseUrl.trimEnd('/')}/releases/latest"
        val (status, body) = try {
            httpGetText(url)
        } catch (_: IOException) {
            return CheckResult.Unreachable
        }

        return when (status) {
            200 -> when (val parsed = ReleaseJson.parseLatest(body, allowNonGitHubUrls)) {
                ReleaseParse.NoApk -> CheckResult.NoAndroidBuild
                ReleaseParse.Unreadable -> CheckResult.Unreadable(null)
                is ReleaseParse.Found ->
                    if (ForkVersion.isNewer(ownVersionName, parsed.release.tagName)) {
                        CheckResult.Newer(parsed.release)
                    } else {
                        CheckResult.UpToDate
                    }
            }
            404 -> CheckResult.NoRelease
            else -> CheckResult.Unreadable(status)
        }
    }

    override fun download(
        release: ForkRelease,
        file: File,
        onProgress: (done: Long, total: Long) -> Boolean
    ): DownloadResult {
        if (release.apkSize <= 0 || release.apkSize > MAX_APK_BYTES) return DownloadResult.Failed
        file.parentFile?.mkdirs()

        var conn: HttpURLConnection? = null
        val result = try {
            conn = openFollowingRedirects(release.apkUrl)
            if (conn.responseCode != HttpURLConnection.HTTP_OK) {
                DownloadResult.Failed
            } else {
                val total = conn.contentLengthLong.takeIf { it > 0 } ?: release.apkSize
                val digest = MessageDigest.getInstance("SHA-256")
                var written = 0L
                var cancelled = false

                conn.inputStream.use { input ->
                    file.outputStream().use { out ->
                        val buffer = ByteArray(16 * 1024)
                        while (true) {
                            if (!onProgress(written, total)) {
                                cancelled = true
                                break
                            }
                            val n = input.read(buffer)
                            if (n < 0) break
                            written += n
                            if (written > MAX_APK_BYTES) {
                                return@use
                            }
                            digest.update(buffer, 0, n)
                            out.write(buffer, 0, n)
                        }
                    }
                }

                when {
                    cancelled -> DownloadResult.Cancelled
                    written != release.apkSize -> DownloadResult.Failed
                    release.expectedSha256 != null &&
                        digest.digest().toHex() != release.expectedSha256 -> DownloadResult.Failed
                    else -> {
                        onProgress(written, total)
                        DownloadResult.Done
                    }
                }
            }
        } catch (_: IOException) {
            DownloadResult.Failed
        } finally {
            conn?.disconnect()
        }

        if (result != DownloadResult.Done) file.delete()
        return result
    }

    private fun httpGetText(url: String): Pair<Int, String> {
        val conn = openFollowingRedirects(url, accept = "application/vnd.github+json")
        return try {
            val code = conn.responseCode
            val stream = if (code in 200..299) conn.inputStream else conn.errorStream
            val body = stream?.bufferedReader()?.use { it.readText() }.orEmpty()
            code to body
        } finally {
            conn.disconnect()
        }
    }

    private fun openFollowingRedirects(
        startUrl: String,
        accept: String? = null
    ): HttpURLConnection {
        var current = startUrl
        repeat(MAX_REDIRECTS) {
            val conn = (URL(current).openConnection() as HttpURLConnection).apply {
                instanceFollowRedirects = false
                connectTimeout = timeoutMs
                readTimeout = timeoutMs
                setRequestProperty("User-Agent", userAgent)
                if (accept != null) setRequestProperty("Accept", accept)
            }
            val code = conn.responseCode
            if (code in listOf(301, 302, 303, 307, 308)) {
                val loc = conn.getHeaderField("Location")
                conn.disconnect()
                if (loc.isNullOrEmpty()) throw IOException("Redirect without Location header")
                current = URL(URL(current), loc).toString()
            } else {
                return conn
            }
        }
        throw IOException("Too many redirects")
    }

    companion object {
        const val TIMEOUT_MS = 15_000
        const val MAX_APK_BYTES = 512L * 1024 * 1024
        private const val MAX_REDIRECTS = 10

        private fun ByteArray.toHex(): String = joinToString("") { "%02x".format(it) }
    }
}
