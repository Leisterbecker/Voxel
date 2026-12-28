#include "audio/ChamberSounds.hpp"

#include "audio/AudioSystem.hpp"
#include "core/Hash.hpp"
#include "core/JobSystem.hpp"
#include "world/Materials.hpp"
#include "world/World.hpp"
#include "world/WorldGenerator.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <format>

namespace vox::audio {

ChamberSounds::ChamberSounds(const SoundBank& bank, const nlohmann::json& cfg) {
    radius_ = cfg.value("radius", radius_);
    rescanDistance_ = cfg.value("rescanDistance", rescanDistance_);
    constexpr const char* NAMES[KINDS] = {"fire", "kettle", "fall", "chime", "dripPool", "dripStone", "creak", "ash", "ice"};
    const nlohmann::json none = nlohmann::json::object();
    for (size_t i = 0; i < KINDS; ++i) {
        const nlohmann::json& j = cfg.contains(NAMES[i]) ? cfg.at(NAMES[i]) : none;
        Rule& r = rules_[i];
        if (const std::string event = j.value("event", std::string()); !event.empty()) r.event = bank.id(event);
        const auto range = [&](const char* key, vec2 v) { return j.contains(key) ? vec2(j.at(key).at(0).get<float>(), j.at(key).at(1).get<float>()) : v; };
        r.period = range("period", r.period);
        r.pitch = range("pitch", r.pitch);
        r.gain = j.value("gain", r.gain);
    }
}

bool ChamberSounds::causeThere(const CauseContext& ctx, const ChamberVoice& v) const {
    const i64vec3 at(glm::floor(v.cause));
    bool loaded = false;
    const MaterialId m = ctx.world->voxel(at, &loaded);
    if (!loaded) return true; // too far away to know: as it was made
    if (v.material == 0) return ctx.materials->isSolid(m);
    for (i64 z = -1; z <= 1; ++z)
        for (i64 y = -1; y <= 1; ++y)
            for (i64 x = -1; x <= 1; ++x)
                if (ctx.world->voxel(at + i64vec3(x, y, z)) == v.material) return true;
    return false;
}

void ChamberSounds::update(const CauseContext& ctx, AudioSystem& audio) {
    if (!ctx.generator || !ctx.world) return;
    if (pending_ && pending_->done.load(std::memory_order_acquire)) {
        // Voices that are still around go on, their loops do not start anew.
        std::vector<Voice> old = std::move(voices_);
        voices_.clear();
        for (const ChamberVoice& v : pending_->found) {
            const auto it = std::find_if(old.begin(), old.end(), [&](const Voice& o) { return o.v.seed == v.seed && o.v.at == v.at; });
            if (it != old.end()) {
                voices_.push_back(*it);
                it->loop = 0;
                continue;
            }
            Voice n{v};
            const Rule& r = rules_[static_cast<size_t>(v.kind)];
            n.next = ctx.time + r.period.y * hashToFloat(v.seed); // not all of them at once
            voices_.push_back(n);
        }
        for (const Voice& o : old)
            if (o.loop) audio.destroyLoop(o.loop, fade_);
        pending_.reset();
        nextCheck_ = 0.0;
    }
    if (!pending_ && (ctx.generator != generator_ || glm::length(ctx.listener - scannedAt_) * ctx.voxelSize > rescanDistance_)) {
        generator_ = ctx.generator;
        scannedAt_ = ctx.listener;
        auto scan = std::make_shared<Scan>();
        pending_ = scan;
        auto job = [scan, gen = ctx.generator, center = ctx.listener, r = static_cast<double>((radius_ + rescanDistance_) / ctx.voxelSize)] {
            gen->chamberVoicesNear(center, dvec3(r), scan->found);
            std::erase_if(scan->found, [&](const ChamberVoice& v) { return glm::length(v.at - center) > r; });
            scan->done.store(true, std::memory_order_release);
        };
        if (ctx.jobs) ctx.jobs->submit(5.0f, job);
        else job();
    }

    if (ctx.time >= nextCheck_) { // continuous ones
        nextCheck_ = ctx.time + 0.5;
        silent_ = 0;
        for (Voice& v : voices_) {
            const Rule& r = rules_[static_cast<size_t>(v.v.kind)];
            const bool there = causeThere(ctx, v.v);
            silent_ += there ? 0 : 1;
            if (r.event == NO_EVENT || r.period.y > 0.0f) continue;
            if (there && !v.loop) v.loop = audio.createLoop(r.event, v.v.at, r.gain, glm::mix(r.pitch.x, r.pitch.y, v.v.size));
            else if (!there && v.loop) audio.destroyLoop(std::exchange(v.loop, 0), 300.0f);
        }
    }
    for (Voice& v : voices_) { // single ones
        const Rule& r = rules_[static_cast<size_t>(v.v.kind)];
        if (r.event == NO_EVENT || r.period.y <= 0.0f || ctx.time < v.next) continue;
        v.next = ctx.time + glm::mix(r.period.x, r.period.y, hashToFloat(hashCombine(v.v.seed, ++v.count)));
        if (glm::length(v.v.at - ctx.listener) * ctx.voxelSize > radius_ || !causeThere(ctx, v.v)) continue;
        audio.playOneShot(r.event, v.v.at, r.gain, glm::mix(r.pitch.x, r.pitch.y, v.v.size));
        ++played_;
    }
}

std::string ChamberSounds::status() const {
    const auto loops = std::count_if(voices_.begin(), voices_.end(), [](const Voice& v) { return v.loop != 0; });
    return std::format("{} Quellen, {} Dauerklaenge, {} verstummt, {} Einzelklaenge gespielt", voices_.size(), loops, silent_, played_);
}

} // namespace vox::audio
