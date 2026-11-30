// SPDX-License-Identifier: GPL-2.0-or-later

package org.dolphinemu.dolphinemu.features.update

/** Parsed fork version tag such as "2606-fork-14", "2606-fork-14-3", or "2606-fork-14-dirty". */
data class ForkVersion(
    val major: Int,
    val forkRevision: Int,
    val commitsAhead: Int = 0,
    val dirty: Boolean = false
) {
    companion object {
        private val PATTERN = Regex("^(\\d+)-fork-(\\d+)(?:-(\\d+))?(-dirty)?$")

        fun parse(desc: String): ForkVersion? {
            val match = PATTERN.matchEntire(desc.trim()) ?: return null
            val major = match.groupValues[1].toIntOrNull() ?: return null
            val rev = match.groupValues[2].toIntOrNull() ?: return null
            val ahead = match.groupValues[3].takeIf { it.isNotEmpty() }?.toIntOrNull() ?: 0
            val dirty = match.groupValues[4].isNotEmpty()
            return ForkVersion(major, rev, ahead, dirty)
        }

        /**
         * True if [candidateTag] is a clean fork release tag whose (major, forkRevision) is
         * strictly greater than [currentDesc]'s.
         */
        fun isNewer(currentDesc: String, candidateTag: String): Boolean {
            val cur = parse(currentDesc) ?: return false
            val cand = parse(candidateTag) ?: return false
            if (cand.commitsAhead != 0 || cand.dirty) return false
            return if (cand.major != cur.major) {
                cand.major > cur.major
            } else {
                cand.forkRevision > cur.forkRevision
            }
        }
    }
}
