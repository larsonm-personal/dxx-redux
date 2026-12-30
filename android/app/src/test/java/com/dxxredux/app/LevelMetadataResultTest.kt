package com.dxxredux.app

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

class LevelMetadataResultTest {
    @Test
    fun fromJsonReadsLevelDataWarnings() {
        val result =
            LevelMetadataResult.fromJson(
                """
                {
                  "status": "ok",
                  "levels": [{
                    "level_num": 2,
                    "data_warnings": [
                      "Ignored 1 unusable dynamic-light source",
                      "Skipped 20 invalid dynamic-light target references"
                    ]
                  }]
                }
                """.trimIndent(),
            )

        assertEquals(
            listOf(
                "Ignored 1 unusable dynamic-light source",
                "Skipped 20 invalid dynamic-light target references",
            ),
            result.levels.single().dataWarnings,
        )
    }

    @Test
    fun fromJsonReadsAndFormatsLevelStatistics() {
        val result =
            LevelMetadataResult.fromJson(
                """
                {
                  "status": "ok",
                  "levels": [{
                    "level_num": 2,
                    "segment_count": 518,
                    "wall_count": 115,
                    "trigger_count": 16,
                    "object_count": 229,
                    "texture_count": 53
                  }]
                }
                """.trimIndent(),
            )

        val level = result.levels.single()
        assertEquals(518, level.segmentCount)
        assertEquals(115, level.wallCount)
        assertEquals(16, level.triggerCount)
        assertEquals(229, level.objectCount)
        assertEquals(53, level.textureCount)
        assertEquals(
            "Statistics: 518 cubes, 115 walls, 16 triggers, 229 objects, 53 textures",
            formatLevelMetadataStatistics(
                level.segmentCount,
                level.wallCount,
                level.triggerCount,
                level.objectCount,
                level.textureCount,
            ),
        )
    }

    @Test
    fun fromJsonReadsCoopStartsHeader() {
        val result =
            LevelMetadataResult.fromJson(
                """
                {
                  "status": "ok",
                  "source": "Example mission",
                  "game": "d2",
                  "mission_name": "example",
                  "mission_filename": "example.mn2",
                  "coop_starts": "1-4",
                  "levels": [],
                  "problems": []
                }
                """.trimIndent(),
            )

        assertEquals("1-4", result.coopStarts)
    }

    @Test
    fun fromJsonReadsMissionIntentEvidence() {
        val result =
            LevelMetadataResult.fromJson(
                """
                {
                  "status": "ok",
                  "mission_intent": {
                    "classification": "single_player_or_coop_and_multiplayer_anarchy",
                    "rule": "descriptor_both",
                    "confidence": "high",
                    "reason": "Explicit declarations enable both kinds of play",
                    "declarations": {
                      "anarchy_only": false,
                      "normal": true,
                      "coop": true,
                      "anarchy": true,
                      "robo_anarchy": false,
                      "capture_flag": false,
                      "hoard": false
                    },
                    "normal_levels": 1,
                    "campaign_actor_levels": 1,
                    "arena_like_levels": 0,
                    "solo_like_levels": 0,
                    "player_start_min": 8,
                    "player_start_max": 8,
                    "coop_start_min": 3,
                    "coop_start_max": 3,
                    "robots": 26,
                    "hostages": 1,
                    "matcens": 2,
                    "guidebots": 1,
                    "powerups": 12,
                    "reactors": 1
                  },
                  "levels": []
                }
                """.trimIndent(),
            )

        val intent = result.missionIntent!!
        assertEquals("single_player_or_coop_and_multiplayer_anarchy", intent.classification)
        assertEquals("descriptor_both", intent.rule)
        assertEquals(listOf("Normal", "Coop", "Anarchy"), intent.declarations.enabledLabels())
        assertEquals(8, intent.playerStartMin)
        assertEquals(26, intent.robots)
        assertEquals(
            "Single-player / coop + multiplayer anarchy",
            missionIntentClassificationLabel(intent.classification),
        )
    }

    @Test
    fun fromJsonReadsInheritedMidiMetadata() {
        val result =
            LevelMetadataResult.fromJson(
                """
                {
                  "status": "ok",
                  "music_tracks": [{
                    "slot_index": 9,
                    "slot_kind": "level",
                    "filename": "game05.hmp",
                    "format": "hmp",
                    "resolved_name": "Created for Final Insertion Levels... (Verran Eventide)",
                    "duration_ms": 123456,
                    "metadata_source_filename": "game05.mid",
                    "inherited_from_midi": true,
                    "parse_status": "ok",
                    "smf_format": 1,
                    "track_count": 12,
                    "time_division": 480,
                    "title": "Created for Final Insertion Levels; Descent 2",
                    "composer": "Verran Eventide",
                    "display_name": "Created for Final Insertion Levels... (Verran Eventide)",
                    "metadata_truncated": false,
                    "text_events": [{"track_index":0,"type":"Copyright","text":"Copyright by Verran Eventide"}]
                  }],
                  "levels": []
                }
                """.trimIndent(),
            )

        val track = result.musicTracks.single()
        assertEquals("game05.hmp", track.filename)
        assertEquals("game05.mid", track.metadata.metadata_source_filename)
        assertTrue(track.metadata.inherited_from_midi)
        assertEquals("Verran Eventide", track.metadata.composer)
        assertEquals("Created for Final Insertion Levels... (Verran Eventide)", track.resolvedName)
        assertEquals(123456, track.durationMs)
        assertEquals(
            "Copyright",
            track.metadata.text_events
                .single()
                .type,
        )
    }

    @Test
    fun fromJsonRetainsCompressedAudioMetadata() {
        val result =
            LevelMetadataResult.fromJson(
                """
                {
                  "status": "ok",
                  "music_tracks": [{
                    "slot_index": 4,
                    "slot_kind": "credits",
                    "filename": "credits.flac",
                    "format": "flac",
                    "resolved_name": "Reactor Core (Jane Doe)",
                    "duration_ms": 65432,
                    "parse_status": "ok",
                    "title": "Reactor Core",
                    "composer": "Jane Doe",
                    "artist": "Test Performer",
                    "album": "DXX Test Album",
                    "genre": "Game",
                    "display_name": "Reactor Core (Jane Doe)",
                    "properties": [{"key":"CUSTOM","values":["First","Second"]}]
                  }],
                  "levels": []
                }
                """.trimIndent(),
            )

        val metadata = result.musicTracks.single().audioMetadata!!
        assertEquals("Reactor Core (Jane Doe)", result.musicTracks.single().resolvedName)
        assertEquals("Jane Doe", metadata.composer)
        assertEquals("Test Performer", metadata.artist)
        assertEquals("DXX Test Album", metadata.album)
        assertEquals(listOf("First", "Second"), metadata.properties.single().values)
    }

    @Test
    fun regressionProjectionContainsCompactTrackDetails() {
        val result =
            LevelMetadataResult.fromJson(
                """
                {
                  "status": "ok",
                  "music_tracks": [{
                    "slot_index": 5,
                    "slot_kind": "level",
                    "filename": "level01.ogg",
                    "format": "ogg",
                    "resolved_name": "Reactor Core (Jane Doe)",
                    "duration_ms": 65432,
                    "parse_status": "ok",
                    "title": "Reactor Core",
                    "composer": "Jane Doe",
                    "display_name": "Reactor Core (Jane Doe)",
                    "properties": [{"key":"ARTIST","values":["Test Performer"]}]
                  }],
                  "levels": []
                }
                """.trimIndent(),
            )

        val projection = result.automationJson().getJSONArray("track_names")

        val row = projection.getJSONObject(0)
        assertEquals(setOf("track", "name", "filename", "format", "length_s"), row.keys().asSequence().toSet())
        assertEquals(5, row.getInt("track"))
        assertEquals("Reactor Core (Jane Doe)", row.getString("name"))
        assertEquals("level01.ogg", row.getString("filename"))
        assertEquals("ogg", row.getString("format"))
        assertEquals(65, row.getInt("length_s"))
        assertFalse(row.has("parse_status"))
        assertFalse(row.has("title"))
        assertFalse(row.has("properties"))
    }

    @Test
    fun regressionProjectionIncludesOnlyFailedParseStatus() {
        val result =
            LevelMetadataResult.fromJson(
                """
                {
                  "status": "ok",
                  "music_tracks": [{
                    "slot_index": 0,
                    "filename": "broken.mp3",
                    "format": "mp3",
                    "resolved_name": "broken",
                    "duration_ms": 0,
                    "parse_status": "invalid"
                  }],
                  "levels": []
                }
                """.trimIndent(),
            )

        val row = result.automationJson().getJSONArray("track_names").getJSONObject(0)
        assertEquals(0, row.getInt("length_s"))
        assertEquals("invalid", row.getString("parse_status"))
    }

    @Test
    fun fromJsonPreservesGuidedWeaponRequirementForSwitchesAndDoors() {
        val result =
            LevelMetadataResult.fromJson(
                """
                {
                  "status": "ok", "source": "Guided route", "game": "d2",
                  "mission_name": "guided", "mission_filename": "guided.mn2",
                  "levels": [{ "level_num": 1, "route_steps": [
                    { "index": 1, "kind": "trigger", "activation_kind": "shoot_switch",
                      "required_weapon": "guided_missile", "label": "Shoot using guided missile" },
                    { "index": 2, "kind": "hidden_door", "activation_kind": "open_hidden_door",
                      "required_weapon": "guided_missile", "label": "Shoot using guided missile" },
                    { "index": 3, "kind": "trigger", "activation_kind": "shoot_switch" }
                  ]}], "problems": []
                }
                """.trimIndent(),
            )
        val steps = result.levels.single().routeSteps
        assertEquals(listOf("guided_missile", "guided_missile", ""), steps.map { it.requiredWeapon })
        assertEquals("Shoot using guided missile", steps[0].label)
        assertEquals("Shoot using guided missile", steps[1].label)
    }

    @Test
    fun projectionRetainsLauncherFailuresAndBatchIdentity() {
        val failure = LevelMetadataResult.failed("Fixture", "d2", "No mission", listOf("missing file"))
        assertEquals("analysis_failed", failure.failureKind)
        val projected =
            failure.automationJson(
                MissionProjectionOverrides(missionName = "Batch item", missionPath = "mine.mn2", targetIndex = 3),
            )
        assertEquals("failed", projected.getString("status"))
        assertEquals("Fixture", projected.getString("source"))
        assertEquals("d2", projected.getString("game"))
        assertEquals("Batch item", projected.getString("mission_name"))
        assertEquals("mine.mn2", projected.getString("mission_path"))
        assertEquals(3, projected.getInt("target_index"))
        assertEquals(0, projected.getInt("level_count"))
        assertEquals(0, projected.getJSONArray("levels").length())
        assertEquals("No mission", projected.getJSONArray("problems").getString(0))
        assertEquals("missing file", projected.getJSONArray("diagnostics").getString(0))
    }

    @Test
    fun projectionRoundsLongTrackDurationsWithoutOverflow() {
        val result =
            LevelMetadataResult.fromJson(
                """{"music_tracks":[{"resolved_name":"Long","duration_ms":2147483647,"parse_status":"ok"}]}""",
            )
        val track = result.automationJson().getJSONArray("track_names").getJSONObject(0)
        assertEquals(2147484, track.getInt("length_s"))
    }

    @Test
    fun routeShowsClosuresAndWeaponSpecificInstructions() {
        val result =
            LevelMetadataResult.fromJson(
                """
                {"levels":[{"level_num":1, "route_required_key_mask":0, "route_completing_key_mask_set":1, "route_steps":[
                  {"kind":"trigger","activation_kind":"shoot_switch","required_weapon":"phoenix",
                   "label":"Wait for the reflecting door to close","closes":[{"seg":8,"wall":0}],"object":17},
                  {"kind":"trigger","activation_kind":"shoot_switch","required_weapon":"vulcan",
                   "opens":[{"seg":9,"side":4}]}
                ]}]}
                """.trimIndent(),
            )
        val steps = result.levels.single().routeSteps
        assertEquals("Closes segment 8 wall 0", steps[0].routeLinkSummary())
        assertEquals("Opens segment 9 side 4", steps[1].routeLinkSummary())
        assertEquals(
            listOf("1. Wait for the reflecting door to close", "2. Shoot using the Vulcan cannon"),
            levelMetadataRouteStepHeadings(steps),
        )
        val projected =
            result
                .automationJson()
                .getJSONArray("levels")
                .getJSONObject(0)
                .getJSONArray("route_steps")
        assertEquals(17, projected.getJSONObject(0).getInt("object"))
        assertEquals(
            8,
            projected
                .getJSONObject(0)
                .getJSONArray("closes")
                .getJSONObject(0)
                .getInt("seg"),
        )
    }

    @Test
    fun fromJsonReadsObjectiveLabelPosition() {
        val result =
            LevelMetadataResult.fromJson(
                """
                {
                  "status": "ok",
                  "source": "Example mission",
                  "game": "d2",
                  "mission_name": "example",
                  "mission_filename": "example.mn2",
                  "coop_starts": "1",
                  "levels": [{
                    "level_num": 1,
                    "route_steps": [{
                      "index": 1,
                      "kind": "key",
                      "label": "blue key",
                      "key_carrier_objnum": 42,
                      "label_pos": {"x": 12.5, "y": -4.0, "z": 88.25}
                    }]
                  }],
                  "problems": []
                }
                """.trimIndent(),
            )

        assertEquals(
            LevelMetadataPosition(12.5, -4.0, 88.25),
            result.levels
                .single()
                .routeSteps
                .single()
                .labelPosition,
        )
        assertEquals(
            42,
            result.levels
                .single()
                .routeSteps
                .single()
                .keyCarrierObjnum,
        )
    }

    @Test
    fun fromJsonReadsChangedReplacementsAndOmitsUnchangedRows() {
        val result =
            LevelMetadataResult.fromJson(
                """
                {
                  "status": "ok",
                  "levels": [{
                    "level_num": 4,
                    "replacements": [
                      {"kind":"player_ship_size","label":"Player ship size","base_game":310325,"mod":310313},
                      {"kind":"unchanged","label":"Unchanged","base_game":10,"mod":10}
                    ]
                  }]
                }
                """.trimIndent(),
            )

        val replacement =
            result.levels
                .single()
                .replacements
                .single()
        assertEquals("Player ship size", replacement.label)
        assertEquals(310325, replacement.baseGame)
        assertEquals(310313, replacement.mod)
        assertEquals("4.735184", formatLevelMetadataReplacement(replacement, replacement.baseGame))
        assertEquals("4.735001", formatLevelMetadataReplacement(replacement, replacement.mod))
        assertTrue(result.problems.isEmpty())
    }

    @Test
    fun fromJsonReadsNestedReplacementGroups() {
        val result =
            LevelMetadataResult.fromJson(
                """
                {
                  "status": "ok",
                  "levels": [{
                    "level_num": 4,
                    "replacement_groups": [
                      {"kind":"ship_stats","label":"Ship stats","summary":"1 change","items":[
                        {"kind":"player_ship","label":"Player ship","fields":[
                          {"kind":"player_ship_size","label":"Size","base_game":310325,"mod":310313,"format":"fixed"}
                        ]}
                      ]},
                      {"kind":"weapon_balance","label":"Weapon balance","summary":"1 change","items":[
                        {"kind":"weapon","label":"Weapon 30","fields":[
                          {"kind":"added","label":"Definition","base_game_text":"Not present","mod_text":"Added"}
                        ]}
                      ]},
                      {"kind":"robot_changes","label":"Robot changes","summary":"1 change","items":[
                        {"kind":"robot","number":60,"label":"Robot 60","fields":[
                          {"kind":"shields","label":"Shields","base_game":655360,"mod":1310720,"format":"fixed"}
                        ]}
                      ]},
                      {"kind":"asset_replacements","label":"Texture/model/sound replacements",
                       "summary":"1 change","items":[
                        {"kind":"textures","label":"Textures","summary":"12 replaced","fields":[]}
                      ]}
                    ]
                  }]
                }
                """.trimIndent(),
            )

        val groups = result.levels.single().replacementGroups
        assertEquals(4, groups.size)
        assertEquals(
            "fixed",
            groups[0]
                .items
                .single()
                .fields
                .single()
                .format,
        )
        val added =
            groups[1]
                .items
                .single()
                .fields
                .single()
        assertEquals("Not present", added.baseGameText)
        assertEquals("Added", added.modText)
        assertEquals(60, groups[2].items.single().number)
        assertEquals("12 replaced", groups[3].items.single().summary)
    }
}
