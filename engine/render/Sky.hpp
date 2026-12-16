#pragma once
// Sky and celestial lighting derived from the time of day and the weather (AtmosphereState):
// sun and moon positions, the light that reaches the ground (atmospheric transmittance, so low sun turns golden
// and red), wind-driven cloud motion, lightning, and the uniform block for shaders/atmosphere.glsl.
// Physical constants come from assets/atmosphere.json.
#include "core/Types.hpp"
#include "world/Atmosphere.hpp"

#include <nlohmann/json_fwd.hpp>

namespace vox {

// Must match `Atmosphere` in shaders/atmosphere.glsl (std140).
struct AtmosphereUniforms {
    vec4 sunDir;          // xyz: direction towards the sun, w: sun disc angular radius (rad)
    vec4 sunIlluminance;  // rgb: above the atmosphere (scene units), w: sky radiance scale
    vec4 moonDir;         // xyz: direction towards the moon, w: illuminated fraction 0..1
    vec4 moonIlluminance; // rgb: full-moon illuminance, w: moon disc angular radius (rad)
    vec4 rayleigh;        // rgb: scattering (1/m), w: scale height (m)
    vec4 mie;             // x: scattering, y: absorption (1/m, incl. haze turbidity), z: scale height (m), w: g
    vec4 ozone;           // rgb: absorption (1/m), w: layer center altitude (m)
    vec4 planet;          // x: ground radius, y: top radius (m), z: camera altitude (m, >= 1), w: ozone half width
    vec4 haze;            // x: extinction (1/m) at sea level, y: falloff (1/m), z: multiple scattering, w: phase g
    vec4 hazeTint;        // rgb, w: distance (m) up to which the sky is fogged
    vec4 fog;             // x: extinction (1/m), y: top altitude (world m), z: falloff above the top (1/m), w: noise
    vec4 fogTint;         // rgb, w: phase g
    vec4 clouds;          // x: cover, y: density, z: base altitude (m), w: thickness (m)
    vec4 cloudType;       // x: cumulus, y: stratus, z: cirrus, w: time (s)
    vec4 wind;            // xy: accumulated cloud drift (m), z: speed (m/s), w: gustiness
    vec4 weather;         // x: rain, y: snow, z: wetness, w: snow cover
    vec4 storm;           // x: storm, y: lightning flash (0..1), z: star brightness, w: night factor (0 day .. 1 night)
    vec4 airglow;         // rgb: night sky radiance, w: unused
    vec4 starAxis;        // xyz: celestial pole, w: rotation angle (rad)
    vec4 volume;          // x: march steps (0 = off), y: range (m), z: unused, w: time (s)
    vec4 fogBase;         // xy: wind drift of the fog noise (m), z: sun shadow map texel size (m), w: unused
};

struct SkyLight {
    vec3 sunDir{0, 1, 0}, moonDir{0, -1, 0};
    vec3 lightDir{0, 1, 0}; // the light that casts shadows: the sun, or the moon at night
    vec3 lightColor{1.0f};  // its color times intensity at the camera (after the atmosphere, before clouds)
    float day = 1.0f;       // 0 night .. 1 day (lantern, exposure limits)
    bool moonIsLight = false;
};

struct VolumetricSettings {
    int steps = 8;          // samples along the view ray (0 = off, analytic fog only)
    float range = 96.0f;    // meters of the view ray covered by the samples (shadowed); beyond analytic fog
};

class Sky {
public:
    void load(const nlohmann::json& atmosphereJson);
    // Advances cloud drift and lightning.
    void update(float dt, const AtmosphereState& weather);
    SkyLight light(float hour, float cameraAltitude, const AtmosphereState& weather) const;
    AtmosphereUniforms uniforms(float hour, float cameraAltitude, float fogBaseAltitude, float time,
                                const AtmosphereState& weather, const VolumetricSettings& volumetric) const;

    float moonPhase = 0.42f; // 0 new moon, 0.5 full moon (editable in the debug UI)
    float lightning() const { return flash_; }

private:
    // Transmittance from altitude `h` (m) along direction with cosine `mu` to the zenith, through the whole
    // atmosphere (0 if the ray hits the ground).
    vec3 transmittance(float h, float mu, float turbidity) const;
    float turbidity(const AtmosphereState& w) const;

    float groundRadius_ = 6360000.0f, topRadius_ = 6460000.0f;
    vec3 rayleigh_{5.802e-6f, 13.558e-6f, 33.1e-6f};
    float rayleighH_ = 8000.0f;
    float mieScattering_ = 3.996e-6f, mieAbsorption_ = 0.444e-6f, mieH_ = 1200.0f, mieG_ = 0.8f;
    vec3 ozone_{0.65e-6f, 1.881e-6f, 0.085e-6f};
    float ozoneCenter_ = 25000.0f, ozoneWidth_ = 15000.0f;
    float hazeReference_ = 0.0011f;
    vec3 sunIlluminance_{3.5f};
    float sunRadius_ = 0.02f;
    float skyScale_ = 3.0f, multipleScattering_ = 0.6f;
    vec3 moonIlluminance_{0.16f};
    float moonRadius_ = 0.017f;
    float starBrightness_ = 1.0f;
    vec3 airglow_{0.0016f, 0.0022f, 0.0045f};
    float poleElevation_ = 0.87f;

    vec2 cloudDrift_{0.0f};
    vec2 fogDrift_{0.0f};
    float flash_ = 0.0f, flashTimer_ = 0.0f;
    u32 rng_ = 0x9E3779B9u;
};

} // namespace vox
