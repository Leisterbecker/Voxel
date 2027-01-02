#include "world/StormWatch.hpp"

#include <algorithm>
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
    lane = j.value("lane", lane), laneSeconds = j.value("laneSeconds", laneSeconds), laneSpare = j.value("laneSpare", laneSpare);
    pair("laneWind", laneWind);
    if (j.contains("grow")) grow = j["grow"].get<std::vector<float>>();
    grow.resize(std::min<size_t>(grow.size(), StormBlow::OLDEST - 2));
}

int StormWatchParams::ageAfter(double days) const {
    if (days < wither.x) return 0;
    if (days < wither.y) return 1;
    int age = 2;
    for (const float g : grow) if (days >= g) ++age;
    return age;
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

void StormWatch::room() {
    while (static_cast<int>(blows_.size()) >= params.most) blows_.erase(blows_.begin()), struck_.erase(struck_.begin());
}

void StormWatch::beginLane(const Now& now, float turns, float vs, const Guards& guards) {
    endLane();
    room();
    StormBlow b;
    b.growing = true;
    b.storm = lane_ = LANES + ++lanes_, b.turns = turns < 0.0f ? -1.0f : 1.0f, b.spare = params.laneSpare / vs;
    b.guards = guards ? guards() : nullptr;
    b.track = std::make_shared<std::vector<StormBlow::Knot>>();
    blows_.push_back(std::move(b)), struck_.push_back(now.hours);
    knots_.clear(), laneSteps_ = 0;
}

void StormWatch::enclose(StormBlow& b) {
    dvec2 lo(1e18), hi(-1e18);
    for (const StormBlow::Knot& k : *b.track) lo = glm::min(lo, k.at - static_cast<double>(StormBlow::LANE * k.radius)), hi = glm::max(hi, k.at + static_cast<double>(StormBlow::LANE * k.radius));
    if (b.track->empty()) lo = hi = dvec2(0.0);
    b.center = 0.5 * (lo + hi), b.reach = static_cast<float>(0.5 * glm::length(hi - lo));
}

void StormWatch::endLane() {
    for (StormBlow& b : blows_) if (b.storm == lane_) b.growing = false;
}

bool StormWatch::whirl(float dt, const Funnel& f, const Now& now, float vs, const Guards& guards) {
    shown_ += dt;
    const float force = std::clamp(params.lane * (std::abs(f.speed) - params.laneWind.x) / std::max(params.laneWind.y - params.laneWind.x, 0.1f), 0.0f, 1.0f);
    if (force > 0.02f) {
        const dvec2 at = f.at / static_cast<double>(vs);
        // Another one, or this one was moved by hand.
        if (lane_ && !knots_.empty() && glm::length(at - knots_.back().at) * vs > 60.0 + 4.0 * f.radius) endLane(), lane_ = 0;
        if (!lane_) beginLane(now, f.speed, vs, guards);
        if (knots_.empty() || glm::length(at - knots_.back().at) * vs > 0.4 * f.radius)
            knots_.push_back({at, f.radius / vs, force, now.at / static_cast<double>(vs)}), grown_ = true;
    }
    const bool over = force <= 0.02f;
    bool changed = false;
    if (lane_ && ((grown_ && shown_ >= params.laneSeconds) || over)) {
        for (StormBlow& b : blows_)
            if (b.storm == lane_) b.track = std::make_shared<std::vector<StormBlow::Knot>>(knots_), b.growing = !over, enclose(b), changed = true;
        shown_ = 0.0f, grown_ = false, ++laneSteps_;
        if (changed) publish();
    }
    if (over) lane_ = 0;
    return changed;
}

void StormWatch::drawLane(dvec2 through, float dir, float length, float radius, const Now& now, float vs, const Guards& guards) {
    beginLane(now, 1.0f, vs, guards);
    const dvec2 on(std::cos(dir), std::sin(dir)), side(-on.y, on.x);
    const int n = std::max(static_cast<int>(length / (0.5f * radius)), 2);
    for (int i = 0; i <= n; ++i) {
        const double u = static_cast<double>(i) / n, s = (u - 0.5) * length; // it wavers, but passes through the point
        const float ends = static_cast<float>(std::clamp(8.0 * std::min(u, 1.0 - u), 0.0, 1.0));
        const dvec2 at = through + on * s + side * (1.6 * radius * std::sin(s / (6.0 * radius)));
        knots_.push_back({at / static_cast<double>(vs), radius * (0.9f + 0.1f * std::sin(static_cast<float>(s) / 70.0f)) / vs, ends, now.at / static_cast<double>(vs)});
    }
    blows_.back().track = std::make_shared<std::vector<StormBlow::Knot>>(knots_), blows_.back().growing = false, enclose(blows_.back());
    lane_ = 0, grown_ = false;
    publish();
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
    room();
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
        else if (const auto gale = std::find_if(blows_.rbegin(), blows_.rend(), [](const StormBlow& b) { return !b.track; }); since_ > params.again && force > 0.8f * peak_ && peak_ > 0.0f && gale != blows_.rend()) {
            // Trees that stood in view or too near get their turn once the player has moved on.
            const StormBlow& b = *gale;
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
            const int age = params.ageAfter(days);
            if (age == blows_[i].age) continue;
            blows_[i].age = age, changed = true;
            if (age > 2) blows_[i].built = guards ? guards() : nullptr; // nothing comes up in a hut
        }
    // The forest recovers where nobody sees it: after a jump in time, or while the player is far away.
    for (size_t i = 0; i < blows_.size();) {
        const bool old = (now.hours - struck_[i]) / 24.0 > params.clearDays;
        const double gone = blows_[i].track ? blows_[i].reach * vs + 1500.0 : params.reach; // a lane is out of sight much sooner
        if (old && (jump || glm::length(now.at / static_cast<double>(vs) - blows_[i].center) * vs > gone)) {
            blows_.erase(blows_.begin() + static_cast<std::ptrdiff_t>(i)), struck_.erase(struck_.begin() + static_cast<std::ptrdiff_t>(i)), changed = true;
        } else ++i;
    }
    if (changed) publish();
    return changed;
}

void StormWatch::strike(float force, const Now& now, int age, float vs, const Guards& guards, bool sparing) {
    ++storm_, peak_ = 0.0f;
    blow(std::clamp(force, 0.0f, 1.0f), now, vs, guards, sparing);
    blows_.back().age = std::clamp(age, 0, StormBlow::OLDEST), gale_ = now.hours, fixed_ = age > 0;
    publish();
}

void StormWatch::grown(int age) {
    if (!blows_.empty()) blows_.back().age = std::clamp(age, 0, StormBlow::OLDEST), fixed_ = true, publish();
}

bool StormWatch::loosen(u32 storm, const std::vector<i64vec3>& trees, StormBlow::Phase phase) {
    bool any = false;
    for (const i64vec3& tree : trees) {
        StormBlow* b = nullptr;
        for (StormBlow& k : blows_)
            if (k.storm == storm && (!b || b->looseAt(tree) == StormBlow::Spared)) b = &k; // where it is noted already, else the newest
        if (!b) continue;
        auto loose = b->loose ? std::make_shared<std::unordered_map<u64, StormBlow::Phase>>(*b->loose) : std::make_shared<std::unordered_map<u64, StormBlow::Phase>>();
        (*loose)[StormBlow::looseKey(tree)] = phase;
        b->loose = std::move(loose), any = true;
    }
    if (any) publish();
    return any;
}

void StormWatch::clear() {
    blows_.clear(), struck_.clear(), peak_ = 0.0f, fixed_ = false, storm_ = 0, lanes_ = lane_ = 0, grown_ = false; // the same command throws the same trees again
    publish();
}

} // namespace vox
