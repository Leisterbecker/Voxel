#pragma once
#include "Game.hpp"

namespace game {

// Headless audio test (no GPU, no audio device): loads the world around --pos, walks the player with the real
// physics in the direction of --move (gait --gait, optional jumps), runs the complete audio system and renders the
// mix offline into --audio-out (WAV) and the event log into --audio-log (CSV). Prints position, surface, gait,
// acoustics and mix levels once per second, and the cost of the audio update.
int runAudioTest(const LaunchOptions& options);

// Binaural check without world and device (D-S7): white noise from fixed directions around the listener, with and
// without HRTF; measures level and time differences between the ears and the spectra (front/back, up/down) and
// checks them against expected ranges. --audio-out writes orbits (horizontal, then vertical through the median
// plane) as WAV, --audio-log the measurements as CSV. Returns 0 if all checks pass.
int runHrtfTest(const LaunchOptions& options);

} // namespace game
