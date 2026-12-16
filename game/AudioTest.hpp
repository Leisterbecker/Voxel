#pragma once
#include "Game.hpp"

namespace game {

// Headless audio test (no GPU, no audio device): loads the world around --pos, walks the player with the real
// physics in the direction of --move (gait --gait, optional jumps), runs the complete audio system and renders the
// mix offline into --audio-out (WAV) and the event log into --audio-log (CSV). Prints position, surface, gait,
// acoustics and mix levels once per second, and the cost of the audio update.
int runAudioTest(const LaunchOptions& options);

} // namespace game
