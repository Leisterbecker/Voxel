#pragma once
// Procedural placeholder sounds (footsteps per surface, splashes, drips, water loops ...).
// Deterministic: the same name and variant always give the same samples. Used by `--synth-sounds` to write the
// WAV files in assets/sounds/synth/; real recordings can replace them without code changes (sounds.json).
#include "core/Types.hpp"

#include <filesystem>
#include <string>
#include <vector>

namespace vox::audio::synth {

constexpr u32 SAMPLE_RATE = 44100;

struct ClipSpec {
    std::string name; // file stem, e.g. "step_grass_03"
    std::vector<float> samples;
};

// Every placeholder clip the game uses.
std::vector<ClipSpec> generateAll();
// Clips generated at load time instead of stored as files (weather loops, thunder): sounds.json refers to them as
// "synth:<name>". Generated directly at `sampleRate`. Returns false for unknown names. Thread-safe (clips can be
// generated in parallel).
bool generate(const std::string& name, u32 sampleRate, std::vector<float>& out);
// Writes a mono 16-bit WAV.
void writeWav(const std::filesystem::path& file, const std::vector<float>& samples, u32 sampleRate);
// Generates all clips into `dir` (creates it). Returns the number of files.
int writeAll(const std::filesystem::path& dir);

} // namespace vox::audio::synth
