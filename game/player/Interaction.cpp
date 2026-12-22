#include "Interaction.hpp"

#include "../Components.hpp"
#include "core/Log.hpp"
#include "world/World.hpp"

#include <imgui.h>

#include <algorithm>
#include <cmath>
#include <format>

namespace game::player {

namespace {

// Ray vs box: entry distance (0 if the ray starts inside), or < 0 if missed.
double rayBox(dvec3 ro, dvec3 rd, dvec3 lo, dvec3 hi) {
    double t0 = 0.0, t1 = 1e30;
    for (int a = 0; a < 3; ++a) {
        if (std::abs(rd[a]) < 1e-12) {
            if (ro[a] < lo[a] || ro[a] > hi[a]) return -1.0;
            continue;
        }
        double ta = (lo[a] - ro[a]) / rd[a], tb = (hi[a] - ro[a]) / rd[a];
        if (ta > tb) std::swap(ta, tb);
        t0 = std::max(t0, ta);
        t1 = std::min(t1, tb);
        if (t0 > t1) return -1.0;
    }
    return t0;
}

double distanceToBox(dvec3 p, dvec3 lo, dvec3 hi) { return glm::length(glm::max(glm::max(lo - p, p - hi), dvec3(0.0))); }

} // namespace

void InteractionSystem::addProvider(const std::string& name, UsableProvider provider) {
    removeProvider(name);
    providers_.push_back({name, std::move(provider)});
}

void InteractionSystem::removeProvider(const std::string& name) {
    std::erase_if(providers_, [&](const Provider& p) { return p.name == name; });
}

void InteractionSystem::update(entt::registry& registry, const World& world, dvec3 eye, vec3 forward, float voxelSize) {
    const double vs = voxelSize;
    std::vector<InteractTarget> all;
    for (auto [e, tr, u] : registry.view<Transform, Usable>().each()) {
        if (!u.enabled || !u.onUse) continue;
        InteractTarget t;
        t.label = u.label;
        t.verb = u.verb;
        const dvec3 c = tr.position + dvec3(u.center) / vs;
        t.boxMin = c - dvec3(u.halfExtent) / vs;
        t.boxMax = c + dvec3(u.halfExtent) / vs;
        t.reach = u.reach / vs;
        t.entity = e;
        t.use = [e, &registry](UseContext& ctx) {
            if (!registry.valid(e)) return;
            if (auto* us = registry.try_get<Usable>(e); us && us->onUse) us->onUse(e, ctx);
        };
        all.push_back(std::move(t));
    }
    for (const Provider& p : providers_) p.fn(eye, 10.0 / vs, all);

    // In reach and visible: the line from the eye to the box must not end at a voxel outside the (slightly grown) box.
    candidates_.clear();
    const dvec3 fwd = glm::normalize(dvec3(forward));
    const double cosCone = std::cos(glm::radians(static_cast<double>(coneDeg)));
    int best = -1;
    double bestScore = 1e30;
    for (InteractTarget& t : all) {
        if (distanceToBox(eye, t.boxMin, t.boxMax) > t.reach) continue;
        const dvec3 center = (t.boxMin + t.boxMax) * 0.5;
        const double tHit = rayBox(eye, fwd, t.boxMin, t.boxMax);
        const dvec3 toC = center - eye;
        const double dist = glm::length(toC);
        const double cosA = dist > 1e-9 ? glm::dot(toC / dist, fwd) : 1.0;
        // Line of sight to the aimed point (the hit on the box) or the center.
        const dvec3 aim = tHit >= 0.0 ? eye + fwd * tHit : center;
        const dvec3 d = aim - eye;
        const double len = glm::length(d);
        if (len > 1e-6) {
            if (const auto hit = world.raycast(eye, d / len, len)) {
                const dvec3 hv = dvec3(hit->voxel) + 0.5;
                const dvec3 grow(1.5);
                const bool inside = glm::all(glm::greaterThanEqual(hv, t.boxMin - grow)) && glm::all(glm::lessThanEqual(hv, t.boxMax + grow));
                if (!inside && hit->distance < len - 1.0) continue; // a wall in between
            }
        }
        double score;
        if (tHit >= 0.0) score = tHit;                        // looked at directly: nearest wins
        else if (cosA >= cosCone) score = 1e6 + (1.0 - cosA) * 1e6; // roughly looked at
        else score = -1.0;
        candidates_.push_back(std::move(t));
        if (score >= 0.0 && score < bestScore) {
            bestScore = score;
            best = static_cast<int>(candidates_.size()) - 1;
        }
    }
    target_ = best;
    const InteractTarget* tg = target();
    const bool same = tg && ((tg->entity != entt::null && tg->entity == lastEntity_) || (tg->key != 0 && tg->key == lastKey_));
    if (!same) highlight_ = 0.0f;
    lastEntity_ = tg ? tg->entity : entt::null;
    lastKey_ = tg ? tg->key : 0;
}

bool InteractionSystem::use(UseContext& ctx) {
    const InteractTarget* t = target();
    if (!t || !t->use) return false;
    if (!ctx.notify) ctx.notify = [this](const std::string& s) { notify(s); };
    t->use(ctx);
    return true;
}

void InteractionSystem::notify(const std::string& text, float seconds) {
    log::info("> {}", text);
    messages_.push_back({text, seconds});
    if (messages_.size() > 4) messages_.erase(messages_.begin());
}

void InteractionSystem::draw(const View& v, const std::string& keyName, float dt) {
    const ImGuiIO& io = ImGui::GetIO();
    const float w = io.DisplaySize.x, h = io.DisplaySize.y;
    ImDrawList* dl = ImGui::GetBackgroundDrawList();
    for (Message& m : messages_) m.left -= dt;
    std::erase_if(messages_, [](const Message& m) { return m.left <= 0.0f; });

    auto textCentered = [&](float y, const std::string& s, ImU32 col) {
        const ImVec2 sz = ImGui::CalcTextSize(s.c_str());
        const ImVec2 p((w - sz.x) * 0.5f, y);
        dl->AddRectFilled(ImVec2(p.x - 8, p.y - 4), ImVec2(p.x + sz.x + 8, p.y + sz.y + 4), IM_COL32(0, 0, 0, 140), 4.0f);
        dl->AddText(p, col, s.c_str());
    };
    float y = h * 0.78f;
    for (auto it = messages_.rbegin(); it != messages_.rend(); ++it) {
        const int a = static_cast<int>(255.0f * std::clamp(it->left / 0.5f, 0.0f, 1.0f));
        textCentered(y, it->text, IM_COL32(235, 230, 215, a));
        y -= ImGui::GetTextLineHeight() + 12.0f;
    }

    const InteractTarget* t = target();
    if (!t) return;
    highlight_ = std::min(1.0f, highlight_ + dt / 0.15f);
    // Corner brackets of the box (camera space like Inspector::drawOutlines).
    const float tanHalf = std::tan(glm::radians(v.fovDeg) * 0.5f), aspect = w / std::max(1.0f, h);
    auto toCam = [&](dvec3 p) {
        const vec3 r = vec3(p - v.eye);
        return vec3(glm::dot(r, v.right), glm::dot(r, v.up), glm::dot(r, v.forward));
    };
    auto toScreen = [&](vec3 c) {
        return ImVec2((c.x / (c.z * tanHalf * aspect) + 1.0f) * 0.5f * w, (1.0f - c.y / (c.z * tanHalf)) * 0.5f * h);
    };
    const ImU32 col = IM_COL32(255, 236, 180, static_cast<int>(220 * highlight_));
    const float nearZ = 0.5f;
    auto line = [&](dvec3 a, dvec3 b) {
        vec3 ca = toCam(a), cb = toCam(b);
        if (ca.z < nearZ && cb.z < nearZ) return;
        if (ca.z < nearZ) ca = glm::mix(ca, cb, (nearZ - ca.z) / (cb.z - ca.z));
        if (cb.z < nearZ) cb = glm::mix(cb, ca, (nearZ - cb.z) / (ca.z - cb.z));
        dl->AddLine(toScreen(ca), toScreen(cb), col, 2.0f);
    };
    const dvec3 lo = t->boxMin, hi = t->boxMax, ext = (hi - lo) * 0.25;
    for (int c = 0; c < 8; ++c) {
        const dvec3 p((c & 1) ? hi.x : lo.x, (c & 2) ? hi.y : lo.y, (c & 4) ? hi.z : lo.z);
        const dvec3 s((c & 1) ? -1.0 : 1.0, (c & 2) ? -1.0 : 1.0, (c & 4) ? -1.0 : 1.0);
        line(p, p + dvec3(s.x * ext.x, 0, 0));
        line(p, p + dvec3(0, s.y * ext.y, 0));
        line(p, p + dvec3(0, 0, s.z * ext.z));
    }
    textCentered(h * 0.62f, std::format("[{}] {} {}", keyName, t->label, t->verb),
                 IM_COL32(255, 245, 220, static_cast<int>(255 * highlight_)));
}

} // namespace game::player
