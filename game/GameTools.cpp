// Tools for reproducible runs: bookmarks, camera paths, benchmarks and scenes (screenshot series).
#include "Game.hpp"

#include "core/Log.hpp"
#include "core/Paths.hpp"
#include "core/Profiler.hpp"

#include <chrono>
#include <ctime>
#include <fstream>

namespace game {

namespace fs = std::filesystem;

namespace {

std::string quote(const fs::path& p) { return "\"" + p.generic_string() + "\""; }

std::string camCommand(const CameraKey& k) {
    return std::format("cam {:.2f} {:.2f} {:.2f} {:.1f} {:.1f}", k.pos.x, k.pos.y, k.pos.z, k.yaw, k.pitch);
}

std::string nowIso() {
    const std::time_t t = std::time(nullptr);
    char buf[32];
    std::strftime(buf, sizeof(buf), "%Y-%m-%dT%H:%M:%S", std::localtime(&t));
    return buf;
}

} // namespace

CameraKey Game::camera() const {
    const auto& tr = registry_.get<Transform>(player_);
    return {tr.position * static_cast<double>(voxelSize_), glm::degrees(tr.yaw), glm::degrees(tr.pitch)};
}

void Game::setCamera(const CameraKey& k) {
    cancelJump();
    auto& tr = registry_.get<Transform>(player_);
    auto& body = registry_.get<CharacterBody>(player_);
    tr.position = k.pos / static_cast<double>(voxelSize_);
    tr.yaw = glm::radians(k.yaw);
    tr.pitch = glm::radians(k.pitch);
    body.position = tr.position;
    body.velocity = dvec3(0);
    registry_.get<PlayerControl>(player_).flying = true;
}

void Game::goToBookmark(const Bookmark& b) {
    if (jumpsWait()) {
        setCamera(b.camera);
        if (b.hour) hour_ = *b.hour;
        return;
    }
    teleport(b.camera.pos / static_cast<double>(voxelSize_), 0.0, [this, b] {
        setCamera(b.camera);
        if (b.hour) hour_ = *b.hour;
    });
}

void Game::updateSettled() {
    const World::Stats st = world_->stats();
    const auto gs = gpuWorld_.stats();
    // Chunks missing for lack of GPU memory count as loaded only while memory is still full (no progress possible).
    const bool done = st.syncedLevels == world_->settings().levels && st.pendingJobs == 0 && gs.pendingBytes == 0 &&
                      (st.waitingForGpu == 0 || gs.outOfMemory) &&
                      world_->isLoadedAround(registry_.get<Transform>(player_).position) && map_->missingTiles() == 0 && valleyFog_.settled() &&
                      mountainClouds_.settled() && riverFlow_.settled() && (!generator_->movesDunes() || sandPlumes_.settled()) && placeMood_.settled() && surf_.settled() && !stormPending_.valid() && treeFalls_.settled() && !(treeFalls_.forced && !treeFalls_.busy()) && (!stormWatch_.state() || (generator_->storm() && generator_->storm()->version == stormWatch_.state()->version)) && sky_.wind().terrain.settled() &&
                      !jump_.landing && poisWide_ && !portalView_.pending.valid() && (!portalView_.land || portalView_.open <= 0.0f || portalView_.open >= 1.0f) &&
                      (!portalView_.scene || portalView_.scene->settled()) &&
                      farField_.complete() && renderer_.farFieldUploaded() &&
                      !sky_.cloudsRefreshing(); // teleport or jump of the sun: average light and clouds from here on (D-R22)
    settleFrames_ = done ? settleFrames_ + 1 : 0;
}

void Game::updatePlayback(float dt) {
    if (!playback_) return;
    Playback& p = *playback_;
    if (p.loading) {
        // Start once the first key is fully loaded (at least a few frames after placing the camera).
        setCamera(p.path.sample(0.0));
        if (++p.elapsed > 3 && settleFrames_ >= 3) {
            p.loading = false;
            p.elapsed = 0;
            p.chunksAtStart = world_->stats().chunksGenerated;
            p.jobsAtStart = jobs_->categoryStats();
            log::info("Pfad {}: Start, {:.0f} m in {:.1f} s{}", p.name, p.path.length(), p.seconds,
                      p.benchOut.empty() ? "" : " (Benchmark)");
        }
        return;
    }
    if (p.elapsed > 0 && !p.benchOut.empty()) {
        const auto gs = gpuWorld_.stats();
        p.bench.frame(dt * 1000.0, renderer_.gpuLastFrameMs(), world_->stats().pendingJobs,
                      static_cast<double>(gs.bricksUsed) / std::max(1u, gs.bricksCapacity));
        if (const auto last = prof::history(1); !last.empty()) p.bench.profile(last.back());
    }
    p.elapsed += dt;
    const double t = p.elapsed / p.seconds;
    setCamera(p.path.sample(t));
    if (t < 1.0) return;

    if (!p.benchOut.empty()) {
        const VkExtent2D re = renderer_.renderExtent();
        nlohmann::json patches = nlohmann::json::object();
        for (const auto& [k, v] : patches_) patches[k] = v;
        const nlohmann::json context = {
            {"name", p.benchOut.stem().string()},
            {"path", p.name},
            {"pathMeters", std::round(p.path.length())},
            {"date", nowIso()},
            {"device", renderer_.deviceName()},
#ifdef NDEBUG
            {"build", "Release"},
#else
            {"build", "Debug"},
#endif
            {"resolution", {re.width, re.height}},
            {"renderScale", renderer_.renderScale()},
            {"levels", worldSettings_.levels},
            {"grid", {worldSettings_.grid.x, worldSettings_.grid.y, worldSettings_.grid.z}},
            {"voxelSize", voxelSize_},
            {"seed", generator_->seed()},
            {"patches", patches},
        };
        nlohmann::json r = p.bench.result(context, world_->stats().chunksGenerated - p.chunksAtStart);
        // Jobs during the run: count and mean execution time per category (chunk generation per LOD level).
        nlohmann::json jobs = nlohmann::json::object();
        for (const auto& c : jobs_->categoryStats()) {
            double count = static_cast<double>(c.completed), total = c.totalMs;
            for (const auto& s : p.jobsAtStart)
                if (std::string(s.name) == c.name) count -= static_cast<double>(s.completed), total -= s.totalMs;
            if (count > 0) jobs[c.name] = {{"count", count}, {"avgMs", std::round(total / count * 1000.0) / 1000.0}};
        }
        r["jobs"] = jobs;
        std::error_code ec;
        if (p.benchOut.has_parent_path()) fs::create_directories(p.benchOut.parent_path(), ec);
        std::ofstream(p.benchOut) << r.dump(2) << "\n";
        log::info("Benchmark {}: {} Frames, {:.1f} FPS, Frame ms avg {} p95 {} p99 {} max {}, GPU ms avg {} p95 {} -> {}",
                  p.name, r["frames"].get<size_t>(), r["fps"].get<double>(), r["frameMs"]["avg"].dump(),
                  r["frameMs"]["p95"].dump(), r["frameMs"]["p99"].dump(), r["frameMs"]["max"].dump(),
                  r["gpuMs"]["avg"].dump(), r["gpuMs"]["p95"].dump(), p.benchOut.string());
    } else {
        log::info("Pfad {}: fertig", p.name);
    }
    playback_.reset();
}

void Game::prepareScene() {
    dev_ = std::make_unique<DevStore>(paths::assetRoot().parent_path() / "scenes");
    if (options_.scene.empty()) return;
    try {
        scene_ = nlohmann::json::parse(paths::readText(options_.scene), nullptr, true, true);
    } catch (const std::exception& e) {
        throw std::runtime_error(options_.scene.string() + ": " + e.what());
    }
    scripted_ = true;
    sceneSettings_ = scene_.value("settings", nlohmann::json::object());
    const nlohmann::json scenePatches = scene_.value("patches", nlohmann::json::object()); // items() needs an lvalue
    for (const auto& [path, value] : scenePatches.items()) {
        const auto dot = path.find('.');
        std::string ptr = "/" + path.substr(dot + 1);
        std::replace(ptr.begin(), ptr.end(), '.', '/');
        patches_.emplace_back(path.substr(0, dot) + ":" + ptr, value);
    }
    if (!options_.width && scene_.contains("size")) {
        options_.width = scene_["size"].at(0).get<int>();
        options_.height = scene_["size"].at(1).get<int>();
    }
    const nlohmann::json scenePaths = scene_.value("paths", nlohmann::json::object());
    for (const auto& [name, keys] : scenePaths.items()) {
        CameraPath path;
        for (const auto& k : keys) path.keys.push_back(cameraKeyFromJson(k));
        dev_->paths()[name] = path;
    }
    sceneOut_ = options_.out.empty() ? fs::path("scene_out") / options_.scene.stem() : options_.out;
    std::error_code ec;
    fs::create_directories(sceneOut_, ec);
    log::info("Szene {} -> {}", options_.scene.string(), sceneOut_.string());
}

// Translates the scene into a console script: every shot resets the shared defaults, places the camera,
// runs its commands, waits until everything is loaded and takes the screenshot.
std::vector<std::string> Game::compileScene() const {
    std::vector<std::string> s;
    const nlohmann::json defaults = scene_.value("defaults", nlohmann::json::object());
    auto setup = [&](const nlohmann::json& shot) {
        auto value = [&](const char* key) { return shot.contains(key) ? shot[key] : defaults.value(key, nlohmann::json()); };
        s.push_back("set map.open 0; set ui.console 0");
        if (auto h = value("hour"); !h.is_null()) s.push_back(std::format("time {}", h.get<float>()));
        s.push_back(std::format("set debug.view {}", value("debugView").is_null() ? 0 : value("debugView").get<int>()));
        if (auto f = value("fov"); !f.is_null()) s.push_back(std::format("set renderer.fov {}", f.get<float>()));
        for (const nlohmann::json* src : {&defaults, &shot})
            if (src->contains("commands")) {
                const auto& c = (*src)["commands"];
                if (c.is_string()) s.push_back(c.get<std::string>());
                else
                    for (const auto& line : c) s.push_back(line.get<std::string>());
            }
    };
    auto ui = [&](const nlohmann::json& shot) {
        return shot.value("ui", defaults.value("ui", false)) ? " ui" : "";
    };
    int images = 0;
    for (const auto& shot : scene_.value("shots", nlohmann::json::array())) {
        const std::string name = shot.at("name").get<std::string>();
        if (shot.contains("path")) {
            const std::string pathName = shot["path"].get<std::string>();
            const CameraPath* path = dev_->findPath(pathName);
            if (!path) throw std::runtime_error("Szene: unbekannter Pfad " + pathName);
            const int frames = std::max(1, shot.value("frames", 5));
            for (int i = 0; i < frames; ++i) {
                s.push_back(camCommand(path->sample(frames > 1 ? static_cast<double>(i) / (frames - 1) : 0.0)));
                setup(shot);
                s.push_back("waitload");
                s.push_back(std::format("screenshot {}{}", quote(sceneOut_ / std::format("{}_{:02}.bmp", name, i)), ui(shot)));
                ++images;
            }
            continue;
        }
        CameraKey cam;
        std::optional<float> hour;
        if (shot.contains("bookmark")) {
            const Bookmark* b = dev_->findBookmark(shot["bookmark"].get<std::string>());
            if (!b) throw std::runtime_error("Szene: unbekannter Bookmark " + shot["bookmark"].get<std::string>());
            cam = b->camera;
            hour = b->hour;
        }
        if (shot.contains("pos")) cam = cameraKeyFromJson(shot);
        s.push_back(camCommand(cam));
        if (hour) s.push_back(std::format("time {}", *hour));
        setup(shot);
        s.push_back("waitload");
        s.push_back(std::format("screenshot {}{}", quote(sceneOut_ / (name + ".bmp")), ui(shot)));
        ++images;
    }
    for (const auto& b : scene_.value("benchmarks", nlohmann::json::array())) {
        const std::string name = b.at("name").get<std::string>();
        setup(b);
        s.push_back(std::format("path play {} {} bench {}", b.at("path").get<std::string>(), b.value("seconds", 10.0),
                                quote(sceneOut_ / (name + ".json"))));
    }
    s.push_back(std::format("echo Szene fertig: {} Bilder, {} Benchmarks in {}", images,
                            scene_.value("benchmarks", nlohmann::json::array()).size(), sceneOut_.string()));
    s.push_back("quit");
    return s;
}

void Game::registerToolCommands() {
    Console& c = *console_;
    using Args = Console::Args;

    c.addCommand("cam", "cam [x y z [yaw pitch]]", "Kamera exakt setzen (Fuesse in m, Winkel in Grad) oder anzeigen",
                 [this](const Args& a) {
                     if (a.size() == 1) {
                         log::info("{}", camCommand(camera()));
                         return;
                     }
                     if (a.size() != 4 && a.size() != 6) throw std::runtime_error("cam x y z [yaw pitch]");
                     CameraKey k = camera();
                     k.pos = dvec3(std::stod(a[1]), std::stod(a[2]), std::stod(a[3]));
                     if (a.size() == 6) k.yaw = std::stof(a[4]), k.pitch = std::stof(a[5]);
                     setCamera(k);
                 });
    c.addCommand("look", "look <yaw> <pitch>", "Blickrichtung in Grad setzen", [this](const Args& a) {
        if (a.size() != 3) throw std::runtime_error("look yaw pitch");
        CameraKey k = camera();
        k.yaw = std::stof(a[1]);
        k.pitch = std::stof(a[2]);
        setCamera(k);
    });
    c.addCommand("waitload", "waitload [sekunden]", "Skript: warten, bis Welt, Uploads und Kartenkacheln fertig sind",
                 [this](const Args& a) {
                     const u64 start = console_->frame();
                     // World loaded for a few frames, then the temporal light accumulation converges (as --screenshot).
                     console_->waitFor([this, start] {
                         return console_->frame() >= start + 3 && settleFrames_ >= 3 + accumulateFrames_;
                     },
                                       "waitload", a.size() > 1 ? std::stod(a[1]) : 600.0);
                 });

    auto bookmarkNames = [this] {
        std::vector<std::string> v{"add", "go", "del", "list"};
        for (const auto& b : dev_->bookmarks()) v.push_back(b.name);
        return v;
    };
    c.addCommand(
        "bm", "bm [list | add <name> [notiz] | go <name> | del <name> | <name>]",
        "Bookmarks (scenes/bookmarks.json): Position, Blick und Uhrzeit",
        [this](const Args& a) {
            const std::string sub = a.size() > 1 ? a[1] : "list";
            if (sub == "list") {
                if (dev_->bookmarks().empty()) log::info("Keine Bookmarks (bm add <name>)");
                for (const auto& b : dev_->bookmarks())
                    log::info("{:20} {}{}", b.name, camCommand(b.camera), b.note.empty() ? "" : "  # " + b.note);
            } else if (sub == "add") {
                if (a.size() < 3) throw std::runtime_error("bm add <name> [notiz]");
                Bookmark b{a[2], camera(), hour_, ""};
                for (size_t i = 3; i < a.size(); ++i) b.note += (i > 3 ? " " : "") + a[i];
                dev_->setBookmark(b);
                dev_->saveBookmarks();
                log::info("Bookmark {} gespeichert: {}", b.name, camCommand(b.camera));
            } else if (sub == "del") {
                if (a.size() < 3 || !dev_->removeBookmark(a[2])) throw std::runtime_error("Kein Bookmark " + (a.size() > 2 ? a[2] : ""));
                dev_->saveBookmarks();
            } else {
                const std::string name = sub == "go" && a.size() > 2 ? a[2] : sub;
                const Bookmark* b = dev_->findBookmark(name);
                if (!b) throw std::runtime_error("Kein Bookmark " + name);
                goToBookmark(*b);
                log::info("Bookmark {}{}", b->name, b->note.empty() ? "" : ": " + b->note);
            }
        },
        bookmarkNames);

    auto pathNames = [this] {
        std::vector<std::string> v{"list", "key", "undo", "clear", "save", "play", "shots", "stop"};
        for (const auto& [n, _] : dev_->paths()) v.push_back(n);
        return v;
    };
    c.addCommand(
        "path",
        "path list | key <name> | undo <name> | clear <name> | save | play <name> <s> [bench <datei.json>] | "
        "shots <name> <n> <praefix> [ui] | stop",
        "Kamerapfade (scenes/paths.json): aufnehmen, abspielen, Benchmark, Bildserie",
        [this](const Args& a) {
            const std::string sub = a.size() > 1 ? a[1] : "list";
            auto needPath = [&](size_t i) -> CameraPath& {
                if (a.size() <= i) throw std::runtime_error("Pfadname fehlt");
                auto it = dev_->paths().find(a[i]);
                if (it == dev_->paths().end()) throw std::runtime_error("Kein Pfad " + a[i]);
                return it->second;
            };
            if (sub == "list") {
                for (const auto& [n, p] : dev_->paths())
                    log::info("{:20} {} Punkte, {:.0f} m", n, p.keys.size(), p.length());
            } else if (sub == "key") {
                if (a.size() < 3) throw std::runtime_error("path key <name>");
                CameraPath& p = dev_->paths()[a[2]];
                p.keys.push_back(camera());
                log::info("Pfad {}: Punkt {} ({}), {:.0f} m; 'path save' speichert", a[2], p.keys.size(), camCommand(camera()),
                          p.length());
            } else if (sub == "undo") {
                CameraPath& p = needPath(2);
                if (!p.keys.empty()) p.keys.pop_back();
                log::info("Pfad {}: {} Punkte", a[2], p.keys.size());
            } else if (sub == "clear") {
                needPath(2);
                dev_->paths().erase(a[2]);
            } else if (sub == "save") {
                dev_->savePaths();
                log::info("Pfade gespeichert: {}", (dev_->dir() / "paths.json").string());
            } else if (sub == "play") {
                const CameraPath& p = needPath(2);
                if (p.keys.empty()) throw std::runtime_error("Pfad ohne Punkte");
                Playback pb;
                pb.name = a[2];
                pb.path = p;
                pb.seconds = a.size() > 3 ? std::max(0.1, std::stod(a[3])) : 10.0;
                if (a.size() > 5 && a[4] == "bench") pb.benchOut = a[5];
                playback_ = std::move(pb);
                console_->waitFor([this] { return !playback_; }, "path play", 3600.0);
            } else if (sub == "shots") {
                const CameraPath& p = needPath(2);
                if (a.size() < 5) throw std::runtime_error("path shots <name> <n> <praefix> [ui]");
                const int n = std::max(1, std::stoi(a[3]));
                const std::string ui = a.size() > 5 && a[5] == "ui" ? " ui" : "";
                for (int i = 0; i < n; ++i) {
                    console_->execute(camCommand(p.sample(n > 1 ? static_cast<double>(i) / (n - 1) : 0.0)));
                    console_->execute("waitload");
                    console_->execute(std::format("screenshot {}{}", quote(std::format("{}_{:02}.bmp", a[4], i)), ui));
                }
            } else if (sub == "stop") {
                playback_.reset();
            } else {
                throw std::runtime_error("Unbekannter Unterbefehl " + sub);
            }
        },
        pathNames);
}

} // namespace game
