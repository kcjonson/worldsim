# The nav mesh prototype (docs/technical/low-resolution-mesh.md, "The prototype"). Test code that never merges, and in no
# default build: name the targets.

# Records real ground from the Quick Start planet. Needs planets/quickstart.wsplanet.
add_executable(mesh-prototype-country EXCLUDE_FROM_ALL
    Country.cpp
    MakeCountry.cpp
)
target_link_libraries(mesh-prototype-country PRIVATE sim assets worldgen test-support)

# Plays the recorded play. Needs only what the first one wrote.
add_executable(mesh-prototype EXCLUDE_FROM_ALL
    AreaMesh.cpp
    AskQueue.cpp
    Checks.cpp
    Country.cpp
    CountryMap.cpp
    FakeMesh.cpp
    InPlaceMesh.cpp
    KindLabels.cpp
    KindMesh.cpp
    KindMeshJoin.cpp
    KindMeshReads.cpp
    KindRoutes.cpp
    KindSearch.cpp
    Main.cpp
    Memory.cpp
    Pens.cpp
    Play.cpp
    Runner.cpp
    Scenario.cpp
    Stage.cpp
    VersionChecks.cpp
    VersionCounts.cpp
    VersionMesh.cpp
    VersionReads.cpp
    VersionRoutes.cpp
    WalkCheck.cpp
    Walls.cpp
    WayCheck.cpp
    WorkBook.cpp
)
target_link_libraries(mesh-prototype PRIVATE sim test-support)
if(WIN32)
    target_link_libraries(mesh-prototype PRIVATE psapi)
endif()
