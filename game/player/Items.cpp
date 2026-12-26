#include "Items.hpp"

#include "world/Materials.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace game::player {

namespace {

vec3 hexToLinear(const std::string& hex, const std::string& item) {
    if (hex.size() != 7 || hex[0] != '#') throw std::runtime_error("items.json: " + item + ": Farbe '" + hex + "' ist kein #rrggbb");
    auto ch = [&](int i) {
        const float c = static_cast<float>(std::stoi(hex.substr(1 + 2 * i, 2), nullptr, 16)) / 255.0f;
        return c <= 0.04045f ? c / 12.92f : std::pow((c + 0.055f) / 1.055f, 2.4f);
    };
    return {ch(0), ch(1), ch(2)};
}

vec3 toVec3(const nlohmann::json& j) { return {j.at(0).get<float>(), j.at(1).get<float>(), j.at(2).get<float>()}; }

// One shape: a box (min/max) or a rod from a to b with radius r (or [r at a, r at b]).
struct Shape {
    bool rod = false;
    vec3 a{0}, b{0};
    float ra = 0.0f, rb = 0.0f;
    u16 color = 0;
    bool inside(vec3 p) const {
        if (!rod) return glm::all(glm::greaterThanEqual(p, a)) && glm::all(glm::lessThanEqual(p, b));
        const vec3 ab = b - a;
        const float t = std::clamp(glm::dot(p - a, ab) / std::max(glm::dot(ab, ab), 1e-9f), 0.0f, 1.0f);
        return glm::length(p - (a + ab * t)) <= glm::mix(ra, rb, t);
    }
    vec3 lo() const { return rod ? glm::min(a, b) - vec3(std::max(ra, rb)) : a; }
    vec3 hi() const { return rod ? glm::max(a, b) + vec3(std::max(ra, rb)) : b; }
};

ItemDef parseItem(const nlohmann::json& j) {
    ItemDef it;
    it.id = j.at("id").get<std::string>();
    it.name = j.value("name", it.id);
    it.kind = j.value("kind", it.kind);
    it.voxel = j.value("voxel", it.voxel);
    it.digSpeed = j.value("digSpeed", it.digSpeed);
    it.stack = j.value("stack", (it.kind == "tool" || it.kind == "prop") ? 1 : 64);
    if (j.contains("hold")) it.hold = toVec3(j.at("hold"));
    // Named colors -> palette indices.
    std::vector<std::string> names;
    for (const auto& [name, hex] : j.at("colors").items()) {
        names.push_back(name);
        it.palette.push_back(hexToLinear(hex.get<std::string>(), it.id));
    }
    it.base.assign(it.palette.size(), "vox_default");
    if (j.contains("glow")) // {"flame": "lantern_glow"}: these colors glow like that material
        for (const auto& [name, mat] : j.at("glow").items()) {
            const auto f = std::find(names.begin(), names.end(), name);
            if (f == names.end()) throw std::runtime_error("items.json: " + it.id + ": glow nennt unbekannte Farbe '" + name + "'");
            it.base[1 + (f - names.begin())] = mat.get<std::string>();
        }
    if (j.contains("wear")) {
        const auto& w = j.at("wear");
        it.wear.slot = w.at("slot").get<std::string>();
        if (it.wear.slot != "head" && it.wear.slot != "body" && it.wear.slot != "hands" && it.wear.slot != "feet")
            throw std::runtime_error("items.json: " + it.id + ": wear.slot '" + it.wear.slot + "' (head, body, hands, feet)");
        it.wear.clo = w.value("clo", 0.0f);
        it.wear.waterproof = w.value("waterproof", 0.0f);
        if (w.contains("look"))
            for (const auto& [part, hex] : w.at("look").items()) it.wear.look.emplace_back(part, hexToLinear(hex.get<std::string>(), it.id));
    }
    auto colorIndex = [&](const std::string& n) {
        const auto f = std::find(names.begin(), names.end(), n);
        if (f == names.end()) throw std::runtime_error("items.json: " + it.id + ": unbekannte Farbe '" + n + "'");
        return static_cast<u16>(1 + (f - names.begin()));
    };
    std::vector<Shape> shapes;
    for (const auto& s : j.at("shapes")) {
        Shape sh;
        const std::string cname = s.at("color").get<std::string>();
        sh.color = cname == "none" ? u16(0) : colorIndex(cname); // "none" carves (hollows, openings)
        if (s.contains("box")) {
            sh.a = glm::min(toVec3(s.at("box").at(0)), toVec3(s.at("box").at(1)));
            sh.b = glm::max(toVec3(s.at("box").at(0)), toVec3(s.at("box").at(1)));
        } else if (s.contains("rod")) {
            sh.rod = true;
            sh.a = toVec3(s.at("rod").at(0));
            sh.b = toVec3(s.at("rod").at(1));
            const auto& r = s.at("r");
            sh.ra = r.is_array() ? r.at(0).get<float>() : r.get<float>();
            sh.rb = r.is_array() ? r.at(1).get<float>() : sh.ra;
            // Thinner than half a voxel would vanish.
            sh.ra = std::max(sh.ra, it.voxel * 0.55f);
            sh.rb = std::max(sh.rb, it.voxel * 0.55f);
        } else {
            throw std::runtime_error("items.json: " + it.id + ": Form braucht \"box\" oder \"rod\"");
        }
        shapes.push_back(sh);
    }
    if (shapes.empty()) throw std::runtime_error("items.json: " + it.id + ": keine Formen");
    vec3 lo(1e9f), hi(-1e9f);
    for (const Shape& s : shapes) {
        lo = glm::min(lo, s.lo());
        hi = glm::max(hi, s.hi());
    }
    const ivec3 l = ivec3(glm::floor(lo / it.voxel)), h = ivec3(glm::ceil(hi / it.voxel));
    const ivec3 size = h - l;
    if (glm::any(glm::greaterThan(size, ivec3(64))))
        throw std::runtime_error("items.json: " + it.id + ": groesser als 64 Voxel je Achse (voxel vergroessern)");
    std::vector<MaterialId> dense(static_cast<size_t>(size.x) * size.y * size.z, AIR);
    for (int z = 0; z < size.z; ++z)
        for (int y = 0; y < size.y; ++y)
            for (int x = 0; x < size.x; ++x) {
                const vec3 p = (vec3(l + ivec3(x, y, z)) + 0.5f) * it.voxel;
                u16 c = 0;
                for (const Shape& s : shapes) // later shapes paint over earlier ones
                    if (s.inside(p)) c = s.color;
                dense[x + static_cast<size_t>(y) * size.x + static_cast<size_t>(z) * size.x * size.y] = c;
            }
    it.model = VoxelModel(size, -l, dense);
    return it;
}

} // namespace

void ItemLibrary::load(const nlohmann::json& j) {
    items_.clear();
    for (const auto& e : j.at("items")) items_.push_back(parseItem(e));
}

void ItemLibrary::add(ItemDef item) {
    for (ItemDef& it : items_)
        if (it.id == item.id) {
            it = std::move(item);
            return;
        }
    items_.push_back(std::move(item));
}

const ItemDef* ItemLibrary::find(const std::string& id) const {
    for (const ItemDef& it : items_)
        if (it.id == id) return &it;
    return nullptr;
}

void ItemLibrary::addMaterials(MaterialRegistry& materials, const nlohmann::json& itemsJson) {
    ItemLibrary lib;
    lib.load(itemsJson);
    for (const ItemDef& it : lib.items()) {
        for (size_t i = 1; i < it.palette.size(); ++i) materials.addColorMaterial(it.base[i], it.palette[i]);
        for (const auto& [part, color] : it.wear.look) materials.addColorMaterial("vox_default", color); // on the body (D-P10)
    }
}

VoxelModel ItemLibrary::toMaterials(const ItemDef& it, MaterialRegistry& materials) {
    std::vector<MaterialId> map(it.palette.size(), AIR);
    for (size_t i = 1; i < map.size(); ++i) map[i] = materials.addColorMaterial(it.base[i], it.palette[i]);
    const ivec3 n = it.model.size();
    std::vector<MaterialId> dense(static_cast<size_t>(n.x) * n.y * n.z, AIR);
    for (int z = 0; z < n.z; ++z)
        for (int y = 0; y < n.y; ++y)
            for (int x = 0; x < n.x; ++x)
                dense[x + static_cast<size_t>(y) * n.x + static_cast<size_t>(z) * n.x * n.y] = map[it.model.get(x, y, z)];
    return VoxelModel(n, it.model.anchor(), dense);
}

} // namespace game::player
