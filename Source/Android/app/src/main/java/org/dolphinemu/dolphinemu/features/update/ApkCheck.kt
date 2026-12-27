// SPDX-License-Identifier: GPL-2.0-or-later

package org.dolphinemu.dolphinemu.features.update

import android.content.Context
import android.content.pm.PackageInfo
import android.content.pm.PackageManager
import android.os.Build
import java.io.File
import java.security.MessageDigest

/** App identity checked before handing a downloaded APK to Android's PackageInstaller. */
data class PackageFacts(
    val packageName: String,
    val versionCode: Long,
    val versionName: String,
    /** SHA-256 hex digest of each signing certificate. */
    val signers: Set<String>
)

object ApkCheck {
    fun verdict(
        own: PackageFacts,
        candidate: PackageFacts?,
        expectedVersionName: String
    ): Boolean =
        candidate != null &&
            candidate.packageName == own.packageName &&
            own.signers.isNotEmpty() &&
            candidate.signers == own.signers &&
            candidate.versionCode > own.versionCode &&
            candidate.versionName == expectedVersionName

    fun own(context: Context): PackageFacts {
        val pm = context.packageManager
        val info = if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.TIRAMISU) {
            pm.getPackageInfo(
                context.packageName,
                PackageManager.PackageInfoFlags.of(signingFlags().toLong())
            )
        } else {
            @Suppress("DEPRECATION")
            pm.getPackageInfo(context.packageName, signingFlags())
        }
        return facts(info)!!
    }

    fun ofArchive(context: Context, file: File): PackageFacts? {
        val pm = context.packageManager
        val info = if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.TIRAMISU) {
            pm.getPackageArchiveInfo(
                file.path,
                PackageManager.PackageInfoFlags.of(signingFlags().toLong())
            )
        } else {
            @Suppress("DEPRECATION")
            pm.getPackageArchiveInfo(file.path, signingFlags())
        }
        return info?.let(::facts)
    }

    @Suppress("DEPRECATION")
    private fun signingFlags(): Int = when {
        Build.VERSION.SDK_INT >= Build.VERSION_CODES.R -> PackageManager.GET_SIGNING_CERTIFICATES
        Build.VERSION.SDK_INT >= Build.VERSION_CODES.P ->
            PackageManager.GET_SIGNING_CERTIFICATES or PackageManager.GET_SIGNATURES
        else -> PackageManager.GET_SIGNATURES
    }

    @Suppress("DEPRECATION")
    private fun facts(info: PackageInfo): PackageFacts? {
        val rawCerts = if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.P) {
            val signing = info.signingInfo
            if (signing != null) {
                if (signing.hasMultipleSigners()) {
                    signing.apkContentsSigners.toList()
                } else {
                    listOfNotNull(signing.signingCertificateHistory?.lastOrNull())
                }
            } else {
                info.signatures?.toList().orEmpty()
            }
        } else {
            info.signatures?.toList().orEmpty()
        }
        if (rawCerts.isEmpty()) return null

        val digest = MessageDigest.getInstance("SHA-256")
        val signers = rawCerts.map { sig ->
            digest.digest(sig.toByteArray()).joinToString("") { "%02x".format(it) }
        }.toSet()

        val versionCode = if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.P) {
            info.longVersionCode
        } else {
            info.versionCode.toLong()
        }

        return PackageFacts(
            packageName = info.packageName,
            versionCode = versionCode,
            versionName = info.versionName.orEmpty(),
            signers = signers
        )
    }
}
