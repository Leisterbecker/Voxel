// Jumps to far places without a frozen picture (D-G61), see Journey.hpp.
#include "Journey.hpp"

#include "Game.hpp"
#include "core/Log.hpp"
#include "core/Profiler.hpp"

#include <imgui.h>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <thread>

namespace game {

Destination toPoint(dvec3 position, double lift) {
    return {[position, lift](const WorldGenerator&, const std::atomic<bool>&) { return Landing{position, lift}; }, dvec2(position.x, position.z)};
}

static Landing onGround(const WorldGenerator& gen, dvec2 at, double lift) {
    return {dvec3(at.x, std::max(gen.surfaceAt(at.x, at.y).height, gen.seaLevelVoxels()), at.y), lift};
}

Destination toGround(dvec2 at, double lift) {
    return {[at, lift](const WorldGenerator& gen, const std::atomic<bool>&) { return onGround(gen, at, lift); }, at};
}

Destination toPlace(std::string name, dvec3 from) {
    return {[name = std::move(name), from](const WorldGenerator& gen, const std::atomic<bool>& dropped) {
        const auto lower = [](std::string s) {
            for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            return s;
        };
        const std::string q = lower(name);
        // Circle after circle, the near ones first: far land takes long, and most places are near.
        constexpr double REACH = 20000.0, R = 2000.0, STEP = 2800.0;
        std::vector<dvec2> circles;
        const int n = static_cast<int>(REACH / STEP) + 1;
        for (int i = -n; i <= n; ++i)
            for (int k = -n; k <= n; ++k)
                if (const dvec2 c = dvec2(i, k) * STEP; glm::length(c) < REACH) circles.push_back(c);
        std::sort(circles.begin(), circles.end(), [](dvec2 a, dvec2 b) { return glm::dot(a, a) < glm::dot(b, b); });
        const double m = 1.0 / gen.voxelSize();
        for (const dvec2 c : circles) {
            if (dropped) break;
            const PointOfInterest* best = nullptr;
            const auto away = [&](const PointOfInterest& p) { return glm::length(dvec2(p.position.x - from.x, p.position.z - from.z)); };
            const auto found = gen.pointsOfInterest(from + dvec3(c.x * m, 0.0, c.y * m), R * m);
            for (const auto& p : found)
                if ((lower(p.name).find(q) != std::string::npos || lower(p.kind) == q) && (!best || away(p) < away(*best))) best = &p;
            if (!best) continue;
            Landing l = onGround(gen, dvec2(best->position.x, best->position.z + 6.0 * m), 2.0); // next to the place, not inside its well or tower
            l.name = best->name + " (" + best->kind + ")";
            return l;
        }
        throw std::runtime_error("Kein Ort '" + name + "' im Umkreis von 20 km");
    }};
}

std::vector<PointOfInterest> placesAround(const WorldGenerator& gen, dvec3 at, double radius, const std::atomic<bool>& alive) {
    for (const Hydrology::TileRef& t : gen.hydrology().unbuiltTiles(at.x, at.z, radius + 1000.0 / gen.voxelSize())) {
        if (!alive) return {};
        gen.hydrology().prepare(t);
    }
    return gen.pointsOfInterest(at, radius);
}

constexpr float FIRST = -3e6f; // before everything the place we leave still wants
constexpr double AROUND = 2500.0; // m: so far ask water in sight, fog and springs

// The hydrology tiles side by side instead of one after the other.
void GroundJobs::prepare(const WorldGenerator& gen, dvec2 at, const Ref<Landing>& landing) {
    for (const Hydrology::TileRef& t : gen.hydrology().unbuiltTiles(at.x, at.y, AROUND / gen.voxelSize())) {
        shared_->inFlight++;
        jobs_.submit(FIRST, [s = shared_, t, landing, g = &gen] {
            if (s->alive && !landing->dropped) g->hydrology().prepare(t);
            s->inFlight--;
        }, "Hydrologie");
    }
}

GroundJobs::Ref<Landing> GroundJobs::land(const WorldGenerator& gen, Destination to) {
    auto q = std::make_shared<Query<Landing>>();
    std::erase_if(landings_, [](const auto& l) { return l.expired(); });
    landings_.push_back(q);
    if (to.at) prepare(gen, *to.at, q);
    auto s = shared_;
    s->inFlight++;
    // A thread of its own: the workers may sit in long jobs of the place we leave, and a jump to known land takes no time.
    std::thread([this, q, s, to = std::move(to), g = &gen] {
        prof::setThreadName("Reiseziel");
        const auto gone = [&] { return !s->alive || q->dropped; };
        if (!gone()) {
            try {
                Landing l = to.where(*g, q->dropped);
                const double m = 1.0 / g->voxelSize();
                const dvec3 p = l.position;
                if (!to.at && !gone()) prepare(*g, dvec2(p.x, p.z), q);
                while (!gone()) { // lend a hand
                    const auto left = g->hydrology().unbuiltTiles(p.x, p.z, AROUND * m);
                    if (left.empty()) break;
                    g->hydrology().prepare(left.front());
                }
                // What the first frames there ask for: fog, wind and clouds over the mountains, water in sight, waterfalls, springs.
                for (int i = -1; i <= 1 && !gone(); ++i)
                    for (int k = -1; k <= 1; ++k) g->surfaceAt(p.x + i * 150.0 * m, p.z + k * 150.0 * m);
                if (!to.near && !gone()) l.air = Orography::read(dvec2(p.x, p.z) / m, [g](float* out, dvec2 c, int n, float spacing) { g->broadHeights(out, c, n, spacing); });
                if (!gone()) {
                    g->siteAt(p.x, p.z);
                    g->waterAt(p.x, p.z, p.y);
                    g->waterfallsNear(p, 150.0 * m);
                    g->springsNear(p, 150.0 * m);
                }
                q->value = std::move(l);
            } catch (const std::exception& e) {
                q->error = e.what();
            }
        }
        q->done = true;
        s->inFlight--;
    }).detach(); // stop() waits for inFlight
    return q;
}

void GroundJobs::drop(Ref<Landing>& landing) {
    if (landing) landing->dropped = true;
    landing = {};
}

void GroundJobs::stop() {
    for (const auto& l : landings_)
        if (const auto q = l.lock()) q->dropped = true;
    landings_.clear();
    shared_->alive = false;
    while (shared_->inFlight.load() > 0) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    shared_ = std::make_shared<Shared>();
}

// Scripts and screenshots expect to be there when the command returns.
bool Game::jumpsWait() const { return jumpMode_ >= 0 ? jumpMode_ == 0 : !interactive_; }

void Game::cancelJump() {
    if (jump_.landing) GroundJobs::drop(jump_.landing), jump_ = {};
}

void Game::jump(Destination to, std::function<void()> then) {
    cancelJump();
    jump_ = {};
    jump_.then = std::move(then);
    if (jumpsWait()) {
        if (to.at) world_->prepareGround(dvec3(to.at->x, 0.0, to.at->y));
        const std::atomic<bool> dropped{false};
        return arrive(to.where(*generator_, dropped));
    }
    const dvec3 here = registry_.get<Transform>(player_).position;
    to.near = to.at && glm::length(*to.at - dvec2(here.x, here.z)) * voxelSize_ < 15000.0; // Orography reads on by itself
    jump_.landing = ground_->land(*generator_, std::move(to));
}

void Game::arrive(const Landing& l) {
    auto& tr = registry_.get<Transform>(player_);
    auto& body = registry_.get<CharacterBody>(player_);
    tr.position = l.position + dvec3(0, l.lift / voxelSize_, 0);
    world_->prepareGround(tr.position);
    if (!l.air.h.empty()) orography_.offer(l.air);
    log::info("Teleport to {:.1f}, {:.1f}, {:.1f} m", tr.position.x * voxelSize_, tr.position.y * voxelSize_, tr.position.z * voxelSize_);
    if (!l.name.empty()) log::info("Teleport zu {}", l.name);
    body.position = tr.position;
    body.velocity = dvec3(0);
    registry_.get<PlayerControl>(player_).flying = true;
    const auto then = std::move(jump_.then);
    jump_ = {};
    if (then) then();
}

void Game::updateJump(float dt) {
    if (!jump_.landing) return;
    jump_.waited += dt;
    if (!jump_.landing->done) return;
    const auto l = std::move(jump_.landing);
    if (l->error.empty()) return arrive(l->value);
    log::error("{}", l->error);
    jump_ = {};
}

void Game::drawJump() const {
    if (!jump_.landing || jump_.waited < 0.2f) return; // known land: there before one could read it
    const ImGuiIO& io = ImGui::GetIO();
    const char* text = "Reiseziel wird vorbereitet ...";
    const ImVec2 ts = ImGui::CalcTextSize(text), at((io.DisplaySize.x - ts.x) * 0.5f, io.DisplaySize.y * 0.6f);
    ImDrawList* dl = ImGui::GetForegroundDrawList();
    dl->AddRectFilled(ImVec2(at.x - 12, at.y - 7), ImVec2(at.x + ts.x + 12, at.y + ts.y + 7), IM_COL32(0, 0, 0, 150), 5.0f);
    dl->AddText(at, IM_COL32(255, 255, 255, 240), text);
}

// The places around the player for the map and the debug window. Close ones first after a jump: the wide circle needs land
// that is only worked out for it.
void Game::updatePois(dvec3 at, float dt) {
    if (poiQuery_ && poiQuery_->done) {
        if (poiQuery_->error.empty()) pois_ = std::move(poiQuery_->value);
        poisWide_ = !poiFresh_;
        poiQuery_ = {};
    }
    poiRefresh_ -= dt;
    if (poiQuery_ || poiRefresh_ > 0.0) return;
    const double m = 1.0 / voxelSize_;
    const bool fresh = poiFresh_ = glm::length(at - poiAt_) > 1000.0 * m;
    if (fresh) poisWide_ = false;
    poiAt_ = at;
    poiRefresh_ = fresh ? 0.0 : 2.0;
    poiQuery_ = ground_->ask<std::vector<PointOfInterest>>(*generator_, fresh ? 300.0f : 5000.0f,
        [at, r = (fresh ? 500.0 : 3000.0) * m](const WorldGenerator& g, const std::atomic<bool>& alive) { return placesAround(g, at, r, alive); }, "Orte");
}

} // namespace game
