// SPDX-License-Identifier: GPL-2.0-or-later

package org.dolphinemu.dolphinemu.features.update

import kotlinx.serialization.json.Json
import kotlinx.serialization.json.JsonArray
import kotlinx.serialization.json.JsonObject
import kotlinx.serialization.json.booleanOrNull
import kotlinx.serialization.json.contentOrNull
import kotlinx.serialization.json.jsonPrimitive
import kotlinx.serialization.json.longOrNull

/** A published GitHub release carrying an Android APK asset. */
data class ForkRelease(
    val tagName: String,
    val publishedAt: String,
    val releaseNotes: String,
    val releaseUrl: String,
    val assetName: String,
    val apkUrl: String,
    val apkSize: Long,
    val expectedSha256: String?
)

sealed interface ReleaseParse {
    data class Found(val release: ForkRelease) : ReleaseParse
    data object NoApk : ReleaseParse
    data object Unreadable : ReleaseParse
}

object ReleaseJson {
    private val SHA256_HEX = Regex("^[0-9a-fA-F]{64}$")

    fun expectedApkName(tag: String): String = "dolphin-extra-android-$tag-all.apk"

    fun parseDigestSha256(digest: String?): String? {
        if (digest == null || !digest.startsWith("sha256:")) return null
        val hex = digest.removePrefix("sha256:")
        return if (SHA256_HEX.matches(hex)) hex.lowercase() else null
    }

    fun parseSha256FromBody(body: String, assetName: String): String? {
        if (body.isEmpty() || assetName.isEmpty()) return null
        val needle = "`$assetName`"
        for (line in body.lineSequence()) {
            val idx = line.indexOf(needle)
            if (idx < 0) continue
            var scan = idx + needle.length
            while (scan < line.length) {
                val open = line.indexOf('`', scan)
                if (open < 0) break
                val close = line.indexOf('`', open + 1)
                if (close < 0) break
                val token = line.substring(open + 1, close)
                if (SHA256_HEX.matches(token)) return token.lowercase()
                scan = close + 1
            }
        }
        return null
    }

    /**
     * Parses a GitHub `GET /repos/<owner>/<repo>/releases/latest` JSON payload.
     * When [allowNonGitHubUrls] is false (production), asset download URLs must start with
     * `https://github.com/`.
     */
    fun parseLatest(json: String, allowNonGitHubUrls: Boolean = false): ReleaseParse {
        val root = try {
            Json.parseToJsonElement(json) as? JsonObject ?: return ReleaseParse.Unreadable
        } catch (_: Exception) {
            return ReleaseParse.Unreadable
        }

        if (root["draft"]?.jsonPrimitive?.booleanOrNull == true ||
            root["prerelease"]?.jsonPrimitive?.booleanOrNull == true
        ) {
            return ReleaseParse.Unreadable
        }

        val tagName = root["tag_name"]?.jsonPrimitive?.contentOrNull?.takeIf { it.isNotEmpty() }
            ?: return ReleaseParse.Unreadable
        if (ForkVersion.parse(tagName)?.let { it.commitsAhead == 0 && !it.dirty } != true) {
            return ReleaseParse.Unreadable
        }

        val assets = root["assets"] as? JsonArray ?: return ReleaseParse.Unreadable
        val expectedName = expectedApkName(tagName)
        val body = root["body"]?.jsonPrimitive?.contentOrNull.orEmpty()
        val publishedAt = root["published_at"]?.jsonPrimitive?.contentOrNull.orEmpty()
        val htmlUrl = root["html_url"]?.jsonPrimitive?.contentOrNull.orEmpty()

        val apk = assets
            .mapNotNull { it as? JsonObject }
            .firstOrNull { it["name"]?.jsonPrimitive?.contentOrNull == expectedName }
            ?: return ReleaseParse.NoApk

        val url = apk["browser_download_url"]?.jsonPrimitive?.contentOrNull.orEmpty()
        val size = apk["size"]?.jsonPrimitive?.longOrNull ?: 0L
        val validUrl = if (allowNonGitHubUrls) {
            url.startsWith("http://") || url.startsWith("https://")
        } else {
            url.startsWith("https://github.com/")
        }
        if (!validUrl || size <= 0L) return ReleaseParse.Unreadable

        val sha256 = parseDigestSha256(apk["digest"]?.jsonPrimitive?.contentOrNull)
            ?: parseSha256FromBody(body, expectedName)

        return ReleaseParse.Found(
            ForkRelease(
                tagName = tagName,
                publishedAt = publishedAt,
                releaseNotes = body,
                releaseUrl = htmlUrl,
                assetName = expectedName,
                apkUrl = url,
                apkSize = size,
                expectedSha256 = sha256
            )
        )
    }
}
