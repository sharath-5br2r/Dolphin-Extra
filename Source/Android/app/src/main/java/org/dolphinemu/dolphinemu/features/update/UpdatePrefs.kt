// SPDX-License-Identifier: GPL-2.0-or-later

package org.dolphinemu.dolphinemu.features.update

import android.content.Context

interface UpdatePrefsApi {
    fun isAutoCheckEnabled(): Boolean
    fun setAutoCheckEnabled(enabled: Boolean)
    fun skippedTag(): String?
    fun skipTag(tag: String)
}

class UpdatePrefs(context: Context) : UpdatePrefsApi {
    private val prefs = context.getSharedPreferences(PREFS_NAME, Context.MODE_PRIVATE)

    override fun isAutoCheckEnabled(): Boolean = prefs.getBoolean(KEY_AUTO_CHECK, true)

    override fun setAutoCheckEnabled(enabled: Boolean) {
        prefs.edit().putBoolean(KEY_AUTO_CHECK, enabled).apply()
    }

    override fun skippedTag(): String? = prefs.getString(KEY_SKIPPED_TAG, null)

    override fun skipTag(tag: String) {
        prefs.edit().putString(KEY_SKIPPED_TAG, tag).apply()
    }

    private companion object {
        const val PREFS_NAME = "dolphin_app_updater"
        const val KEY_AUTO_CHECK = "auto_check_at_startup"
        const val KEY_SKIPPED_TAG = "skipped_tag"
    }
}
