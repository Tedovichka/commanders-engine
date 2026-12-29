// The Android app: the mixer of the game's sounds on AAudio (AndroidAudio.cpp).
#pragma once

/// On the engine's thread, each frame: the sounds that ended go to WebAudio.cpp, and a stream that stopped opens again.
void AndroidAudio_update();
/// The mixer's CPU time, callbacks and voices since the last report, to the engine's output.
void AndroidAudio_report();
