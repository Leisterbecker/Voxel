#include "world/StormWatch.hpp"

#include <cmath>
#include <nlohmann/json.hpp>

namespace vox {

void StormWatchParams::load(const nlohmann::json& j) {
    const auto pair = [&](const char* k, vec2& v) { if (j.contains(k)) v = vec2(j[k][0].get<float>(), j[k][1].get<float>()); };
    strength = j.value("strength", strength);
    pair("gust", gust), pair("wither", wither), pair("wrack", wrack);
    pauseHours = j.value("pauseHours", pauseHours), step = j.value("step", step);
    everySeconds = j.value("everySeconds", everySeconds), again = j.value("again", again);
    spare = j.value("spare", spare), viewReach = j.value("viewReach", viewReach), viewAngle = j.value("viewAngle", viewAngle);
    reach = j.value("reach", reach), clearDays = j.value("clearDays", clearDays), most = std::max(j.value("most", most), 1);
}

float StormWatchParams::force(float g) const {
    const float t = std::clamp((g - gust.x) / std::max(gust.y - gust.x, 0.1f), 0.0f, 1.0f);
    return std::clamp(strength * t * std::sqrt(t), 0.0f, 1.0f); // the load grows faster than the wind
}

void StormWatch::publish() {
    auto s = std::make_shared<StormDamage>();
    s->version = ++version_, s->blows = blows_;
    state_ = std::move(s);
}

void StormWatch::blow(float force, const Now& now, float vs, const Guards& guards, bool sparing) {
    StormBlow b;
    b.storm = storm_, b.center = now.at / static_cast<double>(vs), b.reach = params.reach / vs, b.force = force;
    const float d = glm::radians(now.windDir);
    b.angle = std::atan2(-std::cos(d), std::sin(d));
    b.eye = b.center, b.view = now.view;
    if (sparing) b.spare = params.spare / vs, b.viewReach = params.viewReach / vs, b.viewCos = std::cos(glm::radians(params.viewAngle));
    b.wrack = std::max(glm::mix(params.wrack.x, params.wrack.y, force), now.seaRise > 0.3f ? now.seaRise + 0.4f : 0.0f);
    b.guards = guards ? guards() : nullptr;
    // The oldest storm makes room, all of it.
    while (static_cast<int>(blows_.size()) >= params.most) blows_.erase(blows_.begin()), struck_.erase(struck_.begin());
    blows_.push_back(std::move(b)), struck_.push_back(now.hours);
    peak_ = std::max(peak_, force), since_ = 0.0f;
}

bool StormWatch::update(float dt, const Now& now, float vs, const Guards& guards) {
    const bool jump = known_ && (now.hours - last_ > 1.5 || now.hours < last_ - 0.01);
    const bool slept = jump && now.hours > last_ && now.hours - last_ < 72.0;
    if (known_ && now.hours < last_) for (double& t : struck_) t = std::min(t, now.hours); // the clock was turned back
    known_ = true, last_ = now.hours;
    since_ += dt;
    bool changed = false;
    float force = params.force(now.gust);
    const float missed = slept ? params.force(now.slept) : 0.0f;
    if (std::max(force, missed) > 0.03f) {
        if (now.hours - gale_ > params.pauseHours) ++storm_, peak_ = 0.0f, since_ = 1e9f;
        gale_ = now.hours;
        if (missed > peak_ + 0.5f * params.step) blow(missed, now, vs, guards, false), changed = true; // nobody was looking
        else if ((force > peak_ + params.step || peak_ == 0.0f) && since_ > params.everySeconds) blow(force, now, vs, guards, true), changed = true;
        else if (since_ > params.again && force > 0.8f * peak_ && peak_ > 0.0f && !blows_.empty()) {
            // Trees that stood in view or too near get their turn once the player has moved on.
            const StormBlow& b = blows_.back();
            const dvec2 here = now.at / static_cast<double>(vs);
            if (glm::length(here - b.eye) * vs > 0.8 * params.spare || glm::dot(b.view, now.view) < 0.3f) blow(peak_, now, vs, guards, true), changed = true;
            else since_ = params.again - 5.0f;
        }
    }
    // Leaves turn brown and drop overnight, not before the eyes.
    const double clock = std::fmod(now.hours, 24.0);
    if (!fixed_ && (jump || clock < 4.5 || clock > 22.5))
        for (size_t i = 0; i < blows_.size(); ++i) {
            const double days = (now.hours - struck_[i]) / 24.0;
            const int age = days >= params.wither.y ? 2 : days >= params.wither.x ? 1 : 0;
            if (age != blows_[i].age) blows_[i].age = age, changed = true;
        }
    // The forest recovers where nobody sees it: after a jump in time, or while the player is far away.
    for (size_t i = 0; i < blows_.size();) {
        const bool old = (now.hours - struck_[i]) / 24.0 > params.clearDays;
        if (old && (jump || glm::length(now.at / static_cast<double>(vs) - blows_[i].center) * vs > params.reach)) {
            blows_.erase(blows_.begin() + static_cast<std::ptrdiff_t>(i)), struck_.erase(struck_.begin() + static_cast<std::ptrdiff_t>(i)), changed = true;
        } else ++i;
    }
    if (changed) publish();
    return changed;
}

void StormWatch::strike(float force, const Now& now, int age, float vs, const Guards& guards, bool sparing) {
    ++storm_, peak_ = 0.0f;
    blow(std::clamp(force, 0.0f, 1.0f), now, vs, guards, sparing);
    blows_.back().age = std::clamp(age, 0, 2), gale_ = now.hours, fixed_ = age > 0;
    publish();
}

bool StormWatch::loosen(u32 storm, const i64vec3& tree, StormBlow::Phase phase) {
    StormBlow* b = nullptr;
    for (StormBlow& k : blows_)
        if (k.storm == storm && (!b || b->looseAt(tree) == StormBlow::Spared)) b = &k; // where it is noted already, else the newest
    if (!b) return false;
    auto loose = b->loose ? std::make_shared<std::unordered_map<u64, StormBlow::Phase>>(*b->loose) : std::make_shared<std::unordered_map<u64, StormBlow::Phase>>();
    (*loose)[StormBlow::looseKey(tree)] = phase;
    b->loose = std::move(loose);
    publish();
    return true;
}

void StormWatch::clear() {
    blows_.clear(), struck_.clear(), peak_ = 0.0f, fixed_ = false, storm_ = 0; // the same command throws the same trees again
    publish();
}

} // namespace vox
