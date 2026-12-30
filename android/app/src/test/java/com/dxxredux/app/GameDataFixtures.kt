package com.dxxredux.app

import org.junit.rules.TemporaryFolder
import java.io.File

/** Original test inputs. Copy to a test-owned folder before making changes. */
internal val gameDataFixtures = File(System.getProperty("dxx.gameDataRoot") ?: "../../game_data").absoluteFile

internal fun TemporaryFolder.newMissionArchive(suffix: String = ".zip"): File =
    File.createTempFile("mission", suffix, root)
