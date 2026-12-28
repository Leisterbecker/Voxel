#pragma once
// Sounds of the chambers in the caves (D-H36): stove and kettle of the hermitage, drops that make crystals ring, creaking stone
// trees, small falls, working ice. The chambers name what makes a sound and which voxel is behind it (chamberVoices in
// world/CaveChambers.hpp); here it is played as long as that voxel is there.
#include "audio/SoundCauses.hpp"
#include "world/CaveChambers.hpp"

#include <nlohmann/json_fwd.hpp>

#include <array>
#include <atomic>
#include <memory>
#include <vector>

namespace vox::audio {

class SoundBank;

class ChamberSounds : public SoundCauseProvider {
public:
    ChamberSounds(const SoundBank& bank, const nlohmann::json& cfg); // sounds.json "chambers"
    const char* name() const override { return "Kammern"; }
    void update(const CauseContext& ctx, AudioSystem& audio) override;
    std::string status() const override;

private:
    static constexpr size_t KINDS = static_cast<size_t>(ChamberVoice::Kind::COUNT);
    struct Rule {
        EventId event = NO_EVENT;
        vec2 period{0.0f}; // s between two of one voice, 0 = continuous
        vec2 pitch{1.0f};  // of small and of large things
        float gain = 1.0f;
    };
    struct Voice {
        ChamberVoice v;
        u32 loop = 0;
        double next = 0.0;
        u32 count = 0;
    };
    struct Scan {
        std::vector<ChamberVoice> found;
        std::atomic<bool> done{false};
    };
    bool causeThere(const CauseContext& ctx, const ChamberVoice& v) const;

    std::array<Rule, KINDS> rules_;
    float radius_ = 45.0f, rescanDistance_ = 8.0f, fade_ = 1500.0f;
    std::vector<Voice> voices_;
    std::shared_ptr<Scan> pending_;
    const WorldGenerator* generator_ = nullptr;
    dvec3 scannedAt_{1e30};
    double nextCheck_ = 0.0;
    u64 played_ = 0;
    int silent_ = 0; // their voxel is gone
};

} // namespace vox::audio
