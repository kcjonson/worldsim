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
    AnimalWays.cpp
    AskQueue.cpp
    Checks.cpp
    Country.cpp
    CountryMap.cpp
    FakeMesh.cpp
    HandoverCases.cpp
    InPlaceMesh.cpp
    JoinedRoutes.cpp
    JoinedSearch.cpp
    KindMesh.cpp
    KindMeshReads.cpp
    KindRoutes.cpp
    KindSearch.cpp
    KnownSolids.cpp
    Main.cpp
    Memory.cpp
    Pens.cpp
    Play.cpp
    Room.cpp
    Runner.cpp
    Scenario.cpp
    Seam.cpp
    SeparateMesh.cpp
    Solids.cpp
    Stage.cpp
    WalkCheck.cpp
    Walls.cpp
    WorkBook.cpp
)
target_link_libraries(mesh-prototype PRIVATE sim test-support)
if(WIN32)
    target_link_libraries(mesh-prototype PRIVATE psapi)
endif()
