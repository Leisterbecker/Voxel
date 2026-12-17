#include "audio/SoundBank.hpp"

#include "audio/Synth.hpp"

#include "core/Log.hpp"
#include "world/Materials.hpp"

#include <miniaudio.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <future>
#include <memory>
#include <stdexcept>

namespace vox::audio {

namespace {
const char* BUS_NAMES[BUS_COUNT] = {"sfx", "ambience", "music", "ui"};

std::vector<float> decodeMono(const std::filesystem::path& file, u32 sampleRate) {
    ma_decoder_config cfg = ma_decoder_config_init(ma_format_f32, 1, sampleRate);
    ma_decoder dec;
    if (ma_decoder_init_file(file.string().c_str(), &cfg, &dec) != MA_SUCCESS)
        throw std::runtime_error("Cannot decode sound: " + file.string());
    std::vector<float> pcm;
    float buf[4096];
    for (;;) {
        ma_uint64 read = 0;
        ma_decoder_read_pcm_frames(&dec, buf, 4096, &read);
        if (read == 0) break;
        pcm.insert(pcm.end(), buf, buf + read);
    }
    ma_decoder_uninit(&dec);
    return pcm;
}
} // namespace

const char* busName(Bus b) { return BUS_NAMES[static_cast<int>(b)]; }

Bus busFromName(const std::string& name) {
    for (int i = 0; i < BUS_COUNT; ++i)
        if (name == BUS_NAMES[i]) return static_cast<Bus>(i);
    throw std::runtime_error("Unknown audio bus: " + name);
}

void SoundBank::load(const nlohmann::json& j, const std::filesystem::path& soundDir, u32 sampleRate) {
    raw_ = std::make_shared<nlohmann::json>(j);
    soundDir_ = soundDir;
    plantTransmission_ = j.value("plantTransmission", plantTransmission_);
    std::unordered_map<std::string, u32> clipByPath;
    size_t decodedFrames = 0;
    std::vector<u32> synthClips;

    auto addClip = [&](const std::string& rel, bool stream) {
        if (auto it = clipByPath.find(rel); it != clipByPath.end()) return it->second;
        if (rel.starts_with("synth:")) {
            // Procedural clip, generated now at the engine rate (no file).
            Clip c;
            c.path = rel;
            const u32 id = static_cast<u32>(clips_.size());
            synthClips.push_back(id); // generated below, in parallel
            clips_.push_back(std::move(c));
            clipByPath[rel] = id;
            return id;
        }
        const std::filesystem::path file = soundDir / rel;
        if (!std::filesystem::exists(file)) throw std::runtime_error("Missing sound file: " + file.string());
        Clip c;
        c.path = rel;
        c.stream = stream;
        if (!stream) {
            c.pcm = decodeMono(file, sampleRate);
            c.seconds = static_cast<double>(c.pcm.size()) / sampleRate;
            decodedFrames += c.pcm.size();
        }
        const u32 id = static_cast<u32>(clips_.size());
        clips_.push_back(std::move(c));
        clipByPath[rel] = id;
        return id;
    };
    auto expand = [&](const std::string& pattern) {
        std::vector<std::string> out;
        if (!pattern.empty() && pattern.back() == '*') throw std::runtime_error("Clip pattern needs an extension: " + pattern);
        const size_t star = pattern.find('*');
        if (pattern.starts_with("synth:")) return std::vector<std::string>{pattern};
        if (star == std::string::npos) return std::vector<std::string>{pattern};
        const std::filesystem::path relDir = std::filesystem::path(pattern).parent_path();
        const std::string fileGlob = std::filesystem::path(pattern).filename().string();
        const size_t fs = fileGlob.find('*');
        const std::string prefix = fileGlob.substr(0, fs), suffix = fileGlob.substr(fs + 1);
        const std::filesystem::path dir = soundDir / relDir;
        if (std::filesystem::is_directory(dir))
            for (const auto& e : std::filesystem::directory_iterator(dir)) {
                const std::string n = e.path().filename().string();
                if (n.size() >= prefix.size() + suffix.size() && n.starts_with(prefix) && n.ends_with(suffix))
                    out.push_back((relDir / n).generic_string());
            }
        std::sort(out.begin(), out.end());
        if (out.empty()) throw std::runtime_error("No sound files match: " + pattern);
        return out;
    };

    for (const auto& [name, e] : j.at("events").items()) {
        EventDef d;
        d.name = name;
        const bool stream = e.value("stream", false);
        std::vector<std::string> patterns;
        if (e.at("clips").is_array()) patterns = e.at("clips").get<std::vector<std::string>>();
        else patterns.push_back(e.at("clips").get<std::string>());
        for (const auto& p : patterns)
            for (const auto& f : expand(p)) d.clips.push_back(addClip(f, stream));
        d.bus = busFromName(e.value("bus", "sfx"));
        d.gain = e.value("gain", d.gain);
        d.gainJitter = e.value("gainJitter", d.gainJitter);
        if (e.contains("pitch")) d.pitch = vec2(e["pitch"][0].get<float>(), e["pitch"][1].get<float>());
        d.minDistance = e.value("minDistance", d.minDistance);
        d.maxDistance = e.value("maxDistance", d.maxDistance);
        d.rolloff = e.value("rolloff", d.rolloff);
        d.reverb = e.value("reverb", d.reverb);
        d.priority = e.value("priority", d.priority);
        d.spatial = e.value("spatial", d.spatial);
        d.occlude = e.value("occlude", d.spatial);
        d.cooldown = e.value("cooldown", d.cooldown);
        eventByName_[name] = static_cast<EventId>(events_.size());
        events_.push_back(std::move(d));
    }

    // Procedural clips (weather loops, thunder): a few hundred ms of DSP each, so generate them in parallel.
    {
        std::vector<std::future<bool>> jobs;
        for (u32 id : synthClips)
            jobs.push_back(std::async(std::launch::async, [this, id, sampleRate] {
                Clip& c = clips_[id];
                const bool ok = synth::generate(c.path.substr(6), sampleRate, c.pcm);
                c.seconds = static_cast<double>(c.pcm.size()) / sampleRate;
                return ok;
            }));
        for (size_t k = 0; k < jobs.size(); ++k)
            if (!jobs[k].get()) throw std::runtime_error("Unknown synth clip: " + clips_[synthClips[k]].path);
        for (u32 id : synthClips) decodedFrames += clips_[id].pcm.size();
    }

    auto optEvent = [&](const nlohmann::json& c, const char* key) {
        return c.contains(key) ? id(c[key].get<std::string>()) : NO_EVENT;
    };
    for (const auto& [name, c] : j.at("categories").items()) {
        AcousticCategory cat;
        cat.name = name;
        cat.absorption = c.value("absorption", cat.absorption);
        cat.transmission = c.value("transmission", cat.transmission);
        cat.step = optEvent(c, "step");
        cat.land = optEvent(c, "land");
        cat.dig = optEvent(c, "dig");
        cat.place = optEvent(c, "place");
        cat.rustle = optEvent(c, "rustle");
        categoryByName_[name] = static_cast<int>(categories_.size());
        categories_.push_back(std::move(cat));
    }
    log::info("Sound bank: {} events, {} clips ({:.1f} MB decoded), {} acoustic categories", events_.size(), clips_.size(),
              decodedFrames * sizeof(float) / 1048576.0, categories_.size());
}

void SoundBank::bindMaterials(const MaterialRegistry& materials) {
    materialCategory_.assign(materials.count(), 0);
    const int air = categoryByName_.contains("air") ? categoryIndex("air") : 0;
    for (size_t m = 0; m < materials.count(); ++m) {
        const MaterialDef& def = materials.get(static_cast<MaterialId>(m));
        std::string name = def.acoustic;
        if (m == AIR) {
            materialCategory_[m] = air;
            continue;
        }
        if (name.empty()) name = (def.flags & MAT_LIQUID) ? "water" : (def.flags & MAT_PLANT) ? "foliage" : "stone";
        materialCategory_[m] = categoryIndex(name);
    }
}

EventId SoundBank::find(const std::string& name) const {
    auto it = eventByName_.find(name);
    return it == eventByName_.end() ? NO_EVENT : it->second;
}

EventId SoundBank::id(const std::string& name) const {
    const EventId e = find(name);
    if (e == NO_EVENT) throw std::runtime_error("Unknown sound event: " + name);
    return e;
}

int SoundBank::categoryIndex(const std::string& name) const {
    auto it = categoryByName_.find(name);
    if (it == categoryByName_.end()) throw std::runtime_error("Unknown acoustic category: " + name);
    return it->second;
}

const nlohmann::json& SoundBank::section(const std::string& name) const {
    static const nlohmann::json empty = nlohmann::json::object();
    return raw_ && raw_->contains(name) ? (*raw_)[name] : empty;
}

} // namespace vox::audio
