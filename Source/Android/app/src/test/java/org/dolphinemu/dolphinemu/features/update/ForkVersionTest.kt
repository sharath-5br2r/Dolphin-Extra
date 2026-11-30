// SPDX-License-Identifier: GPL-2.0-or-later

package org.dolphinemu.dolphinemu.features.update

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test

class ForkVersionTest {
    @Test
    fun parsesReleaseAndDevStrings() {
        assertEquals(ForkVersion(2606, 14, 0, false), ForkVersion.parse("2606-fork-14"))
        assertEquals(ForkVersion(2606, 14, 3, false), ForkVersion.parse("2606-fork-14-3"))
        assertEquals(ForkVersion(2606, 14, 3, true), ForkVersion.parse("2606-fork-14-3-dirty"))
        assertEquals(ForkVersion(2606, 14, 0, true), ForkVersion.parse("2606-fork-14-dirty"))
        assertNull(ForkVersion.parse("2606"))
        assertNull(ForkVersion.parse("v1.0.0"))
        assertNull(ForkVersion.parse(""))
    }

    @Test
    fun comparesReleaseVersionsStrictly() {
        assertTrue(ForkVersion.isNewer("2606-fork-14", "2606-fork-15"))
        assertTrue(ForkVersion.isNewer("2606-fork-14-3", "2606-fork-15"))
        assertTrue(ForkVersion.isNewer("2606-fork-14", "2609-fork-1"))

        assertFalse(ForkVersion.isNewer("2606-fork-14", "2606-fork-14"))
        assertFalse(ForkVersion.isNewer("2606-fork-14-3", "2606-fork-14"))
        assertFalse(ForkVersion.isNewer("2606-fork-15", "2606-fork-14"))
        assertFalse(ForkVersion.isNewer("2606-fork-14", "2606-fork-15-dirty"))
        assertFalse(ForkVersion.isNewer("2606-fork-14", "2606-fork-15-1"))
    }
}
