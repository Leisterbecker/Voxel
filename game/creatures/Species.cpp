#include "Species.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace game::creatures {

namespace {

constexpr std::array<const char*, static_cast<size_t>(Input::Count)> INPUT_NAMES = {
    "threat", "alarm", "hunger", "fatigue", "daylight", "rain", "temperature", "inWater", "nearWater", "onTree",
    "onGround", "groupDistance", "young", "male", "random", "hour", "nearMud", "wallowNeed", "prey", "predator", "heardAlarm", "season", "rival", "raptor", "carrion"};

constexpr std::array<const char*, 15> ACTION_NAMES = {"idle", "wander", "forage", "alert", "flee",  "rest",
                                                      "call", "follow", "climb", "perch", "wallow", "hunt", "spar", "mob", "dig"};
constexpr std::array<const char*, 8> GAIT_NAMES = {"stand", "walk", "hop", "trot", "run", "fly", "swim", "climb"};

template <size_t N> int indexOf(const std::array<const char*, N>& names, const std::string& s, const char* what) {
    for (size_t i = 0; i < N; ++i)
        if (s == names[i]) return static_cast<int>(i);
    throw std::runtime_error(std::string("creatures.json: unbekannte(r) ") + what + " '" + s + "'");
}

vec2 readVec2(const nlohmann::json& j, const char* key, vec2 def) {
    if (!j.contains(key)) return def;
    const auto& a = j.at(key);
    return {a.at(0).get<float>(), a.at(1).get<float>()};
}

} // namespace

const char* inputName(Input i) { return INPUT_NAMES[static_cast<size_t>(i)]; }
const char* actionTypeName(ActionType t) { return ACTION_NAMES[static_cast<size_t>(t)]; }
const char* ageName(Age a) {
    static const char* names[] = {"baby", "juvenile", "adult"};
    return names[static_cast<size_t>(a)];
}
const char* gaitName(Gait g) { return GAIT_NAMES[static_cast<size_t>(g)]; }

float Curve::operator()(float x) const {
    if (points.empty()) return 1.0f;
    if (x <= points.front().x) return points.front().y;
    for (size_t i = 1; i < points.size(); ++i)
        if (x <= points[i].x) {
            const vec2 a = points[i - 1], b = points[i];
            const float t = (b.x > a.x) ? (x - a.x) / (b.x - a.x) : 1.0f;
            return a.y + (b.y - a.y) * t;
        }
    return points.back().y;
}

float SpeciesDef::speed(Gait g) const {
    const auto it = speeds.find(gaitName(g));
    if (it != speeds.end()) return it->second;
    switch (g) {
    case Gait::Stand: return 0.0f;
    case Gait::Trot: return speed(Gait::Walk) * 2.5f;
    case Gait::Hop: return speed(Gait::Walk);
    case Gait::Swim: return speed(Gait::Walk) * 0.6f;
    case Gait::Climb: return speed(Gait::Walk);
    default: break;
    }
    const auto w = speeds.find("walk");
    return w != speeds.end() ? w->second : 1.0f;
}

float SpeciesDef::turnRate() const {
    const auto it = speeds.find("turn");
    return it != speeds.end() ? it->second : 4.0f;
}

bool matchPattern(const std::string& pattern, const std::string& name) {
    // Iterative wildcard match ('*' only).
    size_t p = 0, n = 0, star = std::string::npos, mark = 0;
    while (n < name.size()) {
        if (p < pattern.size() && pattern[p] == name[n]) {
            ++p;
            ++n;
        } else if (p < pattern.size() && pattern[p] == '*') {
            star = p++;
            mark = n;
        } else if (star != std::string::npos) {
            p = star + 1;
            n = ++mark;
        } else {
            return false;
        }
    }
    while (p < pattern.size() && pattern[p] == '*') ++p;
    return p == pattern.size();
}

bool DietDef::leaps(int species) const { return std::find(leapPrey.begin(), leapPrey.end(), species) != leapPrey.end(); }

int CreatureConfig::find(const std::string& id) const {
    for (size_t i = 0; i < species.size(); ++i)
        if (species[i].id == id) return static_cast<int>(i);
    return -1;
}

CreatureConfig CreatureConfig::fromJson(const nlohmann::json& j) {
    CreatureConfig c;
    if (j.contains("population")) {
        const auto& p = j.at("population");
        auto& s = c.population;
        s.cellSize = p.value("cellSize", s.cellSize);
        s.spawnRadius = p.value("spawnRadius", s.spawnRadius);
        s.despawnRadius = p.value("despawnRadius", s.despawnRadius);
        s.physicsRadius = p.value("physicsRadius", s.physicsRadius);
        s.maxCreatures = p.value("maxCreatures", s.maxCreatures);
        s.spawnChecksPerFrame = p.value("spawnChecksPerFrame", s.spawnChecksPerFrame);
        s.thinkHz = p.value("thinkHz", s.thinkHz);
        s.senseHz = p.value("senseHz", s.senseHz);
    }
    if (j.contains("biomes")) {
        const auto& jb = j.at("biomes");
        c.wooded = jb.value("wooded", std::vector<std::string>{});
        for (const auto& [name, like] : jb.at("like").items())
            for (const auto& [known, w] : like.items()) c.biomeLike[name].emplace_back(known, w.get<float>());
    }
    if (j.contains("materials")) {
        c.trunkPatterns = j.at("materials").value("trunk", std::vector<std::string>{});
        c.foliagePatterns = j.at("materials").value("foliage", std::vector<std::string>{});
        c.flowerPatterns = j.at("materials").value("flowers", std::vector<std::string>{});
        c.anthillPatterns = j.at("materials").value("anthill", std::vector<std::string>{});
        c.moleSoilPatterns = j.at("materials").value("moleSoil", std::vector<std::string>{});
    }
    for (const auto& js : j.at("species")) {
        SpeciesDef s;
        s.id = js.at("id").get<std::string>();
        s.label = js.value("label", s.id);
        s.body = js.at("body").get<std::string>();
        const std::string loc = js.value("locomotion", "walker");
        if (loc == "walker") s.locomotor = Locomotor::Walker;
        else if (loc == "hopper") s.locomotor = Locomotor::Hopper;
        else if (loc == "climber") s.locomotor = Locomotor::Climber;
        else if (loc == "bird") s.locomotor = Locomotor::Bird;
        else if (loc == "swimmer") s.locomotor = Locomotor::Swimmer;
        else if (loc == "fish") s.locomotor = Locomotor::Fish;
        else if (loc == "swarm") s.locomotor = Locomotor::Swarm;
        else throw std::runtime_error("creatures.json: unbekannte Fortbewegung '" + loc + "' bei " + s.id);
        s.modelVoxel = js.value("modelVoxel", s.modelVoxel);
        if (js.contains("collider")) {
            const auto& co = js.at("collider");
            s.colliderWidth = co.value("width", s.colliderWidth);
            s.colliderHeight = co.value("height", s.colliderHeight);
            s.stepHeight = co.value("stepHeight", s.stepHeight);
            s.jumpHeight = co.value("jumpHeight", s.jumpHeight);
        }
        if (js.contains("speeds"))
            for (const auto& [k, v] : js.at("speeds").items()) s.speeds[k] = v.get<float>();
        if (js.contains("habitat")) {
            const auto& h = js.at("habitat");
            if (h.contains("biomes"))
                for (const auto& [k, v] : h.at("biomes").items()) s.biomes[k] = v.get<float>();
            s.village = h.value("village", s.village);
            s.edge = h.value("edge", s.edge);
            s.needsTrees = h.value("needsTrees", s.needsTrees);
            s.pond = h.value("pond", s.pond);
            s.river = h.value("river", s.river);
            s.lake = h.value("lake", s.lake);
            s.sea = h.value("sea", s.sea);
            s.seaTemp = readVec2(h, "seaTemp", s.seaTemp);
            s.tempMean = readVec2(h, "tempMean", s.tempMean);
            s.seaCharacters = h.value("seaCharacters", s.seaCharacters);
            s.farSeen = h.value("farSeen", s.farSeen);
            s.siteChance = h.value("siteChance", s.siteChance);
            s.waterDistance = h.value("waterDistance", s.waterDistance);
            s.cliff = h.value("cliff", s.cliff);
            s.mudDistance = h.value("mudDistance", s.mudDistance);
            if (h.contains("spawnSites")) s.spawnSites = ivec2(h["spawnSites"][0].get<int>(), h["spawnSites"][1].get<int>());
        }
        s.density = js.value("density", s.density);
        if (js.contains("group")) s.group = ivec2(js["group"][0].get<int>(), js["group"][1].get<int>());
        s.scavenges = js.value("scavenges", s.scavenges);
        for (const auto& jh : js.value("herds", nlohmann::json::array())) {
            SpeciesDef::HerdDef h;
            h.id = jh.at("id").get<std::string>();
            h.weight = jh.value("weight", h.weight);
            if (jh.contains("male")) h.male = ivec2(jh["male"][0].get<int>(), jh["male"][1].get<int>());
            if (jh.contains("female")) h.female = ivec2(jh["female"][0].get<int>(), jh["female"][1].get<int>());
            for (const auto& pt : jh.value("season", nlohmann::json::array())) h.season.points.emplace_back(pt.at(0).get<float>(), pt.at(1).get<float>());
            s.herds.push_back(std::move(h));
        }
        s.homeRadius = js.value("homeRadius", s.homeRadius);
        s.perchHeight = readVec2(js, "perchHeight", s.perchHeight);
        s.wingBeat = js.value("wingBeat", s.wingBeat);
        if (js.contains("swim")) {
            const auto& w = js.at("swim");
            s.swims = true;
            s.draft = w.value("draft", s.draft);
            s.swimDepth = w.value("depth", s.swimDepth);
        }
        if (js.contains("wade")) {
            s.wades = true;
            s.wadeDepth = readVec2(js.at("wade"), "depth", s.wadeDepth);
            s.nestSite = js.at("wade").value("nest", s.nestSite);
            s.nestRadius = js.at("wade").value("nestRadius", s.nestRadius);
            if (!s.nestSite.empty() && s.nestSite != "top") throw std::runtime_error("creatures.json: unbekannter Horst '" + s.nestSite + "' bei " + s.id);
        }
        if (js.contains("ledges")) {
            const auto& l = js.at("ledges");
            s.ledges = l.value("places", std::vector<std::string>{});
            s.ledgeRadius = l.value("radius", 150.0f);
            s.ledgeShare = l.value("share", s.ledgeShare);
        }
        s.spawnRadius = js.value("spawnRadius", s.spawnRadius);
        if (js.contains("senses")) {
            const auto& se = js.at("senses");
            s.alertDistance = se.value("alert", s.alertDistance);
            s.fleeDistance = se.value("flee", s.fleeDistance);
            s.hearing = se.value("hearing", s.hearing);
            s.nightVision = se.value("nightVision", s.nightVision);
            s.groupAlarm = se.value("groupAlarm", s.groupAlarm);
            s.heardAlarm = se.value("heardAlarm", s.heardAlarm);
            s.habituate = se.value("habituate", s.habituate);
        }
        if (js.contains("needs")) {
            s.hungerPerMinute = js["needs"].value("hungerPerMinute", s.hungerPerMinute);
            s.fatiguePerMinute = js["needs"].value("fatiguePerMinute", s.fatiguePerMinute);
            s.wallowPerMinute = js["needs"].value("wallowPerMinute", s.wallowPerMinute);
        }
        if (js.contains("sexes"))
            for (const auto& x : js.at("sexes")) s.sexes.push_back({x.at("id"), x.value("label", x.at("id").get<std::string>()), x.value("share", 0.5f)});
        if (s.sexes.empty()) s.sexes.push_back({"female", "Weibchen", 1.0f});
        if (!js.contains("ages")) throw std::runtime_error("creatures.json: " + s.id + " hat keine Altersstufen (\"ages\" mit baby und juvenile)");
        for (const Age age : {Age::Baby, Age::Juvenile}) {
            if (!js.at("ages").contains(ageName(age)))
                throw std::runtime_error("creatures.json: " + s.id + ".ages fehlt \"" + ageName(age) + "\"");
            const auto& y = js.at("ages").at(ageName(age));
            AgeDef& d = s.ages[static_cast<size_t>(age)];
            d.label = y.at("label").get<std::string>();
            d.scale = y.at("scale").get<float>();
            d.chance = y.value("chance", d.chance);
            if (y.contains("count")) d.count = ivec2(y["count"][0].get<int>(), y["count"][1].get<int>());
            d.follows = y.value("follows", d.follows);
            d.nest = y.value("nest", d.nest);
        }
        s.variants = std::max(1, js.value("variants", s.variants));
        if (js.contains("steps")) {
            const auto& st = js.at("steps");
            s.stepsPerCycle = st.value("perCycle", 4);
            s.stepGain = st.value("gain", s.stepGain);
            s.stepPitch = st.value("pitch", s.stepPitch);
            s.stepMinSpeed = st.value("minSpeed", s.stepMinSpeed);
            s.stepRustle = st.value("rustle", s.stepRustle);
        }
        if (js.contains("home")) {
            const auto& h = js.at("home");
            s.home.type = h.at("type").get<std::string>();
            s.home.label = h.value("label", s.home.type);
            s.home.radius = h.value("radius", s.home.radius);
            s.home.near = h.value("near", std::vector<std::string>{});
            s.home.open = h.value("open", s.home.open);
            s.home.hideDistance = h.value("hideDistance", s.home.hideDistance);
            s.home.hide = h.value("hide", s.home.hide);
            s.home.bank = h.value("bank", s.home.bank);
            if (h.contains("site")) s.home.site.parse(h.at("site"));
        }
        if (js.contains("mole")) { // moles (D-C40)
            const auto& h = js.at("mole");
            s.mole.has = true;
            s.mole.dig = h.value("dig", s.mole.dig);
            s.mole.tunnel = h.value("tunnel", s.mole.tunnel);
            s.mole.spacing = readVec2(h, "spacing", s.mole.spacing);
            s.mole.burst = readVec2(h, "burst", s.mole.burst);
            s.mole.pause = readVec2(h, "pause", s.mole.pause);
            s.mole.growth = h.value("growth", s.mole.growth);
            s.mole.show = h.value("show", s.mole.show);
            s.mole.sense = h.value("sense", s.mole.sense);
            s.mole.maxHills = std::clamp(h.value("maxHills", s.mole.maxHills), 1, 64);
            if (h.contains("start")) s.mole.start = ivec2(h["start"][0].get<int>(), h["start"][1].get<int>());
            s.mole.radius = h.value("radius", s.mole.radius);
        }
        if (js.contains("hop")) {
            const auto& h = js.at("hop");
            s.hop.set = true;
            s.hop.length = readVec2(h, "length", s.hop.length);
            s.hop.pause = readVec2(h, "pause", s.hop.pause);
            s.hop.fleeLength = readVec2(h, "fleeLength", s.hop.fleeLength);
            s.hop.fleePause = readVec2(h, "fleePause", s.hop.fleePause);
            s.hop.arc = h.value("arc", s.hop.arc);
            s.hop.maxRise = h.value("maxRise", s.hop.maxRise);
        }
        s.appearance = js.value("appearance", nlohmann::json::object());
        for (const auto& pt : js.value("presence", nlohmann::json::array())) s.presence.points.emplace_back(pt.at(0).get<float>(), pt.at(1).get<float>());
        if (js.contains("school")) {
            const auto& js2 = js.at("school");
            if (js2.contains("size")) s.school.size = ivec2(js2.at("size")[0].get<int>(), js2.at("size")[1].get<int>());
            s.school.fry = js2.value("fry", s.school.fry);
            s.school.radius = js2.value("radius", s.school.radius);
            s.school.depth = readVec2(js2, "depth", s.school.depth);
            s.school.height = readVec2(js2, "height", s.school.height);
            s.school.babyHeight = readVec2(js2, "babyHeight", s.school.height);
            s.school.jitter = js2.value("jitter", s.school.jitter);
            s.school.beat = js2.value("beat", s.school.beat);
            s.school.flowers = js2.value("flowers", s.school.flowers);
            s.school.nest = js2.value("nest", s.school.nest);
            if (!s.school.nest.empty() && s.school.nest != "tree" && s.school.nest != "ground" && s.school.nest != "mound")
                throw std::runtime_error("creatures.json: unbekanntes Nest '" + s.school.nest + "' bei " + s.id);
            s.school.visit = readVec2(js2, "visit", s.school.visit);
            s.school.inNest = readVec2(js2, "inNest", s.school.inNest);
            s.school.babyCrawls = js2.value("babyCrawls", s.school.babyCrawls);
            if (js2.contains("trails")) s.school.trails = ivec2(js2.at("trails")[0].get<int>(), js2.at("trails")[1].get<int>());
            s.school.trailLength = readVec2(js2, "trailLength", s.school.trailLength);
            s.school.drawDistance = js2.value("drawDistance", s.school.drawDistance);
            s.school.breathe = readVec2(js2, "breathe", s.school.breathe);
            s.school.arcTime = js2.value("arcTime", s.school.arcTime);
            s.school.crest = js2.value("crest", s.school.crest);
            s.school.leap = js2.value("leap", s.school.leap);
            s.school.leapHeight = js2.value("leapHeight", s.school.leapHeight);
            s.school.minDepth = js2.value("minDepth", s.school.minDepth);
            s.school.bottom = js2.value("bottom", s.school.bottom);
            s.school.ball = js2.value("ball", s.school.ball);
            if (js2.contains("trips")) s.school.trips = ivec2(js2.at("trips")[0].get<int>(), js2.at("trips")[1].get<int>());
        }
        if (js.contains("pack")) {
            const auto& jp = js.at("pack");
            auto& pk = s.pack;
            pk.has = true;
            pk.cell = jp.value("cell", pk.cell);
            pk.chance = jp.value("chance", pk.chance);
            pk.territory = readVec2(jp, "territory", pk.territory);
            pk.speed = jp.value("speed", pk.speed);
            pk.near = jp.value("near", pk.near);
            pk.far = jp.value("far", pk.far);
            pk.howlRange = jp.value("howlRange", pk.howlRange);
            pk.woods = jp.value("woods", pk.woods);
            pk.howlEvery = readVec2(jp, "howlEvery", pk.howlEvery);
            for (const auto& pt : jp.value("active", nlohmann::json::array())) pk.active.points.emplace_back(pt.at(0).get<float>(), pt.at(1).get<float>());
            for (const auto& pt : jp.value("howl", nlohmann::json::array())) pk.howl.points.emplace_back(pt.at(0).get<float>(), pt.at(1).get<float>());
            if (pk.near >= pk.far) throw std::runtime_error("creatures.json: " + s.id + ".pack: near muss kleiner als far sein");
        }
        if (js.contains("antlerCycle")) {
            const auto& ac = js.at("antlerCycle");
            s.antlers.has = true;
            s.antlers.cast = ac.value("cast", s.antlers.cast);
            s.antlers.grow = ac.value("grow", s.antlers.grow);
            s.antlers.full = ac.value("full", s.antlers.full);
            s.antlers.clean = ac.value("clean", s.antlers.clean);
            s.antlers.spread = ac.value("spread", s.antlers.spread);
        }
        if (js.contains("sounds"))
            for (const auto& [k, v] : js.at("sounds").items()) s.sounds[k] = v.get<std::string>();
        for (const auto& ja : js.at("actions")) {
            ActionDef a;
            a.id = ja.at("id").get<std::string>();
            a.type = static_cast<ActionType>(indexOf(ACTION_NAMES, ja.at("type").get<std::string>(), "Aktion"));
            a.weight = ja.value("weight", a.weight);
            a.duration = readVec2(ja, "duration", a.duration);
            if (ja.contains("gait")) a.gait = static_cast<Gait>(indexOf(GAIT_NAMES, ja.at("gait").get<std::string>(), "Gangart"));
            else if (a.type == ActionType::Idle || a.type == ActionType::Alert || a.type == ActionType::Rest ||
                     a.type == ActionType::Call)
                a.gait = Gait::Stand;
            a.radius = ja.value("radius", a.radius);
            a.distance = ja.value("distance", a.distance);
            a.sound = ja.value("sound", "");
            if (!a.sound.empty() && !s.sounds.contains(a.sound))
                throw std::runtime_error("creatures.json: Aktion " + s.id + "." + a.id + " nennt unbekannten Klang '" + a.sound + "'");
            a.soundChance = ja.value("soundChance", a.soundChance);
            a.interval = readVec2(ja, "interval", a.interval);
            a.perch = ja.value("perch", false);
            a.tree = ja.value("tree", false);
            a.water = ja.value("water", false);
            a.home = ja.value("home", false);
            a.zigzag = ja.value("zigzag", 0.0f);
            a.uphill = ja.value("uphill", false);
            a.warn = ja.value("warn", 0.0f);
            if (const std::string from = ja.value("from", "baby"); from == "juvenile") a.minAge = Age::Juvenile;
            else if (from == "adult") a.minAge = Age::Adult;
            else if (from != "baby") throw std::runtime_error("creatures.json: " + s.id + "." + a.id + ": unbekanntes Alter '" + from + "'");
            if (const std::string to = ja.value("to", "adult"); to == "juvenile") a.maxAge = Age::Juvenile;
            else if (to == "baby") a.maxAge = Age::Baby;
            else if (to != "adult") throw std::runtime_error("creatures.json: " + s.id + "." + a.id + ": unbekanntes Alter '" + to + "'");
            a.crouch = ja.value("crouch", false);
            a.curl = ja.value("curl", false);
            a.lookout = ja.value("lookout", false);
            a.dive = ja.value("dive", false);
            a.slide = ja.value("slide", false);
            a.soar = ja.value("soar", false);
            a.travel = ja.value("travel", false);
            a.nest = ja.value("nest", false);
            a.ascend = readVec2(ja, "ascend", a.ascend);
            a.hover = readVec2(ja, "hover", a.hover);
            a.seaFlight = readVec2(ja, "seaFlight", a.seaFlight);
            for (const auto& jc : ja.value("considerations", nlohmann::json::array())) {
                const Input in = static_cast<Input>(indexOf(INPUT_NAMES, jc.at(0).get<std::string>(), "Eingabe"));
                Curve curve;
                for (const auto& pt : jc.at(1)) curve.points.emplace_back(pt.at(0).get<float>(), pt.at(1).get<float>());
                a.considerations.emplace_back(in, std::move(curve));
            }
            s.actions.push_back(std::move(a));
        }
        c.species.push_back(std::move(s));
    }
    // Diets need all species: prey names -> indices, predators derived per prey species (D-C9).
    for (size_t i = 0; i < c.species.size(); ++i) {
        const auto& js = j.at("species").at(i);
        for (const auto& name : js.value("mobs", std::vector<std::string>{})) {
            const int k = c.find(name);
            if (k < 0) throw std::runtime_error("creatures.json: " + c.species[i].id + ".mobs nennt unbekannte Art '" + name + "'");
            c.species[i].mobs.push_back(k);
        }
        if (!js.contains("diet")) continue;
        const auto& jd = js.at("diet");
        DietDef& d = c.species[i].diet;
        for (const auto& [name, pref] : jd.at("prey").items()) {
            const int k = c.find(name);
            if (k < 0) throw std::runtime_error("creatures.json: " + c.species[i].id + ".diet nennt unbekannte Beute '" + name + "'");
            d.prey.emplace_back(k, pref.get<float>());
            c.species[k].predators.push_back(static_cast<int>(i));
        }
        d.huntRange = jd.value("huntRange", d.huntRange);
        d.pounce = jd.value("pounce", d.pounce);
        d.catchDistance = jd.value("catch", d.catchDistance);
        d.stalk = jd.value("stalk", d.stalk);
        d.rushTime = jd.value("rushTime", d.rushTime);
        d.eatSeconds = jd.value("eat", d.eatSeconds);
        d.satiety = jd.value("satiety", d.satiety);
        d.stealth = jd.value("stealth", d.stealth);
        d.dive = jd.value("dive", d.dive);
        d.plunge = readVec2(jd, "plunge", d.plunge);
        d.plungeCatch = jd.value("plungeCatch", d.plungeCatch);
        d.pack = jd.value("pack", d.pack);
        d.flank = jd.value("flank", d.flank);
        if (jd.contains("overpower"))
            for (const auto& [name, chance] : jd.at("overpower").items()) {
                const int k = c.find(name);
                if (k < 0) throw std::runtime_error("creatures.json: " + c.species[i].id + ".diet.overpower nennt unbekannte Art '" + name + "'");
                d.overpower.emplace_back(k, chance.get<float>());
            }
        if (jd.contains("leap")) {
            const auto& jl = jd.at("leap");
            for (const auto& name : jl.at("prey")) {
                const int k = c.find(name.get<std::string>());
                if (k < 0) throw std::runtime_error("creatures.json: " + c.species[i].id + ".diet.leap nennt unbekannte Beute '" + name.get<std::string>() + "'");
                d.leapPrey.push_back(k);
            }
            d.leapDistance = readVec2(jl, "distance", d.leapDistance);
            d.leapListen = readVec2(jl, "listen", d.leapListen);
            d.leapHeight = jl.value("height", d.leapHeight);
        }
    }
    return c;
}

int SpeciesDef::AntlerCycle::stageAt(float season, float personal) const {
    auto frac = [](float x) { return x - std::floor(x); };
    const float d = frac(season - cast - (personal - 0.5f) * 2.0f * spread); // time since this animal cast its antlers
    if (d < frac(grow - cast)) return 3;
    if (d < frac(full - cast)) return 1;
    if (d < frac(clean - cast)) return 2;
    return 0;
}

} // namespace game::creatures
