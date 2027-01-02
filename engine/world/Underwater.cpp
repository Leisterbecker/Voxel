// Below the water surface (D-U1, docs/UNDERWATER.md): bed of rivers, lakes and the sea. Part of WorldGenerator, data in
// assets/underwater.json. worldgen decides where water is and how high it stands (planet map, hydrology); this file
// shapes and dresses what lies below the surface:
//   - bed shape (D-U2): flat shelf (Schaar) and steep drop-off (Halde) in lakes, pools (Kolke) in rivers, only below
//     the top `keepTop` of the water column (reed belt and shallows of D-G28 stay as they are);
//   - lake characters (D-U3): clear, sandy, forest and bog lakes with their own bed bands and patches;
//   - aquatic flora (D-U4): vegetation candidates that fall into water draw from underwater.json "flora".
// All functions are pure (noise and hashes of the position), like the rest of the generator.
#include <atomic>
#include "world/WorldGenerator.hpp"

#include "core/Hash.hpp"
#include "world/Planet.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <nlohmann/json.hpp>
#include <stdexcept>
#include <string>
#include <unordered_map>

namespace vox {

namespace {
thread_local bool tlShapingSea = false; // shapeSea asks for the character of the bed it shapes (D-U18)
float smooth01(float a, float b, float x) {
    const float t = std::clamp((x - a) / (b - a), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}
vec2 readPair(const nlohmann::json& j, const char* key, vec2 fallback) {
    if (!j.contains(key)) return fallback;
    return {j[key][0].get<float>(), j[key][1].get<float>()};
}
} // namespace

void WorldGenerator::loadUnderwater(const nlohmann::json& uw) {
    const float toVox = 1.0f / voxelSize_;
    const auto bed = uw.at("bed");
    riverbedMat_ = mats_.id(bed.at("river").get<std::string>());
    lakebedMat_ = mats_.id(bed.at("lake").get<std::string>());
    // Bed below the sea per surface biome; micro-biomes (patches) take their biome's bed unless named.
    const MaterialId fallback = mats_.id(bed.at("default").get<std::string>());
    const auto byBiome = bed.value("biomes", nlohmann::json::object());
    for (const auto& [name, mat] : byBiome.items()) {
        bool known = false;
        for (const SurfaceBiome& s : surface_) known |= s.name == name;
        if (!known) throw std::runtime_error("underwater.json: unknown biome " + name);
    }
    for (SurfaceBiome& s : surface_) {
        const std::string& own = s.name;
        const std::string* key = byBiome.contains(own) ? &own : (s.parent >= 0 ? &surface_[s.parent].name : nullptr);
        s.underwater = key && byBiome.contains(*key) ? mats_.id(byBiome[*key].get<std::string>()) : fallback;
    }

    UnderwaterDef& d = uw_;
    d = UnderwaterDef{};
    // --- Shape (D-U2).
    if (uw.contains("shape")) {
        const auto& s = uw["shape"];
        d.keepTop = s.value("keepTop", 1.0f) * toVox;
        const vec2 shelf = readPair(s, "shelf", {1.0f, 2.2f});
        d.shelfMin = shelf.x * toVox, d.shelfMax = shelf.y * toVox;
        d.shelfScale = s.value("shelfScale", 150.0f) * toVox;
        d.shelfSlope = s.value("shelfSlope", 0.3f);
        d.dropSlope = std::max(s.value("dropSlope", 1.8f), 1.05f);
        d.moundAmp = s.value("moundHeight", 0.0f) * toVox;
        d.moundScale = s.value("moundScale", 8.0f) * toVox;
        d.poolDepth = s.value("poolDepth", 0.0f) * toVox;
        d.poolScale = s.value("poolScale", 25.0f) * toVox;
        d.poolThreshold = s.value("poolThreshold", 0.2f);
    }
    // --- Characters (D-U3).
    auto readCharacter = [&](const nlohmann::json& j, UnderwaterDef::Character& c, u64 seed) {
        c.name = j.value("name", std::string());
        c.label = j.value("label", c.name);
        c.weight = j.value("weight", 1.0f);
        if (j.contains("altitude")) {
            const auto& a = j["altitude"];
            c.altitude = vec3(a[0].get<float>() * toVox, a[1].get<float>() * toVox, a[2].get<float>());
        }
        for (const auto& b : j.at("bands")) {
            UnderwaterDef::Band band;
            band.depth = b.value("depth", 1e9f) * toVox;
            band.top = mats_.id(b.at("top").get<std::string>());
            band.alt = b.contains("alt") ? mats_.id(b["alt"].get<std::string>()) : band.top;
            band.mix = b.value("mix", 0.0f);
            band.sub = mats_.id(b.value("sub", b.at("top").get<std::string>()));
            c.bands.push_back(band);
        }
        if (c.bands.empty()) throw std::runtime_error("underwater.json: character " + c.name + " has no bands");
        for (const auto& p : j.value("patches", nlohmann::json::array())) {
            UnderwaterDef::Patch patch;
            patch.material = mats_.id(p.at("material").get<std::string>());
            patch.depth = readPair(p, "depth", {0.0f, 1e9f}) * toVox;
            patch.share = p.value("share", 0.1f);
            patch.scale = p.value("scale", 4.0f) * toVox;
            patch.threshold = shareThreshold(patch.share);
            patch.seed = hashCombine(seed, std::hash<std::string>{}(p.at("material").get<std::string>()));
            c.patches.push_back(patch);
        }
        for (const auto& bn : j.value("biomes", nlohmann::json::array())) {
            int found = -1;
            for (size_t i = 0; i < surface_.size(); ++i)
                if (surface_[i].name == bn.get<std::string>()) found = static_cast<int>(i);
            if (found < 0) throw std::runtime_error("underwater.json: character " + c.name + ": unknown biome " + bn.get<std::string>());
            c.biomes.push_back(found);
        }
        c.reef = j.value("reef", 0.0f) * toVox;
        c.reefScale = j.value("reefScale", 40.0f) * toVox;
        c.ripple = j.value("ripple", 0.0f) * toVox;
        c.rippleLen = j.value("rippleLength", 1.2f) * toVox;
        c.rippleDepth = j.value("rippleDepth", 30.0f) * toVox;
        c.dune = j.value("dune", 0.0f) * toVox;
        c.duneLen = j.value("duneLength", 25.0f) * toVox;
        c.mottle = j.value("mottle", 0.0f) * toVox;
        c.mottleScale = j.value("mottleScale", 3.0f) * toVox;
        c.steep = j.value("steep", 1e9f);
        c.steepMat = j.contains("steepMaterial") ? mats_.id(j["steepMaterial"].get<std::string>()) : AIR;
        c.seed = seed;
        // Warm sea (D-U7).
        if (j.contains("temperature")) {
            const vec2 t = readPair(j, "temperature", {-1e30f, 1e30f});
            c.tempMin = t.x, c.tempMax = t.y;
        }
        c.tempFade = std::max(j.value("temperatureFade", 1.5f), 0.01f);
        c.onSteep = j.value("onSteep", false);
        if (j.contains("depth") && j["depth"].is_array()) {
            const vec2 dd = readPair(j, "depth", {-1e30f, 1e30f});
            c.depthMin = dd.x * toVox, c.depthMax = dd.y * toVox;
        }
        c.depthFade = j.value("depthFade", 30.0f) * toVox;
        c.ridgeOnly = j.value("ridgeOnly", false);
        if (j.contains("scour")) {
            const auto& sc = j["scour"];
            c.scour = sc.value("depth", 1.0f) * toVox;
            c.scourScale = sc.value("scale", 30.0f) * toVox;
            c.scourWidth = sc.value("width", 0.1f);
        }
        if (j.contains("fingers")) { // D-U33, lengths in m
            const auto& fj = j["fingers"];
            c.finger = fj.value("height", 3.0f) * toVox;
            c.fingerSpacing = fj.value("spacing", 40.0f) * toVox;
            c.fingerWidth = fj.value("width", 0.35f);
            c.fingerShare = fj.value("share", 0.5f);
            c.fingerScale = fj.value("scale", 600.0f) * toVox;
            c.fingerYouth = fj.value("youth", 0.0f);
        }
        if (j.contains("channels")) { // D-U34, lengths in m
            const auto& ch = j["channels"];
            c.chanDepth = ch.value("depth", 3.0f) * toVox;
            c.chanSpacing = ch.value("spacing", 160.0f) * toVox;
            c.chanWidth = ch.value("width", 0.3f);
            c.chanStretch = std::max(ch.value("stretch", 8.0f), 1.0f);
            c.chanFlat = std::clamp(ch.value("flat", 0.4f), 0.0f, 0.9f);
            const auto w = ch.value("waves", nlohmann::json::object());
            c.waveHeight = w.value("height", 0.0f) * toVox;
            c.waveLen = std::max(w.value("length", 16.0f) * toVox, 4.0f);
            c.waveSkew = std::clamp(w.value("skew", 0.75f), 0.5f, 0.95f);
            const auto r = ch.value("ripples", nlohmann::json::object());
            c.curRipple = r.value("height", 0.0f) * toVox;
            c.curRippleLen = std::max(r.value("length", 0.8f) * toVox, 4.0f);
            const auto b = ch.value("banks", nlohmann::json::object());
            c.bankHeight = b.value("height", 0.0f) * toVox;
            c.bankShare = b.value("share", 0.5f);
            c.bankLen = b.value("length", 60.0f) * toVox;
            auto mat = [&](const char* k, MaterialId& top, MaterialId& alt, float& mix) {
                if (!ch.contains(k)) return;
                const auto& m = ch[k];
                top = mats_.id(m.at("top").get<std::string>());
                alt = m.contains("alt") ? mats_.id(m["alt"].get<std::string>()) : top;
                mix = m.value("mix", 0.0f);
            };
            if (ch.contains("mouths")) { // D-U36
                const auto& mj = ch["mouths"];
                c.mouthReach = mj.value("reach", 3.0f);
                c.mouthMax = mj.value("maxReach", 6000.0f) * toVox;
                c.mouthShare = mj.value("share", 0.5f);
                c.mouthMinDepth = mj.value("minDepth", 6.0f) * toVox;
                c.mouthDepth = mj.value("depth", 1.0f);
                c.mouthWidth = mj.value("width", 0.4f);
                c.mouthTurn = std::clamp(mj.value("turn", 0.8f), 0.0f, 1.0f);
                c.mouthRiverMin = 0.5f * mj.value("minRiver", 10.0f) * toVox; // river widths in m
                c.mouthRiverFull = std::max(0.5f * mj.value("fullRiver", 14.0f) * toVox, c.mouthRiverMin + 1.0f);
            }
            if (ch.contains("straits")) { // D-U38
                const auto& sj = ch["straits"];
                c.straitMax = sj.value("maxWidthKm", 16.0f) * 1000.0f * toVox;
                c.straitFull = std::min(sj.value("fullWidthKm", 5.0f) * 1000.0f * toVox, 0.9f * c.straitMax);
                c.straitOpen = std::max(sj.value("open", 2.0f), 0.5f);
                c.straitShare = sj.value("share", 0.5f);
                c.straitMinDepth = sj.value("minDepth", 6.0f) * toVox;
                c.straitMaxDepth = sj.value("maxDepth", 60.0f) * toVox;
                c.straitDepth = sj.value("depth", 0.6f);
                c.straitWidth = sj.value("width", 0.4f);
                c.straitTurn = std::clamp(sj.value("turn", 0.85f), 0.0f, 1.0f);
            }
            mat("floor", c.chanTop, c.chanAlt, c.chanMix);
            mat("bank", c.bankTop, c.bankAlt, c.bankMix);
        }
        if (j.contains("fringe")) {
            const auto& f = j["fringe"];
            c.fringeCrest = std::max(f.value("crest", 1.5f) * toVox, d.keepTop);
            c.fringeEdge = f.value("edge", 6.0f) * toVox;
            c.fringeJitter = f.value("edgeJitter", 0.0f) * toVox;
            c.fringeJitterScale = f.value("edgeJitterScale", 30.0f) * toVox;
            c.fringeMoat = f.value("moat", 0.0f) * toVox;
            c.fringeWall = std::max(f.value("wall", 4.0f), 1.05f);
            c.fringeRough = f.value("rough", 0.0f) * toVox;
            c.grooveScale = f.value("grooveScale", 20.0f) * toVox;
            c.grooveWidth = f.value("grooveWidth", 0.0f);
            c.grooveCut = f.value("grooveCut", 0.0f) * toVox;
        }
        if (j.contains("patchReefs")) {
            const auto& f = j["patchReefs"];
            c.patchHeight = f.value("height", 2.0f) * toVox;
            c.patchScale = f.value("scale", 15.0f) * toVox;
            c.patchThreshold = shareThreshold(f.value("share", 0.2f));
            c.patchTop = mats_.id(f.at("top").get<std::string>());
            c.patchAlt = f.contains("alt") ? mats_.id(f["alt"].get<std::string>()) : c.patchTop;
            c.patchMix = f.value("mix", 0.0f);
        }
    };
    if (uw.contains("lakes")) {
        const auto& l = uw["lakes"];
        d.characterScale = l.value("characterScale", 600.0f) * toVox;
        u64 k = 0;
        for (const auto& j : l.at("characters")) {
            UnderwaterDef::Character c;
            readCharacter(j, c, 0x1A4E0 + ++k);
            d.characters.push_back(std::move(c));
        }
        if (d.characters.size() > 16) throw std::runtime_error("underwater.json: at most 16 lake characters");
    }
    if (uw.contains("sea")) {
        const auto& l = uw["sea"];
        d.seaScale = l.value("characterScale", 1500.0f) * toVox;
        d.seaSteep = l.value("steep", 1e9f);
        d.bedSlopeFlora = l.value("bedSlopeFlora", true);
        d.seaTempDefault = l.value("temperatureWithoutPlanet", 10.0f);
        d.ridgeKm = l.value("ridgeKm", 40.0f);
        if (l.contains("seamounts")) { // D-U15, lengths in m
            const auto& j = l["seamounts"];
            auto& sm = d.seamounts;
            sm.enabled = j.value("enabled", true);
            auto v2 = [&](const nlohmann::json& o, const char* k, vec2 def, float f) {
                return o.contains(k) ? vec2(o[k][0].get<float>(), o[k][1].get<float>()) * f : def;
            };
            sm.ringKm = j.value("ringKm", sm.ringKm);
            sm.rise = v2(j, "rise", sm.rise, 1.0f);
            sm.depth = v2(j, "depth", sm.depth, toVox);
            sm.minCoastKm = j.value("minCoastKm", sm.minCoastKm);
            if (j.contains("gullies")) {
                const auto& g = j["gullies"];
                sm.gullyCut = g.value("cut", 70.0f) * toVox;
                sm.gullySpacing = g.value("spacing", 2500.0f) * toVox;
                sm.gullyWidth = g.value("width", 250.0f) * toVox;
                sm.gullyStretch = g.value("stretch", sm.gullyStretch);
                sm.gullyFloor = g.value("floor", sm.gullyFloor);
            }
            if (j.contains("cones")) {
                const auto& c = j["cones"];
                sm.coneCell = c.value("cell", 2500.0f) * toVox;
                sm.coneChance = c.value("chance", sm.coneChance);
                sm.coneRadius = v2(c, "radius", sm.coneRadius, toVox);
                sm.coneHeight = v2(c, "height", sm.coneHeight, toVox);
                sm.craterShare = c.value("craters", sm.craterShare);
                sm.craterDepth = c.value("craterDepth", sm.craterDepth);
            }
            if (j.contains("guyots")) {
                const auto& g = j["guyots"];
                sm.guyotShare = g.value("share", sm.guyotShare);
                sm.guyotScale = g.value("scale", 60000.0f) * toVox;
                sm.guyotDepth = v2(g, "depth", sm.guyotDepth, toVox);
                sm.guyotEdge = g.value("edge", 30.0f) * toVox;
            }
            sm.rough = j.value("rough", 3.0f) * toVox;
            sm.roughScale = j.value("roughScale", 60.0f) * toVox;
            if (j.contains("aprons")) {
                sm.apronHeight = j["aprons"].value("height", 25.0f) * toVox;
                sm.apronScale = j["aprons"].value("scale", 1200.0f) * toVox;
            }
        }
        if (l.contains("canyons")) { // D-U14, lengths in m
            const auto& j = l["canyons"];
            auto& cy = d.canyons;
            cy.enabled = j.value("enabled", true);
            auto v2 = [&](const char* k, vec2 def) {
                if (!j.contains(k)) return def;
                return vec2(j[k][0].get<float>(), j[k][1].get<float>()) * toVox;
            };
            cy.depth = v2("depth", cy.depth * voxelSize_);
            cy.fade = v2("fade", cy.fade * voxelSize_);
            cy.minCoastKm = j.value("minCoastKm", cy.minCoastKm);
            cy.maxCoastKm = j.value("maxCoastKm", cy.maxCoastKm);
            cy.share = j.value("share", cy.share);
            cy.regionScale = j.value("regionScale", cy.regionScale * voxelSize_) * toVox;
            cy.spacing = j.value("spacing", cy.spacing * voxelSize_) * toVox;
            cy.stretch = j.value("stretch", cy.stretch);
            cy.width = j.value("width", cy.width * voxelSize_) * toVox;
            cy.floorShare = j.value("floor", cy.floorShare);
            cy.cut = j.value("cut", cy.cut * voxelSize_) * toVox;
            cy.meander = j.value("meander", cy.meander * voxelSize_) * toVox;
            cy.meanderScale = j.value("meanderScale", cy.meanderScale * voxelSize_) * toVox;
            if (j.contains("gullies")) {
                const auto& g = j["gullies"];
                cy.gullyCut = g.value("cut", cy.gullyCut * voxelSize_) * toVox;
                cy.gullySpacing = g.value("spacing", cy.gullySpacing * voxelSize_) * toVox;
                cy.gullyWidth = g.value("width", cy.gullyWidth * voxelSize_) * toVox;
                cy.gullyFoot = g.value("foot", cy.gullyFoot * voxelSize_) * toVox;
            }
            if (j.contains("fans")) { // D-U21
                const auto& f = j["fans"];
                cy.fanHeight = f.value("height", 0.0f) * toVox;
                cy.fanDepth = f.value("depth", 900.0f) * toVox;
                cy.fanSpread = f.value("spread", cy.fanSpread);
            }
        }
        u64 k = 0;
        for (const auto& j : l.at("characters")) {
            UnderwaterDef::Character c;
            readCharacter(j, c, 0x5EA00 + ++k);
            d.sea.push_back(std::move(c));
        }
        if (l.contains("seamounts") && l["seamounts"].contains("summit")) { // D-U17 (after the characters)
            const auto& j = l["seamounts"]["summit"];
            auto& sm = d.seamounts;
            const std::string n = j.at("character").get<std::string>();
            for (size_t i = 0; i < d.sea.size(); ++i)
                if (d.sea[i].name == n) sm.summitCharacter = static_cast<int>(i);
            if (sm.summitCharacter < 0) throw std::runtime_error("underwater.json: sea.seamounts.summit: unknown sea character '" + n + "'");
            if (j.contains("rise")) sm.summitRise = vec2(j["rise"][0].get<float>(), j["rise"][1].get<float>());
            if (j.contains("depth")) sm.summitDepth = vec2(j["depth"][0].get<float>(), j["depth"][1].get<float>()) * toVox;
        }
        if (l.contains("riverMouth")) { // D-G47
            const std::string n = l["riverMouth"].get<std::string>();
            for (size_t i = 0; i < d.sea.size(); ++i)
                if (d.sea[i].name == n) d.riverMouth = static_cast<int>(i);
            if (d.riverMouth < 0) throw std::runtime_error("underwater.json: sea.riverMouth: unknown sea character '" + n + "'");
        }
        if (l.contains("reefs")) { // D-U16, lengths in m
            const auto& j = l["reefs"];
            auto& rf = d.reefs;
            rf.enabled = j.value("enabled", true);
            auto v2 = [&](const nlohmann::json& o, const char* k, vec2 def, float f) {
                return o.contains(k) ? vec2(o[k][0].get<float>(), o[k][1].get<float>()) * f : def;
            };
            rf.temperature = v2(j, "temperature", rf.temperature, 1.0f);
            rf.crest = j.value("crest", 1.5f) * toVox;
            rf.rough = j.value("rough", 0.4f) * toVox;
            auto character = [&](const char* k) {
                const std::string n = j.at(k).get<std::string>();
                for (size_t i = 0; i < d.sea.size(); ++i)
                    if (d.sea[i].name == n) return static_cast<int>(i);
                throw std::runtime_error("underwater.json: sea.reefs." + std::string(k) + ": unknown sea character '" + n + "'");
            };
            rf.reefCharacter = character("reefCharacter");
            rf.lagoonCharacter = character("lagoonCharacter");
            if (j.contains("barrier")) {
                const auto& b = j["barrier"];
                rf.barrierShare = b.value("share", rf.barrierShare);
                rf.barrierRegion = b.value("regionScale", 150000.0f) * toVox;
                rf.barrierKm = v2(b, "km", rf.barrierKm, 1.0f);
                rf.barrierScale = b.value("scale", 30000.0f) * toVox;
                rf.barrierWiggleKm = b.value("wiggleKm", rf.barrierWiggleKm);
                rf.barrierWiggleScale = b.value("wiggleScale", 4000.0f) * toVox;
                rf.barrierWidth = b.value("width", 250.0f) * toVox;
                rf.backSlope = b.value("backSlope", rf.backSlope);
                rf.wallSlope = b.value("wallSlope", rf.wallSlope);
                rf.barrierBase = v2(b, "maxBase", rf.barrierBase, toVox);
                rf.passScale = b.value("passScale", 3000.0f) * toVox;
                rf.passShare = b.value("passShare", rf.passShare);
            }
            if (j.contains("atolls")) {
                const auto& a = j["atolls"];
                rf.atollShare = a.value("share", rf.atollShare);
                rf.atollScale = a.value("scale", 60000.0f) * toVox;
                rf.atollRise = a.value("rise", rf.atollRise);
                rf.atollWidth = a.value("width", 350.0f) * toVox;
                rf.lagoonDepth = v2(a, "lagoonDepth", rf.lagoonDepth, toVox);
                rf.atollWall = a.value("wall", rf.atollWall);
                rf.atollBack = a.value("back", rf.atollBack);
            }
        }
        if (d.sea.size() > UnderwaterDef::MAX_SEA) throw std::runtime_error("underwater.json: at most 46 sea characters"); // bits 16..61
        if (l.contains("coralWalls")) { // D-U24
            const auto& j = l["coralWalls"];
            const std::string n = j.at("character").get<std::string>();
            for (size_t i = 0; i < d.sea.size(); ++i)
                if (d.sea[i].name == n) d.coralWalls.character = static_cast<int>(i);
            if (d.coralWalls.character < 0) throw std::runtime_error("underwater.json: sea.coralWalls.character: unknown sea character '" + n + "'");
            d.coralWalls.share = j.value("share", 0.5f);
            d.coralWalls.scale = j.value("scale", 400.0f) * toVox;
        }
        if (l.contains("overlays")) { // D-U27, D-U28
            auto seaIndex = [&](const std::string& n) {
                for (size_t i = 0; i < d.sea.size(); ++i)
                    if (d.sea[i].name == n) return static_cast<int>(i);
                throw std::runtime_error("underwater.json: sea.overlays: unknown sea character '" + n + "'");
            };
            for (const auto& j : l["overlays"]) {
                UnderwaterDef::Overlay m;
                m.character = seaIndex(j.at("character").get<std::string>());
                for (const auto& r : j.at("replace")) m.replace |= 1ull << seaIndex(r.get<std::string>());
                m.share = j.value("share", 0.3f);
                m.scale = j.value("scale", 600.0f) * toVox;
                m.minDepth = j.contains("minDepth") ? j["minDepth"].get<float>() * toVox : -1e30f;
                m.maxDepth = j.value("maxDepth", 12.0f) * toVox;
                m.depthFade = j.value("depthFade", 3.0f) * toVox;
                m.seed = 0x5E61 + 0x100 * static_cast<u64>(d.overlays.size()); // the first (seagrass, D-U27) keeps its noise
                if (j.contains("rocks")) { // only over these rocks of the rock map (volcanic grounds, D-U32)
                    if (!rockMap_) continue;  // without the planet map there is no rock map: the overlay is off
                    m.rock.assign(rockMap_->typeCount(), 0);
                    for (const auto& r : j["rocks"]) {
                        bool found = false;
                        for (int i = 0; i < rockMap_->typeCount(); ++i)
                            if (rockMap_->type(i).name == r.get<std::string>()) m.rock[i] = 1, found = true;
                        if (!found) throw std::runtime_error("underwater.json: sea.overlays: unknown rock '" + r.get<std::string>() + "'");
                    }
                }
                if (j.value("enabled", true)) d.overlays.push_back(m);
            }
        }
        if (l.contains("estuaries")) { // D-U23, lengths in m
            const auto& j = l["estuaries"];
            auto& e = d.estuary;
            e.enabled = j.value("enabled", true);
            static std::atomic<u64> epochs{0};
            e.epoch = ++epochs;
            const std::string n = j.at("character").get<std::string>();
            for (size_t i = 0; i < d.sea.size(); ++i)
                if (d.sea[i].name == n) e.character = static_cast<int>(i);
            if (e.character < 0) throw std::runtime_error("underwater.json: sea.estuaries.character: unknown sea character '" + n + "'");
            e.reach = j.value("reach", 300.0f) * toVox;
            e.perWidth = j.value("perWidth", e.perWidth);
            e.maxReach = j.value("maxReach", 2500.0f) * toVox;
            e.stretch = j.value("stretch", e.stretch);
            e.back = j.value("back", e.back);
            e.minHalfWidth = j.value("minHalfWidth", 3.0f) * toVox;
            e.maxDepth = j.value("maxDepth", 25.0f) * toVox;
            e.depthFade = j.value("depthFade", 5.0f) * toVox;
            e.edge = j.value("edge", e.edge);
            e.edgeScale = j.value("edgeScale", 60.0f) * toVox;
        }
        if (!d.sea.empty() && !d.sea[0].onSteep) d.sea[0].onSteep = true; // the first one is the rocky default
    }
    if (uw.contains("rivers")) {
        readCharacter(uw["rivers"], d.river, 0x21AE5);
        d.riverDepthJitter = uw["rivers"].value("depthJitter", 0.3f) * toVox;
    }
    if (uw.contains("greatRivers")) readCharacter(uw["greatRivers"], d.greatRiver, 0x21AE6);
    // --- Flora (D-U4).
    auto layerIndex = [&](const std::string& name) {
        for (size_t i = 0; i < layers_.size(); ++i)
            if (layers_[i].name == name) return static_cast<int>(i);
        throw std::runtime_error("underwater.json: unknown vegetation layer " + name);
    };
    for (const auto& f : uw.value("flora", nlohmann::json::array())) {
        UnderwaterDef::Flora fl;
        const std::string id = f.at("structure").get<std::string>();
        fl.structure = structures_.index(id);
        if (fl.structure < 0) throw std::runtime_error("underwater.json: unknown structure " + id);
        fl.layer = layerIndex(f.value("layer", std::string("floor")));
        // A structure wider than the layer's search radius would be cut off at chunk borders (as for biome vegetation).
        const double needed = structures_.get(fl.structure).radiusMeters * toVox + 2.0;
        layers_[fl.layer].maxRadius = std::max(layers_[fl.layer].maxRadius, needed);
        fl.depth = readPair(f, "depth", {0.0f, 1e9f}) * toVox;
        fl.fade = f.value("fade", 0.3f) * toVox;
        fl.density = f.value("density", 0.1f);
        if (f.contains("cluster")) fl.clusterScale = f["cluster"].get<float>() * toVox;
        fl.clump = f.value("clump", fl.clusterScale > 0.0f ? 0.7f : 0.0f);
        fl.steepMax = f.value("steepMax", 1e9f);
        fl.steepMin = f.value("steepMin", -1.0f);
        fl.tempMax = f.value("temperatureMax", 1e30f);
        fl.tempMin = f.value("temperatureMin", -1e30f);
        for (const auto& z : f.value("zones", nlohmann::json::array())) { // D-U37
            const std::string s = z.get<std::string>();
            if (s == "sand") fl.zones |= 1;
            else if (s == "floor") fl.zones |= 2;
            else if (s == "bank") fl.zones |= 4;
            else throw std::runtime_error("underwater.json: flora " + id + ": zone must be sand, floor or bank");
        }
        if (f.contains("reef")) {
            const std::string r = f["reef"].get<std::string>();
            if (r != "on" && r != "off") throw std::runtime_error("underwater.json: flora " + id + ": reef must be on or off");
            fl.reef = r == "on" ? 1 : -1;
        }
        // Groups where another structure groups (D-U39): the same cluster noise as its entries (give them the same `cluster`).
        fl.seed = std::hash<std::string>{}(f.value("clusterWith", id)) ^ 0xF10A;
        if (f.contains("clusterWith") && structures_.index(f["clusterWith"].get<std::string>()) < 0)
            throw std::runtime_error("underwater.json: flora " + id + ": unknown clusterWith " + f["clusterWith"].get<std::string>());
        if (!structures_.get(fl.structure).onWater && !f.value("emerge", false)) {
            if (d.submerged.size() <= static_cast<size_t>(fl.structure)) d.submerged.resize(fl.structure + 1, 0);
            d.submerged[fl.structure] = 1;
        }
        if (f.contains("find")) {
            if (d.findLabel.size() <= static_cast<size_t>(fl.structure)) d.findLabel.resize(fl.structure + 1);
            d.findLabel[fl.structure] = f["find"].get<std::string>();
        }
        if (f.value("alongFlow", false)) {
            if (d.alongFlow.size() <= static_cast<size_t>(fl.structure)) d.alongFlow.resize(fl.structure + 1, 0);
            d.alongFlow[fl.structure] = 1;
        }
        for (const auto& w : f.at("in")) {
            const std::string n = w.get<std::string>();
            if (n == "river") fl.where |= UnderwaterDef::RIVER;
            else if (n == "greatRiver") fl.where |= UnderwaterDef::GREAT_RIVER;
            else if (n == "sea") fl.where |= ((1ull << d.sea.size()) - 1ull) << UnderwaterDef::SEA_SHIFT;
            else if (n == "lake") fl.where |= (1ull << d.characters.size()) - 1ull;
            else {
                bool found = false;
                for (size_t i = 0; i < d.characters.size(); ++i)
                    if (d.characters[i].name == n) fl.where |= 1ull << i, found = true;
                for (size_t i = 0; i < d.sea.size(); ++i)
                    if (d.sea[i].name == n) fl.where |= 1ull << (UnderwaterDef::SEA_SHIFT + i), found = true;
                if (!found) throw std::runtime_error("underwater.json: flora " + id + ": unknown water " + n);
            }
        }
        d.flora.push_back(fl);
    }
    loadWaterMedia(uw);
    loadUnderwaterShrines(uw);
    loadBlueHoles(uw.contains("sea") ? uw["sea"] : nlohmann::json::object()); // D-U18 (after the sea characters)
    loadSeepVents(uw.contains("sea") ? uw["sea"] : nlohmann::json::object());  // D-U31
}

// --- Shape (D-U2) ------------------------------------------------------------------------------------------------------

float WorldGenerator::shapeBed(float h, float water, u8 waterKind, double x, double z) const {
    const UnderwaterDef& d = uw_;
    const float depth = water - h;
    if (water < -1e29f || depth <= d.keepTop) return h;
    const float below = depth - d.keepTop; // voxels below the untouched top of the water column
    if (waterKind == 1) {
        // River pools: patches along the channel where the bed lies deeper, faded in below the untouched top.
        if (d.poolDepth <= 0.0f) return h;
        const float n = vnoise(x, z, d.poolScale, 0xB0071);
        const float pool = smooth01(d.poolThreshold, d.poolThreshold + 0.35f, n);
        return h - pool * d.poolDepth * smooth01(0.0f, 4.0f, below);
    }
    // Lakes: a flat shelf (Schaar) out from the shore, then a steep drop-off (Halde) down to the original depth. The
    // mapping is continuous: shelf width s at slope a, drop-off of width t at slope k with a*s + k*t = s + t.
    const float s = d.shelfMin + (d.shelfMax - d.shelfMin) * (0.5f + 0.5f * vnoise(x, z, d.shelfScale, 0x5E1F));
    const float a = d.shelfSlope, k = d.dropSlope;
    const float t = s * (1.0f - a) / (k - 1.0f);
    float mapped;
    if (below <= s) mapped = below * a;
    else if (below <= s + t) mapped = a * s + (below - s) * k;
    else mapped = below;
    // Gentle mounds on the deep floor (old slumps, mud heaps), never up into the shelf zone.
    if (d.moundAmp > 0.0f && below > s + t)
        mapped -= d.moundAmp * smooth01(s + t, s + t + 3.0f * d.moundAmp, below) *
                  std::max(0.0f, vnoise(x, z, d.moundScale, 0x40D5));
    return water - d.keepTop - mapped;
}

// --- Sea floor (D-U5) ----------------------------------------------------------------------------------------------

float WorldGenerator::seaTemperature(double x, double z) const {
    if (!planet_) return uw_.seaTempDefault;
    const dvec2 p = planetPosition(x, z);
    const PlanetMap::ClimateSample c = planet_->climateAt(p.x, p.y);
    return c.tempMean + planet_->lapseRate() * c.elevation; // back down to sea level
}

float WorldGenerator::ridgeAt(double x, double z) const {
    if (!planet_) return 0.0f;
    const dvec2 p = planetPosition(x, z);
    const double cm = planet_->cellMeters();
    const int i = static_cast<int>(std::floor(p.x / cm)), j = static_cast<int>(std::floor(p.y / cm));
    const float conv = planet_->boundaryConvergence(i, j), dist = planet_->boundaryDistanceKm(i, j);
    return smooth01(-0.15f, -0.45f, conv) * (1.0f - smooth01(uw_.ridgeKm * 0.5f, uw_.ridgeKm, dist));
}

float WorldGenerator::estuaryAt(double x, double z, float* riverHalfWidth) const {
    const UnderwaterDef::Estuary& e = uw_.estuary;
    if (!e.enabled || tlPlainSea || !hydro_->enabled()) return 0.0f;
    // Mouths within reach of a 256 m cell, kept per thread: neighbouring columns ask about the same cell.
    const double r = e.maxReach * std::max(e.stretch, 1.0f), cell = 2560.0;
    const i64 cx = static_cast<i64>(std::floor(x / cell)), cz = static_cast<i64>(std::floor(z / cell));
    thread_local std::vector<Hydrology::Mouth> mouths;
    thread_local i64 lastX = INT64_MIN, lastZ = INT64_MIN;
    thread_local u64 lastEpoch = 0;
    if (cx != lastX || cz != lastZ || lastEpoch != e.epoch) {
        mouths.clear();
        hydro_->mouthsNear(cx * cell - r, cz * cell - r, (cx + 1) * cell + r, (cz + 1) * cell + r, mouths);
        std::erase_if(mouths, [&](const Hydrology::Mouth& m) { return m.halfWidth < e.minHalfWidth; });
        lastX = cx, lastZ = cz, lastEpoch = e.epoch;
    }
    float best = 0.0f;
    for (const Hydrology::Mouth& m : mouths) {
        const vec2 d(static_cast<float>(x - m.p.x), static_cast<float>(z - m.p.y));
        const float along = glm::dot(d, m.dir), across = m.dir.x * d.y - m.dir.y * d.x;
        const float a = along / (along > 0.0f ? e.stretch : e.back);
        const float reach = std::min(e.reach + e.perWidth * m.halfWidth, e.maxReach);
        const float v = 1.0f - std::sqrt(a * a + across * across) / reach;
        if (v > best) {
            best = v;
            if (riverHalfWidth) *riverHalfWidth = m.halfWidth;
        }
    }
    return best;
}

int WorldGenerator::seaCharacter(double x, double z, float slope, float depth, float* inside) const {
    const UnderwaterDef& d = uw_;
    if (d.sea.empty()) return -1;
    if (inside) *inside = 1.0f;
    if (!tlShapingSea && d.blueHoles.enabled) // inside the shaft of a blue hole (D-U18)
        if (const int h = blueHoleCharacter(x, z); h >= 0) return h;
    if (greatRivers_ && uw_.riverMouth >= 0 && depth < 40.0f / voxelSize_ && greatRivers_->muddyAt(planetPosition(x, z))) { // D-G47
        if (inside) *inside = 1.0f;
        return uw_.riverMouth;
    }
    if (d.estuary.enabled && depth < d.estuary.maxDepth + d.estuary.depthFade && slope <= d.seaSteep) { // river mouths (D-U23)
        const UnderwaterDef::Estuary& e = d.estuary;
        const float s = estuaryAt(x, z) * (1.0f - smooth01(e.maxDepth - e.depthFade, e.maxDepth + e.depthFade, depth));
        if (s > 0.0f) {
            const float v = s + e.edge * vnoise(x, z, e.edgeScale, 0xE57A);
            if (v > 0.5f) {
                if (inside) *inside = smooth01(0.5f, 0.6f, v);
                return e.character;
            }
        }
    }
    // Weights by water temperature (D-U7): cool characters fade out towards the tropics, warm ones in. Characters
    // outside their window get weight 0 and take no share of the noise range.
    const float t = seaTemperature(x, z);
    float w[UnderwaterDef::MAX_SEA];
    float total = 0.0f;
    int first = -1, last = -1;
    for (size_t i = 0; i < d.sea.size(); ++i) {
        const auto& c = d.sea[i];
        w[i] = c.weight * smooth01(c.tempMin - c.tempFade, c.tempMin + c.tempFade, t) *
               (1.0f - smooth01(c.tempMax - c.tempFade, c.tempMax + c.tempFade, t));
        if (c.depthMin > -1e29f || c.depthMax < 1e29f) // deep sea (D-U10)
            w[i] *= smooth01(c.depthMin - c.depthFade, c.depthMin + c.depthFade, depth) *
                    (1.0f - smooth01(c.depthMax - c.depthFade, c.depthMax + c.depthFade, depth));
        if (c.ridgeOnly && w[i] > 0.0f) w[i] *= ridgeAt(x, z);
        total += w[i];
        if (w[i] > 0.0f) last = static_cast<int>(i), first = first < 0 ? static_cast<int>(i) : first;
    }
    if (slope > d.seaSteep || last < 0) { // steep slopes are bare rock (or reef wall in warm water)
        int best = 0;
        float bw = 0.0f;
        for (size_t i = 0; i < d.sea.size(); ++i)
            if (d.sea[i].onSteep && w[i] > bw) bw = w[i], best = static_cast<int>(i);
        if (const int cw = d.coralWalls.character; cw >= 0 && last >= 0 && w[cw] > 0.0f) { // corals on canyon walls (D-U24)
            const float n = 0.5f + 0.5f * vnoise(x, z, d.coralWalls.scale, 0xC0A1);
            if (n < d.coralWalls.share * std::min(1.0f, 2.0f * w[cw] / d.sea[cw].weight)) return cw;
        }
        return best;
    }
    const bool summit = d.seamounts.summitCharacter >= 0 && depth > d.seamounts.summitDepth.x && depth < d.seamounts.summitDepth.y;
    if ((d.reefs.enabled && t >= d.reefs.temperature.x) || summit) { // reef systems (D-U16), seamount summits (D-U17)
        const int r = reefSite(x, z, depth).character;
        if (r >= 0 && (w[r] > 0.0f || r == d.seamounts.summitCharacter)) return r;
    }
    const float n = vnoise(x, z, d.seaScale, 0x5EA1) + 0.3f * vnoise(x, z, d.seaScale * 0.3f, 0x5EA2);
    const float u = std::clamp(0.5f + 0.5f * n / 0.75f, 0.0f, 0.9999f) * total;
    float acc = 0.0f;
    for (int i = first; i <= last; ++i) {
        if (w[i] <= 0.0f) continue;
        const float lo = acc;
        acc += w[i];
        if (u < acc || i == last) {
            // How far inside its share of the noise range: 0 at a border to another character, 1 well inside.
            if (inside) *inside = smooth01(0.0f, 0.08f * total, std::min(i != first ? u - lo : 1e9f, i != last ? acc - u : 1e9f));
            for (const auto& m : d.overlays) { // seagrass meadows, maerl ... (D-U27, D-U28)
                if (!(m.replace >> i & 1ull)) continue;
                const auto& mc = d.sea[m.character];
                const bool narrows = mc.straitMax > 0.0f && mc.straitMaxDepth > m.maxDepth;
                if (depth > (narrows ? mc.straitMaxDepth : m.maxDepth) + m.depthFade) continue;
                // In front of river mouths the current channels reach into shallower water and take more of the bed (D-U36),
                // in narrow waters also deeper (D-U38).
                const float ms = mc.mouthReach > 0.0f ? mouthCurrent(mc, x, z) : 0.0f;
                const float ss = mc.straitMax > 0.0f ? straitCurrent(mc, x, z) : 0.0f;
                const float maxDepth = narrows ? m.maxDepth + ss * (mc.straitMaxDepth - m.maxDepth) : m.maxDepth;
                if (depth > maxDepth + m.depthFade) continue;
                float minDepth = m.minDepth;
                if (minDepth > -1e29f) {
                    if (ms > 0.0f) minDepth += ms * (mc.mouthMinDepth - m.minDepth);
                    if (ss > 0.0f) minDepth = std::min(minDepth, m.minDepth + ss * (mc.straitMinDepth - m.minDepth));
                }
                if (depth < minDepth - m.depthFade) continue;
                float k = std::min(1.0f, m.share + ms * mc.mouthShare + ss * mc.straitShare) *
                          (1.0f - smooth01(maxDepth - m.depthFade, maxDepth + m.depthFade, depth)) *
                          smooth01(mc.tempMin - mc.tempFade, mc.tempMin + mc.tempFade, t) *
                          (1.0f - smooth01(mc.tempMax - mc.tempFade, mc.tempMax + mc.tempFade, t));
                if (minDepth > -1e29f) k *= smooth01(minDepth - m.depthFade, minDepth + m.depthFade, depth);
                if (!m.rock.empty() && k > 0.0f) { // share of the wanted rocks where the provinces blend (D-U32)
                    const LandMix rm = rockMix(x, z);
                    float r = 0.0f;
                    for (int q = 0; q < rm.n; ++q)
                        if (rm.type[q] < m.rock.size() && m.rock[rm.type[q]]) r += rm.w[q];
                    k *= smooth01(0.2f, 0.6f, r);
                }
                const float v = 0.5f + 0.5f * (vnoise(x, z, m.scale, m.seed) + 0.3f * vnoise(x, z, m.scale * 0.25f, m.seed + 1)) / 1.1f;
                if (v < k) {
                    if (inside) *inside = std::min(*inside, smooth01(0.0f, 0.06f, k - v));
                    return m.character;
                }
            }
            return i;
        }
    }
    return last;
}

float WorldGenerator::patchReef(const UnderwaterDef::Character& c, double x, double z) const {
    if (c.patchHeight <= 0.0f) return 0.0f;
    const float n = vnoise(x, z, c.patchScale, c.seed ^ 0xC0A1) + 0.3f * vnoise(x, z, c.patchScale * 0.33f, c.seed ^ 0xC0A2);
    return smooth01(c.patchThreshold, c.patchThreshold + 0.12f, n);
}

namespace {
// Asymmetric wave profile at `f` in [0, 1): a long gentle stoss side up to the crest at `skew`, a short steep lee side;
// rounded, 0..1.
float skewedWave(double f, float skew) {
    const float u = static_cast<float>(f - std::floor(f));
    const float v = u < skew ? u / skew : (1.0f - u) / (1.0f - skew);
    return v * v * (3.0f - 2.0f * v);
}
constexpr float kPi = 3.14159265f;
// Directions are snapped to 2K orientations over [-pi, pi] (D-U34): a wave in world coordinates along a direction that
// turns even slightly from column to column shifts its crests by the angle times the coordinate (10^5 voxels), which
// leaves column noise instead of crests. The two orientations around `ang` and the blend between them.
struct Snap {
    int k0 = 0;
    float t = 0.0f;
};
Snap snapAngle(float ang, int K) {
    const float f = std::clamp((ang + kPi) / (kPi / K), 0.0f, 2.0f * K - 1e-3f);
    Snap s;
    s.k0 = static_cast<int>(f);
    s.t = smooth01(0.3f, 0.7f, f - static_cast<float>(s.k0));
    return s;
}
} // namespace

float WorldGenerator::seaRipple(const UnderwaterDef::Character& c, double x, double z, float depth) const {
    if (c.ripple <= 0.0f || depth >= c.rippleDepth) return 0.0f;
    // Wave ripples (D-U5): long crests across a slowly turning direction, weaker towards the depth limit. Since D-U34 the
    // direction snaps to 32 orientations, each a plain wave in world coordinates (before, the turn made column noise).
    constexpr int K = 16;
    const Snap sn = snapAngle(kPi * vnoise(x, z, 300.0f / voxelSize_, 0x41B1), K);
    const float wob = 0.8f / 6.28318f * vnoise(x, z, c.rippleLen * 4.0f, 0x41B2);
    auto wave = [&](int k) {
        const double a = -3.14159265358979 + k * (3.14159265358979 / K);
        const double along = (x * std::cos(a) + z * std::sin(a)) / c.rippleLen;
        const double f = along - std::floor(along) + wob;
        return 0.5f + 0.5f * std::sin(static_cast<float>(f * 6.28318530718));
    };
    const float r = (1.0f - sn.t) * wave(sn.k0) + sn.t * wave(sn.k0 + 1);
    return c.ripple * r * (1.0f - smooth01(c.rippleDepth * 0.6f, c.rippleDepth, depth));
}

float WorldGenerator::mouthCurrent(const UnderwaterDef::Character& c, double x, double z, vec2* dir) const {
    if (dir) *dir = vec2(0.0f);
    const UnderwaterDef::Estuary& e = uw_.estuary;
    if (c.mouthReach <= 0.0f || !e.enabled || tlPlainSea || !hydro_->enabled()) return 0.0f;
    // Mouths lie on the coast: far out at sea there is none within reach, and asking would build the hydrology out there.
    if (planet_) {
        const dvec2 p = planetPosition(x, z);
        if (planet_->coastDistanceKm(p.x, p.y) > c.mouthMax * voxelSize_ * 0.001f * 1.2f + 2.5f) return 0.0f;
    }
    // Mouths within reach of a 256 m cell, kept per thread like the plumes' (estuaryAt). Never farther than the plumes look:
    // a wider box would build hydrology tiles out at sea and thrash their cache (48 tiles).
    constexpr float STRETCH = 1.2f; // the current runs out along the river's flow a little farther than across it
    const float maxReach = std::min(c.mouthMax, e.maxReach * std::max(e.stretch, 1.0f) / STRETCH);
    const double r = maxReach * STRETCH, cell = 2560.0;
    const i64 cx = static_cast<i64>(std::floor(x / cell)), cz = static_cast<i64>(std::floor(z / cell));
    thread_local std::vector<Hydrology::Mouth> mouths;
    thread_local i64 lastX = INT64_MIN, lastZ = INT64_MIN;
    thread_local u64 lastEpoch = 0;
    thread_local float lastMax = 0.0f, lastMin = -1.0f;
    if (cx != lastX || cz != lastZ || lastEpoch != e.epoch || lastMax != maxReach || lastMin != c.mouthRiverMin) {
        mouths.clear();
        hydro_->mouthsNear(cx * cell - r, cz * cell - r, (cx + 1) * cell + r, (cz + 1) * cell + r, mouths);
        std::erase_if(mouths, [&](const Hydrology::Mouth& m) { return m.halfWidth <= c.mouthRiverMin; });
        lastX = cx, lastZ = cz, lastEpoch = e.epoch, lastMax = maxReach, lastMin = c.mouthRiverMin;
    }
    // Like the plume (estuaryAt), only `mouthReach` times as far and rounder; strengths of several mouths add up, the flow directions
    // are summed by strength so the channels turn smoothly between them.
    float sum = 0.0f;
    vec2 flow(0.0f);
    for (const Hydrology::Mouth& m : mouths) {
        const vec2 d(static_cast<float>(x - m.p.x), static_cast<float>(z - m.p.y));
        const float along = glm::dot(d, m.dir), across = m.dir.x * d.y - m.dir.y * d.x;
        const float a = along / (along > 0.0f ? STRETCH : e.back);
        const float reach = std::min((e.reach + e.perWidth * m.halfWidth) * c.mouthReach, maxReach);
        const float v = 1.0f - std::sqrt(a * a + across * across) / reach;
        if (v <= 0.0f) continue;
        const float s = smooth01(0.0f, 0.6f, v) * smooth01(c.mouthRiverMin, c.mouthRiverFull, m.halfWidth);
        sum += s;
        flow += s * m.dir;
    }
    const float s = std::min(sum, 1.0f);
    if (dir && sum > 0.0f) *dir = flow / sum * s;
    return s;
}

float WorldGenerator::straitCurrent(const UnderwaterDef::Character& c, double x, double z, vec2* axis) const {
    if (axis) *axis = vec2(1.0f, 0.0f);
    if (c.straitMax <= 0.0f || !planet_) return 0.0f;
    // The coast as the world sees it: the planet map looked up with the shore warp (bays and points, D-G38).
    auto coastKm = [&](double ax, double az) {
        const dvec2 p = planetPosition(ax, az) + shoreWarp(ax, az);
        return planet_->coastDistanceKm(p.x, p.y);
    };
    const float maxKm = c.straitMax * voxelSize_ * 0.001f, fullKm = c.straitFull * voxelSize_ * 0.001f;
    {
        const float d = coastKm(x, z); // within a node of a strait: never farther from both coasts than half its width
        if (d < -1.5f || d > 0.5f * maxKm + 1.5f) return 0.0f;
    }
    // Nodes every km, kept per thread: the width across in 12 directions (rays marched over the coast distance), the
    // narrowest one; the water must run on along the strait's axis at both ends, else it is a bay or the head of a fjord.
    // The axis is kept as a doubled angle so nodes average without regard to its sign.
    struct Node {
        float s = 0.0f;
        vec2 dbl{0.0f};
    };
    const double kmV = 1000.0 / voxelSize_;
    auto compute = [&](i64 i, i64 j) {
        Node nd;
        const double wx = static_cast<double>(i) * kmV, wz = static_cast<double>(j) * kmV;
        const float d0 = coastKm(wx, wz);
        if (d0 <= 0.0f || d0 > 0.5f * maxKm + 1.0f) return nd;
        auto ray = [&](float ux, float uz, float limit) {
            float t = 0.0f;
            for (int n = 0; n < 48 && t < limit; ++n) {
                const float d = coastKm(wx + ux * t * kmV, wz + uz * t * kmV);
                if (d <= 0.02f) return t;
                t += std::max(0.7f * d, 0.15f); // the warped field is no true distance: step short
            }
            return limit;
        };
        constexpr int K = 12;
        std::array<float, K> w{};
        int kb = 0;
        for (int k = 0; k < K; ++k) {
            const float th = k * kPi / K, ux = std::cos(th), uz = std::sin(th);
            w[k] = ray(ux, uz, maxKm) + ray(-ux, -uz, maxKm);
            if (w[k] < w[kb]) kb = k;
        }
        const float best = std::max(w[kb], 0.2f); // a node right on the shore: no width of its own
        if (best >= maxKm) return nd;
        const float wm = w[(kb + K - 1) % K], wp = w[(kb + 1) % K], den = wm - 2.0f * best + wp;
        const float off = den > 1e-4f ? std::clamp(0.5f * (wm - wp) / den, -0.5f, 0.5f) : 0.0f;
        const float th = (kb + off) * kPi / K + 0.5f * kPi; // along the strait
        const float ux = std::cos(th), uz = std::sin(th), need = c.straitOpen * best;
        const float run = std::min(ray(ux, uz, need), ray(-ux, -uz, need));
        nd.s = (1.0f - smooth01(fullKm, maxKm, best)) * smooth01(0.5f * need, need, run);
        nd.dbl = nd.s * vec2(std::cos(2.0f * th), std::sin(2.0f * th));
        return nd;
    };
    // One cache per thread for every generator and character (tools compare two generators in one process); a reload
    // gets a new epoch and so new keys.
    thread_local std::unordered_map<u64, Node> cache;
    if (cache.size() > 40000) cache.clear();
    const u64 salt = hashCombine(static_cast<u64>(reinterpret_cast<uintptr_t>(&c)), uw_.estuary.epoch);
    auto node = [&](i64 i, i64 j) -> const Node& {
        const u64 key = hashCombine(hashCombine(static_cast<u64>(i), static_cast<u64>(j)), salt);
        auto it = cache.find(key);
        if (it == cache.end()) it = cache.emplace(key, compute(i, j)).first;
        return it->second;
    };
    const double gx = x / kmV, gz = z / kmV;
    const i64 i = static_cast<i64>(std::floor(gx)), j = static_cast<i64>(std::floor(gz));
    const float tx = static_cast<float>(gx - i), tz = static_cast<float>(gz - j);
    const Node &a = node(i, j), &b = node(i + 1, j), &e = node(i, j + 1), &f = node(i + 1, j + 1);
    const float s = glm::mix(glm::mix(a.s, b.s, tx), glm::mix(e.s, f.s, tx), tz);
    if (s <= 1e-4f) return 0.0f;
    if (axis) {
        const vec2 dbl = glm::mix(glm::mix(a.dbl, b.dbl, tx), glm::mix(e.dbl, f.dbl, tx), tz);
        const float phi = 0.5f * std::atan2(dbl.y, dbl.x); // -pi/2 .. pi/2: towards +x
        *axis = vec2(std::cos(phi), std::sin(phi));
    }
    return s;
}

float WorldGenerator::seaChannels(const UnderwaterDef::Character& c, double x, double z, int* zone) const {
    if (zone) *zone = 0;
    if (c.chanDepth <= 0.0f) return 0.0f;
    // Current channels (D-U34): tidal currents run along the coast, i.e. across the gradient of the coast distance (planet
    // map, over 8 km so its 2-km cells leave no kinks), and swing a little. Without the planet map they run along x.
    float ang = 0.0f;
    if (planet_) {
        const double o = 4000.0 / voxelSize_;
        auto coast = [&](double ax, double az) { const dvec2 p = planetPosition(ax, az); return planet_->coastDistanceKm(p.x, p.y); };
        const float gx = coast(x + o, z) - coast(x - o, z), gz = coast(x, z + o) - coast(x, z - o);
        if (gx * gx + gz * gz > 1e-6f) ang = std::atan2(gx, -gz); // flow (-gz, gx): the coast on its left
    }
    // In front of river mouths (D-U36) the channels turn towards the river's flow and grow deeper and wider.
    vec2 mdir(0.0f);
    const float ms = c.mouthReach > 0.0f ? mouthCurrent(c, x, z, &mdir) : 0.0f;
    auto turnTo = [](float from, float to, float k) {
        float diff = to - from;
        diff -= 2.0f * kPi * std::floor((diff + kPi) / (2.0f * kPi));
        return from + diff * k;
    };
    if (ms > 0.0f && glm::dot(mdir, mdir) > 1e-6f) ang = turnTo(ang, std::atan2(mdir.y, mdir.x), c.mouthTurn * std::min(1.0f, glm::length(mdir)));
    // In narrow waters (D-U38) onto the strait's axis. An axis has no sign: it is taken towards +x, except near north-south,
    // where that choice flips; there it is taken towards -z (north) and the two patterns cross-fade between the choices.
    vec2 sax(1.0f, 0.0f);
    const float ss = c.straitMax > 0.0f ? straitCurrent(c, x, z, &sax) : 0.0f;
    float angB = ang, fade = 0.0f;
    if (ss > 0.0f) {
        const float k = c.straitTurn * ss, phi = std::atan2(sax.y, sax.x);
        const float north = sax.y <= 0.0f ? phi : phi + kPi; // the same axis towards -z
        fade = 1.0f - smooth01(0.15f, 0.4f, sax.x);
        if (sax.y <= 0.0f) fade = 0.0f; // both choices agree
        angB = turnTo(ang, north, k);
        ang = turnTo(ang, phi, k);
    }
    const float noiseTurn = 0.35f * vnoise(x, z, c.chanSpacing * 25.0f, c.seed ^ 0xC4A0);
    const float chanDepth = c.chanDepth * (1.0f + ms * c.mouthDepth + ss * c.straitDepth);
    const float chanWidth = c.chanWidth * (1.0f + ms * c.mouthWidth + ss * c.straitWidth);
    constexpr int K = 16;
    struct Out {
        float relief = 0.0f, chan = 0.0f, bank = 0.0f;
    };
    auto one = [&](int k) {
        const double a = -3.14159265358979 + k * (3.14159265358979 / K);
        const double ca = std::cos(a), sa = std::sin(a);
        const double along = x * ca + z * sa, across = -x * sa + z * ca;
        // Channels: zero lines of a noise stretched along the flow; flat floor, sloping sides up to the rim.
        const double la = along / c.chanStretch;
        const float n = vnoise(la, across, c.chanSpacing, c.seed ^ 0xC4A1) + 0.25f * vnoise(la, across, c.chanSpacing * 0.35f, c.seed ^ 0xC4A2);
        const float t = std::abs(n);
        const float w = chanWidth * (0.75f + 0.25f * vnoise(la * 0.5, across, c.chanSpacing * 3.0f, c.seed ^ 0xC4A3));
        Out o;
        o.chan = 1.0f - smooth01(w * c.chanFlat, w, t);
        const float deep = 0.75f + 0.25f * vnoise(la, across, c.chanSpacing * 1.5f, c.seed ^ 0xC4A8);
        o.relief = -chanDepth * o.chan * deep;
        // Shell banks: low lenses along the rims, long in the flow.
        if (c.bankHeight > 0.0f) {
            const float rim = smooth01(w * 0.85f, w * 1.15f, t) * (1.0f - smooth01(w * 1.5f, w * 2.1f, t));
            const float v = 0.5f + 0.5f * vnoise(along, across * 4.0, c.bankLen, c.seed ^ 0xC4A4);
            o.bank = rim * smooth01(1.0f - c.bankShare, 1.0f - c.bankShare + 0.12f, v);
            o.relief += c.bankHeight * o.bank;
        }
        const float sand = smooth01(w, w * 1.6f, t);
        // Sand waves between the channels, crests across the flow, steep side downstream.
        if (c.waveHeight > 0.0f) {
            const double f = along / c.waveLen + 0.3 * vnoise(x, z, c.waveLen * 5.0f, c.seed ^ 0xC4A5);
            o.relief += c.waveHeight * sand * (1.0f - o.bank) * skewedWave(f, c.waveSkew) *
                        (0.6f + 0.4f * vnoise(x, z, c.chanSpacing, c.seed ^ 0xC4A6));
        }
        // Current ripples everywhere, weaker in the coarse channel floor and on the shells.
        if (c.curRipple > 0.0f) {
            const double f = along / c.curRippleLen + 0.5 * vnoise(x, z, c.curRippleLen * 6.0f, c.seed ^ 0xC4A7);
            o.relief += c.curRipple * (0.4f + 0.6f * sand) * (1.0f - 0.7f * o.bank) * skewedWave(f, 0.7f);
        }
        return o;
    };
    auto lerp = [](Out a, const Out& b, float t) {
        a.relief += t * (b.relief - a.relief), a.chan += t * (b.chan - a.chan), a.bank += t * (b.bank - a.bank);
        return a;
    };
    auto field = [&](float a) {
        a += noiseTurn;
        a -= 2.0f * kPi * std::floor((a + kPi) / (2.0f * kPi));
        const Snap sn = snapAngle(a, K);
        const Out o0 = one(sn.k0);
        return sn.t > 0.0f ? lerp(o0, one(sn.k0 + 1), sn.t) : o0;
    };
    Out o = fade < 1.0f ? field(ang) : Out{};
    if (fade > 0.0f) o = fade < 1.0f ? lerp(o, field(angB), fade) : field(angB);
    if (zone) *zone = o.chan > 0.5f ? 1 : (o.bank > 0.4f ? 2 : 0);
    return o.relief;
}

float WorldGenerator::shapeSea(float h, double x, double z) const {
    const UnderwaterDef& d = uw_;
    const float depth = seaLevel_ - h;
    if (depth <= d.keepTop || d.sea.empty()) return h;
    float inside = 1.0f;
    tlShapingSea = true; // the bed around a blue hole keeps its own character's relief up to the brink (D-U18)
    const int ci = seaCharacter(x, z, 0.0f, depth, &inside);
    tlShapingSea = false;
    const UnderwaterDef::Character& c = d.sea[ci];
    const float room = depth - d.keepTop; // never up into the untouched top of the water
    float add = 0.0f;
    if (c.reef > 0.0f) {
        // Reef ridges: ridged noise (sharp crests where the field crosses zero), broken into knobs by a second field.
        const float r1 = 1.0f - std::abs(vnoise(x, z, c.reefScale, 0x4EEF));
        const float r2 = 0.5f + 0.5f * vnoise(x, z, c.reefScale * 0.31f, 0x4EF0);
        const float ridge = std::pow(std::clamp(r1, 0.0f, 1.0f), 3.0f) * (0.35f + 0.65f * r2);
        add += c.reef * ridge * inside; // faded in from the character's border, no wall where the sand begins
    }
    if (c.dune > 0.0f) add += c.dune * inside * vnoise(x * 0.7, z * 1.3, c.duneLen, 0xD0E5);
    // Lumpy small relief (D-U19): on a wide, almost flat floor the 0.1-m voxel steps run as long straight lines along the
    // contours; small lumps of a few metres break them into closed, irregular patches.
    const auto mottle = [&]() {
        return c.mottle > 0.0f ? c.mottle * inside * (vnoise(x, z, c.mottleScale, c.seed ^ 0x307E) + 0.5f * vnoise(x, z, c.mottleScale * 0.37f, c.seed ^ 0x307F)) : 0.0f;
    };
    add += mottle();
    add += seaRipple(c, x, z, depth) * inside;
    if (c.chanDepth > 0.0f) add += seaChannels(c, x, z) * inside; // current channels (D-U34)
    if (c.scour > 0.0f) {
        // Iceberg furrows (D-U12): ridged noise stretched along a slowly turning direction, a groove where it peaks.
        const float a = 3.14159f * vnoise(x, z, c.scourScale * 20.0f, c.seed ^ 0x5C0);
        const double along = x * std::cos(a) + z * std::sin(a), across = -x * std::sin(a) + z * std::cos(a);
        const float g = 1.0f - std::abs(vnoise(along * 0.15, across, c.scourScale, c.seed ^ 0x5C1));
        const float groove = smooth01(1.0f - c.scourWidth, 1.0f - 0.3f * c.scourWidth, g);
        add -= c.scour * groove * inside * smooth01(0.0f, 2.0f * c.scour, depth - d.keepTop); // not in the shallowest strip
    }
    if (c.finger > 0.0f && planet_) {
        // Lava fingers (D-U33): where lava ran into the sea it left ridges down the slope. The slope comes from the planet
        // map (2 km cells, sampled 1.5 km apart), so it turns slowly; across it a wobbling comb of crests, along it the
        // crests break into lobes; only in patches (`fingerShare`).
        float mask = smooth01(0.5f - c.fingerShare * 0.5f, 0.6f - c.fingerShare * 0.5f,
                              0.5f + 0.5f * vnoise(x, z, c.fingerScale, c.seed ^ 0xF16A));
        if (mask > 0.0f && c.fingerYouth > 0.0f && rockMap_) {
            // Only off young lava (D-U35): the land's youth (D-G49) is a field of km-sized noise over the volcanic provinces, so its
            // value here at sea is the one of the coast nearby; old, green volcanic land has no fresh flows running into the sea.
            Raw r{};
            r.rock = rockRelief(rockMix(x, z));
            mask *= smooth01(0.6f * c.fingerYouth, c.fingerYouth, volcanicYouth(r, x, z));
        }
        if (mask > 0.0f) {
            // The direction must not turn from column to column: times the large world coordinates even a tiny turn
            // would shift the crests by metres. Each corner of a 400-m grid keeps one direction and its own origin; the
            // ridges of the four corners around a column are blended.
            const double cell = 400.0 / voxelSize_;
            const double fx = x / cell - 0.5, fz = z / cell - 0.5;
            const double ix = std::floor(fx), iz = std::floor(fz);
            float sum = 0.0f;
            for (int k = 0; k < 4; ++k) {
                const double cx = (ix + (k & 1) + 0.5) * cell, cz = (iz + (k >> 1) + 0.5) * cell;
                const float w = static_cast<float>(((k & 1) ? fx - ix : 1.0 - (fx - ix)) * ((k >> 1) ? fz - iz : 1.0 - (fz - iz)));
                const dvec2 p = planetPosition(cx, cz);
                const double e = 1500.0;
                vec2 g(planet_->elevationAt(p.x + e, p.y) - planet_->elevationAt(p.x - e, p.y),
                       planet_->elevationAt(p.x, p.y + e) - planet_->elevationAt(p.x, p.y - e));
                g.y *= static_cast<float>(planetNorth_); // planet z to world z
                if (glm::length(g) < 1e-3f) continue;
                g = glm::normalize(g);
                const double lx = x - cx, lz = z - cz;
                const double across = -lx * g.y + lz * g.x, along = lx * g.x + lz * g.y;
                const float wob = 0.35f * vnoise(x, z, c.fingerSpacing * 3.0f, c.seed ^ 0xF16B);
                const float f = 0.5f + 0.5f * std::cos(6.28318f * (static_cast<float>(across / c.fingerSpacing) + wob));
                const float crest = smooth01(1.0f - c.fingerWidth, 1.0f, f);
                const float lobes = 0.6f + 0.4f * vnoise(cx + along / 3.0, cz + across, c.fingerSpacing, c.seed ^ 0xF16C);
                sum += w * crest * lobes;
            }
            add += c.finger * sum * mask * inside;
        }
    }
    if (c.patchHeight > 0.0f) {
        // Patch reefs (D-U7): flat-topped knolls with a lumpy crown, never above the untouched top.
        const float m = patchReef(c, x, z);
        if (m > 0.0f) add += c.patchHeight * inside * m * (0.75f + 0.25f * vnoise(x, z, c.patchScale * 0.15f, c.seed ^ 0xC0A3));
    }
    if (c.fringeEdge > 0.0f && depth > c.fringeCrest) {
        // Fringing reef (D-U7): everything shallower than the edge becomes a reef flat near the crest depth, the outer
        // part highest (crest), a shallow moat behind it; seaward the wall drops steeply back to the old bed. Grooves
        // cut sand channels into the edge (spur and groove).
        float edge = c.fringeEdge + c.fringeJitter * vnoise(x, z, c.fringeJitterScale, c.seed ^ 0xF41);
        if (c.grooveWidth > 0.0f) {
            const float g = 1.0f - std::abs(vnoise(x * 1.7, z, c.grooveScale, c.seed ^ 0xF42));
            edge -= c.grooveCut * smooth01(1.0f - c.grooveWidth, 1.0f - 0.4f * c.grooveWidth, g);
        }
        if (edge > c.fringeCrest) {
            const float s = std::clamp((depth - d.keepTop) / std::max(edge - d.keepTop, 1.0f), 0.0f, 1.0f);
            float flat = c.fringeCrest + c.fringeMoat * 4.0f * s * (1.0f - s);
            if (c.fringeRough > 0.0f) flat += c.fringeRough * (0.5f + 0.5f * vnoise(x, z, 30.0f, c.seed ^ 0xF43));
            const float target = depth <= edge ? flat : flat + (depth - edge) * c.fringeWall;
            if (target < depth) add += (depth - target) * inside;
        }
    }
    // Channels running downslope (canyons D-U14, seamount gullies D-U15): ridged noise stretched along the local downslope
    // direction, so that its zero lines mostly run downslope. The noise lives in a turned frame, so the direction is
    // quantized to 8 orientations; neighbouring ones are blended (`orient`, then `channel` for each of the two).
    constexpr int K = 8;
    constexpr float PI = 3.14159265f;
    struct Orient {
        int k0 = 0, k1 = 0;
        float t = 0.0f;
    };
    const auto orient = [&](float gx, float gz) {
        float ang = std::atan2(gz, gx);
        if (ang < 0.0f) ang += PI;
        if (ang >= PI) ang -= PI;
        const float f = ang / (PI / K);
        Orient o;
        o.k0 = static_cast<int>(f) % K, o.k1 = (o.k0 + 1) % K;
        o.t = smooth01(0.25f, 0.75f, f - std::floor(f));
        return o;
    };
    // Depth profile of one orientation's channels at the (warped) point: 1 on the thalweg's flat floor, 0 at the rim.
    const auto channel = [&](int k, double wx, double wz, float stretch, float floorShare, float scale, float width, u64 seed) {
        const float a = k * (PI / K);
        const double along = wx * std::cos(a) + wz * std::sin(a), across = -wx * std::sin(a) + wz * std::cos(a);
        auto field = [&](double l, double c) { return vnoise(l / stretch, c, scale, seed + k) + 0.25f * vnoise(l / stretch, c, scale * 0.3f, seed + 16 + k); };
        const float n = field(along, across);
        if (std::abs(n) > 0.5f) return 0.0f;
        // Distance to the zero line (value / gradient), so the width does not follow the steepness of the noise.
        const double e = 0.02 * scale;
        const float gc = (field(along, across + e) - field(along, across - e)) / static_cast<float>(2.0 * e);
        const float gl = (field(along + e, across) - field(along - e, across)) / static_cast<float>(2.0 * e);
        const float g2 = std::max(gc * gc + gl * gl, 1.0f / (scale * scale));
        const float u = std::abs(n) / std::sqrt(g2) / width; // 0 on the thalweg, 1 at the rim
        if (u >= 1.0f) return 0.0f;
        // Where the course turns across the slope (bottom of a hairpin), the channel fades out. The floor in the
        // denominator keeps flat spots of the noise from drawing seams.
        const float turn = std::abs(gl) / (std::abs(gc) + 0.3f / scale);
        return (1.0f - smooth01(0.5f, 1.0f, turn)) * (1.0f - smooth01(floorShare, 1.0f, u));
    };
    // Seamounts (D-U15): a peak of the planet map stands above every point of a ring around it (a slope does not: the
    // shelf side is higher). 0..1, also faded in with the depth.
    const auto seamountMask = [&]() -> float {
        const UnderwaterDef::Seamounts& sm = uw_.seamounts;
        if (!sm.enabled || !planet_ || depth <= sm.depth.x) return 0.0f;
        const dvec2 p = planetPosition(x, z);
        const float e = planet_->elevationAt(p.x, p.y);
        if (e >= 0.0f || planet_->coastDistanceKm(p.x, p.y) < sm.minCoastKm) return 0.0f;
        const double R = sm.ringKm * 1000.0;
        float ring = -1e30f;
        for (int i = 0; i < 12 && ring < e; ++i)
            ring = std::max(ring, planet_->elevationAt(p.x + R * std::cos(i * PI / 6.0), p.y + R * std::sin(i * PI / 6.0)));
        return smooth01(sm.rise.x, sm.rise.y, e - ring) * smooth01(sm.depth.x, sm.depth.y, depth);
    };
    const float peak = seamountMask();
    // Submarine canyons (D-U14) in the continental slope, downslope = gradient of the planet map's coast distance.
    // Voxels below the bed.
    const auto canyonCut = [&]() -> float {
        const UnderwaterDef::Canyons& cy = uw_.canyons;
        const float end = cy.fanHeight > 0.0f ? cy.depth.y + cy.fanDepth : cy.depth.y; // debris fans below the mouth (D-U21)
        if (!cy.enabled || !planet_ || depth <= cy.depth.x || depth >= end) return 0.0f;
        const float zone = depth >= cy.depth.y ? 0.0f : smooth01(cy.depth.x, cy.depth.x + cy.fade.x, depth) * (1.0f - smooth01(cy.depth.y - cy.fade.y, cy.depth.y, depth));
        const float fanZone = cy.fanHeight > 0.0f ? smooth01(cy.depth.y - cy.fade.y, cy.depth.y, depth) *
                                                        (1.0f - smooth01(cy.depth.y + 0.5f * cy.fanDepth, end, depth)) : 0.0f;
        if (zone <= 0.0f && fanZone <= 0.0f) return 0.0f;
        const float region = smooth01(0.88f - cy.share, 1.12f - cy.share, 0.5f * vnoise(x, z, cy.regionScale, 0xCA41) + 0.5f);
        if (region <= 0.0f) return 0.0f;
        // Downslope direction from the coast distance, over 8 km so the 2-km cells of the map leave no kinks.
        const double o = 4000.0 / voxelSize_;
        auto coast = [&](double ax, double az) { const dvec2 p = planetPosition(ax, az); return planet_->coastDistanceKm(p.x, p.y); };
        const float c0 = coast(x, z);
        if (c0 < cy.minCoastKm || c0 >= cy.maxCoastKm) return 0.0f;
        const float gx = coast(x + o, z) - coast(x - o, z), gz = coast(x, z + o) - coast(x, z - o);
        const float g = std::sqrt(gx * gx + gz * gz) / 8.0f; // km per km: ≈ 1 on an open coast
        // Only on the slope off a continent: not far out at sea, not on seamounts (D-U15).
        const float sure = smooth01(0.25f, 0.6f, g) * (1.0f - smooth01(cy.maxCoastKm * 0.75f, cy.maxCoastKm, c0)) * (1.0f - peak);
        if (sure <= 0.0f) return 0.0f;
        const Orient r = orient(gx, gz);
        // The course swings sideways; one warp for all orientations, so a canyon keeps its place when they blend.
        const double wx = x + cy.meander * vnoise(x, z, cy.meanderScale, 0xCA42), wz = z + cy.meander * vnoise(x, z, cy.meanderScale, 0xCA43);
        auto profile = [&](int k, float scale, float width, u64 seed) { return channel(k, wx, wz, cy.stretch, cy.floorShare, scale, width, seed); };
        float cut = 0.0f;
        if (zone > 0.0f) {
            const float strength = (0.7f + 0.3f * vnoise(x, z, cy.spacing * 2.5f, 0xCA44)) * zone * region * sure;
            cut = cy.cut * strength * ((1.0f - r.t) * profile(r.k0, cy.spacing, cy.width, 0xCA50) + r.t * profile(r.k1, cy.spacing, cy.width, 0xCA50));
            if (cy.gullyCut > 0.0f && depth < cy.gullyFoot) {
                const float up = 1.0f - smooth01(cy.gullyFoot * 0.6f, cy.gullyFoot, depth);
                const float gully = (1.0f - r.t) * profile(r.k0, cy.gullySpacing, cy.gullyWidth, 0xCA70) + r.t * profile(r.k1, cy.gullySpacing, cy.gullyWidth, 0xCA70);
                cut = std::max(cut, cy.gullyCut * gully * up * zone * region * sure);
            }
        }
        if (fanZone > 0.0f) {
            // Debris fan (D-U21): the canyon's line continues, widening downslope, rounded across (no flat floor),
            // with a lobed edge; it fills the last part of the canyon and spreads on the rise below.
            const float p = std::clamp((depth - (cy.depth.y - cy.fade.y)) / (cy.fade.y + cy.fanDepth), 0.0f, 1.0f);
            const float W = cy.width * (1.0f + cy.fanSpread * p);
            auto lobe = [&](int k) { return channel(k, wx, wz, cy.stretch, 0.0f, cy.spacing, W, 0xCA50); };
            const float edge = 0.7f + 0.3f * vnoise(x, z, cy.spacing * 0.35f, 0xCA45) + 0.15f * vnoise(x, z, cy.spacing * 0.1f, 0xCA46);
            // Only on an even slope: where the coast distance has a crest (equally far from two coasts) the downslope
            // direction flips, and the lines of the noise run along the crest – a fan there would be a long wall.
            const float gl = std::max(std::sqrt(gx * gx + gz * gz), 1e-6f);
            const double ux = gx / gl * o, uz = gz / gl * o;
            const float even = smooth01(0.1f, 0.3f, std::min(coast(x + ux, z + uz) - c0, c0 - coast(x - ux, z - uz)) / 4.0f);
            const float fan = cy.fanHeight * fanZone * region * sure * even * edge * ((1.0f - r.t) * lobe(r.k0) + r.t * lobe(r.k1));
            cut -= fan;
        }
        return cut;
    };
    add -= canyonCut();
    // Seamount fine form (D-U15) on the submerged peaks of the planet map: planed tops of old seamounts (guyots), gullies
    // down the flanks, parasitic cones with craters, rough lava. Voxels, + = up.
    const auto seamount = [&](float mask) -> float {
        const UnderwaterDef::Seamounts& sm = uw_.seamounts;
        if (mask <= 0.0f) return 0.0f;
        float delta = 0.0f;
        if (sm.guyotShare > 0.0f) { // old seamounts: the top planed at a level, a rounded edge
            const float old = smooth01(0.9f - sm.guyotShare, 1.1f - sm.guyotShare, 0.5f + 0.5f * vnoise(x, z, sm.guyotScale, 0x5E01));
            if (old > 0.0f) {
                const float L = glm::mix(sm.guyotDepth.x, sm.guyotDepth.y, 0.5f + 0.5f * vnoise(x, z, sm.guyotScale * 0.7f, 0x5E02));
                const float k = sm.guyotEdge, hm = std::clamp(0.5f + 0.5f * (depth - L) / k, 0.0f, 1.0f);
                const float planed = glm::mix(L, depth, hm) + k * hm * (1.0f - hm) * 0.5f; // smooth max of depth and L
                delta -= (planed - depth) * old * mask;
            }
        }
        if (sm.gullyCut > 0.0f) { // gullies down the flanks: downslope = away from the summit
            const double o = 3000.0 / voxelSize_;
            auto elev = [&](double ax, double az) { const dvec2 q = planetPosition(ax, az); return planet_->elevationAt(q.x, q.y); };
            const float gx = elev(x - o, z) - elev(x + o, z), gz = elev(x, z - o) - elev(x, z + o);
            const float sure = smooth01(90.0f, 300.0f, std::sqrt(gx * gx + gz * gz)); // m over 6 km: none on the flat summit
            if (sure > 0.0f) {
                const Orient r = orient(gx, gz);
                const float gully = (1.0f - r.t) * channel(r.k0, x, z, sm.gullyStretch, sm.gullyFloor, sm.gullySpacing, sm.gullyWidth, 0x5E10) +
                                    r.t * channel(r.k1, x, z, sm.gullyStretch, sm.gullyFloor, sm.gullySpacing, sm.gullyWidth, 0x5E10);
                delta -= sm.gullyCut * gully * sure * mask;
            }
        }
        if (sm.coneChance > 0.0f) { // parasitic cones in a jittered grid, some with a crater
            const i64 ci = static_cast<i64>(std::floor(x / sm.coneCell)), cj = static_cast<i64>(std::floor(z / sm.coneCell));
            float cone = 0.0f;
            for (i64 dj = -1; dj <= 1; ++dj)
                for (i64 di = -1; di <= 1; ++di) {
                    const u64 hc = hash2(ci + di, cj + dj, 0x5E0C0);
                    if (hashToFloat(hc) >= sm.coneChance) continue;
                    const double cx = (static_cast<double>(ci + di) + 0.2 + 0.6 * hashToFloat(hashCombine(hc, 1))) * sm.coneCell;
                    const double cz = (static_cast<double>(cj + dj) + 0.2 + 0.6 * hashToFloat(hashCombine(hc, 2))) * sm.coneCell;
                    const float r = glm::mix(sm.coneRadius.x, sm.coneRadius.y, hashToFloat(hashCombine(hc, 3)));
                    const float d = static_cast<float>(std::sqrt((x - cx) * (x - cx) + (z - cz) * (z - cz)));
                    if (d >= r) continue;
                    const float H = glm::mix(sm.coneHeight.x, sm.coneHeight.y, hashToFloat(hashCombine(hc, 4)));
                    float v = H * std::pow(1.0f - d / r, 1.3f);
                    const float cr = 0.35f * r;
                    if (hashToFloat(hashCombine(hc, 5)) < sm.craterShare && d < cr) { // bowl below the rim
                        const float rim = H * std::pow(1.0f - cr / r, 1.3f), q = d / cr;
                        v = rim - sm.craterDepth * H * (1.0f - q * q);
                    }
                    cone = std::max(cone, v);
                }
            delta += cone * mask;
        }
        if (sm.rough > 0.0f) delta += sm.rough * mask * (vnoise(x, z, sm.roughScale, 0x5E0D) + 0.5f * vnoise(x, z, sm.roughScale * 0.4f, 0x5E0E));
        if (sm.apronHeight > 0.0f) { // rubble tongues on the lower flanks (D-U17), where the mask is still low
            const float band = smooth01(0.0f, 0.15f, mask) * (1.0f - smooth01(0.3f, 0.5f, mask));
            const float lobe = smooth01(0.1f, 0.6f, 0.5f + 0.5f * vnoise(x, z, sm.apronScale, 0x5E20) + 0.25f * vnoise(x, z, sm.apronScale * 0.35f, 0x5E21));
            delta += sm.apronHeight * band * lobe;
        }
        return delta;
    };
    add += seamount(peak);
    // Reef systems of warm seas (D-U16): the bed is built up to the reef's target, whatever else shaped it.
    // The character's small relief (dunes, ripples, patch reefs) is laid on again at the reef's depth: the lagoon floor keeps it.
    const UnderwaterDef::ReefSite reef = reefSite(x, z, depth);
    if (reef.target < depth) {
        const float at = reef.target;
        float small = 0.0f;
        if (c.dune > 0.0f) small += c.dune * inside * vnoise(x * 0.7, z * 1.3, c.duneLen, 0xD0E5);
        small += mottle();
        small += seaRipple(c, x, z, at) * inside;
        if (c.patchHeight > 0.0f) {
            const float m = patchReef(c, x, z);
            if (m > 0.0f) small += c.patchHeight * inside * m * (0.75f + 0.25f * vnoise(x, z, c.patchScale * 0.15f, c.seed ^ 0xC0A3));
        }
        add = std::max(add, depth - at + small);
    }
    h += std::min(add, room);
    // Blue holes (D-U18): rim, funnel and shaft cut into the shaped bed.
    if (uw_.blueHoles.enabled) h = seaLevel_ - blueHoleDepth(x, z, seaLevel_ - h);
    return h;
}

// Reef systems of warm seas (D-U16). Barrier reefs: a reef line at a distance from the coast (the coast distance of the
// planet map, warped like the coast itself), a flat crest, a steep wall seaward, a gentle back slope into the lagoon, passes
// where a noise field is high. Atolls: on warm seamounts (D-U15) the ring follows the contour where the seamount rises
// `atollRise` above its surroundings; the distance to it is estimated from the slope of the planet map. Pure.
UnderwaterDef::ReefSite WorldGenerator::reefSite(double x, double z, float depth) const {
    UnderwaterDef::ReefSite out;
    const UnderwaterDef::Reefs& rf = uw_.reefs;
    if (!planet_ || depth <= uw_.keepTop) return out;
    if (greatRivers_ && greatRivers_->muddyAt(planetPosition(x, z))) return out; // no corals in muddy water (D-G47)
    // Seamount summits (D-U17): the upper part of a seamount takes its own character (cold-water reefs on rock).
    const UnderwaterDef::Seamounts& sm0 = uw_.seamounts;
    if (sm0.enabled && sm0.summitCharacter >= 0 && depth > sm0.summitDepth.x && depth < sm0.summitDepth.y) {
        const dvec2 q = planetPosition(x, z);
        const float e = planet_->elevationAt(q.x, q.y);
        if (e < 0.0f && planet_->coastDistanceKm(q.x, q.y) >= sm0.minCoastKm) {
            const double R = sm0.ringKm * 1000.0;
            float ring = -1e30f;
            for (int i = 0; i < 12 && ring < e - sm0.summitRise.x; ++i)
                ring = std::max(ring, planet_->elevationAt(q.x + R * std::cos(i * 0.5235988), q.y + R * std::sin(i * 0.5235988)));
            const float top = smooth01(sm0.summitRise.x, sm0.summitRise.y, e - ring);
            // Ragged border: the summit character reaches further down in places.
            if (top > 0.45f + 0.3f * vnoise(x, z, 8000.0f, 0x5E30)) out.character = sm0.summitCharacter;
        }
    }
    if (!rf.enabled) return out;
    const float warm = smooth01(rf.temperature.x, rf.temperature.y, seaTemperature(x, z));
    if (warm <= 0.0f) return out;
    const float crest = rf.crest + rf.rough * (0.5f + 0.5f * vnoise(x, z, 300.0f, 0xBA05));
    // Raise towards `target`, faded by `weight`; the highest offer wins. The character goes with the highest offer that
    // reaches this column (also when the bed is already there: materials ask with the shaped depth).
    float reach = 1e30f;
    auto offer = [&](float target, float weight, int character) {
        if (weight <= 0.0f) return;
        const float t = glm::mix(depth, target, std::min(weight, 1.0f));
        if (t < out.target && t < depth) out.target = t;
        if (weight > 0.5f && target < depth + 20.0f && target < reach) reach = target, out.character = character;
    };
    const dvec2 p = planetPosition(x, z);
    // Barrier reefs along the coasts.
    const float region = smooth01(0.88f - rf.barrierShare, 1.12f - rf.barrierShare, 0.5f + 0.5f * vnoise(x, z, rf.barrierRegion, 0xBA01));
    if (region > 0.0f) {
        // Smoothed over a few km: the reef line runs calmer than the coast and its bays.
        float D = 0.0f;
        constexpr double kR = 2500.0;
        constexpr double kOff[9][2] = {{0, 0}, {kR, 0}, {-kR, 0}, {0, kR}, {0, -kR}, {0.7 * kR, 0.7 * kR}, {-0.7 * kR, 0.7 * kR}, {0.7 * kR, -0.7 * kR}, {-0.7 * kR, -0.7 * kR}};
        for (const auto& k : kOff) D += planet_->coastDistanceKm(p.x + k[0], p.y + k[1]);
        D /= 9.0f;
        const float Dr = glm::mix(rf.barrierKm.x, rf.barrierKm.y, 0.5f + 0.5f * vnoise(x, z, rf.barrierScale, 0xBA02)) +
                         rf.barrierWiggleKm * (vnoise(x, z, rf.barrierWiggleScale, 0xBA03) + 0.35f * vnoise(x, z, rf.barrierWiggleScale * 0.3f, 0xBA06));
        if (D > 0.3f && D < Dr + 3.0f) {
            const float d = (D - Dr) * 1000.0f / voxelSize_; // voxels, + = seaward of the crest
            const float W = rf.barrierWidth * (0.6f + 0.8f * (0.5f + 0.5f * vnoise(x, z, rf.barrierWiggleScale * 0.8f, 0xBA07)));
            const float gap = 1.0f - smooth01(1.0f - 2.0f * rf.passShare, 1.15f - 2.0f * rf.passShare, 0.5f + 0.5f * vnoise(x, z, rf.passScale, 0xBA04));
            const float base = 1.0f - smooth01(rf.barrierBase.x, rf.barrierBase.y, depth);
            const float w = region * gap * base * warm;
            const float tgt = std::abs(d) <= W ? crest : (d > W ? crest + (d - W) * rf.wallSlope : crest + (-d - W) * rf.backSlope);
            const bool inLagoon = d < -2.0f * W && D > 0.6f;
            offer(inLagoon ? std::min(tgt, depth) : tgt, w, inLagoon ? rf.lagoonCharacter : rf.reefCharacter);
            if (inLagoon) offer(tgt, w, rf.lagoonCharacter);
        }
    }
    // Atolls on warm seamounts.
    const UnderwaterDef::Seamounts& sm = uw_.seamounts;
    const float pick = smooth01(0.88f - rf.atollShare, 1.12f - rf.atollShare, 0.5f + 0.5f * vnoise(x, z, rf.atollScale, 0xA701));
    if (pick > 0.0f && sm.enabled) {
        const float e = planet_->elevationAt(p.x, p.y);
        if (e < 0.0f && planet_->coastDistanceKm(p.x, p.y) >= sm.minCoastKm) {
            const double R = sm.ringKm * 1000.0;
            // Is it a seamount? Count (softly) the ring points above it: none on a peak, half on a slope. The ring itself
            // follows the mean of the ring, so it runs along the contours (a maximum would make it a polygon).
            float above = 0.0f, mean = 0.0f;
            int i = 0;
            for (; i < 12 && above < 5.0f; ++i) { // most columns stop after a few samples: not a peak
                const float v = planet_->elevationAt(p.x + R * std::cos(i * 0.5235988), p.y + R * std::sin(i * 0.5235988));
                above += smooth01(-600.0f, 600.0f, v - e), mean += v / 12.0f; // wide: on a flat plain all points cross at once
            }
            const float rise = e - mean;
            if (i == 12) { // the wall ends by itself where it meets the old bed
                const double o = 3000.0;
                const float gx = planet_->elevationAt(p.x + o, p.y) - planet_->elevationAt(p.x - o, p.y);
                const float gz = planet_->elevationAt(p.x, p.y + o) - planet_->elevationAt(p.x, p.y - o);
                const float slope = std::max(std::sqrt(gx * gx + gz * gz) / 6000.0f, 0.005f); // m per m
                // The ring swings in and out, its crest changes width, passes open it to the lagoon.
                const float level = rf.atollRise * (1.0f + 0.3f * vnoise(x, z, rf.passScale * 2.5f, 0xA703) + 0.1f * vnoise(x, z, rf.passScale * 0.7f, 0xA704));
                const float dd = (rise - level) / slope / voxelSize_; // voxels, + = inside the ring
                const float W = rf.atollWidth * (0.6f + 0.8f * (0.5f + 0.5f * vnoise(x, z, rf.passScale * 1.5f, 0xA705)));
                const float lagoonFloor = glm::mix(rf.lagoonDepth.x, rf.lagoonDepth.y, 0.5f + 0.5f * vnoise(x, z, 20000.0f, 0xA702));
                const float gap = 1.0f - smooth01(1.0f - 2.0f * rf.passShare, 1.15f - 2.0f * rf.passShare, 0.5f + 0.5f * vnoise(x, z, rf.passScale, 0xA706));
                const float top = glm::mix(lagoonFloor, crest, gap);
                const float tgt = dd > W ? std::min(lagoonFloor, top + (dd - W) * rf.atollBack)
                                         : (dd >= -W ? top : top + (-dd - W) * rf.atollWall);
                const float w = pick * warm * (1.0f - smooth01(3.0f, 5.0f, above)); // a slope has about 6
                offer(tgt, w, dd > 2.0f * W ? rf.lagoonCharacter : rf.reefCharacter);
            }
        }
    }
    return out;
}

// --- Characters and bed materials (D-U3) ---------------------------------------------------------------------------

int WorldGenerator::lakeCharacter(double x, double z, float water, int biome) const {
    const UnderwaterDef& d = uw_;
    if (d.characters.empty()) return -1;
    // Water in some biomes always has one character (bog pools in the wetland).
    const int root = biome >= 0 ? rootBiome(biome) : -1;
    for (size_t i = 0; i < d.characters.size(); ++i)
        for (int b : d.characters[i].biomes)
            if (b == biome || b == root) return static_cast<int>(i);
    // One large noise field picks the character; high lakes lean towards the ones with an altitude boost.
    float total = 0.0f;
    float w[32];
    for (size_t i = 0; i < d.characters.size(); ++i) {
        const auto& c = d.characters[i];
        const float alt = c.altitude.x < 1e29f ? 1.0f + (c.altitude.z - 1.0f) * smooth01(c.altitude.x, c.altitude.y, water) : 1.0f;
        w[i] = c.weight * alt;
        total += w[i];
    }
    // Two octaves, stretched to an even distribution in [0, 1).
    const float n = vnoise(x, z, d.characterScale, 0xC4A2) + 0.3f * vnoise(x, z, d.characterScale * 0.35f, 0xC4A3);
    const float u = std::clamp(0.5f + 0.5f * n / 0.75f, 0.0f, 0.9999f) * total;
    float acc = 0.0f;
    for (size_t i = 0; i < d.characters.size(); ++i) {
        acc += w[i];
        if (u < acc) return static_cast<int>(i);
    }
    return static_cast<int>(d.characters.size()) - 1;
}

void WorldGenerator::bedMaterials(u8 waterKind, float depth, float slope, float water, double x, double z, int biome,
                                  MaterialId fallback, MaterialId& top, MaterialId& sub) const {
    const UnderwaterDef& d = uw_;
    const UnderwaterDef::Character* c = nullptr;
    if (waterKind == 1 && surface_[biome].sandyRiver && !d.greatRiver.bands.empty()) c = &d.greatRiver; // D-G47
    else if (waterKind == 1 && !d.river.bands.empty()) c = &d.river;
    else if (waterKind == 2) {
        const int ci = lakeCharacter(x, z, water, biome);
        if (ci >= 0) c = &d.characters[ci];
    }
    else if (waterKind == 0) {
        if (depth < d.keepTop * 0.5f) { // beach and the shallowest strip keep the biome's bed
            top = sub = fallback;
            return;
        }
        float inside = 1.0f;
        const int si = seaCharacter(x, z, slope, depth, &inside);
        if (si >= 0) c = &d.sea[si];
        if (c && c->chanDepth > 0.0f && inside > 0.5f && slope <= c->steep) { // channel floors and shell banks (D-U34)
            int zone = 0;
            seaChannels(*c, x, z, &zone);
            const bool floor = zone == 1 && c->chanTop != AIR, bank = zone == 2 && c->bankTop != AIR;
            if (floor || bank) {
                top = sub = floor ? c->chanTop : c->bankTop;
                const float mix = floor ? c->chanMix : c->bankMix;
                if (mix > 0.0f && hashToFloat(hash2(static_cast<i64>(std::floor(x)), static_cast<i64>(std::floor(z)), 0xC4B)) < mix)
                    top = floor ? c->chanAlt : c->bankAlt;
                return;
            }
        }
    }
    if (!c) {
        top = sub = waterKind == 1 ? riverbedMat_ : (waterKind == 2 ? lakebedMat_ : fallback);
        return;
    }
    // Band by depth, with ragged borders.
    const float jd = depth + d.riverDepthJitter * vnoise(x, z, 3.0f / voxelSize_, 0xBA4D);
    const UnderwaterDef::Band* band = &c->bands.back();
    for (const auto& b : c->bands)
        if (jd < b.depth) {
            band = &b;
            break;
        }
    top = band->top, sub = band->sub;
    if (band->mix > 0.0f && hashToFloat(hash2(static_cast<i64>(std::floor(x)), static_cast<i64>(std::floor(z)), 0xB3D)) < band->mix)
        top = band->alt;
    if (waterKind == 0 && c->patchHeight > 0.0f && patchReef(*c, x, z) > 0.3f) { // patch reef knolls (D-U7)
        top = sub = c->patchTop;
        if (c->patchMix > 0.0f && hashToFloat(hash2(static_cast<i64>(std::floor(x)), static_cast<i64>(std::floor(z)), 0xC0B)) < c->patchMix)
            top = c->patchAlt;
        return;
    }
    if (slope > c->steep && c->steepMat != AIR) {
        top = sub = c->steepMat; // drop-off and steep banks: gravel and stones
        return;
    }
    for (const auto& p : c->patches) {
        if (depth < p.depth.x || depth > p.depth.y) continue;
        if (vnoise(x, z, p.scale, p.seed) + 0.25f * vnoise(x, z, p.scale * 0.3f, p.seed + 1) > p.threshold) {
            top = p.material;
            break;
        }
    }
}

// --- Flora (D-U4) ---------------------------------------------------------------------------------------------------

int WorldGenerator::chooseAquatic(int layer, const Composed& c, double x, double z, float depth, float roll, float bedSlope) const {
    const UnderwaterDef& d = uw_;
    if (d.flora.empty()) return -1;
    u64 where = 0;
    const UnderwaterDef::Character* sea = nullptr;
    const float slope = bedSlope >= 0.0f ? bedSlope : glm::length(c.gradient);
    if (c.waterKind == 1) where = surface_[c.biome].sandyRiver && !d.greatRiver.bands.empty() ? UnderwaterDef::GREAT_RIVER : UnderwaterDef::RIVER;
    else if (c.waterKind == 2) {
        const int ci = lakeCharacter(x, z, c.water, c.biome);
        if (ci < 0) return -1;
        where = 1ull << ci;
    } else {
        const int si = seaCharacter(x, z, slope, depth);
        if (si < 0) return -1;
        where = 1ull << (UnderwaterDef::SEA_SHIFT + si);
        sea = &d.sea[si];
    }
    int onReef = 0; // patch reef under this candidate: computed when a flora entry asks (D-U7)
    float seaTemp = 1e30f; // sea temperature, computed when a flora entry asks (D-U13)
    int zone = -1;         // zone of the current channels, computed when a flora entry asks (D-U37)
    float acc = 0.0f;
    for (const auto& f : d.flora) {
        if (f.layer != layer || !(f.where & where) || depth < f.depth.x || depth > f.depth.y || slope > f.steepMax || slope < f.steepMin) continue;
        if (f.tempMax < 1e29f) {
            if (seaTemp > 1e29f) seaTemp = seaTemperature(x, z);
            if (seaTemp > f.tempMax) continue;
        }
        float tempFade = 1.0f; // D-U27: fades in over 2 deg C above temperatureMin
        if (f.tempMin > -1e29f) {
            if (seaTemp > 1e29f) seaTemp = seaTemperature(x, z);
            tempFade = smooth01(f.tempMin - 1.0f, f.tempMin + 1.0f, seaTemp);
            if (tempFade <= 0.0f) continue;
        }
        if (f.zones) {
            if (zone < 0) {
                zone = 0;
                if (sea && sea->chanDepth > 0.0f) seaChannels(*sea, x, z, &zone);
            }
            if (!(f.zones >> zone & 1)) continue;
        }
        if (f.reef != 0) {
            if (!onReef) onReef = sea && patchReef(*sea, x, z) > 0.3f ? 1 : -1;
            if (onReef != f.reef) continue;
        }
        float w = tempFade * f.density * smooth01(f.depth.x, f.depth.x + f.fade, depth) * (1.0f - smooth01(f.depth.y - f.fade, f.depth.y, depth));
        if (f.clusterScale > 0.0f && f.clump > 0.0f) {
            const float u = vnoise(x, z, f.clusterScale, f.seed) * 0.5f + 0.5f;
            w *= (1.0f - f.clump) + f.clump * smooth01(0.35f, 0.75f, u) / clusterNorm_;
        }
        acc += w;
        if (roll < acc) return f.structure;
    }
    return -1;
}

// --- Finds (D-U6) ----------------------------------------------------------------------------------------------------

std::vector<WorldGenerator::UnderwaterFind> WorldGenerator::underwaterFindsNear(dvec2 center, double radius) const {
    std::vector<UnderwaterFind> out;
    if (uw_.findLabel.empty()) return out;
    constexpr int LEVEL = 3; // the large vegetation layer places down to level 5; level 3 columns are 25.6 m wide
    const i64 width = static_cast<i64>(CHUNK_SIZE) << LEVEL;
    auto colOf = [&](double v) { return static_cast<i64>(std::floor(v / static_cast<double>(width))); };
    for (i64 cz = colOf(center.y - radius); cz <= colOf(center.y + radius); ++cz)
        for (i64 cx = colOf(center.x - radius); cx <= colOf(center.x + radius); ++cx) {
            const auto col = column(LEVEL, cx, cz);
            for (const Placement& p : col->placements) {
                if (static_cast<size_t>(p.structure) >= uw_.findLabel.size() || uw_.findLabel[p.structure].empty()) continue;
                if (colOf(static_cast<double>(p.anchor.x)) != cx || colOf(static_cast<double>(p.anchor.z)) != cz) continue; // reported once
                const double dx = static_cast<double>(p.anchor.x) - center.x, dz = static_cast<double>(p.anchor.z) - center.y;
                if (dx * dx + dz * dz > radius * radius) continue;
                out.push_back({uw_.findLabel[p.structure], structures_.get(p.structure).id, p.anchor});
            }
        }
    return out;
}

int WorldGenerator::aquaticRotation(int structure, double x, double z, int rotation) const {
    if (static_cast<size_t>(structure) >= uw_.alongFlow.size() || !uw_.alongFlow[structure]) return rotation;
    // Downstream = where the water surface falls (rivers have a slope; lakes are flat and keep the random rotation).
    const double dd = 2.0 / voxelSize_;
    auto waterAt = [&](double px, double pz) { return compose(sampleRaw(px, pz, false), px, pz, false).water; };
    const float wx = waterAt(x - dd, z) - waterAt(x + dd, z), wz = waterAt(x, z - dd) - waterAt(x, z + dd);
    if (std::abs(wx) + std::abs(wz) < 0.02f / voxelSize_ || std::abs(wx) > 1e20f || std::abs(wz) > 1e20f) return rotation;
    // rotateXZ: r = 0 keeps +x, 1 turns it to +z, 2 to -x, 3 to -z.
    if (std::abs(wx) >= std::abs(wz)) return wx > 0.0f ? 0 : 2;
    return wz > 0.0f ? 1 : 3;
}

// --- Water as a medium for the renderer (D-R19) ------------------------------------------------------------------------

void WorldGenerator::loadWaterMedia(const nlohmann::json& uw) {
    const auto& media = uw.at("media");
    const auto medium = [&](const std::string& name) {
        const auto& t = media.at("types");
        if (!t.contains(name)) throw std::runtime_error("underwater.json: unknown medium " + name);
        const auto rgb = [&](const char* key) {
            const auto v = t[name].at(key).get<std::array<float, 3>>();
            return glm::max(vec3(v[0], v[1], v[2]), vec3(1e-4f));
        };
        return WaterMedium{rgb("absorb"), rgb("scatter")};
    };
    mediumByKind_[0] = medium(media.at("sea").get<std::string>());
    mediumByKind_[1] = medium(media.at("river").get<std::string>());
    mediumByKind_[2] = medium(media.at("lake").get<std::string>());
    mediumByBiome_.assign(surface_.size(), std::nullopt);
    const auto special = media.value("biomes", nlohmann::json::object());
    for (const auto& [name, type] : special.items()) {
        bool known = false;
        for (size_t i = 0; i < surface_.size(); ++i) {
            const SurfaceBiome& s = surface_[i];
            const bool own = s.name == name;
            known |= own;
            const bool inherits = s.parent >= 0 && surface_[s.parent].name == name && !special.contains(s.name);
            if (own || inherits) mediumByBiome_[i] = medium(type.get<std::string>());
        }
        if (!known) throw std::runtime_error("underwater.json: unknown biome " + name);
    }
    // Lake characters (D-U3) may have their own water.
    mediumByCharacter_.assign(uw_.characters.size(), std::nullopt);
    const auto characters = media.value("characters", nlohmann::json::object());
    for (const auto& [name, type] : characters.items()) {
        bool known = false;
        for (size_t i = 0; i < uw_.characters.size(); ++i)
            if (uw_.characters[i].name == name) mediumByCharacter_[i] = medium(type.get<std::string>()), known = true;
        if (!known) throw std::runtime_error("underwater.json: unknown lake character " + name);
    }
    // Deep sea (D-U10): the medium blends into a nearly black one with the depth of the bed.
    abyss_.reset(), flood_.reset();
    if (media.contains("types") && media["types"].contains("flood")) flood_ = medium("flood"); // D-W51
    if (media.contains("abyss")) {
        const auto& a = media["abyss"];
        abyss_ = medium(a.at("medium").get<std::string>());
        abyssFrom_ = a.value("from", 300.0f) / voxelSize_;
        abyssTo_ = a.value("to", 1500.0f) / voxelSize_;
    }
    // Sea characters (D-U7): clear turquoise water over warm reefs.
    mediumBySea_.assign(uw_.sea.size(), std::nullopt);
    const auto seaCharacters = media.value("seaCharacters", nlohmann::json::object()); // keep alive for the loop
    for (const auto& [name, type] : seaCharacters.items()) {
        bool known = false;
        for (size_t i = 0; i < uw_.sea.size(); ++i)
            if (uw_.sea[i].name == name) mediumBySea_[i] = medium(type.get<std::string>()), known = true;
        if (!known) throw std::runtime_error("underwater.json: unknown sea character " + name);
    }
}

WorldGenerator::WaterColumn WorldGenerator::waterAt(double x, double z, double eyeY) const {
    const ClimateInfo c = climateAt(x, z);
    WaterColumn w{c.height, c.water, mediumByKind_[std::min<int>(c.waterKind, 2)]};
    if (c.waterKind == 0) { // the sea: by its floor character (warm reefs, D-U7), else the same along all coasts
        const int si = seaCharacter(x, z, 0.0f, seaLevel_ - c.height);
        if (si >= 0 && mediumBySea_[si]) w.medium = *mediumBySea_[si];
        if (abyss_) { // the deep sea goes black with depth (D-U11): the eye's, but never deeper than the bed (D-U16)
            const float eyeDepth = static_cast<float>(std::max(static_cast<double>(seaLevel_) - eyeY, 0.0));
            const float t = smooth01(abyssFrom_, abyssTo_, std::min(seaLevel_ - c.height, eyeDepth));
            w.medium.absorb = glm::mix(w.medium.absorb, abyss_->absorb, t);
            w.medium.scatter = glm::mix(w.medium.scatter, abyss_->scatter, t);
        }
        return w;
    }
    if (c.waterKind == 2) {
        const int lake = lakeCharacter(x, z, c.water, c.surfaceBiome);
        if (lake >= 0 && mediumByCharacter_[lake]) {
            w.medium = *mediumByCharacter_[lake];
            return w;
        }
    }
    for (const int biome : {c.surfaceBiome, c.biome}) // special biomes (bog, shore) first, then the climate
        if (biome >= 0 && mediumByBiome_[biome]) {
            w.medium = *mediumByBiome_[biome];
            break;
        }
    if (const float mud = smooth01(0.15f, 0.9f, waterStage_); mud > 0.0f && flood_) { // a flood carries the soil of the fields (D-W51)
        const float k = mud * (c.waterKind == 1 ? 1.0f : 0.45f);
        w.medium.absorb = glm::mix(w.medium.absorb, flood_->absorb, k), w.medium.scatter = glm::mix(w.medium.scatter, flood_->scatter, k);
    }
    return w;
}

} // namespace vox
