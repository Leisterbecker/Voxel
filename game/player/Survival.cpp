#include "Survival.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>

namespace game::player {

void SurvivalRules::load(const nlohmann::json& j) {
    auto get = [&](const nlohmann::json& o, const char* k, float& v) { v = o.value(k, v); };
    get(j, "health", health);
    get(j, "regen", regen);
    get(j, "regenBelow", regenBelow);
    get(j, "harmFrom", harmFrom);
    get(j, "harmAtOne", harmAtOne);
    get(j, "breath", breath);
    get(j, "breathBack", breathBack);
    get(j, "drown", drown);
    get(j, "fallSafe", fallSafe);
    get(j, "fallPerMs", fallPerMs);
    get(j, "lava", lava);
    get(j, "avalanche", avalanche);
    get(j, "avalancheMost", avalancheMost);
    get(j, "slow", slow);
    get(j, "tire", tire);
    get(j, "shakeFrom", shakeFrom);
    get(j, "shake", shake);
    get(j, "deathFade", deathFade);
    get(j, "wakeFade", wakeFade);
    startKit = j.value("startKit", startKit);
    supplies = j.value("supplies", supplies);
    if (j.contains("campfire")) {
        const auto& c = j.at("campfire");
        fire.wood = c.value("wood", fire.wood);
        fire.build = c.value("build", fire.build);
        fire.feed = c.value("feed", fire.feed);
        get(c, "burnPerWood", fire.burnPerWood);
        get(c, "maxBurn", fire.maxBurn);
        get(c, "heatNear", fire.heatNear);
        get(c, "near", fire.near);
        get(c, "heatFar", fire.heatFar);
        get(c, "far", fire.far);
        get(c, "range", fire.range);
        get(c, "maxHeat", fire.maxHeat);
        get(c, "rainOut", fire.rainOut);
        get(c, "snowShare", fire.snowShare);
        get(c, "dry", fire.dry);
        fire.ember = c.value("ember", fire.ember);
        fire.ash = c.value("ash", fire.ash);
        get(c, "emberRadius", fire.emberRadius);
        fire.model = c.value("model", fire.model);
        fire.flames = c.value("flames", fire.flames);
    }
}

const char* deathText(Harm h) {
    switch (h) {
    case Harm::Cold: return "Du bist erfroren.";
    case Harm::Heat: return "Die Hitze hat dich umgebracht.";
    case Harm::Drowning: return "Du bist ertrunken.";
    case Harm::Fall: return "Du bist zu tief gestürzt.";
    case Harm::Avalanche: return "Eine Lawine hat dich begraben.";
    case Harm::Tree: return "Ein stürzender Baum hat dich erschlagen.";
    case Harm::Lava: return "Du bist in der Lava verbrannt.";
    default: return "Du bist gestorben.";
    }
}

bool updateVitals(Vitals& v, const SurvivalRules& r, const VitalsInput& in, std::string& warn) {
    if (v.health < 0.0f) v.health = r.health;
    if (v.breath < 0.0f) v.breath = r.breath;
    if (v.dying()) return false;
    const float dt = in.dt;
    v.hurt = std::max(0.0f, v.hurt - dt * 1.5f);
    float harm = 0.0f;
    Harm cause = Harm::None;
    auto add = [&](float hp, Harm h) {
        if (hp <= 0.0f) return;
        if (hp > harm) cause = h; // the worst counts as the cause
        harm += hp;
    };
    // Cold and heat: nothing below harmFrom, then rising to harmAtOne HP/s at 1.
    auto ramp = [&](float x) { return r.harmAtOne * std::clamp((x - r.harmFrom) / std::max(1.0f - r.harmFrom, 0.01f), 0.0f, 1.0f); };
    add(ramp(in.cold) * dt, Harm::Cold);
    add(ramp(in.hot) * dt, Harm::Heat);
    // Air: the breath runs out under water, then it drowns.
    if (in.headUnderWater) {
        v.breath = std::max(0.0f, v.breath - dt);
        if (v.breath <= 0.0f) add(r.drown * dt, Harm::Drowning);
    } else {
        v.breath = std::min(r.breath, v.breath + r.breathBack * dt);
    }
    add(in.avalanche, Harm::Avalanche);
    add(in.tree, Harm::Tree);
    if (in.inLava) add(r.lava * dt, Harm::Lava);
    if (in.impact > r.fallSafe) add((in.impact - r.fallSafe) * r.fallPerMs, Harm::Fall);

    if (harm > 0.0f) {
        v.health -= harm;
        v.lastHarm = cause;
        v.hurt = std::min(1.0f, v.hurt + std::max(harm * 0.08f, cause == Harm::Fall ? 0.8f : 0.0f) + dt * 0.6f);
    } else if (in.cold < r.regenBelow && in.hot < r.regenBelow && !in.headUnderWater) {
        v.health = std::min(r.health, v.health + r.regen * dt);
    }

    // Warnings before it harms (and as it gets worse).
    auto level = [](float x) { return x >= 0.75f ? 3 : x >= 0.5f ? 2 : x >= 0.25f ? 1 : 0; };
    const int lc = level(in.cold), lh = level(in.hot);
    static const char* coldText[] = {"", "Dir wird kalt.", "Du frierst – such Wärme!", "Du erfrierst!"};
    static const char* hotText[] = {"", "Dir wird heiß.", "Du überhitzt – such Schatten und Wasser!", "Ein Hitzschlag droht!"};
    if (lc > v.coldWarned) warn = coldText[lc];
    if (lh > v.hotWarned) warn = hotText[lh];
    if (lc < v.coldWarned && in.cold < 0.2f * static_cast<float>(v.coldWarned)) v.coldWarned = lc; // hysteresis
    else v.coldWarned = std::max(v.coldWarned, lc);
    if (lh < v.hotWarned && in.hot < 0.2f * static_cast<float>(v.hotWarned)) v.hotWarned = lh;
    else v.hotWarned = std::max(v.hotWarned, lh);
    if (in.headUnderWater && v.breath < 0.35f * r.breath && !v.breathWarned) {
        warn = "Dir geht die Luft aus!";
        v.breathWarned = true;
    }
    if (v.breath >= r.breath) v.breathWarned = false;

    if (v.health > 0.0f) return false;
    v.health = 0.0f;
    v.cause = cause;
    return true;
}

float walkFactor(const SurvivalRules& r, float cold, float hot) { return 1.0f - r.slow * std::clamp(std::max(cold, hot), 0.0f, 1.0f); }
float staminaFactor(const SurvivalRules& r, float cold, float hot) { return 1.0f - r.tire * std::clamp(std::max(cold, hot), 0.0f, 1.0f); }
float handFactor(const SurvivalRules& r, float shivering) {
    return 1.0f - r.shake * std::clamp((shivering - r.shakeFrom) / std::max(1.0f - r.shakeFrom, 0.01f), 0.0f, 1.0f);
}

int wearSlot(const std::string& name) {
    if (name == "head") return WEAR_HEAD;
    if (name == "body") return WEAR_BODY;
    if (name == "hands") return WEAR_HANDS;
    if (name == "feet") return WEAR_FEET;
    return -1;
}

const char* wearSlotName(int slot) {
    static const char* names[] = {"Kopf", "Körper", "Hände", "Füße"};
    return slot >= 0 && slot < WEAR_COUNT ? names[slot] : "?";
}

ClothingEffect clothingEffect(const Clothing& c, const ItemLibrary& items) {
    ClothingEffect e;
    float dry = 1.0f; // share of the rain that still gets through
    for (const std::string& id : c.worn) {
        const ItemDef* d = id.empty() ? nullptr : items.find(id);
        if (!d) continue;
        e.clo += d->wear.clo;
        dry *= 1.0f - std::clamp(d->wear.waterproof, 0.0f, 1.0f);
    }
    e.waterproof = std::clamp(1.0f - dry, 0.0f, 0.95f);
    return e;
}

FireEvent updateFire(Campfire& f, const SurvivalRules::Fire& r, float dt, float rain, float snow) {
    const float soak = std::clamp((rain + r.snowShare * snow) * f.open, 0.0f, 1.0f);
    if (soak > 0.03f) f.wet = std::min(1.0f, f.wet + dt * soak / std::max(r.rainOut, 1.0f) * (f.lit ? 1.0f : 1.5f));
    else f.wet = std::max(0.0f, f.wet - dt * (f.lit ? 3.0f : 1.0f) / std::max(r.dry, 1.0f)); // a fire dries its place itself
    if (!f.lit) return FireEvent::None;
    f.fuel -= dt;
    if (f.wet >= 1.0f) {
        f.lit = false;
        return FireEvent::RainedOut;
    }
    if (f.fuel <= 0.0f) {
        f.fuel = 0.0f;
        f.lit = false;
        return FireEvent::BurntOut;
    }
    return FireEvent::None;
}

float fireHeat(const SurvivalRules::Fire& r, float meters) {
    if (meters >= r.range) return 0.0f;
    // heatNear at `near`, heatFar at `far`, falling as a power of the distance; fades to 0 at `range`.
    const float k = std::log(std::max(r.heatNear, 0.01f) / std::max(r.heatFar, 0.01f)) / std::log(std::max(r.far / r.near, 1.01f));
    const float heat = r.heatNear * std::pow(r.near / std::max(meters, 0.3f), k);
    const float fade = meters <= r.far ? 1.0f : 1.0f - (meters - r.far) / std::max(r.range - r.far, 0.01f);
    return std::min(heat, r.maxHeat) * std::clamp(fade, 0.0f, 1.0f);
}

} // namespace game::player
