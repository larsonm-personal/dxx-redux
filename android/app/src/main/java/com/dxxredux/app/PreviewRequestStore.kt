package com.dxxredux.app

import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.NonCancellable
import kotlinx.coroutines.withContext
import org.json.JSONObject
import java.io.File

private const val PREVIEW_MAX_AGE_MS = 24L * 60L * 60L * 1_000L
private const val REQUEST_FILE = "request.json"

internal data class PreviewLaunchRequest(
    val game: String,
    val requestFile: File,
    val store: PreviewRequestStore,
) {
    fun delete(cacheDir: File) = store.delete(cacheDir, requestFile.absolutePath)
}

internal suspend fun launchPreviewRequest(
    cacheDir: File,
    prepare: () -> PreviewLaunchRequest,
    start: suspend (PreviewLaunchRequest) -> Unit,
) {
    var pending: PreviewLaunchRequest? = null
    try {
        // Keep ownership even if cancellation drops the result on the way back to the UI
        val request = withContext(Dispatchers.IO) { prepare().also { pending = it } }
        start(request)
        pending = null
    } finally {
        pending?.let { request ->
            withContext(NonCancellable + Dispatchers.IO) { request.delete(cacheDir) }
        }
    }
}

internal fun LevelMetadataLevelRow.isPreviewable(): Boolean =
    status.equals("ok", ignoreCase = true) && levelFile.isNotBlank()

internal sealed class PreviewRequestStore(
    val kind: String,
) {
    private val cacheName = "${kind}_preview"
    protected val schema = "dxx-$kind-preview-request-v1"
    val requestPathExtra = "${cacheName}_request_path"
    val errorExtra = "${cacheName}_error"

    protected data class ValidatedRequest(
        val file: File,
        val dataDir: File,
        val json: JSONObject,
    )

    private fun root(cacheDir: File): File = File(cacheDir, cacheName)

    fun prune(cacheDir: File): Int = OwnedCacheDirectories.prune(root(cacheDir), PREVIEW_MAX_AGE_MS)

    fun delete(
        cacheDir: File,
        requestPath: String,
    ): Boolean {
        val file = File(requestPath)
        if (file.name != REQUEST_FILE) return false
        return OwnedCacheDirectories.delete(root(cacheDir), file.parentFile ?: return false)
    }

    protected fun createRequest(
        cacheDir: File,
        game: String,
        build: (File) -> JSONObject,
    ): PreviewLaunchRequest {
        require(game == GameFileFormats.GAME_D1 || game == GameFileFormats.GAME_D2) { "Unsupported preview game" }
        prune(cacheDir)
        val cacheRoot = root(cacheDir)
        val workDir = OwnedCacheDirectories.create(cacheRoot)
        try {
            val writeDir = File(workDir, "runtime-write").canonicalFile
            check(writeDir.mkdir()) { "Could not create isolated preview write directory" }
            val request = build(workDir).put("preview_write_dir", writeDir.absolutePath)
            val file = OwnedCacheDirectories.writeUtf8Atomically(workDir, REQUEST_FILE, request.toString(2) + "\n")
            return PreviewLaunchRequest(game, file, this)
        } catch (e: Exception) {
            OwnedCacheDirectories.delete(cacheRoot, workDir)
            throw e
        }
    }

    protected fun readRequest(
        cacheDir: File,
        requestPath: String,
        expectedGame: String,
    ): ValidatedRequest {
        val file = File(requestPath).canonicalFile
        val workDir = requireNotNull(file.parentFile) { "Preview request directory is missing" }
        require(file.name == REQUEST_FILE && OwnedCacheDirectories.isOwned(root(cacheDir), workDir)) {
            "Preview request is outside the preview cache"
        }
        val request = JSONObject(file.readText(Charsets.UTF_8))
        require(request.optString("schema") == schema) { "Unsupported preview request" }
        require(
            request.optString("request_id") == workDir.name,
        ) { "Preview request identity does not match its directory" }
        require(request.optString("game") == expectedGame) { "Preview request game does not match the Activity" }
        val writeDir = directory(request.optString("preview_write_dir"), "write")
        require(writeDir.parentFile == workDir) { "Preview write directory is outside the request directory" }
        return ValidatedRequest(file, directory(request.optString("data_dir"), "base data"), request)
    }

    protected fun levelRequest(
        target: LevelMetadataTarget,
        row: LevelMetadataLevelRow,
        workDir: File,
    ): JSONObject {
        require(row.isPreviewable()) { "Preview requires a successfully scanned level with a filename" }
        val canonical =
            target.copy(
                sourcePath =
                    target.sourcePath?.let {
                        val source = File(it).canonicalFile
                        require(it.isNotBlank() && source.exists()) { "Preview source is missing" }
                        source.absolutePath
                    },
                dataDir = directory(target.dataDir, "base data").absolutePath,
                extraDataDir = target.extraDataDir?.let { directory(it, "mission data").absolutePath },
                archivePath =
                    target.archivePath?.let {
                        val archive = File(it).canonicalFile
                        require(archive.isFile) { "Preview archive file is missing" }
                        archive.absolutePath
                    },
            )
        return LevelMetadataAnalyzer
            .buildPreparedRequestJson(canonical, workDir.name, workDir, schema)
            .put("level_file", row.levelFile)
            .put("level_num", row.levelNum)
            .put("secret_level", row.secret)
    }

    protected fun directory(
        path: String?,
        label: String,
    ): File {
        require(!path.isNullOrBlank()) { "Preview $label directory is missing" }
        return File(path).canonicalFile.also { require(it.isDirectory) { "Preview $label directory is missing" } }
    }
}
