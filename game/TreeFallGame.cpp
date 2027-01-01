// A storm throws a tree while the player looks on (D-W59): it groans, leans, falls and strikes the ground. The world first shows
// the gap it leaves, then the piece moves as voxel instances, then the world shows it lying there. Along the lane of a tornado
// several go at once (D-W61); the rest of the lane changes without a show, as before.
#include "Components.hpp"
#include "Game.hpp"
#include "core/Log.hpp"
#include "core/Profiler.hpp"

#include <algorithm>
#include <cmath>
#include <numeric>
#include <nlohmann/json.hpp>

namespace game {

using namespace vox;

static constexpr u32 TREE_SLOTS = 96, CHIP_MODELS = 4;
static constexpr size_t TREE_WORDS = 3u << 20, LANE_WORDS = 2u << 20; // 12 MB, 8 MB each

void TreeFallParams::load(const nlohmann::json& j) {
    strength = j.value("strength", strength);
    if (j.contains("every")) every = vec2(j["every"][0].get<float>(), j["every"][1].get<float>());
    near = j.value("near", near), far = j.value("far", far), harm = j.value("harm", harm), limbHarm = j.value("limbHarm", limbHarm);
    lane = j.value("lane", lane), laneFar = j.value("laneFar", laneFar);
}

void Game::initTreeFalls() {
    for (TreeFalls::Act& a : treeFalls_.acts) {
        if (renderer_.voxelModelCount() + static_cast<int>(TREE_SLOTS + CHIP_MODELS) > Renderer::MAX_INSTANCE_MODELS) return log::warn("Baumsturz: kein Platz fuer Modelle");
        a.words = static_cast<u32>(&a == &treeFalls_.acts[0] ? TREE_WORDS : LANE_WORDS), a.bank = renderer_.reserveVoxelModels(TREE_SLOTS + CHIP_MODELS, a.words);
    }
}

void Game::treeNoise(const char* event, const dvec3& at, float gain, float pitch) {
    const double away = glm::length(at - view_.eye) * static_cast<double>(voxelSize_);
    treeFalls_.noises.push_back({treeFalls_.clock + away / 343.0, event, at, gain, pitch});
}

// Leaves and splinters around a place.
void Game::scatterChips(size_t act, const dvec3& at, vec3 spread, int leaves, int splinters, float force) {
    TreeFalls& f = treeFalls_;
    const u32 first = f.acts[act].bank + TREE_SLOTS;
    const vec3 wind = sky_.wind().at(at * static_cast<double>(voxelSize_));
    if (f.acts[act].leaf == AIR) leaves = 0;
    for (int i = 0; i < leaves + splinters && f.chips.size() < 320; ++i) {
        const bool leaf = i < leaves;
        TreeFalls::Chip c;
        c.pos = at + dvec3(vec3(f.rng.range(-1.0f, 1.0f), f.rng.range(-0.3f, 1.0f), f.rng.range(-1.0f, 1.0f)) * spread);
        c.vel = vec3(f.rng.range(-1.0f, 1.0f), f.rng.range(0.2f, 1.3f), f.rng.range(-1.0f, 1.0f)) * force + wind * 0.2f;
        c.axis = glm::normalize(vec3(f.rng.range(-1.0f, 1.0f), f.rng.range(-1.0f, 1.0f), f.rng.range(0.1f, 1.0f)));
        c.spin = f.rng.range(2.0f, 8.0f), c.turn = f.rng.range(0.0f, 6.0f), c.life = f.rng.range(3.0f, 7.0f);
        c.top = leaf ? f.rng.range(1.0f, 2.2f) : 9.0f;
        c.model = first + (leaf ? static_cast<u32>(f.rng.uniform() * 2.99f) : 3u), c.act = act;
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

    for (size_t i = 0; i < f.acts.size(); ++i) updateTreeAct(i, dt);
}

// Room and season for the search.
WorldGenerator::TreeFallAsk Game::treeFallAsk(const TreeFalls::Act& act, float far) {
    TreeFalls& f = treeFalls_;
    const double vs = voxelSize_;
    WorldGenerator::TreeFallAsk ask;
    ask.player = registry_.get<Transform>(player_).position, ask.view = stormNow().view, ask.near = f.params.near / vs, ask.far = far / vs, ask.seed = static_cast<u64>(++f.count);
    ask.mostWords = act.words - 256, ask.mostParts = TREE_SLOTS, ask.guards = stormGuards(); // the rest is for the chips
    if (const WeatherSim* sim = weather_.simulation(); sim && sim->loaded() && renderer_.leafFall && renderer_.phenologyPhase) // as the world shows its leaves
        ask.foliage = sim->phenology(sim->time(), static_cast<float>(ask.player.y * vs) - climateDatum_).leafCover;
    return ask;
}

// The lane of a tornado has grown: trees that are best to see go one by one instead of all at once (D-W61). True: wait for them
// before the world learns of `want`.
bool Game::seekLaneFalls(const std::shared_ptr<const StormDamage>& have, const std::shared_ptr<const StormDamage>& want) {
    TreeFalls& f = treeFalls_;
    using Phase = TreeFalls::Phase;
    for (size_t i = 1; i < f.acts.size(); ++i) if (f.acts[i].phase == Phase::Seeking) return true;
    if (f.params.strength <= 0.0f || f.params.lane <= 0 || want->blows.empty()) return false;
    const StormBlow& lane = want->blows.back();
    if (!lane.track || f.laneAsked == lane.track) return false;
    const StormBlow* old = nullptr;
    if (have) for (const StormBlow& b : have->blows) if (b.storm == lane.storm) old = &b;
    // Only where the funnel is, not a lane by hand; and not when nothing but its trees changed.
    if (!(lane.growing || (old && old->growing)) || (old && old->growing == lane.growing && old->track->size() == lane.track->size())) return false;
    for (size_t i = 1; i < f.acts.size(); ++i) {
        TreeFalls::Act& act = f.acts[i];
        if (!act.words || act.phase != Phase::Idle || f.chipsOf(i)) continue;
        auto task = std::make_shared<std::packaged_task<std::vector<std::shared_ptr<TreeFall>>()>>([gen = generator_.get(), have, want, ask = treeFallAsk(act, f.params.laneFar), most = f.params.lane] {
            VOX_PROFILE_SCOPE("Baumsturz");
            static const StormDamage NONE;
            return gen->laneTreeFalls(have ? *have : NONE, *want, ask, most);
        });
        act.seeking = task->get_future(), act.phase = Phase::Seeking, f.laneAsked = lane.track;
        jobs_->submit(250.0f, [task] { (*task)(); }, "Baumsturz");
        return true;
    }
    return false;
}

// One falling tree: noises, leaves, whoever stands below it.
void Game::stepTreeFall(size_t act, TreeFalls::Item& item, float dt) {
    TreeFalls& f = treeFalls_;
    const bool gale = act == 0;
    const TreeFall& tree = *item.tree;
    const float before = item.t;
    item.t += dt;
    if (gale && f.hold) item.t = std::min(item.t, *f.hold);
    const float tall = tree.height * voxelSize_, big = std::clamp(tall / 18.0f, 0.15f, 1.3f);
    if (!item.cracked && item.t >= tree.creak()) {
        item.cracked = true;
        treeNoise(tree.kind == TreeFall::Limb ? "tree.limb" : tree.kind == TreeFall::Snapped ? "tree.crack" : "tree.roots", tree.from, tree.kind == TreeFall::Limb ? 0.8f : 0.6f + 0.5f * big, 1.15f - 0.2f * big);
        scatterChips(act, tree.from, vec3(4.0f), 0, tree.kind != TreeFall::Snapped ? 3 : gale ? 14 : 5, 2.5f);
    }
    if (item.t > tree.creak() && item.t < tree.landing() && f.rng.uniform() < dt * (gale ? 10.0f : 4.0f)) { // leaves come off on the way
        dvec3 foot;
        vec3 along;
        tree.axis(item.t, foot, along);
        const float up = tree.kind == TreeFall::Limb ? 0.0f : tree.height * f.rng.range(0.4f, 0.95f);
        scatterChips(act, foot + dvec3(along * up), vec3(0.6f * tree.crown), 1, 0, 1.0f);
    }
    // Whoever stands below it.
    if (survivalMode() && !item.hurt && item.t > tree.creak() && item.t < tree.landing() + 0.1f && item.t > before) {
        const auto& body = registry_.get<CharacterBody>(player_);
        dvec3 foot;
        vec3 along;
        tree.axis(item.t, foot, along);
        const vec3 d(body.position + dvec3(0.0, 0.6 * body.height, 0.0) - foot);
        if (tree.kind == TreeFall::Limb) {
            if (glm::length(d) < 0.6f * tree.crown + body.halfWidth && tree.speed(item.t) > 2.0f) item.hurt = true, f.pending = std::max(f.pending, f.params.limbHarm);
        } else {
            const float up = std::clamp(glm::dot(d, along), 0.0f, tree.height), v = tree.speed(item.t) * up / std::max(tree.height, 1.0f);
            if (glm::length(d - along * up) < tree.trunk + 1.5 * body.halfWidth && v > 1.5f) item.hurt = true, f.pending = std::max(f.pending, f.params.harm * std::clamp(v / 10.0f, 0.25f, 1.0f));
        }
    }
    if (!item.struck && item.t >= tree.landing()) {
        item.struck = true;
        dvec3 foot;
        vec3 along;
        tree.axis(item.t, foot, along);
        const bool limb = tree.kind == TreeFall::Limb;
        const dvec3 mid = limb ? foot : foot + dvec3(along * (0.65f * tree.height));
        treeNoise(limb ? "tree.rustle" : "tree.crash", mid, limb ? 0.8f : 0.5f + 0.7f * big, 1.2f - 0.3f * big);
        if (limb) scatterChips(act, mid, vec3(0.7f * tree.crown), 12, 2, 1.5f);
        else
            for (int k = 0; k < 6; k += gale ? 1 : 3) scatterChips(act, foot + dvec3(along * (tree.height * (0.45f + 0.1f * static_cast<float>(k)))), vec3(0.7f * tree.crown, 5.0f, 0.7f * tree.crown), 14, 2, 3.0f);
    }
}

void Game::updateTreeAct(size_t index, float dt) {
    TreeFalls& f = treeFalls_;
    TreeFalls::Act& act = f.acts[index];
    using Phase = TreeFalls::Phase;
    const bool gale = index == 0;
    const double vs = voxelSize_;
    const dvec3 me = registry_.get<Transform>(player_).position;
    const auto shown = [&] { const auto s = generator_->storm(); return s && s->version >= act.version; };
    const auto loosen = [&](StormBlow::Phase phase) {
        std::vector<i64vec3> trees;
        for (const TreeFalls::Item& i : act.items) trees.push_back(i.tree->tree);
        if (!stormWatch_.loosen(act.items[0].tree->storm, trees, phase)) return false;
        act.version = stormWatch_.state()->version, act.since = 0.0f;
        return true;
    };
    const auto finish = [&] {
        act.phase = Phase::Idle, act.items.clear(), act.models.clear();
        if (!gale) return;
        f.forced = false, f.hold.reset();
        const float force = std::clamp(stormWatch_.params.force(stormNow().gust), 0.0f, 1.0f);
        f.wait = glm::mix(f.params.every.y, f.params.every.x, std::sqrt(force)) * f.rng.range(0.6f, 1.4f) / std::max(f.params.strength, 0.1f);
    };
    switch (act.phase) {
    case Phase::Idle: {
        if (!gale || !act.words || f.chipsOf(index)) break;
        const auto storm = stormWatch_.state();
        if (!f.forced) {
            if (!timeRuns_ || animTime_ >= 0.0f || scripted_ || f.params.strength <= 0.0f || !storm || storm->blows.empty() || stormWatch_.params.force(stormNow().gust) < 0.03f) break;
            if ((f.wait -= dt) > 0.0f) break;
        }
        // The world has to show the blow first.
        if (!storm || storm->blows.empty() || stormPending_.valid() || !generator_->storm() || generator_->storm()->version != storm->version || !world_->sandSettled()) break;
        WorldGenerator::TreeFallAsk ask = treeFallAsk(act, f.params.far);
        ask.mostWords = TREE_WORDS / 2;
        auto task = std::make_shared<std::packaged_task<std::vector<std::shared_ptr<TreeFall>>()>>([gen = generator_.get(), storm, ask] {
            VOX_PROFILE_SCOPE("Baumsturz");
            std::vector<std::shared_ptr<TreeFall>> out;
            if (auto tree = gen->nextTreeFall(*storm, ask)) out.push_back(std::move(tree));
            return out;
        });
        act.seeking = task->get_future(), act.phase = Phase::Seeking;
        jobs_->submit(250.0f, [task] { (*task)(); }, "Baumsturz");
        break;
    }
    case Phase::Seeking: {
        if (act.items.empty()) {
            if (act.seeking.wait_for(std::chrono::seconds(0)) != std::future_status::ready) break;
            const bool still = scripted_ || animTime_ >= 0.0f;
            MaterialId wood = AIR;
            act.leaf = AIR;
            for (std::shared_ptr<TreeFall>& tree : act.seeking.get()) {
                if (act.models.size() + tree->parts.size() > TREE_SLOTS) break;
                TreeFalls::Item item;
                item.model = act.bank + static_cast<u32>(act.models.size());
                act.models.insert(act.models.end(), tree->parts.begin(), tree->parts.end());
                if (act.leaf == AIR) act.leaf = tree->leaf;
                if (wood == AIR) wood = tree->wood;
                tree->prepare(voxelSize_, still || tree->kind == TreeFall::Limb ? vec2(0.0f) : treeWind_.swayOf(dvec3(tree->tree) + 0.5), gale ? 0.0f : f.rng.range(0.5f, 1.0f));
                if (!gale) item.t = -f.rng.range(0.0f, 1.6f); // not all at the same moment
                item.tree = std::move(tree);
                act.items.push_back(std::move(item));
            }
            if (act.items.empty()) {
                if (f.forced && gale) log::info("Baumsturz: hier steht kein Baum, den der Sturm noch faellen wuerde");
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
            while (act.models.size() < TREE_SLOTS) act.models.push_back(bits(ivec3(1), AIR));
            const MaterialId leaf = act.leaf != AIR ? act.leaf : wood;
            act.models.push_back(bits({1, 1, 1}, leaf)), act.models.push_back(bits({2, 1, 1}, leaf)), act.models.push_back(bits({2, 1, 2}, leaf)), act.models.push_back(bits({4, 1, 1}, wood));
        }
        if (!renderer_.setReservedModels(act.bank, act.models)) break;
        act.models.clear();
        if (!loosen(StormBlow::Falling)) {
            finish();
            break;
        }
        act.phase = Phase::Loosening;
        break;
    }
    case Phase::Loosening: {
        if (!shown()) break;
        act.since += dt;
        if (act.since < 8.0f && !std::all_of(act.items.begin(), act.items.end(), [&](const TreeFalls::Item& i) { return world_->stormSettled(i.tree->stand0, i.tree->stand1); })) break;
        act.phase = Phase::Falling;
        if (!gale) {
            log::info("Baumsturz: {} Baeume am Wirbelsturm, der naechste {:.0f} m entfernt", act.items.size(),
                      std::transform_reduce(act.items.begin(), act.items.end(), 1e9, [](double a, double b) { return std::min(a, b); }, [&](const TreeFalls::Item& i) { return glm::length(i.tree->from - me) * vs; }));
            break;
        }
        const TreeFall& tree = *act.items[0].tree;
        const dvec3 from = tree.from;
        log::info("Baumsturz: {} {} bei {:.0f} {:.0f} {:.0f}, {:.0f} m entfernt, {:.0f} m lang, faellt {:.1f} s", structures_->get(tree.structure).id,
                  tree.kind == TreeFall::Limb ? "verliert einen Ast" : tree.kind == TreeFall::Snapped ? "bricht" : "kippt", from.x * vs, from.y * vs, from.z * vs,
                  glm::length(from - me) * vs, tree.height * vs, tree.landing());
        if (tree.kind != TreeFall::Limb) treeNoise("tree.creak", from, 1.0f, f.rng.range(0.85f, 1.1f));
        break;
    }
    case Phase::Falling: {
        for (TreeFalls::Item& i : act.items) stepTreeFall(index, i, dt);
        // Lying: the world takes them over, as soon as nobody stands in one.
        const auto& body = registry_.get<CharacterBody>(player_);
        const bool ready = std::all_of(act.items.begin(), act.items.end(), [&](const TreeFalls::Item& i) {
            if (glm::length(dvec2(me.x - i.tree->from.x, me.z - i.tree->from.z)) * vs > 400.0) return true;
            return !(gale && f.hold) && i.t >= i.tree->still() && !inFallenWood(*i.tree, i.t, body);
        });
        if (!ready) break;
        if (!loosen(StormBlow::Fallen)) {
            finish();
            break;
        }
        act.phase = Phase::Settling;
        break;
    }
    case Phase::Settling:
        if (!shown()) break;
        act.since += dt;
        if ((act.since > 0.25f && std::all_of(act.items.begin(), act.items.end(), [&](const TreeFalls::Item& i) { return world_->stormSettled(i.tree->lie0, i.tree->lie1); })) || act.since > 4.0f) finish();
        break;
    }
}

void Game::appendTreeFall(std::vector<VoxelInstance>& out) const {
    const TreeFalls& f = treeFalls_;
    const auto storm = generator_->storm();
    for (size_t k = 0; k < f.acts.size(); ++k) {
        const TreeFalls::Act& act = f.acts[k];
        // Along a lane they are there as soon as the world begins to open the gaps: many chunks change at once.
        const bool early = k > 0 && act.phase == TreeFalls::Phase::Loosening && storm && storm->version >= act.version;
        if (!early && act.phase != TreeFalls::Phase::Falling && act.phase != TreeFalls::Phase::Settling) continue;
        for (const TreeFalls::Item& item : act.items) {
            const TreeFall::Pose p = item.tree->pose(std::max(item.t, 0.0f));
            for (size_t i = 0; i < item.tree->parts.size(); ++i) {
                const u32 model = item.model + static_cast<u32>(i);
                out.push_back({model, p.pos, p.rot, static_cast<float>(item.tree->step), 0x7EE000u + static_cast<u32>(k) * 128u + model - act.bank, true});
            }
        }
    }
    for (size_t i = 0; i < f.chips.size(); ++i) {
        const TreeFalls::Chip& c = f.chips[i];
        out.push_back({c.model, c.pos, glm::angleAxis(c.turn, c.axis), (c.top < 5.0f ? 0.07f : 0.05f) / voxelSize_ * std::min(c.life, 1.0f), 0x7EE400u + static_cast<u32>(i), true});
    }
}

} // namespace game
