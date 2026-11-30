// SPDX-License-Identifier: GPL-2.0-or-later

package org.dolphinemu.dolphinemu.features.update

import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Test

class ReleaseJsonTest {
    private val digestHex = "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef"

    @Test
    fun parsesReleaseWithApkAssetAndDigest() {
        val json = """
            {
              "tag_name": "2606-fork-15",
              "published_at": "2026-11-30T00:00:00Z",
              "html_url": "https://github.com/ilyalissoboi/dolphin/releases/tag/2606-fork-15",
              "draft": false,
              "prerelease": false,
              "body": "Release notes",
              "assets": [
                {
                  "name": "dolphin-2606-fork-15-windows-x64.zip",
                  "size": 50000000,
                  "browser_download_url": "https://github.com/ilyalissoboi/dolphin/releases/download/2606-fork-15/dolphin-2606-fork-15-windows-x64.zip"
                },
                {
                  "name": "dolphin-2606-fork-15-arm64-v8a.apk",
                  "size": 30000000,
                  "digest": "sha256:$digestHex",
                  "browser_download_url": "https://github.com/ilyalissoboi/dolphin/releases/download/2606-fork-15/dolphin-2606-fork-15-arm64-v8a.apk"
                }
              ]
            }
        """.trimIndent()

        val parsed = ReleaseJson.parseLatest(json)
        assertTrue(parsed is ReleaseParse.Found)
        val release = (parsed as ReleaseParse.Found).release
        assertEquals("2606-fork-15", release.tagName)
        assertEquals(30000000L, release.apkSize)
        assertEquals(digestHex, release.expectedSha256)
    }

    @Test
    fun fallsBackToBodyPackagesTableForSha256() {
        val json = """
            {
              "tag_name": "2606-fork-15",
              "body": "| `dolphin-2606-fork-15-arm64-v8a.apk` | `$digestHex` |",
              "assets": [
                {
                  "name": "dolphin-2606-fork-15-arm64-v8a.apk",
                  "size": 12345,
                  "browser_download_url": "https://github.com/ilyalissoboi/dolphin/releases/download/2606-fork-15/dolphin-2606-fork-15-arm64-v8a.apk"
                }
              ]
            }
        """.trimIndent()

        val found = ReleaseJson.parseLatest(json) as ReleaseParse.Found
        assertEquals(digestHex, found.release.expectedSha256)
    }

    @Test
    fun reportsNoApkAndRejectsDraftOrNonGitHubUrl() {
        val noApk = """{"tag_name":"2606-fork-15","assets":[]}"""
        assertEquals(ReleaseParse.NoApk, ReleaseJson.parseLatest(noApk))

        val badUrl = """
            {
              "tag_name": "2606-fork-15",
              "assets": [
                {"name":"dolphin-2606-fork-15-arm64-v8a.apk","size":10,"browser_download_url":"https://evil.example/a.apk"}
              ]
            }
        """.trimIndent()
        assertEquals(ReleaseParse.Unreadable, ReleaseJson.parseLatest(badUrl))
    }
}
