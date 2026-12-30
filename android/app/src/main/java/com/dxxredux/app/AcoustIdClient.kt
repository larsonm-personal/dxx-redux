package com.dxxredux.app

import android.content.Context
import android.util.Log
import kotlinx.coroutines.CancellationException
import kotlinx.coroutines.currentCoroutineContext
import kotlinx.coroutines.delay
import kotlinx.coroutines.ensureActive
import kotlinx.coroutines.sync.Mutex
import kotlinx.coroutines.sync.withLock
import okhttp3.FormBody
import okhttp3.OkHttpClient
import okhttp3.Request
import org.json.JSONObject
import java.io.FileNotFoundException
import java.util.concurrent.TimeUnit

internal sealed interface AcoustIdLookupResult {
    data class Match(
        val match: AcoustIdLabelMatch,
    ) : AcoustIdLookupResult

    data object NoMatch : AcoustIdLookupResult

    data class RetryableFailure(
        val reason: String,
    ) : AcoustIdLookupResult

    data class ConfigurationFailure(
        val reason: String,
    ) : AcoustIdLookupResult
}

internal data class AcoustIdHttpResponse(
    val code: Int,
    val body: String,
)

internal class AcoustIdRateLimiter(
    private val nowMs: () -> Long = { TimeUnit.NANOSECONDS.toMillis(System.nanoTime()) },
    private val wait: suspend (Long) -> Unit = { delay(it) },
) {
    private val mutex = Mutex()
    private var lastStartMs: Long? = null

    // Keep the delay and reservation together so simultaneous lookups do not wake into the same slot
    suspend fun awaitTurn() =
        mutex.withLock {
            lastStartMs?.let { previous ->
                val remaining = 350L - (nowMs() - previous)
                if (remaining > 0L) wait(remaining)
            }
            lastStartMs = nowMs()
        }
}

/**
 * Optional AcoustID web lookup for tracks not matched by the local
 * fingerprint database.  Off by default -- requires an API key in
 * acoustid_config.jsonc.
 *
 * Rate limited to 3 requests/second (350ms minimum between calls)
 * with exponential backoff on HTTP 429 or server errors.
 */
object AcoustIdClient {
    private const val TAG = "DXX-AcoustID"
    private const val LOOKUP_URL = "https://api.acoustid.org/v2/lookup"
    private const val MAX_RETRIES = 3
    private const val INITIAL_BACKOFF_MS = 1000L

    private var apiKey: String? = null
    private val rateLimiter = AcoustIdRateLimiter()

    private val httpClient by lazy {
        OkHttpClient
            .Builder()
            .connectTimeout(15, TimeUnit.SECONDS)
            .readTimeout(15, TimeUnit.SECONDS)
            .build()
    }

    /** Load the generated acoustid_config.jsonc asset and report why it is unavailable. */
    internal fun configure(context: Context): AcoustIdConfigurationStatus {
        if (apiKey != null) return AcoustIdConfigurationStatus.AVAILABLE
        return try {
            val raw =
                context.assets
                    .open("acoustid_config.jsonc")
                    .bufferedReader()
                    .use { it.readText() }
            apiKey = AcoustIdConfiguration.parseApiKey(raw)
            if (apiKey == null) {
                AcoustIdConfigurationStatus.INVALID
            } else {
                AcoustIdConfigurationStatus.AVAILABLE
            }
        } catch (_: FileNotFoundException) {
            AcoustIdConfigurationStatus.NOT_PACKAGED
        } catch (_: Exception) {
            AcoustIdConfigurationStatus.INVALID
        }
    }

    /** True if an API key is configured and lookups are available. */
    fun isAvailable(): Boolean = apiKey != null

    /**
     * Look up a fingerprint on AcoustID.
     * Returns a typed result that keeps authoritative empty results separate from failures.
     *
     * Suspends to enforce rate limiting (350ms between calls).
     * Retries with exponential backoff on 429/5xx errors.
     */
    internal suspend fun lookupFingerprint(
        fingerprint: String,
        durationSec: Int,
        maintainedLabel: String,
    ): AcoustIdLookupResult {
        val key = apiKey ?: return AcoustIdLookupResult.ConfigurationFailure("API key unavailable")

        return lookupWithTransport(
            maintainedLabel = maintainedLabel,
            transport = {
                val body =
                    FormBody
                        .Builder()
                        .add("client", key)
                        .add("meta", "recordings releases")
                        .add("duration", durationSec.toString())
                        .add("fingerprint", fingerprint)
                        .build()
                val request =
                    Request
                        .Builder()
                        .url(LOOKUP_URL)
                        .post(body)
                        .build()
                rateLimiter.awaitTurn()
                httpClient.newCall(request).readCancellableResponse { response ->
                    AcoustIdHttpResponse(response.code, response.body.string())
                }
            },
        )
    }

    internal suspend fun lookupWithTransport(
        maintainedLabel: String,
        transport: suspend () -> AcoustIdHttpResponse,
        wait: suspend (Long) -> Unit = { delay(it) },
        logWarning: (String) -> Unit = { Log.w(TAG, it) },
    ): AcoustIdLookupResult {
        var backoffMs = INITIAL_BACKOFF_MS
        var lastFailure: AcoustIdLookupResult.RetryableFailure? = null
        for (attempt in 0..MAX_RETRIES) {
            val outcome =
                try {
                    classifyResponse(transport(), maintainedLabel)
                } catch (e: CancellationException) {
                    throw e
                } catch (e: Exception) {
                    AcoustIdLookupResult.RetryableFailure(e.message ?: e.javaClass.simpleName)
                }
            currentCoroutineContext().ensureActive()
            if (outcome !is AcoustIdLookupResult.RetryableFailure) return outcome
            lastFailure = outcome
            logWarning("Lookup failed (attempt ${attempt + 1}): ${outcome.reason}")
            if (attempt < MAX_RETRIES) {
                wait(backoffMs)
                backoffMs *= 2
            }
        }
        return lastFailure ?: AcoustIdLookupResult.RetryableFailure("Lookup exhausted")
    }

    internal fun classifyResponse(
        response: AcoustIdHttpResponse,
        maintainedLabel: String,
    ): AcoustIdLookupResult {
        if (response.code == 429 || response.code >= 500) {
            return AcoustIdLookupResult.RetryableFailure("HTTP ${response.code}")
        }
        if (response.code !in 200..299) {
            return AcoustIdLookupResult.ConfigurationFailure("HTTP ${response.code}")
        }
        val json =
            try {
                JSONObject(response.body)
            } catch (e: Exception) {
                return AcoustIdLookupResult.RetryableFailure("Malformed response: ${e.message}")
            }
        if (json.optString("status") != "ok") {
            val errorMessage = json.optJSONObject("error")?.optString("message").orEmpty()
            return if (errorMessage.contains("rate", ignoreCase = true) ||
                errorMessage.contains("limit", ignoreCase = true)
            ) {
                AcoustIdLookupResult.RetryableFailure(errorMessage.ifBlank { "API rate limit" })
            } else {
                AcoustIdLookupResult.ConfigurationFailure(errorMessage.ifBlank { "API error" })
            }
        }
        val results =
            json.optJSONArray("results")
                ?: return AcoustIdLookupResult.RetryableFailure("Response omitted results")
        if (results.length() == 0) return AcoustIdLookupResult.NoMatch
        return AcoustIdLabelPolicy.select(json, maintainedLabel)?.let(AcoustIdLookupResult::Match)
            ?: AcoustIdLookupResult.NoMatch
    }
}
