package com.dxxredux.app

import android.app.Instrumentation
import android.content.Intent
import android.os.Handler
import android.os.Looper
import android.os.SystemClock
import android.view.accessibility.AccessibilityNodeInfo
import androidx.activity.compose.setContent
import androidx.compose.material3.MaterialTheme
import androidx.compose.runtime.DisposableEffect
import androidx.compose.runtime.mutableStateOf
import com.dxxredux.app.multiplayer.CreateGameDialog
import com.dxxredux.app.multiplayer.MissionCatalog
import kotlinx.coroutines.currentCoroutineContext
import kotlinx.coroutines.ensureActive
import java.io.File
import java.nio.charset.Charset
import java.util.UUID
import java.util.concurrent.CountDownLatch
import java.util.concurrent.TimeUnit
import java.util.concurrent.atomic.AtomicInteger
import java.util.zip.ZipEntry
import java.util.zip.ZipOutputStream

internal class MissionLoadingChecks(
    private val instrumentation: Instrumentation,
) {
    private fun textNode(text: String): AccessibilityNodeInfo? {
        fun find(node: AccessibilityNodeInfo): AccessibilityNodeInfo? {
            if (node.text?.contains(text) == true || node.contentDescription?.contains(text) == true) return node
            for (index in 0 until node.childCount) {
                node.getChild(index)?.let { child -> find(child)?.let { return it } }
            }
            return null
        }
        return instrumentation.uiAutomation.rootInActiveWindow?.let(::find)
    }

    private fun waitFor(
        message: String,
        condition: () -> Boolean,
    ) {
        val deadline = SystemClock.elapsedRealtime() + 15_000
        while (!condition()) {
            check(SystemClock.elapsedRealtime() < deadline) { message }
            Thread.sleep(40)
        }
    }

    private fun click(text: String) {
        waitFor("Missing control: $text") {
            var node = textNode(text)
            while (node != null && !node.isClickable) node = node.parent
            node?.performAction(AccessibilityNodeInfo.ACTION_CLICK) == true
        }
    }

    private fun checkMissionImport() {
        val root = File(instrumentation.targetContext.cacheDir, "mission-check-${UUID.randomUUID()}")
        check(root.mkdir())
        try {
            val source = File(root, "level.zip")
            ZipOutputStream(source.outputStream(), Charset.forName("IBM437")).use { zip ->
                zip.putNextEntry(ZipEntry("caf\u00e9/level.mn2"))
                zip.write("name = Cafe\nnum_levels = 1\nlevel.rl2\n".toByteArray())
                zip.closeEntry()
                zip.putNextEntry(ZipEntry("caf\u00e9/level.rl2"))
                zip.write(1)
                zip.closeEntry()
            }
            check(source.inputStream().use { MissionZip.isImportCandidate(it, root) })
            val manager = ModManager(root)
            val imported = checkNotNull(manager.importMissionZipFileMovingSource(source))
            check(!source.exists() && imported.displayName == "Cafe")
            val file = ModManager(root).modFile(imported.filename)
            check(MissionZip.inspect(file)?.mission?.path == "caf\u00e9/level.mn2")
        } finally {
            root.deleteRecursively()
        }
    }

    fun run() {
        checkMissionImport()
        val activity =
            instrumentation.startActivitySync(
                Intent(
                    instrumentation.targetContext,
                    SetupActivity::class.java,
                ).addFlags(Intent.FLAG_ACTIVITY_NEW_TASK),
            ) as SetupActivity
        val visible = mutableStateOf(true)
        val opened = CountDownLatch(1)
        val release = CountDownLatch(1)
        val calls = AtomicInteger()
        val cancelled = CountDownLatch(1)
        val dismissed = CountDownLatch(1)
        try {
            instrumentation.runOnMainSync {
                activity.setContent {
                    MaterialTheme {
                        if (visible.value) {
                            DisposableEffect(Unit) { onDispose { dismissed.countDown() } }
                            CreateGameDialog(
                                title = "Host LAN Game",
                                confirmLabel = "Host",
                                onCreate = { _, _ -> error("Unexpected host launch") },
                                onDismiss = {
                                    visible.value = false
                                    cancelled.countDown()
                                },
                                loadCatalog = { context, game ->
                                    check(Looper.myLooper() != Looper.getMainLooper()) { "Catalog loaded on UI thread" }
                                    when (calls.incrementAndGet()) {
                                        1 -> {
                                            opened.countDown()
                                            check(release.await(15, TimeUnit.SECONDS)) { "Fixture was never released" }
                                            currentCoroutineContext().ensureActive()
                                        }

                                        2 -> {
                                            error("Injected catalog read failure")
                                        }
                                    }
                                    MissionCatalog.load(context, game)
                                },
                            )
                        }
                    }
                }
            }
            check(opened.await(10, TimeUnit.SECONDS))
            waitFor("Dialog did not show loading promptly") { textNode("Loading missions and saves") != null }
            val heartbeat = CountDownLatch(1)
            Handler(Looper.getMainLooper()).post { heartbeat.countDown() }
            check(heartbeat.await(1, TimeUnit.SECONDS)) { "Blocked catalog scan froze UI" }
            click("Cancel")
            check(cancelled.await(1, TimeUnit.SECONDS)) { "Cancel blocked on catalog scan" }
            // The active accessibility window can disappear before Compose cancels the first loader
            check(dismissed.await(5, TimeUnit.SECONDS)) { "Dialog did not dismiss" }
            release.countDown()
            instrumentation.runOnMainSync { visible.value = true }
            waitFor("Catalog failure was not visible") { textNode("Could not load missions") != null }
            click("Retry")
            waitFor("Retry never loaded missions and saves") {
                calls.get() >= 3 && textNode("Loading missions and saves") == null &&
                    textNode("Could not load missions") == null
            }
            val afterLoad = calls.get()
            click("Anarchy")
            click("Coop")
            instrumentation.waitForIdleSync()
            check(calls.get() == afterLoad) { "Mode changes rescanned the catalog" }
            click("Cancel")
        } finally {
            release.countDown()
            instrumentation.runOnMainSync { activity.finish() }
            instrumentation.waitForIdleSync()
        }
    }
}
