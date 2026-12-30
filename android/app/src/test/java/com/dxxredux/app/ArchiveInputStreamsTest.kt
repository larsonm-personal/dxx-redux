package com.dxxredux.app

import org.junit.Assert.assertEquals
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertThrows
import org.junit.Assert.assertTrue
import org.junit.Rule
import org.junit.Test
import org.junit.rules.TemporaryFolder
import java.io.ByteArrayInputStream
import java.io.ByteArrayOutputStream
import java.io.InputStream
import java.io.SequenceInputStream
import java.util.zip.CRC32
import java.util.zip.ZipEntry
import java.util.zip.ZipException
import java.util.zip.ZipOutputStream

class ArchiveInputStreamsTest {
    @get:Rule
    val staging = TemporaryFolder()

    private fun assertRejectedZip(
        input: InputStream,
        maxSourceBytes: Long = ExtractionLimits.MAX_ZIP_SOURCE_BYTES,
    ): ZipException {
        val error =
            assertThrows(ZipException::class.java) {
                withStagedZip(input, staging.root, maxSourceBytes) { _, _ -> error("Unexpected ZIP reader callback") }
            }
        assertTrue(
            staging.root
                .listFiles()
                .orEmpty()
                .isEmpty(),
        )
        return error
    }

    @Test
    fun acceptsLegacyNamesAndUtf8Names() {
        for (charset in listOf(
            java.nio.charset.Charset
                .forName("IBM437"),
            Charsets.UTF_8,
        )) {
            val bytes = ByteArrayOutputStream()
            ZipOutputStream(bytes, charset).use { zip ->
                zip.putNextEntry(ZipEntry("caf\u00e9/readme.txt"))
                zip.write("readme".toByteArray())
                zip.closeEntry()
                zip.putNextEntry(ZipEntry("descent.hog"))
                zip.write("game data".toByteArray())
                zip.closeEntry()
            }
            withStagedZip(ByteArrayInputStream(bytes.toByteArray())) { zip, _ ->
                assertEquals("caf\u00e9/readme.txt", zip.nextEntry.name)
                zip.closeEntry()
                assertEquals("descent.hog", zip.nextEntry.name)
                assertEquals("game data", zip.readBytes().toString(Charsets.UTF_8))
            }
        }
    }

    @Test
    fun acceptsPcDemoReservedLocalFlagForStoredAndDeflatedEntries() {
        for (method in listOf(ZipEntry.STORED, ZipEntry.DEFLATED)) {
            val archive = makeZip(method)
            archive[7] = (archive[7].toInt() or 0x80).toByte()
            withStagedZip(ByteArrayInputStream(archive)) { zip, _ ->
                assertEquals("DESCENT1.SOW", zip.nextEntry.name)
                assertEquals("payload", zip.readBytes().toString(Charsets.US_ASCII))
                assertEquals(null, zip.nextEntry)
            }
        }
    }

    @Test
    fun reservedLocalFlagDoesNotPermitMismatchedStreamFlags() {
        for (flag in listOf(1, 2, 8)) {
            val archive = makeZip()
            archive[7] = (archive[7].toInt() or 0x80).toByte()
            archive[6] = (archive[6].toInt() xor flag).toByte()
            assertRejectedZip(ByteArrayInputStream(archive))
        }
    }

    @Test
    fun opensZipAfterSelfExtractorPreamble() {
        val archive = "MZ fake self extractor".toByteArray(Charsets.US_ASCII) + makeZip()

        withStagedZip(ByteArrayInputStream(archive)) { zip, _ ->
            val entry = zip.nextEntry
            assertNotNull(entry)
            assertEquals("DESCENT1.SOW", entry.name)
            assertEquals("payload", zip.readBytes().toString(Charsets.US_ASCII))
        }
    }

    @Test
    fun rejectsStreamsWithoutZipLocalHeader() {
        assertRejectedZip(ByteArrayInputStream("not a zip".toByteArray()))
    }

    @Test
    fun skipsInvalidAndPlausibleFalseLocalHeaders() {
        val invalidHeader = makeLocalHeader(method = 99, name = "bad")
        val plausibleEmptyHeader = makeLocalHeader(method = 0, name = "empty")
        val archive =
            "MZ".toByteArray(Charsets.US_ASCII) +
                invalidHeader +
                plausibleEmptyHeader +
                makeZip()

        withStagedZip(ByteArrayInputStream(archive)) { zip, _ ->
            val entry = zip.nextEntry
            assertNotNull(entry)
            assertEquals("DESCENT1.SOW", entry.name)
            assertEquals("payload", zip.readBytes().toString(Charsets.US_ASCII))
        }
    }

    @Test
    fun rejectsAnExcessiveSelfExtractorPreamble() {
        val archive = makeZip()
        val source = sourceAtSize(ExtractionLimits.MAX_ZIP_PREAMBLE_BYTES + 1 + archive.size, archive)
        val error = assertRejectedZip(source)
        assertTrue(error.message.orEmpty().startsWith("ZIP preamble exceeds"))
    }

    @Test
    fun acceptsExactSelfExtractorPreambleLimit() {
        val archive = makeZip()
        val source = sourceAtSize(ExtractionLimits.MAX_ZIP_PREAMBLE_BYTES + archive.size, archive)
        withStagedZip(source) { zip, _ ->
            assertEquals("DESCENT1.SOW", zip.nextEntry.name)
            assertEquals("payload", zip.readBytes().toString(Charsets.US_ASCII))
        }
    }

    @Test
    fun extractsOrdinaryZipLargerThanPreambleLimitByDefault() {
        assertExtractsStoredPayload(ExtractionLimits.MAX_ZIP_PREAMBLE_BYTES + 1)
    }

    @Test
    fun sourceLargerThanOld512MiBLimitKeepsEntryBudgetAndCleansStage() {
        // An entry at its allowed maximum plus ZIP headers crosses the old source ceiling
        assertExtractsStoredPayload(512L * 1024L * 1024L)
    }

    private fun assertExtractsStoredPayload(payloadBytes: Long) {
        val archive = staging.root.resolve("game-data.zip")
        val buffer = ByteArray(64 * 1024) { (it % 251).toByte() }
        val crc = CRC32()
        var remaining = payloadBytes
        while (remaining > 0) {
            val count = minOf(buffer.size.toLong(), remaining).toInt()
            crc.update(buffer, 0, count)
            remaining -= count
        }
        ZipOutputStream(archive.outputStream()).use { zip ->
            zip.putNextEntry(
                ZipEntry("descent.hog").apply {
                    method = ZipEntry.STORED
                    size = payloadBytes
                    compressedSize = payloadBytes
                    this.crc = crc.value
                },
            )
            remaining = payloadBytes
            while (remaining > 0) {
                val count = minOf(buffer.size.toLong(), remaining).toInt()
                zip.write(buffer, 0, count)
                remaining -= count
            }
            zip.closeEntry()
            zip.writeEntry("DESCENT1.SOW", "payload")
        }
        assertTrue(archive.length() > ExtractionLimits.MAX_ZIP_PREAMBLE_BYTES)
        withStagedZip(archive.inputStream(), staging.root) { zip, sourceBytes ->
            assertEquals(archive.length(), sourceBytes)
            val entry = zip.nextEntry
            assertEquals("descent.hog", entry.name)
            val budget = ExtractionBudget()
            budget.registerEntry(entry.size, entry.compressedSize, entry.name)
            val extractedCrc = CRC32()
            var extractedBytes = 0L
            while (true) {
                val count = zip.read(buffer)
                if (count < 0) break
                extractedBytes += count
                budget.accountActual(count, extractedBytes, entry.compressedSize, entry.name)
                extractedCrc.update(buffer, 0, count)
            }
            assertEquals(payloadBytes, extractedBytes)
            assertEquals(crc.value, extractedCrc.value)
            assertEquals("DESCENT1.SOW", zip.nextEntry.name)
            assertEquals("payload", zip.readBytes().toString(Charsets.US_ASCII))
            assertEquals(null, zip.nextEntry)
        }
        assertEquals(
            listOf(archive),
            staging.root
                .listFiles()
                .orEmpty()
                .toList(),
        )
    }

    @Test
    fun forgedLocalHeaderDoesNotLiftStreamingLimit() {
        val source = PrefixThenZerosInputStream(makeLocalHeader(method = 0, name = "forged"))
        assertRejectedZip(source, maxSourceBytes = 64 * 1024L)
        assertEquals(64 * 1024L + 1, source.bytesRead)
        assertTrue(source.closed)
    }

    @Test
    fun largestSourceLimitStillRequestsANonemptyBuffer() {
        val source =
            object : ByteArrayInputStream(makeZip()) {
                override fun read(
                    buffer: ByteArray,
                    offset: Int,
                    length: Int,
                ): Int {
                    check(length > 0) { "ZIP staging must read at least one byte" }
                    return super.read(buffer, offset, length)
                }
            }
        withStagedZip(source, maxSourceBytes = Long.MAX_VALUE) { zip, _ ->
            assertEquals("DESCENT1.SOW", zip.nextEntry.name)
        }
    }

    @Test
    fun acceptsExactStreamingLimitAndCleansStageOnClose() {
        val archive = makeZip()
        val source = sourceAtSize(64 * 1024L, archive)
        withStagedZip(source, staging.root, maxSourceBytes = 64 * 1024L) { zip, bytes ->
            assertEquals(64 * 1024L, bytes)
            assertEquals("DESCENT1.SOW", zip.nextEntry.name)
            assertEquals("payload", zip.readBytes().toString(Charsets.US_ASCII))
            assertEquals(
                1,
                staging.root
                    .listFiles()
                    .orEmpty()
                    .size,
            )
        }
        assertTrue(
            staging.root
                .listFiles()
                .orEmpty()
                .isEmpty(),
        )
    }

    @Test
    fun rejectsOneByteOverStreamingLimitAndCleansStage() {
        val archive = makeZip()
        val exact = sourceAtSize(64 * 1024L, archive)
        val source = SequenceInputStream(exact, ByteArrayInputStream(byteArrayOf(0)))
        assertRejectedZip(source, maxSourceBytes = 64 * 1024L)
    }

    @Test
    fun rejectsMalformedZipStructureAndCleansStage() {
        assertRejectedZip(ByteArrayInputStream(makeLocalHeader(method = 0, name = "forged")))
    }

    @Test
    fun removesStageWhenReaderThrows() {
        val archive = makeZip()
        val failure = IllegalStateException("reader stopped")
        val thrown =
            assertThrows(IllegalStateException::class.java) {
                withStagedZip(ByteArrayInputStream(archive), staging.root) { zip, sourceBytes ->
                    assertEquals(archive.size.toLong(), sourceBytes)
                    assertEquals("DESCENT1.SOW", zip.nextEntry.name)
                    throw failure
                }
            }
        assertEquals(failure, thrown)
        assertTrue(
            staging.root
                .listFiles()
                .orEmpty()
                .isEmpty(),
        )
    }

    private fun ZipOutputStream.writeEntry(
        name: String,
        contents: String,
    ) {
        putNextEntry(java.util.zip.ZipEntry(name))
        write(contents.toByteArray(Charsets.US_ASCII))
        closeEntry()
    }

    private fun makeZip(method: Int = ZipEntry.DEFLATED): ByteArray {
        val bytes = ByteArrayOutputStream()
        val payload = "payload".toByteArray(Charsets.US_ASCII)
        ZipOutputStream(bytes).use { zip ->
            zip.putNextEntry(
                ZipEntry("DESCENT1.SOW").apply {
                    this.method = method
                    if (method == ZipEntry.STORED) {
                        size = payload.size.toLong()
                        compressedSize = size
                        crc = CRC32().apply { update(payload) }.value
                    }
                },
            )
            zip.write(payload)
            zip.closeEntry()
        }
        return bytes.toByteArray()
    }

    private fun makeLocalHeader(
        method: Int,
        name: String,
    ): ByteArray {
        val nameBytes = name.toByteArray(Charsets.US_ASCII)
        val header = ByteArray(30 + nameBytes.size)
        header[0] = 0x50
        header[1] = 0x4b
        header[2] = 0x03
        header[3] = 0x04
        header[4] = 20
        header[8] = method.toByte()
        header[26] = nameBytes.size.toByte()
        nameBytes.copyInto(header, 30)
        return header
    }

    private fun sourceAtSize(
        size: Long,
        suffix: ByteArray,
    ): InputStream {
        val prefixBytes = size - suffix.size
        check(prefixBytes >= 0)
        return SequenceInputStream(RepeatedZeroInputStream(prefixBytes), ByteArrayInputStream(suffix))
    }

    private class RepeatedZeroInputStream(
        private var remaining: Long,
    ) : InputStream() {
        override fun read(): Int {
            if (remaining == 0L) return -1
            remaining--
            return 0
        }

        override fun read(
            bytes: ByteArray,
            offset: Int,
            length: Int,
        ): Int {
            if (remaining == 0L) return -1
            val count = minOf(length.toLong(), remaining).toInt()
            bytes.fill(0, offset, offset + count)
            remaining -= count
            return count
        }
    }

    private class PrefixThenZerosInputStream(
        private val prefix: ByteArray,
    ) : InputStream() {
        var bytesRead = 0L
            private set
        var closed = false
            private set

        override fun read(): Int {
            val value = if (bytesRead < prefix.size) prefix[bytesRead.toInt()].toInt() and 0xff else 0
            bytesRead++
            return value
        }

        override fun read(
            bytes: ByteArray,
            offset: Int,
            length: Int,
        ): Int {
            repeat(length) { index ->
                bytes[offset + index] = if (bytesRead < prefix.size) prefix[bytesRead.toInt()] else 0
                bytesRead++
            }
            return length
        }

        override fun close() {
            closed = true
        }
    }
}
