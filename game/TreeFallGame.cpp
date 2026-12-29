// A storm throws a tree while the player looks on (D-W59): it groans, leans, falls and strikes the ground. The world first shows
// the gap it leaves, then the piece moves as voxel instances, then the world shows it lying there.
#include "Components.hpp"
#include "Game.hpp"
#include "core/Log.hpp"
#include "core/Profiler.hpp"

#include <algorithm>
#include <cmath>
#include <nlohmann/json.hpp>

namespace game {

using namespace vox;

static constexpr u32 TREE_SLOTS = 48, CHIP_MODELS = 4;
static constexpr size_t TREE_WORDS = 3u << 20; // 12 MB

void TreeFallParams::load(const nlohmann::json& j) {
    strength = j.value("strength", strength);
    if (j.contains("every")) every = vec2(j["every"][0].get<float>(), j["every"][1].get<float>());
    near = j.value("near", near), far = j.value("far", far), harm = j.value("harm", harm), limbHarm = j.value("limbHarm", limbHarm);
}

void Game::initTreeFalls() {
    if (renderer_.voxelModelCount() + static_cast<int>(TREE_SLOTS + CHIP_MODELS) <= Renderer::MAX_INSTANCE_MODELS) renderer_.reserveVoxelModels(TREE_SLOTS + CHIP_MODELS, TREE_WORDS);
    else log::warn("Baumsturz: kein Platz fuer Modelle");
}

void Game::treeNoise(const char* event, const dvec3& at, float gain, float pitch) {
    const double away = glm::length(at - view_.eye) * static_cast<double>(voxelSize_);
    treeFalls_.noises.push_back({treeFalls_.clock + away / 343.0, event, at, gain, pitch});
}

// Leaves and splinters around a place.
void Game::scatterChips(const dvec3& at, vec3 spread, int leaves, int splinters, float force) {
    TreeFalls& f = treeFalls_;
    const u32 first = renderer_.reservedModels() + TREE_SLOTS;
    const vec3 wind = sky_.wind().at(at * static_cast<double>(voxelSize_));
    if (!f.tree || f.tree->leaf == AIR) leaves = 0;
    for (int i = 0; i < leaves + splinters && f.chips.size() < 160; ++i) {
        const bool leaf = i < leaves;
        TreeFalls::Chip c;
        c.pos = at + dvec3(vec3(f.rng.range(-1.0f, 1.0f), f.rng.range(-0.3f, 1.0f), f.rng.range(-1.0f, 1.0f)) * spread);
        c.vel = vec3(f.rng.range(-1.0f, 1.0f), f.rng.range(0.2f, 1.3f), f.rng.range(-1.0f, 1.0f)) * force + wind * 0.2f;
        c.axis = glm::normalize(vec3(f.rng.range(-1.0f, 1.0f), f.rng.range(-1.0f, 1.0f), f.rng.range(0.1f, 1.0f)));
        c.spin = f.rng.range(2.0f, 8.0f), c.turn = f.rng.range(0.0f, 6.0f), c.life = f.rng.range(3.0f, 7.0f);
        c.top = leaf ? f.rng.range(1.0f, 2.2f) : 9.0f;
        c.model = first + (leaf ? static_cast<u32>(f.rng.uniform() * 2.99f) : 3u);
        f.chips.push_back(c);
    }
}

// Wood of the piece where the body stands? Leaves give way.
bool Game::inFallenWood(const TreeFall& tree, float t, const CharacterBody& body) const {
    const TreeFall::Pose pose = tree.pose(t);
    const glm::quat back = glm::conjugate(pose.rot);
    for (double y = 0.05; y < body.height; y += 1.0)
        for (double z = -body.halfWidth; z <= body.halfWidth; z += std::max(body.halfWidth * 0.5, 0.5))
            for (double x = -body.halfWidth; x <= body.halfWidth; x += std::max(body.halfWidth * 0.5, 0.5)) {
                const ivec3 g(glm::floor(back * vec3(body.position + dvec3(x, y, z) - pose.pos) / static_cast<float>(tree.step)));
                for (const PackedModel& p : tree.parts) {
                    const ivec3 v = g + p.anchor;
                    if (glm::any(glm::lessThan(v, ivec3(0))) || glm::any(glm::greaterThanEqual(v, p.size))) continue;
                    const size_t i = static_cast<size_t>(v.x) + static_cast<size_t>(p.size.x) * (static_cast<size_t>(v.y) + static_cast<size_t>(p.size.y) * static_cast<size_t>(v.z));
                    const MaterialId m = static_cast<MaterialId>(p.words[i / 2] >> (16 * (i & 1)) & 0xFFFFu);
                    if (m != AIR && !(materials_->flags(m) & MAT_FOLIAGE)) return true;
                }
            }
    return false;
}

void Game::updateTreeFall(float dt) {
    TreeFalls& f = treeFalls_;
    using Phase = TreeFalls::Phase;
    dt = std::min(dt, 0.1f);
    f.clock += dt;
    if (audio_)
        for (size_t i = 0; i < f.noises.size();) {
            if (f.clock < f.noises[i].when) {
                ++i;
                continue;
            }
            if (const auto e = audio_->bank().find(f.noises[i].event); e != audio::NO_EVENT) audio_->playOneShot(e, f.noises[i].at, f.noises[i].gain, f.noises[i].pitch);
            f.noises.erase(f.noises.begin() + static_cast<std::ptrdiff_t>(i));
        }
    else f.noises.clear();

    const double vs = voxelSize_;
    for (size_t i = 0; i < f.chips.size();) { // leaves sail with the wind
        TreeFalls::Chip& c = f.chips[i];
        const vec3 air = sky_.wind().at(c.pos * vs) * (c.top < 5.0f ? 0.6f : 0.05f) - vec3(0.0f, c.top, 0.0f);
        c.vel += (air - c.vel) * std::min(dt * 9.81f / c.top, 1.0f);
        const dvec3 next = c.pos + dvec3(c.vel * dt) / vs;
        const MaterialId m = world_->voxel(floorToVoxel(next));
        const bool lies = m != AIR && !materials_->isPlant(m) && !(materials_->flags(m) & MAT_FOLIAGE);
        if (!lies) c.pos = next, c.turn += c.spin * dt;
        c.life -= dt;
        if (c.life <= 0.0f || (m != AIR && materials_->isLiquid(m))) f.chips[i] = f.chips.back(), f.chips.pop_back();
        else ++i;
    }

    const dvec3 me = registry_.get<Transform>(player_).position;
    const auto shown = [&] { const auto s = generator_->storm(); return s && s->version >= f.version; };
    const auto finish = [&] {
        f.phase = Phase::Idle, f.tree = nullptr, f.forced = false, f.hold.reset();
        const float force = std::clamp(stormWatch_.params.force(stormNow().gust), 0.0f, 1.0f);
        f.wait = glm::mix(f.params.every.y, f.params.every.x, std::sqrt(force)) * f.rng.range(0.6f, 1.4f) / std::max(f.params.strength, 0.1f);
    };
    switch (f.phase) {
    case Phase::Idle: {
        if (!renderer_.reservedModels() || !f.chips.empty()) break;
        const auto storm = stormWatch_.state();
        if (!f.forced) {
            if (!timeRuns_ || animTime_ >= 0.0f || scripted_ || f.params.strength <= 0.0f || !storm || storm->blows.empty() || stormWatch_.params.force(stormNow().gust) < 0.03f) break;
            if ((f.wait -= dt) > 0.0f) break;
        }
        // The world has to show the blow first.
        if (!storm || storm->blows.empty() || stormPending_.valid() || !generator_->storm() || generator_->storm()->version != storm->version || !world_->sandSettled()) break;
        WorldGenerator::TreeFallAsk ask;
        const StormWatch::Now now = stormNow();
        ask.player = me, ask.view = now.view, ask.near = f.params.near / vs, ask.far = f.params.far / vs, ask.seed = static_cast<u64>(++f.count);
        ask.mostWords = TREE_WORDS / 2, ask.mostParts = TREE_SLOTS, ask.guards = stormGuards();
        if (const WeatherSim* sim = weather_.simulation(); sim && sim->loaded() && renderer_.leafFall && weather_.source() == WeatherController::Source::Simulation)
            ask.foliage = sim->phenology(sim->time(), static_cast<float>(me.y * vs) - climateDatum_).leafCover;
        auto task = std::make_shared<std::packaged_task<std::shared_ptr<TreeFall>()>>([gen = generator_.get(), storm, ask] {
            VOX_PROFILE_SCOPE("Baumsturz");
            return gen->nextTreeFall(*storm, ask);
        });
        f.seeking = task->get_future(), f.phase = Phase::Seeking;
        jobs_->submit(250.0f, [task] { (*task)(); }, "Baumsturz");
        break;
    }
    case Phase::Seeking: {
        if (!f.tree) {
            if (f.seeking.wait_for(std::chrono::seconds(0)) != std::future_status::ready) break;
            f.tree = f.seeking.get();
            if (!f.tree) {
                if (f.forced) log::info("Baumsturz: hier steht kein Baum, den der Sturm noch faellen wuerde");
                finish();
                break;
            }
            // Small pieces that fly about, of the same leaves and wood.
            const auto bits = [](ivec3 size, MaterialId m) {
                PackedModel p;
                p.size = size, p.anchor = size / 2;
                p.words.assign((static_cast<size_t>(size.x) * size.y * size.z + 1) / 2, static_cast<u32>(m) << 16 | m);
                return p;
            };
            f.tree->parts.resize(std::min<size_t>(f.tree->parts.size(), TREE_SLOTS));
            f.models = f.tree->parts;
            while (f.models.size() < TREE_SLOTS) f.models.push_back(bits(ivec3(1), AIR));
            const MaterialId leaf = f.tree->leaf != AIR ? f.tree->leaf : f.tree->wood;
            f.models.push_back(bits({1, 1, 1}, leaf)), f.models.push_back(bits({2, 1, 1}, leaf)), f.models.push_back(bits({2, 1, 2}, leaf)), f.models.push_back(bits({4, 1, 1}, f.tree->wood));
        }
        if (!renderer_.setReservedModels(f.models)) break;
        f.models.clear();
        const bool still = scripted_ || animTime_ >= 0.0f;
        f.tree->prepare(voxelSize_, still || f.tree->kind == TreeFall::Limb ? vec2(0.0f) : treeWind_.swayOf(dvec3(f.tree->tree) + 0.5));
        if (!stormWatch_.loosen(f.tree->storm, f.tree->tree, StormBlow::Falling)) {
            finish();
            break;
        }
        f.version = stormWatch_.state()->version, f.phase = Phase::Loosening, f.since = f.t = 0.0f, f.hurt = f.cracked = f.struck = false;
        break;
    }
    case Phase::Loosening: {
        if (!shown()) break;
        f.since += dt;
        bool loaded = false;
        const MaterialId m = world_->voxel(f.tree->probe, &loaded);
        if (!(loaded && m != f.tree->probed) && !(f.since > 0.1f && world_->sandSettled()) && f.since < 8.0f) break;
        f.phase = Phase::Falling;
        const dvec3 from = f.tree->from;
        log::info("Baumsturz: {} {} bei {:.0f} {:.0f} {:.0f}, {:.0f} m entfernt, {:.0f} m lang, faellt {:.1f} s", structures_->get(f.tree->structure).id,
                  f.tree->kind == TreeFall::Limb ? "verliert einen Ast" : f.tree->kind == TreeFall::Snapped ? "bricht" : "kippt", from.x * vs, from.y * vs, from.z * vs,
                  glm::length(from - me) * vs, f.tree->height * vs, f.tree->landing());
        if (f.tree->kind != TreeFall::Limb) treeNoise("tree.creak", from, 1.0f, f.rng.range(0.85f, 1.1f));
        break;
    }
    case Phase::Falling: {
        const TreeFall& tree = *f.tree;
        const float before = f.t;
        f.t += dt;
        if (f.hold) f.t = std::min(f.t, *f.hold);
        const float tall = tree.height * voxelSize_, big = std::clamp(tall / 18.0f, 0.15f, 1.3f);
        if (!f.cracked && f.t >= tree.creak()) {
            f.cracked = true;
            treeNoise(tree.kind == TreeFall::Limb ? "tree.limb" : tree.kind == TreeFall::Snapped ? "tree.crack" : "tree.roots", tree.from, tree.kind == TreeFall::Limb ? 0.8f : 0.6f + 0.5f * big, 1.15f - 0.2f * big);
            scatterChips(tree.from, vec3(4.0f), 0, tree.kind == TreeFall::Snapped ? 14 : 3, 2.5f);
        }
        if (f.t > tree.creak() && f.t < tree.landing() && f.rng.uniform() < dt * 10.0f) { // leaves come off on the way
            dvec3 foot;
            vec3 along;
            tree.axis(f.t, foot, along);
            const float up = tree.kind == TreeFall::Limb ? 0.0f : tree.height * f.rng.range(0.4f, 0.95f);
            scatterChips(foot + dvec3(along * up), vec3(0.6f * tree.crown), 1, 0, 1.0f);
        }
        // Whoever stands below it.
        if (survivalMode() && !f.hurt && f.t > tree.creak() && f.t < tree.landing() + 0.1f && f.t > before) {
            const auto& body = registry_.get<CharacterBody>(player_);
            dvec3 foot;
            vec3 along;
            tree.axis(f.t, foot, along);
            const vec3 d(body.position + dvec3(0.0, 0.6 * body.height, 0.0) - foot);
            if (tree.kind == TreeFall::Limb) {
                if (glm::length(d) < 0.6f * tree.crown + body.halfWidth && tree.speed(f.t) > 2.0f) f.hurt = true, f.pending = f.params.limbHarm;
            } else {
                const float up = std::clamp(glm::dot(d, along), 0.0f, tree.height), v = tree.speed(f.t) * up / std::max(tree.height, 1.0f);
                if (glm::length(d - along * up) < tree.trunk + 1.5 * body.halfWidth && v > 1.5f) f.hurt = true, f.pending = f.params.harm * std::clamp(v / 10.0f, 0.25f, 1.0f);
            }
        }
        if (!f.struck && f.t >= tree.landing()) {
            f.struck = true;
            dvec3 foot;
            vec3 along;
            tree.axis(f.t, foot, along);
            const bool limb = tree.kind == TreeFall::Limb;
            const dvec3 mid = limb ? foot : foot + dvec3(along * (0.65f * tree.height));
            treeNoise(limb ? "tree.rustle" : "tree.crash", mid, limb ? 0.8f : 0.5f + 0.7f * big, 1.2f - 0.3f * big);
            if (limb) scatterChips(mid, vec3(0.7f * tree.crown), 12, 2, 1.5f);
            else
                for (int k = 0; k < 6; ++k) scatterChips(foot + dvec3(along * (tree.height * (0.45f + 0.1f * static_cast<float>(k)))), vec3(0.7f * tree.crown, 5.0f, 0.7f * tree.crown), 14, 2, 3.0f);
        }
        // Lying: the world takes it over, as soon as nobody stands in it.
        const bool away = glm::length(dvec2(me.x - tree.from.x, me.z - tree.from.z)) * vs > 400.0;
        if (!away && (f.hold || f.t < tree.still() || inFallenWood(tree, f.t, registry_.get<CharacterBody>(player_)))) break;
        if (!stormWatch_.loosen(tree.storm, tree.tree, StormBlow::Fallen)) {
            finish();
            break;
        }
        f.version = stormWatch_.state()->version, f.since = 0.0f, f.phase = Phase::Settling;
        break;
    }
    case Phase::Settling:
        if (!shown()) break;
        f.since += dt;
        if ((f.since > 0.25f && world_->sandSettled()) || f.since > 4.0f) finish();
        break;
    }
}

void Game::appendTreeFall(std::vector<VoxelInstance>& out) const {
    const TreeFalls& f = treeFalls_;
    if (f.tree && (f.phase == TreeFalls::Phase::Falling || f.phase == TreeFalls::Phase::Settling)) {
        const TreeFall::Pose p = f.tree->pose(f.t);
        for (size_t i = 0; i < f.tree->parts.size(); ++i)
            out.push_back({renderer_.reservedModels() + static_cast<u32>(i), p.pos, p.rot, static_cast<float>(f.tree->step), 0x7EE000u + static_cast<u32>(i)});
    }
    for (size_t i = 0; i < f.chips.size(); ++i) {
        const TreeFalls::Chip& c = f.chips[i];
        out.push_back({c.model, c.pos, glm::angleAxis(c.turn, c.axis), (c.top < 5.0f ? 0.07f : 0.05f) / voxelSize_ * std::min(c.life, 1.0f), 0x7EE100u + static_cast<u32>(i)});
    }
}

} // namespace game
