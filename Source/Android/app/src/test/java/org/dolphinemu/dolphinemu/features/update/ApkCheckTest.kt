// SPDX-License-Identifier: GPL-2.0-or-later

package org.dolphinemu.dolphinemu.features.update

import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

class ApkCheckTest {
    private val own = PackageFacts(
        packageName = "org.dolphinemu.dolphinemu",
        versionCode = 1000L,
        versionName = "2606-fork-14",
        signers = setOf("aabbcc")
    )

    @Test
    fun acceptsMatchingPackageSignerHigherCodeAndExpectedVersion() {
        val good = own.copy(versionCode = 1002L, versionName = "2606-fork-15")
        assertTrue(ApkCheck.verdict(own, good, "2606-fork-15"))
    }

    @Test
    fun rejectsMismatches() {
        val good = own.copy(versionCode = 1002L, versionName = "2606-fork-15")
        assertFalse(ApkCheck.verdict(own, null, "2606-fork-15"))
        assertFalse(ApkCheck.verdict(own, good.copy(packageName = "other.app"), "2606-fork-15"))
        assertFalse(ApkCheck.verdict(own, good.copy(signers = setOf("ddeeff")), "2606-fork-15"))
        assertFalse(ApkCheck.verdict(own, good.copy(versionCode = 1000L), "2606-fork-15"))
        assertFalse(ApkCheck.verdict(own, good.copy(versionCode = 999L), "2606-fork-15"))
        assertFalse(ApkCheck.verdict(own, good.copy(versionName = "2606-fork-16"), "2606-fork-15"))
        assertFalse(ApkCheck.verdict(own.copy(signers = emptySet()), good, "2606-fork-15"))
    }
}
