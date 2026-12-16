#pragma once
// Sound definitions from assets/sounds.json: events (what can be played, with variations and mixing data) and
// acoustic categories of materials (footsteps, absorption, sound transmission).
#include "audio/AudioTypes.hpp"
#include "world/Chunk.hpp"

#include <filesystem>
#include <memory>
#include <nlohmann/json_fwd.hpp>
#include <string>
#include <unordered_map>
#include <vector>

namespace vox {
class MaterialRegistry;
}

namespace vox::audio {

struct Clip {
    std::string path;        // relative to assets/sounds
    std::vector<float> pcm;  // mono, engine sample rate (empty for streamed clips)
    bool stream = false;     // decoded on the fly by miniaudio's resource manager
    double seconds = 0.0;
};

struct EventDef {
    std::string name;
    std::vector<u32> clips;
    Bus bus = Bus::Sfx;
    float gain = 1.0f;       // linear
    float gainJitter = 0.0f; // ± fraction
    vec2 pitch{1.0f, 1.0f};  // random range
    float minDistance = 1.0f, maxDistance = 40.0f, rolloff = 1.0f; // meters, inverse distance model
    float reverb = 1.0f;     // scales the send into the environment reverb
    int priority = 5;        // higher wins when voices run out
    bool spatial = true;
    bool occlude = true;     // ray-traced occlusion through the voxel world
    float cooldown = 0.0f;   // seconds between two starts of this event (one-shots)
};

struct AcousticCategory {
    std::string name;
    float absorption = 0.3f;   // 0 = reflects everything, 1 = absorbs everything (mid frequencies)
    float transmission = 60.f; // dB loss per meter of this material
    EventId step = NO_EVENT, land = NO_EVENT, dig = NO_EVENT, place = NO_EVENT, rustle = NO_EVENT;
};

class SoundBank {
public:
    // Loads events and categories, decodes non-streamed clips to `sampleRate`. Clip patterns may end in `*`
    // (`synth/step_grass_*.wav`) to take every matching file. Missing files or names throw.
    void load(const nlohmann::json& j, const std::filesystem::path& soundDir, u32 sampleRate);
    // Maps every material to its category (MaterialDef::acoustic; default by type). Unknown names throw.
    void bindMaterials(const MaterialRegistry& materials);

    EventId find(const std::string& name) const; // NO_EVENT if missing
    EventId id(const std::string& name) const;   // throws if missing
    const EventDef& event(EventId e) const { return events_[e]; }
    size_t eventCount() const { return events_.size(); }
    const Clip& clip(u32 c) const { return clips_[c]; }
    const std::filesystem::path& soundDir() const { return soundDir_; }

    const AcousticCategory& category(int c) const { return categories_[c]; }
    int categoryIndex(const std::string& name) const; // throws if missing
    const AcousticCategory& categoryOf(MaterialId m) const { return categories_[materialCategory_[m]]; }
    int categoryIndexOf(MaterialId m) const { return materialCategory_[m]; }
    float plantTransmission() const { return plantTransmission_; }
    // Per material, cached for ray traversal: absorption and transmission (dB per voxel at the given voxel size).
    float absorptionOf(MaterialId m) const { return categories_[materialCategory_[m]].absorption; }

    const nlohmann::json& section(const std::string& name) const; // raw JSON of other sections (e.g. "player")

private:
    std::vector<Clip> clips_;
    std::vector<EventDef> events_;
    std::unordered_map<std::string, EventId> eventByName_;
    std::vector<AcousticCategory> categories_;
    std::unordered_map<std::string, int> categoryByName_;
    std::vector<int> materialCategory_;
    float plantTransmission_ = 0.5f;
    std::filesystem::path soundDir_;
    std::shared_ptr<nlohmann::json> raw_;
};

} // namespace vox::audio
