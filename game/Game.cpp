#include "Game.hpp"

#include "core/Log.hpp"
#include "core/Paths.hpp"

#include <SDL3/SDL.h>
#include <imgui.h>
#include <imgui_impl_sdl3.h>
#include <imgui_impl_vulkan.h>
#include <nlohmann/json.hpp>

#include <chrono>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <format>
#include <numbers>
#include <sstream>

namespace game {

namespace {

nlohmann::json loadJson(const std::string& relative) {
    return nlohmann::json::parse(paths::readText(paths::asset(relative)), nullptr, true, /*ignore_comments=*/true);
}

std::vector<double> parseNumbers(const std::string& s) {
    std::vector<double> out;
    std::stringstream ss(s);
    std::string item;
    while (std::getline(ss, item, ',')) out.push_back(std::stod(item));
    return out;
}

vec3 mixColor(vec3 a, vec3 b, float t) { return a + (b - a) * std::clamp(t, 0.0f, 1.0f); }

} // namespace

LaunchOptions LaunchOptions::parse(int argc, char** argv) {
    LaunchOptions o;
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        auto next = [&]() -> std::string {
            if (i + 1 >= argc) throw std::runtime_error("Missing value for " + a);
            return argv[++i];
        };
        if (a == "--screenshot") o.screenshot = next();
        else if (a == "--pos") {
            const auto v = parseNumbers(next());
            if (v.size() == 3) o.position = dvec3(v[0], v[1], v[2]);
        } else if (a == "--look") {
            const auto v = parseNumbers(next());
            if (v.size() == 2) o.look = vec2(static_cast<float>(v[0]), static_cast<float>(v[1]));
        } else if (a == "--hour") o.hour = std::stof(next());
        else if (a == "--fly") o.fly = true;
        else if (a == "--validation") o.validation = true;
        else if (a == "--hidden") o.hidden = true;
        else if (a == "--size") {
            const auto v = parseNumbers(next());
            if (v.size() == 2) {
                o.width = static_cast<int>(v[0]);
                o.height = static_cast<int>(v[1]);
            }
        } else if (a == "--debug-view") o.debugView = std::stoi(next());
        else if (a == "--settings") o.settingsOverride = next();
        else if (a == "--map") o.map = next();
        else if (a == "--map-radius") o.mapRadius = std::stod(next());
        else if (a == "--find-caves") o.findCaves = true;
        else if (a == "--catalog") o.catalog = next();
        else if (a == "--catalog-filter") o.catalogFilter = next();
        else if (a == "--move") {
            const auto v = parseNumbers(next());
            if (v.size() == 3) o.move = dvec3(v[0], v[1], v[2]);
        } else if (a == "--move-frames") o.moveFrames = std::stoi(next());
        else if (a == "--stream-test") o.streamTest = std::stod(next());
        else if (a == "--walk") o.walk = true;
        else if (a == "--features-off") {
            std::stringstream list(next());
            for (std::string f; std::getline(list, f, ',');) {
                if (f == "shadows") o.featuresOff |= FEATURE_SHADOWS;
                else if (f == "ao") o.featuresOff |= FEATURE_AO;
                else if (f == "indirect") o.featuresOff |= FEATURE_SKY_OCCLUSION;
                else if (f == "water") o.featuresOff |= FEATURE_WATER;
                else if (f == "temporal") o.featuresOff |= FEATURE_TEMPORAL;
                else if (f == "exposure") o.featuresOff |= FEATURE_AUTO_EXPOSURE;
                else throw std::runtime_error("Unknown feature: " + f);
            }
        }
        else if (a == "--move-realtime") o.moveRealtime = true;
        else if (a == "--capture-every") o.captureEvery = std::stoi(next());
        else if (a == "--help") {
            std::printf("voxelgame [--pos x,y,z] [--look yaw,pitch] [--hour h] [--fly] [--size w,h]\n"
                        "          [--screenshot file.bmp] [--validation] [--debug-view 0-7]\n"
                        "          [--move vx,vy,vz] [--move-frames n] [--walk] [--move-realtime]\n"
                        "          [--capture-every n] [--stream-test seconds]\n"
                        "          [--features-off shadows,ao,indirect,water,temporal,exposure]\n"
                        "          [--settings override.json] [--map file.bmp [--map-radius m] [--find-caves]]\n"
                        "          [--catalog dir [--catalog-filter id,id]]\n");
            std::exit(0);
        }
    }
    return o;
}

Game::Game(const LaunchOptions& options) : options_(options) {
    nlohmann::json settings = loadJson("settings.json");
    if (!options.settingsOverride.empty())
        settings.merge_patch(nlohmann::json::parse(paths::readText(options.settingsOverride), nullptr, true, true));
    voxelSize_ = settings.value("voxelSize", 0.1f);
    const auto& ws = settings.at("world");
    WorldSettings worldSettings;
    worldSettings.levels = ws.value("levels", 6);
    worldSettings.grid = ivec3(ws.at("grid")[0].get<int>(), ws.at("grid")[1].get<int>(), ws.at("grid")[2].get<int>());
    worldSettings.hysteresis = ws.value("hysteresis", 2);
    const auto& rs = settings.at("renderer");
    RenderSettings renderSettings;
    renderSettings.renderScale = rs.value("renderScale", 1.0f);
    renderSettings.vsync = rs.value("vsync", true);
    renderSettings.validation = options.validation || rs.value("validation", false);
    fovDeg_ = rs.value("fov", 75.0f);
    sunSoftnessDeg_ = rs.value("sunSoftnessDeg", sunSoftnessDeg_);
    indirectStrength_ = rs.value("indirectStrength", indirectStrength_);
    historyFrames_ = rs.value("historyFrames", historyFrames_);
    accumulateFrames_ = rs.value("screenshotAccumulateFrames", accumulateFrames_);
    lodRegions_ = rs.value("lodRegions", lodRegions_);
    taa_ = rs.value("taa", taa_);
    lodBand_ = rs.value("lodBand", lodBand_);
    if (rs.contains("autoExposure")) {
        const auto& ae = rs["autoExposure"];
        exposureParams_ = vec4(ae.value("referenceLuminance", exposureParams_.x), ae.value("strength", exposureParams_.y),
                               ae.value("min", exposureParams_.z), ae.value("max", exposureParams_.w));
    }
    hour_ = options.hour.value_or(settings.value("startHour", 9.5f));
    debugView_ = options.debugView;
    features_ &= ~options.featuresOff;

    materials_.loadFromJson(loadJson("materials.json"));
    structures_.load(loadJson("structures.json"), materials_, worldSettings.levels, voxelSize_);
    generator_ = std::make_unique<WorldGenerator>(loadJson("worldgen.json"), loadJson("biomes.json"), materials_, structures_,
                                                  voxelSize_, worldSettings.levels);
    for (const auto& name : settings.value("buildMaterials", std::vector<std::string>{"stone_brick"}))
        buildMaterials_.push_back(materials_.id(name));

    jobs_ = std::make_unique<JobSystem>(settings.value("workerThreads", 0));
    log::info("Job system: {} worker threads", jobs_->threadCount());

    const auto& win = settings.at("window");
    window_ = std::make_unique<Window>("Voxel", options.width ? options.width : win.value("width", 1600),
                                       options.height ? options.height : win.value("height", 900), options.hidden);
    vk_.init(window_->handle(), renderSettings.validation);
    gpuWorld_.init(vk_, worldSettings, rs.value("brickBudgetMB", 2048), rs.value("chunkRecords", 65536u),
                   rs.value("stagingMB", 64), materials_.gpuData());

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGui::GetIO().IniFilename = nullptr;
    ImGui::StyleColorsDark();
    ImGui::GetStyle().WindowRounding = 4.0f;
    ImGui_ImplSDL3_InitForVulkan(window_->handle());
    renderer_.init(vk_, window_->handle(), gpuWorld_, renderSettings);

    world_ = std::make_unique<World>(worldSettings, *generator_, materials_, *jobs_, gpuWorld_);
    players_ = std::make_unique<PlayerSystem>(PlayerSettings::fromJson(settings.at("player")), voxelSize_);

    // Player entity.
    player_ = registry_.create();
    auto& tr = registry_.emplace<Transform>(player_);
    auto& body = registry_.emplace<CharacterBody>(player_);
    auto& pc = registry_.emplace<PlayerControl>(player_);
    players_->configureBody(body);
    if (options.position) tr.position = *options.position / static_cast<double>(voxelSize_);
    else tr.position = generator_->findSpawn();
    if (options.look) {
        tr.yaw = glm::radians(options.look->x);
        tr.pitch = glm::radians(options.look->y);
    }
    pc.flying = options.fly;
    body.position = tr.position;
    log::info("Spawn at ({:.1f}, {:.1f}, {:.1f}) m", tr.position.x * voxelSize_, tr.position.y * voxelSize_,
              tr.position.z * voxelSize_);
}

Game::~Game() {
    if (vk_.device) vkDeviceWaitIdle(vk_.device);
    world_.reset();
    jobs_.reset();
    renderer_.shutdown();
    ImGui_ImplSDL3_Shutdown();
    ImGui::DestroyContext();
    gpuWorld_.shutdown();
    vk_.shutdown();
}

void Game::teleport(dvec3 voxelPos) {
    auto& tr = registry_.get<Transform>(player_);
    auto& body = registry_.get<CharacterBody>(player_);
    auto& pc = registry_.get<PlayerControl>(player_);
    tr.position = voxelPos + dvec3(0, 2.0 / voxelSize_, 0);
    body.velocity = dvec3(0);
    pc.flying = true;
}

void Game::updateEditing(const Input& in, const dvec3& eye, const vec3& fwd) {
    target_ = world_->raycast(eye, dvec3(fwd), 12.0 / voxelSize_);
    if (in.wheel != 0) brushRadius_ = std::clamp(brushRadius_ + in.wheel, 1.0f, 40.0f);
    for (int i = 0; i < 9 && i < static_cast<int>(buildMaterials_.size()); ++i)
        if (in.keyPressed(static_cast<SDL_Scancode>(SDL_SCANCODE_1 + i))) buildIndex_ = i;
    if (!window_->mouseCaptured() || !target_) return;
    const double now = SDL_GetTicks() / 1000.0;
    const bool dig = in.mouseDown[0], build = in.mouseDown[1];
    if (!(dig || build) || (now < editCooldown_ && !(in.mousePressed[0] || in.mousePressed[1]))) return;
    editCooldown_ = now + 0.12;
    const dvec3 center = dvec3(target_->voxel) + 0.5;
    if (dig) world_->editSphere(center, brushRadius_, AIR);
    else world_->editSphere(center + dvec3(target_->normal) * static_cast<double>(brushRadius_), brushRadius_,
                            buildMaterials_[buildIndex_]);
}

FrameUniforms Game::buildUniforms(const dvec3& eye, const vec3& fwd, float time) {
    const WorldSettings& ws = world_->settings();
    FrameUniforms u{};
    // Render origin aligned to the coarsest chunk size so every level's chunk grid is integral.
    const i64 align = static_cast<i64>(CHUNK_SIZE) << (ws.levels - 1);
    const i64vec3 origin = floorDiv(floorToVoxel(eye), align) * align;
    const dvec3 rel = eye - dvec3(origin);
    const vec3 right = glm::normalize(glm::cross(fwd, vec3(0, 1, 0)));
    const vec3 up = glm::cross(right, fwd);
    const VkExtent2D ext = renderer_.swapchainExtent();
    u.camPos = vec4(vec3(rel), voxelSize_);
    u.camForward = vec4(fwd, std::tan(glm::radians(fovDeg_) * 0.5f));
    u.camRight = vec4(right, static_cast<float>(ext.width) / static_cast<float>(std::max(1u, ext.height)));
    u.camUp = vec4(up, time);

    // Sun path and sky colors from the time of day.
    const float dayAngle = (hour_ - 6.0f) / 12.0f * std::numbers::pi_v<float>;
    const vec3 sun = glm::normalize(vec3(std::cos(dayAngle) * 0.85f, std::sin(dayAngle), 0.35f));
    const float elev = sun.y;
    const float day = std::clamp(elev * 4.0f + 0.2f, 0.0f, 1.0f);
    const float sunset = std::clamp(1.0f - std::abs(elev) * 4.0f, 0.0f, 1.0f);
    vec3 sunColor = mixColor(vec3(1.0f, 0.97f, 0.9f), vec3(1.0f, 0.55f, 0.25f), sunset);
    vec3 zenith = mixColor(vec3(0.015f, 0.02f, 0.05f), vec3(0.22f, 0.42f, 0.85f), day);
    vec3 horizon = mixColor(vec3(0.03f, 0.04f, 0.08f), vec3(0.62f, 0.75f, 0.92f), day);
    horizon = mixColor(horizon, vec3(0.95f, 0.55f, 0.35f), sunset * 0.7f);
    const float sunIntensity = std::clamp(elev * 3.0f + 0.15f, 0.0f, 1.0f) * 3.2f;
    u.sunDir = vec4(elev > -0.1f ? sun : -sun, elev > -0.1f ? sunIntensity : 0.12f);
    u.sunColor = vec4(elev > -0.1f ? sunColor : vec3(0.5f, 0.6f, 1.0f), 0.55f + 0.25f * (1.0f - day));
    u.skyZenith = vec4(zenith, 0.0018f); // w: fog density per meter at sea level (thins with altitude)
    u.skyHorizon = vec4(horizon, 1.0f);

    u.grid = ivec4(ws.grid, ws.levels);
    u.origin = ivec4(static_cast<int>(origin.x), static_cast<int>(origin.y), static_cast<int>(origin.z), 0);
    u32 features = features_;
    const auto& playerTr = registry_.get<Transform>(player_);
    const bool underground = playerTr.position.y < generator_->surfaceAt(playerTr.position.x, playerTr.position.z).height -
                                                       3.0f / voxelSize_;
    // Lantern switches on at night and when the sky is far away (caves).
    if (lanternAuto_ && (day < 0.5f || underground)) features |= FEATURE_LANTERN;
    u.flags = uvec4(features, static_cast<u32>(debugView_), 0, 0);
    if (target_) {
        const dvec3 c = dvec3(target_->voxel) + 0.5 - dvec3(origin);
        u.cursor = vec4(vec3(c), brushRadius_);
    }
    u.lantern = vec4(vec3(1.0f, 0.72f, 0.42f) * 1.9f, 3.0f); // color * intensity, falloff radius in meters
    u.lighting = vec4(glm::radians(sunSoftnessDeg_), indirectStrength_, historyFrames_, 0.0f);
    // Eye adaptation may lift dark scenes only partly at night and underground: night should read as night and
    // caves as dark places lit by the lantern, not as a grey day.
    u.exposureParams = exposureParams_;
    u.exposureParams.w = glm::mix(std::min(1.4f, exposureParams_.w), exposureParams_.w, underground ? 0.0f : day);
    {
        // LOD regions: the largest ellipsoid around the camera that stays inside every level's box, given that a
        // box re-centers only after the camera drifted `hysteresis` chunks (plus one chunk for the camera's
        // position inside its chunk).
        const float marginChunks = static_cast<float>(ws.hysteresis + 1);
        const float rxz = (static_cast<float>(std::min(ws.grid.x, ws.grid.z)) * 0.5f - marginChunks) * CHUNK_SIZE;
        const float ry = std::max(static_cast<float>(ws.grid.y) * 0.5f - marginChunks, 1.0f) * CHUNK_SIZE;
        u.lod = vec4(rxz, rxz / ry, lodRegions_ ? 1.0f : 0.0f, taa_ ? lodBand_ : 0.0f);
    }
    u.taa = vec4(0.0f, 0.0f, taa_ ? 1.0f : 0.0f, 0.1f);
    for (int l = 0; l < ws.levels; ++l) {
        // Box of the grid the GPU actually holds this frame (World's committed box can be ahead of it).
        const GpuWorld::GridBox lv = gpuWorld_.gridBox(l);
        const i64 chunkVoxels = static_cast<i64>(CHUNK_SIZE) << l;
        const i64vec3 originChunk = origin / chunkVoxels; // exact, origin is aligned
        const i64vec3 rel = lv.min - originChunk;
        const i64vec3 mod(floorMod(lv.min.x, static_cast<i64>(ws.grid.x)), floorMod(lv.min.y, static_cast<i64>(ws.grid.y)),
                          floorMod(lv.min.z, static_cast<i64>(ws.grid.z)));
        u.levels[l].gridMinRel = ivec4(ivec3(rel), lv.valid ? 1 : 0);
        u.levels[l].slotOffset = ivec4(ivec3(mod), static_cast<int>(lv.topChunkY - originChunk.y));
    }
    return u;
}

void Game::drawUi(double fps, const dvec3& eye) {
    const auto& tr = registry_.get<Transform>(player_);
    const auto& pc = registry_.get<PlayerControl>(player_);
    const auto& body = registry_.get<CharacterBody>(player_);
    ImGuiIO& io = ImGui::GetIO();

    // Crosshair.
    ImDrawList* fg = ImGui::GetForegroundDrawList();
    const ImVec2 c(io.DisplaySize.x * 0.5f, io.DisplaySize.y * 0.5f);
    fg->AddLine(ImVec2(c.x - 8, c.y), ImVec2(c.x + 8, c.y), IM_COL32(255, 255, 255, 200), 1.5f);
    fg->AddLine(ImVec2(c.x, c.y - 8), ImVec2(c.x, c.y + 8), IM_COL32(255, 255, 255, 200), 1.5f);

    const World::Stats st = world_->stats();
    if (st.committedLevels < world_->settings().levels || !world_->isLoadedAround(tr.position)) {
        const char* msg = "Welt wird generiert ...";
        const ImVec2 ts = ImGui::CalcTextSize(msg);
        fg->AddText(ImVec2(c.x - ts.x * 0.5f, c.y + 40), IM_COL32(255, 255, 255, 230), msg);
    }
    if (!showUi_) return;

    ImGui::SetNextWindowPos(ImVec2(10, 10), ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowBgAlpha(0.75f);
    ImGui::Begin("Debug (F1)", nullptr, ImGuiWindowFlags_AlwaysAutoResize);
    ImGui::Text("%.0f FPS  (%.2f ms)  GPU %.2f ms", fps, 1000.0 / std::max(fps, 1.0), renderer_.gpuFrameMs());
    ImGui::Text("GPU ms: Raymarch %.2f  Indirekt %.2f  Licht-Mittel %.2f  Belichtung %.2f  Composite %.2f  TAA %.2f",
                renderer_.passMs(0), renderer_.passMs(1), renderer_.passMs(2), renderer_.passMs(3), renderer_.passMs(4),
                renderer_.passMs(5));
    const VkExtent2D re = renderer_.renderExtent();
    ImGui::Text("Aufloesung: %ux%u", re.width, re.height);
    const dvec3 m = tr.position * static_cast<double>(voxelSize_);
    ImGui::Text("Position: %.1f / %.1f / %.1f m", m.x, m.y, m.z);
    const auto surf = generator_->surfaceAt(tr.position.x, tr.position.z);
    ImGui::Text("Biom: %s%s", generator_->biomeName(surf.biome).c_str(), surf.inVillage ? " (Dorf)" : "");
    ImGui::Text("Modus: %s%s%s", pc.flying ? "Fliegen" : "Laufen", pc.noclip ? " + Noclip" : "",
                pc.sprinting ? " (Sprint)" : "");
    ImGui::Text("Boden: %s  Wasser: %s", body.onGround ? "ja" : "nein", body.inLiquid ? "ja" : "nein");
    if (ImGui::CollapsingHeader("Welt", ImGuiTreeNodeFlags_DefaultOpen)) {
        ImGui::Text("LOD-Ebenen bereit: %d/%d", st.committedLevels, world_->settings().levels);
        ImGui::Text("Jobs offen: %zu  Chunks GPU: %zu", st.pendingJobs, st.gpuChunks);
        const auto gs = gpuWorld_.stats();
        ImGui::Text("Bricks: %u / %u (%.0f%%)", gs.bricksUsed, gs.bricksCapacity, 100.0 * gs.bricksUsed / gs.bricksCapacity);
        if (st.waitingForGpu > 0)
            ImGui::TextColored(ImVec4(1.0f, 0.6f, 0.3f, 1.0f), "%zu Chunks ohne GPU-Speicher (grob dargestellt)", st.waitingForGpu);
        ImGui::Text("Upload offen: %.1f MB", gs.pendingBytes / 1048576.0);
        if (gs.outOfMemory) ImGui::TextColored(ImVec4(1, 0.4f, 0.3f, 1), "GPU-Speicher voll!");
        ImGui::Text("Bearbeitete Chunks: %zu", st.modifiedChunks);
        std::string per;
        for (int l = 0; l < world_->settings().levels; ++l) per += std::to_string(st.chunks[l]) + " ";
        ImGui::Text("Chunks je Ebene: %s", per.c_str());
    }
    if (ImGui::CollapsingHeader("Grafik", ImGuiTreeNodeFlags_DefaultOpen)) {
        float scale = renderer_.renderScale();
        if (ImGui::SliderFloat("Render-Skalierung", &scale, 0.25f, 1.5f, "%.2f")) renderer_.setRenderScale(scale);
        ImGui::SliderFloat("Sichtfeld", &fovDeg_, 50.0f, 110.0f, "%.0f");
        ImGui::SliderFloat("Uhrzeit", &hour_, 0.0f, 24.0f, "%.1f h");
        ImGui::Checkbox("Zeit laeuft", &timeRuns_);
        auto flag = [&](const char* label, u32 bit) {
            bool v = (features_ & bit) != 0;
            if (ImGui::Checkbox(label, &v)) features_ = v ? (features_ | bit) : (features_ & ~bit);
        };
        flag("Schatten", FEATURE_SHADOWS);
        ImGui::SameLine();
        flag("AO", FEATURE_AO);
        ImGui::SameLine();
        flag("Indirektes Licht", FEATURE_SKY_OCCLUSION);
        ImGui::SameLine();
        flag("Akkumulation", FEATURE_TEMPORAL);
        ImGui::SameLine();
        flag("Auto-Belichtung", FEATURE_AUTO_EXPOSURE);
        flag("Wasser", FEATURE_WATER);
        ImGui::SameLine();
        flag("Laterne", FEATURE_LANTERN);
        ImGui::SameLine();
        ImGui::Checkbox("Laterne auto", &lanternAuto_);
        ImGui::SameLine();
        ImGui::Checkbox("LOD-Ellipsoide", &lodRegions_);
        ImGui::SameLine();
        ImGui::Checkbox("TAA", &taa_);
        ImGui::SliderFloat("LOD-Ueberblendung", &lodBand_, 0.0f, 0.5f, "%.2f");
        ImGui::SliderFloat("Sonnenweichheit", &sunSoftnessDeg_, 0.0f, 5.0f, "%.1f Grad");
        ImGui::SliderFloat("Indirektes Licht", &indirectStrength_, 0.0f, 4.0f, "%.2f");
        ImGui::SliderFloat("Verlauf (Frames)", &historyFrames_, 1.0f, 128.0f, "%.0f");
        ImGui::SliderFloat("Anpassungsstaerke", &exposureParams_.y, 0.0f, 1.0f, "%.2f");
        ImGui::Text("Belichtung %.2f  (Szenenhelligkeit %.3f)", renderer_.exposure(), renderer_.averageLuminance());
        const char* views[] = {"Normal", "Normalen", "LOD-Ebenen", "Schritte", "Sonne+Schatten", "Licht (akkumuliert)", "Umgebungsverdeckung", "Laterne"};
        ImGui::Combo("Ansicht", &debugView_, views, 8);
    }
    if (ImGui::CollapsingHeader("Bauen")) {
        ImGui::SliderFloat("Pinselradius", &brushRadius_, 1.0f, 40.0f, "%.0f Voxel");
        for (int i = 0; i < static_cast<int>(buildMaterials_.size()); ++i) {
            const std::string label = std::to_string(i + 1) + ": " + materials_.get(buildMaterials_[i]).name;
            if (ImGui::RadioButton(label.c_str(), buildIndex_ == i)) buildIndex_ = i;
        }
    }
    if (ImGui::CollapsingHeader("Orte in der Naehe")) {
        for (size_t i = 0; i < pois_.size() && i < 12; ++i) {
            const auto& p = pois_[i];
            const double dist = glm::length(dvec2(p.position.x - tr.position.x, p.position.z - tr.position.z)) * voxelSize_;
            const std::string label = p.name + " (" + std::to_string(static_cast<int>(dist)) + " m)##" + std::to_string(i);
            if (ImGui::Button(label.c_str())) teleport(p.position);
        }
    }
    ImGui::End();

    ImGui::SetNextWindowPos(ImVec2(10, io.DisplaySize.y - 10), ImGuiCond_Always, ImVec2(0, 1));
    ImGui::SetNextWindowBgAlpha(0.45f);
    ImGui::Begin("Hilfe", nullptr,
                 ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoInputs);
    ImGui::TextUnformatted(window_->mouseCaptured()
                               ? "WASD laufen | Shift rennen | Leertaste springen | F / 2x Leertaste fliegen | N Noclip\n"
                                 "Fliegen: Leertaste hoch, C runter, Strg Turbo | Linksklick graben, Rechtsklick bauen\n"
                                 "Mausrad Pinselgroesse | 1-9 Material | F1 Debug | F2 Screenshot | Esc Maus freigeben"
                               : "Klicke ins Fenster, um die Maus zu fangen.");
    ImGui::End();
    (void)eye;
}

int Game::run() {
    using clock = std::chrono::steady_clock;
    auto last = clock::now();
    const auto start = last;
    double fpsAccum = 0;
    int fpsFrames = 0;
    double fps = 0;
    Input input;
    bool screenshotRequested = false;
    int settleFrames = 0;
    int movedFrames = -1; // automated --move: frames moved so far, -1 = not started
    const bool automated = !options_.screenshot.empty();
    if (!automated && !options_.hidden) window_->setMouseCaptured(true);

    for (;;) {
        const auto now = clock::now();
        const float dt = std::chrono::duration<float>(now - last).count();
        last = now;
        const double time = std::chrono::duration<double>(now - start).count();
        fpsAccum += dt;
        fpsFrames++;
        if (fpsAccum > 0.5) {
            fps = fpsFrames / fpsAccum;
            fpsAccum = 0;
            fpsFrames = 0;
        }

        const ImGuiIO& io = ImGui::GetIO();
        if (!window_->poll(input, io.WantCaptureMouse, io.WantCaptureKeyboard)) break;
        if (window_->consumeResized()) renderer_.requestResize();
        if (input.keyPressed(SDL_SCANCODE_ESCAPE)) window_->setMouseCaptured(false);
        if (!window_->mouseCaptured() && input.mousePressed[0] && !io.WantCaptureMouse && !automated) {
            window_->setMouseCaptured(true);
            input.mousePressed[0] = false;
            input.mouseDown[0] = false;
        }
        if (input.keyPressed(SDL_SCANCODE_F1)) showUi_ = !showUi_;
        if (input.keyPressed(SDL_SCANCODE_F2)) {
            const auto stamp = std::chrono::system_clock::now().time_since_epoch().count();
            renderer_.requestScreenshot("screenshot_" + std::to_string(stamp) + ".bmp");
        }
        if (input.keyPressed(SDL_SCANCODE_F3)) debugView_ = (debugView_ + 1) % 8;
        if (timeRuns_) hour_ = std::fmod(hour_ + dt / 60.0f, 24.0f); // one in-game hour per minute

        auto& tr = registry_.get<Transform>(player_);
        auto& body = registry_.get<CharacterBody>(player_);
        auto& pc = registry_.get<PlayerControl>(player_);
        const bool ready = world_->isLoadedAround(tr.position);
        if (automated && options_.move && options_.walk && movedFrames >= 0) {
            // Walking test: hold W (and Shift above walking speed) towards the --move direction, so the player
            // moves with real physics, collisions and step-ups at the real frame rate.
            const dvec3 v = *options_.move;
            tr.yaw = static_cast<float>(std::atan2(v.x, -v.z));
            input.down[SDL_SCANCODE_W] = true;
            input.down[SDL_SCANCODE_LSHIFT] = glm::length(dvec2(v.x, v.z)) > 5.0;
            pc.flying = false;
        }
        players_->update(tr, body, pc, input, window_->mouseCaptured(), *world_, materials_, ready, time, dt);
        if (automated && options_.move && !options_.walk && movedFrames >= 0) {
            // Fly-through streaming tests: fixed 1/30 s steps (deterministic) or the real frame time
            // (--move-realtime, so world generation competes for time as in the game).
            const double step = options_.moveRealtime ? std::min(static_cast<double>(dt), 0.25) : 1.0 / 30.0;
            tr.position += *options_.move * step / static_cast<double>(voxelSize_);
            body.position = tr.position;
            body.velocity = dvec3(0);
            pc.flying = true;
        }
        const dvec3 eye = players_->eyePosition(tr, body);
        const vec3 fwd = players_->forward(tr);
        world_->update(eye);
        updateEditing(input, eye, fwd);

        poiRefresh_ -= dt;
        if (poiRefresh_ <= 0) {
            pois_ = generator_->pointsOfInterest(tr.position, 3000.0 / voxelSize_);
            poiRefresh_ = 2.0;
        }

        ImGui_ImplVulkan_NewFrame();
        ImGui_ImplSDL3_NewFrame();
        ImGui::NewFrame();
        if (!automated) drawUi(fps, eye);
        ImGui::Render();
        renderer_.render([&] { return buildUniforms(eye, fwd, static_cast<float>(time)); });

        if (automated) {
            const World::Stats st = world_->stats();
            const bool done = st.committedLevels == world_->settings().levels && st.pendingJobs == 0 &&
                              gpuWorld_.stats().pendingBytes == 0;
            settleFrames = done ? settleFrames + 1 : 0;
            // Wait for the world, then let the temporal accumulation converge before capturing. With --move,
            // fly for the given number of frames first and capture right away (streaming artifacts stay visible).
            bool capture = settleFrames > 3 + accumulateFrames_;
            if (options_.move) {
                if (movedFrames < 0 && capture) movedFrames = 0;
                capture = movedFrames >= 0 && ++movedFrames > options_.moveFrames;
                if (!capture && movedFrames > 0 && options_.captureEvery > 0 && movedFrames % options_.captureEvery == 0 &&
                    !renderer_.screenshotPending()) {
                    // Frame series for spotting pops: <name>_NNNN.bmp, numbered by moved frames.
                    std::filesystem::path p = options_.screenshot;
                    p.replace_filename(p.stem().string() + std::format("_{:04}", movedFrames) + p.extension().string());
                    const dvec3 m = tr.position * static_cast<double>(voxelSize_);
                    log::info("Series frame {} at ({:.1f}, {:.1f}, {:.1f}) m, t={:.2f} s, exposure {:.2f}, luminance {:.4f}, "
                              "GPU {}",
                              movedFrames, m.x, m.y, m.z, time, renderer_.exposure(), renderer_.averageLuminance(),
                              renderer_.passTimings());
                    renderer_.requestScreenshot(p);
                }
            }
            if (!screenshotRequested && capture) {
                const dvec3 m = tr.position * static_cast<double>(voxelSize_);
                log::info("Capturing at ({:.1f}, {:.1f}, {:.1f}) m, GPU {}", m.x, m.y, m.z, renderer_.passTimings());
                for (int l = 0; l < world_->settings().levels; ++l) {
                    const GpuWorld::GridBox b = gpuWorld_.gridBox(l);
                    const double cm = static_cast<double>(CHUNK_SIZE << l) * voxelSize_;
                    log::info("  level {} box y {:.0f}..{:.0f} m, content top {:.0f} m", l, b.min.y * cm,
                              (b.min.y + world_->settings().grid.y) * cm, b.topChunkY * cm);
                }
                const World::Demand d = world_->gpuDemand();
                size_t records = 0, bricks = 0;
                for (int l = 0; l < world_->settings().levels; ++l) {
                    log::info("  level {}: {} chunk records, {} dense bricks ({:.0f} MB)", l, d.records[l], d.bricks[l],
                              d.bricks[l] / 1024.0);
                    records += d.records[l];
                    bricks += d.bricks[l];
                }
                log::info("  total: {} records, {} bricks ({:.0f} MB), {} chunks waiting for GPU memory", records, bricks,
                          bricks / 1024.0, d.missing);
                renderer_.requestScreenshot(options_.screenshot);
                screenshotRequested = true;
            } else if (screenshotRequested && !renderer_.screenshotPending()) {
                break;
            }
            if (time > 600) {
                log::error("Timed out waiting for the world to load");
                return 1;
            }
        }
    }
    return 0;
}

} // namespace game
