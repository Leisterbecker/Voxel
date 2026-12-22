#pragma once
// Northern and southern lights (D-W27): how active the aurora is and where its oval lies. The oval is a ring around the
// pole; a strong solar storm widens it towards the equator, so it stands overhead in the far north on most nights and
// shows low above the northern horizon of temperate latitudes only in storms. Drawn in shaders/aurora.glsl.
#include "core/Types.hpp"

#include <nlohmann/json_fwd.hpp>

namespace vox {

struct AuroraSettings {
    // Edges of the oval (degrees). A storm widens it towards the equator, its polar edge hardly moves.
    float quietLatitude = 69.0f, stormLatitude = 54.0f; // edge towards the equator: no activity .. strongest storm
    float polarLatitude = 74.0f;
    float stormDays = 9.0f;                             // mean days between strong storms
    float brightness = 0.15f;                           // radiance scale (scene units; moonlit clouds ~0.01)

    void load(const nlohmann::json& j);
};

struct AuroraState {
    float activity = 0.0f;    // 0..1
    float latitude = 71.0f;   // degrees (absolute) of the oval's middle
    float offsetKm = 0.0f;    // from the observer to the middle of the oval, towards the pole (negative: beyond)
    float halfWidthKm = 190.0f;
    float intensity = 0.0f;   // 0..1, 0 = nothing to see from here
};

// Activity 0..1 at game time `hours`: a pure function of the time. Storms last one or two nights; within a night the
// light swells and fades in pulses of an hour or two (substorms), strongest around midnight.
float auroraActivity(const AuroraSettings& s, double hours);
// State seen from `latitude` (degrees, negative = south); `activity` from auroraActivity or set by hand.
AuroraState auroraAt(const AuroraSettings& s, float activity, float latitude);

} // namespace vox
