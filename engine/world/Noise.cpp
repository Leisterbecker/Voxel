#include "world/Noise.hpp"

#include <nlohmann/json.hpp>
#include <stdexcept>
#include <string>
#include <vector>

namespace vox {

namespace {

FastNoise::SmartNode<> buildNode(const nlohmann::json& def) {
    if (def.contains("encoded")) {
        auto node = FastNoise::NewFromEncodedNodeTree(def["encoded"].get<std::string>().c_str());
        if (!node) throw std::runtime_error("Invalid encoded FastNoise2 node tree");
        return node;
    }
    const std::string type = def.value("type", "fbm");
    FastNoise::SmartNode<> base = FastNoise::New<FastNoise::OpenSimplex2>();
    FastNoise::SmartNode<> node = base;
    if (type == "fbm" || type == "ridged") {
        FastNoise::SmartNode<FastNoise::Fractal<>> fractal;
        if (type == "fbm") fractal = FastNoise::New<FastNoise::FractalFBm>();
        else fractal = FastNoise::New<FastNoise::FractalRidged>();
        fractal->SetSource(base);
        fractal->SetOctaveCount(def.value("octaves", 4));
        fractal->SetGain(def.value("gain", 0.5f));
        fractal->SetLacunarity(def.value("lacunarity", 2.0f));
        node = fractal;
    } else if (type != "simplex") {
        throw std::runtime_error("Unknown noise type: " + type);
    }
    if (def.contains("warp")) {
        const auto& w = def["warp"];
        auto warp = FastNoise::New<FastNoise::DomainWarpGradient>();
        warp->SetSource(node);
        // Warp amplitude is in noise units: convert meters using the base frequency.
        warp->SetWarpAmplitude(w.value("amplitude", 20.0f) * def.value("frequency", 0.01f));
        warp->SetWarpFrequency(w.value("frequency", 0.01f) / def.value("frequency", 0.01f));
        node = warp;
    }
    return node;
}

} // namespace

NoiseField::NoiseField(const nlohmann::json& def, int seed, float voxelSize) {
    node_ = buildNode(def);
    scale_ = def.value("frequency", 0.01f) * voxelSize;
    seed_ = seed + def.value("seed", 0);
}

void NoiseField::grid2D(float* out, i64 x0, i64 z0, int nx, int nz, int step) const {
    node_->GenUniformGrid2D(out, static_cast<int>(x0 / step), static_cast<int>(z0 / step), nx, nz,
                            scale_ * static_cast<float>(step), seed_);
}

void NoiseField::grid3D(float* out, i64 x0, i64 y0, i64 z0, int n, int step) const {
    node_->GenUniformGrid3D(out, static_cast<int>(x0 / step), static_cast<int>(y0 / step), static_cast<int>(z0 / step),
                            n, n, n, scale_ * static_cast<float>(step), seed_);
}

void NoiseField::positions3D(float* out, int count, const double* x, const double* y, const double* z) const {
    thread_local std::vector<float> xs, ys, zs;
    xs.resize(count);
    ys.resize(count);
    zs.resize(count);
    for (int i = 0; i < count; ++i) {
        xs[i] = static_cast<float>(x[i] * scale_);
        ys[i] = static_cast<float>(y[i] * scale_);
        zs[i] = static_cast<float>(z[i] * scale_);
    }
    node_->GenPositionArray3D(out, count, xs.data(), ys.data(), zs.data(), 0.0f, 0.0f, 0.0f, seed_);
}

float NoiseField::point2D(double x, double z) const {
    return node_->GenSingle2D(static_cast<float>(x * scale_), static_cast<float>(z * scale_), seed_);
}

float NoiseField::point3D(double x, double y, double z) const {
    return node_->GenSingle3D(static_cast<float>(x * scale_), static_cast<float>(y * scale_),
                              static_cast<float>(z * scale_), seed_);
}

} // namespace vox
