#include "Shrines.hpp"

#include <algorithm>
#include <cmath>

namespace game::player {

const char* linkStateName(LinkState s) {
    switch (s) {
    case LinkState::Open: return "offen";
    case LinkState::NoStone: return "Stein fehlt";
    case LinkState::NotVisited: return "nicht besucht";
    }
    return "";
}

void ShrineNetwork::addSource(const std::string& name, ShrineSource source) {
    removeSource(name);
    sources_.push_back({name, std::move(source)});
    lastQuery_ = dvec3(1e300); // ask the new source at the next update
}

void ShrineNetwork::removeSource(const std::string& name) {
    std::erase_if(sources_, [&](const Source& s) { return s.name == name; });
}

const ShrineNetwork::Shrine* ShrineNetwork::known(const std::string& name) const {
    for (const Shrine& s : shrines_)
        if (s.site.name == name) return &s;
    return nullptr;
}

ShrineNetwork::Shrine* ShrineNetwork::find(const std::string& name) {
    if (name.empty()) return nullptr;
    for (Shrine& s : shrines_)
        if (s.site.name == name) return &s;
    for (const Source& src : sources_)
        if (src.src.byName)
            if (auto site = src.src.byName(name)) return &add(*site);
    return nullptr;
}

ShrineNetwork::Shrine& ShrineNetwork::add(const ShrineSite& site, bool placeholder) {
    for (Shrine& s : shrines_)
        if (s.site.name == site.name) {
            s.site = site; // the world may refine the site; the state stays
            s.sockets.slots.resize(static_cast<size_t>(std::clamp(site.sockets, 0, 3)));
            return s;
        }
    Shrine s;
    s.site = site;
    s.placeholder = placeholder;
    s.sockets.slots.assign(static_cast<size_t>(std::clamp(site.sockets, 0, 3)), ItemStack{});
    shrines_.push_back(std::move(s));
    return shrines_.back();
}

void ShrineNetwork::removePlaceholders() {
    std::erase_if(shrines_, [](const Shrine& s) { return s.placeholder; });
    looseStones_.clear();
}

std::vector<std::string> ShrineNetwork::update(dvec3 feet, bool onFoot, float dt, double voxelSize) {
    std::vector<std::string> woke;
    queryTimer_ -= dt;
    const double moved = glm::length(feet - lastQuery_) * voxelSize;
    if (!sources_.empty() && (queryTimer_ <= 0.0f || moved > queryRadius * 0.25)) {
        queryTimer_ = queryInterval;
        lastQuery_ = feet;
        std::vector<ShrineSite> found;
        for (const Source& src : sources_)
            if (src.src.near) src.src.near(feet, queryRadius / voxelSize, found);
        for (const ShrineSite& s : found) add(s);
    }
    if (!onFoot) return woke;
    const double r = awakenRadius / voxelSize;
    for (Shrine& s : shrines_) {
        if (s.awakened || !s.site.reachable) continue;
        const dvec3 d = feet - s.site.pos;
        if (glm::dot(d, d) < r * r && std::abs(d.y) < r) {
            s.awakened = true;
            woke.push_back(s.site.name);
        }
    }
    return woke;
}

bool ShrineNetwork::awaken(const std::string& name) {
    Shrine* s = find(name);
    if (!s || s->awakened) return false;
    s->awakened = true;
    return true;
}

std::vector<ShrineNetwork::Destination> ShrineNetwork::destinations(const std::string& from) {
    std::vector<Destination> out;
    Shrine* here = find(from);
    if (!here) return out;
    auto put = [&](const std::string& name, LinkState st, const char* via) {
        if (name.empty() || name == from) return;
        for (Destination& d : out)
            if (d.name == name) {
                if (static_cast<int>(st) < static_cast<int>(d.state)) d = {name, st, via}; // the better connection wins
                return;
            }
        out.push_back({name, st, via});
    };
    auto visited = [&](const std::string& name) { // no find(): it may add shrines while we hold `here`
        const Shrine* s = known(name);
        return s && s->awakened;
    };
    // Fixed links, from here and to here (both ways).
    if (!here->site.link.empty())
        put(here->site.link, here->site.primal || visited(here->site.link) ? LinkState::Open : LinkState::NotVisited,
            "feste Verbindung");
    for (const Shrine& s : shrines_)
        if (s.site.link == from) put(s.site.name, s.site.primal || s.awakened ? LinkState::Open : LinkState::NotVisited,
                                     "feste Verbindung");
    // Stones in this shrine's sockets.
    for (const ItemStack& st : here->sockets.slots)
        if (!st.empty()) put(st.tag, visited(st.tag) ? LinkState::Open : LinkState::NotVisited, "Stein hier");
    // Stones for this shrine in other shrines' sockets (a connection carries both ways).
    for (const Shrine& s : shrines_)
        for (const ItemStack& st : s.sockets.slots)
            if (!st.empty() && st.tag == from) put(s.site.name, s.awakened ? LinkState::Open : LinkState::NotVisited, "Stein dort");
    // Awakened shrines without a connection: a stone is missing.
    for (const Shrine& s : shrines_)
        if (s.awakened) put(s.site.name, LinkState::NoStone, "");
    std::stable_sort(out.begin(), out.end(), [](const Destination& a, const Destination& b) {
        return static_cast<int>(a.state) < static_cast<int>(b.state);
    });
    return out;
}

bool ShrineNetwork::canTravel(const std::string& from, const std::string& to) {
    for (const Destination& d : destinations(from))
        if (d.name == to) return d.state == LinkState::Open;
    return false;
}

bool ShrineNetwork::insertStone(const std::string& shrine, Inventory& inv, const ItemLibrary& items,
                                const std::string& target, std::string& why) {
    Shrine* s = find(shrine);
    if (!s) {
        why = "Unbekannter Schrein.";
        return false;
    }
    if (target == shrine) {
        why = "Dieser Stein führt hierher.";
        return false;
    }
    if (inv.count(STONE_ITEM, target) <= 0) {
        why = "Kein passender Stein im Inventar.";
        return false;
    }
    for (const ItemStack& st : s->sockets.slots)
        if (!st.empty() && st.tag == target) {
            why = "Dieser Stein steckt schon.";
            return false;
        }
    for (ItemStack& st : s->sockets.slots)
        if (st.empty()) {
            inv.remove(STONE_ITEM, 1, target);
            st = {STONE_ITEM, 1, target};
            (void)items;
            return true;
        }
    why = "Alle Sockel sind belegt.";
    return false;
}

bool ShrineNetwork::takeStone(const std::string& shrine, int socket, Inventory& inv, const ItemLibrary& items,
                              std::string& why) {
    Shrine* s = find(shrine);
    if (!s || socket < 0 || socket >= static_cast<int>(s->sockets.slots.size()) || s->sockets.slots[socket].empty()) {
        why = "Der Sockel ist leer.";
        return false;
    }
    ItemStack& st = s->sockets.slots[socket];
    if (inv.add(items, st.id, 1, st.tag) > 0) {
        why = "Das Inventar ist voll.";
        return false;
    }
    st = {};
    return true;
}

std::vector<StoneSite> ShrineNetwork::stonesNear(dvec3 center, double radius) const {
    std::vector<StoneSite> all;
    for (const Source& src : sources_)
        if (src.src.stones) src.src.stones(center, radius, all);
    for (const StoneSite& s : looseStones_) {
        const dvec3 d = s.pos - center;
        if (glm::dot(d, d) <= radius * radius) all.push_back(s);
    }
    std::erase_if(all, [&](const StoneSite& s) { return taken_.contains(s.id); });
    return all;
}

std::optional<ShrineNetwork::Bearing> ShrineNetwork::bearing(const std::string& target, dvec3 from, double voxelSize) {
    const Shrine* s = find(target);
    if (!s) return std::nullopt;
    dvec3 d = s->site.pos - from;
    d.y = 0.0;
    Bearing b;
    b.meters = glm::length(d) * voxelSize;
    b.dir = b.meters > 1e-6 ? d / glm::length(d) : dvec3(0, 0, -1);
    // Angle from north (−z) clockwise, eight sectors.
    static const char* names[] = {"N", "NO", "O", "SO", "S", "SW", "W", "NW"};
    const double ang = std::atan2(b.dir.x, -b.dir.z); // 0 = north, +π/2 = east
    const int sector = static_cast<int>(std::floor(ang / (3.14159265358979 / 4.0) + 0.5) + 8) % 8;
    b.compass = names[sector];
    return b;
}

} // namespace game::player
