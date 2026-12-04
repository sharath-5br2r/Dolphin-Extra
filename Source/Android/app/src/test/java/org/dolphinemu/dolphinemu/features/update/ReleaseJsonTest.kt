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
              "tag_name": "v2606-2585",
              "published_at": "2026-11-30T00:00:00Z",
              "html_url": "https://github.com/sharath-5br2r/Dolphin-Extra/releases/tag/v2606-2585",
              "draft": false,
              "prerelease": false,
              "body": "Release notes",
              "assets": [
                {
                  "name": "dolphin-extra-windows-v2606-2585-x86_64.zip",
                  "size": 50000000,
                  "browser_download_url": "https://github.com/sharath-5br2r/Dolphin-Extra/releases/download/v2606-2585/dolphin-extra-windows-v2606-2585-x86_64.zip"
                },
                {
                  "name": "dolphin-extra-android-v2606-2585-all.apk",
                  "size": 30000000,
                  "digest": "sha256:$digestHex",
                  "browser_download_url": "https://github.com/sharath-5br2r/Dolphin-Extra/releases/download/v2606-2585/dolphin-extra-android-v2606-2585-all.apk"
                }
              ]
            }
        """.trimIndent()

        val parsed = ReleaseJson.parseLatest(json)
        assertTrue(parsed is ReleaseParse.Found)
        val release = (parsed as ReleaseParse.Found).release
        assertEquals("v2606-2585", release.tagName)
        assertEquals(30000000L, release.apkSize)
        assertEquals(digestHex, release.expectedSha256)
    }

    @Test
    fun fallsBackToBodyPackagesTableForSha256() {
        val json = """
            {
              "tag_name": "v2606-2585",
              "body": "| `dolphin-extra-android-v2606-2585-all.apk` | `$digestHex` |",
              "assets": [
                {
                  "name": "dolphin-extra-android-v2606-2585-all.apk",
                  "size": 12345,
                  "browser_download_url": "https://github.com/sharath-5br2r/Dolphin-Extra/releases/download/v2606-2585/dolphin-extra-android-v2606-2585-all.apk"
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
              "tag_name": "v2606-2585",
              "assets": [
                {"name":"dolphin-extra-android-v2606-2585-all.apk","size":10,"browser_download_url":"https://evil.example/a.apk"}
              ]
            }
        """.trimIndent()
        assertEquals(ReleaseParse.Unreadable, ReleaseJson.parseLatest(badUrl))
    }
}
