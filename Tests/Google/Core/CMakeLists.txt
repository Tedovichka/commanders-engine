# Core GameEngine code needs a game to compile, so g_googletest and z_googletest compile these sources.
set(COREI_GOOGLETEST_SRC
    GoogleTestMain.cpp
    GameEngine/Common/AsciiStringTest.cpp
    GameEngine/Common/FileSystemTest.cpp
    GameEngine/Common/FileSystemTestFixture.h
    GameEngine/Common/INITest.cpp
    GameEngine/Common/INIEditsTest.cpp
    GameEngine/Common/INIRulesTest.cpp
    GameEngine/GameClient/DisplayStringDummyTest.cpp
    GameEngine/GameClient/GamepadTest.cpp
    GameEngine/GameClient/HotkeySchemesTest.cpp
    GameEngine/GameClient/SpectatorHudTest.cpp
    GameEngine/GameLogic/ModDataGuardsTest.cpp
    GameEngine/GameNetwork/ExploredAndGroupEventTest.cpp
    GameEngine/GameNetwork/FormationEventTest.cpp
    GameEngine/GameNetwork/LobbySettingRulesTest.cpp
    GameEngine/GameNetwork/MapBoundaryEventTest.cpp
    GameEngine/GameNetwork/PlayerStatsEventTest.cpp
    GameEngine/GameNetwork/RadiusDecalEventTest.cpp
    GameEngine/GameNetwork/WorldAnimationEventTest.cpp
    GameEngineDevice/StdDevice/Common/StdLocalFileSystemTest.cpp
    Libraries/Compression/CompressionManagerTest.cpp
    Libraries/NetAuthority/NetAuthorityBroadcastTest.cpp
    Libraries/NetAuthority/NetAuthorityContainerSyncTest.cpp
    Libraries/NetAuthority/NetAuthorityExploredTest.cpp
    Libraries/NetAuthority/NetAuthorityMatchRecordTest.cpp
    Libraries/NetAuthority/NetAuthorityMatchWaitsTest.cpp
    Libraries/NetAuthority/NetAuthorityPlayoutTest.cpp
    Libraries/NetAuthority/NetAuthorityProgressTest.cpp
    Libraries/NetAuthority/NetAuthorityPlaybackControlTest.cpp
    Libraries/NetAuthority/NetAuthorityReplayNotesTest.cpp
    Libraries/NetAuthority/NetAuthorityServerTest.cpp
    Libraries/NetAuthority/NetAuthorityTest.cpp
    Libraries/NetAuthority/NetAuthorityUpgradeSyncTest.cpp
    Libraries/WWVegas/WW3D2/hlod_test.cpp
    Libraries/WWVegas/WW3D2/soundrobj_test.cpp
    Libraries/WWVegas/WWMath/WWMathCalls.h
    Libraries/WWVegas/WWMath/WWMathDumps.h
    Libraries/WWVegas/WWMath/WWMathKeys.h
    Libraries/WWVegas/WWMath/WWMathTest.cpp
    Libraries/WWVegas/WWMath/WWMathTestCase.h
)

add_library(corei_googletest INTERFACE)

target_sources(corei_googletest INTERFACE ${COREI_GOOGLETEST_SRC})

target_link_libraries(corei_googletest INTERFACE
    comctl32
    core_netauthority
    depsi_googletest
    GTest::gtest
    imm32
    vfw32
    winmm
)
