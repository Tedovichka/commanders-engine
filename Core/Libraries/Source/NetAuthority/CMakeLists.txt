# Platform independent core of the authoritative game server: connections, the datagram
# protocol, fog of war interest management, the tracks of motion, the views sent as their changes, their even
# playout and the broadcast
# for spectators.
# It uses standard C++17 only, so it does not build with VC6.
set(NETAUTHORITY_SRC
    Broadcast.cpp
    Broadcast.h
    ByteStream.h
    ClientConnection.cpp
    ClientConnection.h
    ContainerSync.h
    DelayedView.cpp
    DelayedView.h
    EntityState.cpp
    EntityState.h
    ExploredRows.h
    FrameClock.cpp
    FrameClock.h
    GameServer.cpp
    GameServer.h
    InterestManager.cpp
    InterestManager.h
    LatencySimulator.cpp
    LatencySimulator.h
    MatchRecord.h
    MatchWaits.cpp
    MatchWaits.h
    MotionTracker.cpp
    MotionTracker.h
    NetAddress.h
    Protocol.cpp
    ProgressSmoother.h
    Protocol.h
    PlaybackControl.cpp
    PlaybackControl.h
    ReplayNotes.cpp
    ReplayNotes.h
    SnapshotCodec.cpp
    SnapshotCodec.h
    SnapshotPlayout.cpp
    SnapshotPlayout.h
    TcpSocket.cpp
    TcpSocket.h
    UdpSocket.cpp
    UdpSocket.h
    UpgradeSync.h
    ViewStream.cpp
    ViewStream.h
    WorkerPool.cpp
    WorkerPool.h
)

add_library(core_netauthority STATIC)
set_target_properties(core_netauthority PROPERTIES OUTPUT_NAME netauthority)

target_sources(core_netauthority PRIVATE ${NETAUTHORITY_SRC})

target_include_directories(core_netauthority INTERFACE
    ${CMAKE_CURRENT_SOURCE_DIR}
)

target_compile_features(core_netauthority PUBLIC cxx_std_17)

if(WIN32)
    target_link_libraries(core_netauthority PUBLIC ws2_32)
endif()
