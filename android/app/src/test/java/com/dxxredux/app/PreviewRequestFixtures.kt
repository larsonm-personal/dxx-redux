package com.dxxredux.app

internal fun previewLevelRow(
    levelFile: String,
    robot: LevelMetadataReplacementItem? = null,
) = LevelMetadataLevelRow(
    levelNum = 1,
    secret = false,
    levelName = "Preview",
    levelFile = levelFile,
    robots = 0,
    hostages = 0,
    secrets = 0,
    matcens = 0,
    energyCenters = 0,
    mineVolume = 0.0,
    mineVolumeNormalized = 0.0,
    mineVolumeText = "",
    travelDistance = 0.0,
    travelTimeSeconds = 0,
    travelTimeText = "",
    guidebotCount = 0,
    guidebotPlaced = false,
    guidebotAccessible = false,
    guidebotPlacementNote = "",
    guidebotNote = "",
    routeStatus = "ok",
    routeProblem = "",
    routeNote = "",
    routeSteps = emptyList(),
    status = "ok",
    problems = emptyList(),
    notes = emptyList(),
    replacementGroups =
        if (robot == null) {
            emptyList()
        } else {
            listOf(
                LevelMetadataReplacementGroup(
                    kind = "robot_changes",
                    label = "Robot changes",
                    summary = "1 change",
                    items = listOf(robot),
                ),
            )
        },
)
