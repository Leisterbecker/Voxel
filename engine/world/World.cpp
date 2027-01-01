#include "world/World.hpp"

#include "core/Log.hpp"
#include "core/Profiler.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <thread>

namespace vox {

namespace {
constexpr float STALE = 1e7f; // priority of chunks that are only out of date: after all missing ones
}

World::World(const WorldSettings& settings, const WorldGenerator& generator, const MaterialRegistry& materials,
             JobSystem& jobs, ChunkGpuSink& gpu)
    : settings_(settings), generator_(generator), materials_(materials), jobs_(jobs), gpu_(gpu) {
    if (settings_.levels < 1 || settings_.levels > 6) throw std::runtime_error("levels must be between 1 and 6");
    if (settings_.grid.x % 2 || settings_.grid.y % 2 || settings_.grid.z % 2)
        throw std::runtime_error("grid dimensions must be even");
    levels_.resize(settings_.levels);
    const size_t slots = static_cast<size_t>(settings_.grid.x) * settings_.grid.y * settings_.grid.z;
    for (auto& l : levels_) l.slots.assign(slots, 0);
}

World::~World() {
    {
        std::lock_guard lock(groundMutex_);
        groundWanted_.y = -1.0;
    }
    // Jobs reference the generator and this object: wait for them to drain.
    while (inFlight_->load() > 0) std::this_thread::sleep_for(std::chrono::milliseconds(1));
}

World::ChunkDebug World::chunkDebug(int l, i64vec3 voxel) const {
    ChunkDebug d;
    if (l < 0 || l >= settings_.levels) return d;
    const Level& level = levels_[l];
    const i64 size = static_cast<i64>(CHUNK_SIZE) << l;
    d.chunk = floorDiv(voxel, size);
    const i64vec3 local = (voxel - d.chunk * size) / static_cast<i64>(1 << l); // voxel in this level's units
    d.brick = ivec3(local / static_cast<i64>(BRICK_SIZE));
    d.inBox = level.hasCommitted && inBox(d.chunk, level.committedMin);
    if (d.inBox) d.slot = level.slots[slotIndex(d.chunk)];
    if (auto it = level.chunks.find(d.chunk); it != level.chunks.end() && it->second.ready) {
        const Entry& e = it->second;
        d.loaded = true;
        d.uniform = !e.chunk;
        d.uniformMaterial = e.uniform;
        if (e.chunk) {
            d.denseBricks = e.chunk->denseBrickCount();
            d.brickDense = e.chunk->isBrickDense(brickIndex(d.brick.x, d.brick.y, d.brick.z));
        }
    }
    if (l == 0) d.modified = modified_.count(d.chunk) > 0;
    return d;
}

World::MemoryStats World::memoryStats() const {
    MemoryStats m;
    double bytes = 0;
    for (int l = 0; l < settings_.levels; ++l)
        for (const auto& [key, e] : levels_[l].chunks) {
            m.entries[l]++;
            bytes += sizeof(Entry) + sizeof(key) + 16; // map node estimate
            if (!e.chunk) continue;
            m.denseChunks[l]++;
            const int bricks = e.chunk->denseBrickCount();
            m.denseBricks[l] += bricks;
            bytes += sizeof(Chunk) + static_cast<double>(bricks) * sizeof(Brick);
        }
    for (const auto& [key, c] : modified_) {
        m.modifiedChunks++;
        bytes += sizeof(Chunk) + static_cast<double>(c.chunk->denseBrickCount()) * sizeof(Brick); // may be shared with level 0
    }
    m.cpuMB = bytes / 1048576.0;
    return m;
}

void World::waitIdle() const {
    while (inFlight_->load() > 0) std::this_thread::sleep_for(std::chrono::milliseconds(1));
}

bool World::inBox(const i64vec3& k, const i64vec3& min) const {
    return k.x >= min.x && k.y >= min.y && k.z >= min.z && k.x < min.x + settings_.grid.x &&
           k.y < min.y + settings_.grid.y && k.z < min.z + settings_.grid.z;
}

size_t World::slotIndex(const i64vec3& key) const {
    const ivec3 g = settings_.grid;
    const i64vec3 s(floorMod(key.x, static_cast<i64>(g.x)), floorMod(key.y, static_cast<i64>(g.y)),
                    floorMod(key.z, static_cast<i64>(g.z)));
    return static_cast<size_t>(s.x + s.y * g.x + s.z * g.x * g.y);
}

u32 World::slotValue(const Entry& e) const {
    if (!e.ready) return SLOT_MISSING; // not generated yet: drawn from the next coarser level
    if (!e.chunk) return e.uniform == AIR ? 0u : (SLOT_UNIFORM | e.uniform);
    return e.gpu == ChunkGpuSink::INVALID ? SLOT_MISSING : e.gpu + 1;
}

bool World::ensureGpu(int l, const i64vec3& key, Entry& e) {
    if (!e.chunk || e.gpu != ChunkGpuSink::INVALID) return true;
    e.gpu = gpu_.uploadChunk(*e.chunk);
    if (e.gpu != ChunkGpuSink::INVALID) {
        gpuChunks_++;
        return true;
    }
    if (!e.retryQueued) {
        e.retryQueued = true;
        levels_[l].gpuRetry.push_back(key);
    }
    return false;
}

// Uploads chunks that failed earlier, finest level first, as soon as memory is free again (typically right
// after a commit evicted the chunks the camera left behind). Stops at the first failure: memory is still full.
void World::retryUploads() {
    for (int l = 0; l < settings_.levels; ++l) {
        Level& level = levels_[l];
        size_t i = 0;
        for (; i < level.gpuRetry.size(); ++i) {
            const i64vec3 key = level.gpuRetry[i];
            auto it = level.chunks.find(key);
            if (it == level.chunks.end()) continue;
            Entry& e = it->second;
            e.retryQueued = false;
            const bool inCommitted = level.hasCommitted && inBox(key, level.committedMin);
            const bool inTarget = level.hasTarget && inBox(key, level.targetMin);
            if (!inCommitted && !inTarget) continue;
            if (!ensureGpu(l, key, e)) {
                // ensureGpu queued it again at the end; keep the remaining order and try next frame.
                level.gpuRetry.erase(level.gpuRetry.begin(), level.gpuRetry.begin() + static_cast<std::ptrdiff_t>(i + 1));
                return;
            }
            if (inCommitted) {
                level.slots[slotIndex(key)] = slotValue(e);
                level.gridDirty = true;
            }
        }
        level.gpuRetry.clear();
    }
}

void World::releaseGpu(Entry& e) {
    if (e.gpu != ChunkGpuSink::INVALID) {
        gpu_.freeChunk(e.gpu);
        gpuChunks_--;
    }
    e.gpu = ChunkGpuSink::INVALID;
}

void World::update(dvec3 camera) {
    VOX_PROFILE_SCOPE("Welt-Update");
    camera_ = camera;
    const i64vec3 camVoxel = floorToVoxel(camera);
    for (int l = 0; l < settings_.levels; ++l) {
        Level& level = levels_[l];
        const i64vec3 camChunk = floorDiv(camVoxel, static_cast<i64>(CHUNK_SIZE) << l);
        const i64vec3 desired = camChunk - i64vec3(settings_.grid / 2);
        const i64vec3 d = glm::abs(desired - level.targetMin);
        if (!level.hasTarget || d.x >= settings_.hysteresis || d.y >= settings_.hysteresis || d.z >= settings_.hysteresis) {
            // The level moves to the new box at once; chunks that are not generated yet are SLOT_MISSING and the
            // ray marcher shows the next coarser level there until they arrive (one by one, nearest first).
            setTarget(l, desired, camera);
            commit(l);
        }
    }

    std::vector<Completed> done;
    {
        std::lock_guard lock(completedMutex_);
        done.swap(completed_);
    }
    chunksGenerated_ += done.size();
    lastCompleted_ = done.size();
    u32 late = 0;
    for (Completed& c : done) {
        Level& level = levels_[c.level];
        auto it = level.chunks.find(c.key);
        if (it == level.chunks.end()) continue;
        Entry& e = it->second;
        e.submitted = false;
        const bool inTarget = level.hasTarget && inBox(c.key, level.targetMin);
        const bool inCommitted = level.hasCommitted && inBox(c.key, level.committedMin);
        if (!inTarget && !inCommitted) {
            level.chunks.erase(it);
            continue;
        }
        if (inTarget && !e.ready) level.missing--;
        // A chunk of the dunes made again (D-G51): often nothing in it has changed.
        const bool unchanged = e.ready && e.chunk && c.result.chunk && e.gpu != ChunkGpuSink::INVALID && e.chunk->same(*c.result.chunk);
        if (!unchanged) releaseGpu(e);
        e.ready = true;
        e.stale = false;
        e.sandShift = c.result.sandShift * generator_.voxelSize();
        e.sandGap = c.result.sandGap;
        e.water = c.result.water, e.waterMoves = c.result.waterMoves, e.seaMoves = c.result.seaMoves; // D-W51
        e.storm = c.result.storm;
        e.uniform = c.result.uniform;
        if (!unchanged) e.chunk = std::shared_ptr<Chunk>(std::move(c.result.chunk));
        if (c.level > 0) applyModifications(c.level, c.key, e);
        else if (modified_.count(c.key)) keepEdits(c.key, e, e.chunk, e.uniform);
        ensureGpu(c.level, c.key, e);
        if (behind(c.level, c.key, e)) late |= 1u << c.level; // they went on while the job ran
        if (inCommitted) {
            level.slots[slotIndex(c.key)] = slotValue(e);
            level.gridDirty = true;
        }
    }

    for (int l = 0; l < settings_.levels; ++l)
        if (late >> l & 1) queueStale(l, camera);
    prepareGround(camera);
    dispatch();
    retryUploads();
    for (int l = 0; l < settings_.levels; ++l) {
        Level& level = levels_[l];
        if (level.gridDirty) gpu_.uploadGrid(l, level.slots, level.committedMin);
        level.gridDirty = false;
    }
}

void World::setTarget(int l, i64vec3 min, dvec3 camera) {
    Level& level = levels_[l];
    level.targetMin = min;
    level.hasTarget = true;
    level.missing = 0;
    // The queue is rebuilt for the new box and the current camera (D-T11): chunks the camera left behind are never
    // generated, and the order follows the camera instead of where it was when the chunk entered a box.
    level.queue.clear();
    const i64 chunkVoxels = static_cast<i64>(CHUNK_SIZE) << l;
    for (i64 z = 0; z < settings_.grid.z; ++z)
        for (i64 y = 0; y < settings_.grid.y; ++y)
            for (i64 x = 0; x < settings_.grid.x; ++x) {
                const i64vec3 key = min + i64vec3(x, y, z);
                auto [it, inserted] = level.chunks.try_emplace(key);
                Entry& e = it->second;
                if (e.ready) {
                    ensureGpu(l, key, e);
                    continue;
                }
                if (inserted && l == 0) {
                    if (auto m = modified_.find(key); m != modified_.end()) {
                        e.ready = true;
                        e.chunk = m->second.chunk;
                        e.sandShift = m->second.sandShift, e.sandGap = m->second.sandGap;
                        e.water = m->second.water, e.waterMoves = m->second.waterMoves, e.seaMoves = m->second.seaMoves;
                        e.storm = m->second.storm; // storms may have passed while it was away
                        if (const auto storm = generator_.storm(); m->second.known && storm && storm->version > e.storm) e.stormNeeded = storm->version, stormMoves_ = true;
                        ensureGpu(l, key, e);
                        continue;
                    }
                }
                level.missing++;
                if (e.submitted) continue;
                const dvec3 center = (dvec3(key) + 0.5) * static_cast<double>(chunkVoxels);
                const double dist = glm::length(center - camera);
                // Near chunks first; coarse levels slightly favored so the horizon fills early.
                level.queue.push_back({static_cast<float>(dist / (1.0 + 0.6 * l)), key});
            }
    queueStale(l, camera);
}

// More than a step behind the dunes? A step is 0.3 m, coarse levels wait for a voxel of theirs.
bool World::behindSand(int l, const Entry& e) const {
    if (e.sandGap < 0.0f) return false;
    const float vs = generator_.voxelSize(), moved = std::abs(generator_.sandShift() - e.sandShift);
    // The surface cannot have come closer than by the way the dunes went.
    return moved >= std::max(0.29f, 0.99f * vs * static_cast<float>(1 << l)) && e.sandGap * vs <= moved + 1.0f;
}

bool World::sandSettled() const {
    if (sandMoves_ || waterMoves_ || stormMoves_)
        for (const Level& level : levels_)
            if (std::any_of(level.queue.begin(), level.queue.end(), [](const Queued& q) { return q.priority >= STALE; })) return false;
    return true;
}

// A step of the water is one voxel of the level (D-W51).
bool World::behindWater(int l, i64 y, const Entry& e) const {
    if (!e.waterMoves && !e.seaMoves) return false;
    const float vs = generator_.voxelSize(), step = 0.95f * vs * static_cast<float>(1 << std::min(l, 3));
    const WaterState now = generator_.waterState();
    // `last`: how high the last flood stood; silt and sand show where the water has gone again.
    const auto moved = [&](float level, float last, float level0, float last0) {
        if (std::abs(level - level0) >= step) return true;
        const float a = std::max({last, level, 0.0f}), b = std::max({last0, level0, 0.0f});
        return std::abs(a - b) >= 2.0f * step || (last > level + 0.05f) != (last0 > level0 + 0.05f);
    };
    if (e.waterMoves && moved(now.stage, now.mark, e.water.stage, e.water.mark)) return true;
    if (!e.seaMoves) return false;
    if (e.waterMoves) return moved(now.sea, now.seaMark, e.water.sea, e.water.seaMark); // land and shore
    // Open sea (D-W55): only the chunks its surface leaves or comes to.
    if (std::abs(now.sea - e.water.sea) < step) return false;
    const float size = static_cast<float>(static_cast<i64>(CHUNK_SIZE) << l), y0 = static_cast<float>(y) * size, sea = generator_.seaLevelVoxels();
    const float a = sea + e.water.sea / vs, b = sea + now.sea / vs, slack = static_cast<float>(1 << l);
    return y0 <= std::max(a, b) + slack && y0 + size >= std::min(a, b) - slack;
}

void World::waterMoved() {
    waterMoves_ = true;
    for (int l = 0; l < settings_.levels; ++l) queueStale(l, camera_);
}

void World::remake(int l, const std::vector<i64vec3>& keys, u32 storm) {
    if (l >= settings_.levels) return;
    stormMoves_ = true;
    for (const i64vec3& key : keys)
        if (const auto it = levels_[l].chunks.find(key); it != levels_[l].chunks.end()) {
            // Work of the player from before the first storm: nobody knows the ground below it, and no tree falls there.
            if (const auto m = modified_.find(key); l == 0 && m != modified_.end() && !m->second.known) continue;
            it->second.stormNeeded = storm;
        }
    queueStale(l, camera_);
}

bool World::stormSettled(const i64vec3& lo, const i64vec3& hi) const {
    for (int l = 0; l < std::min(settings_.levels, WorldGenerator::STORM_LEVELS); ++l) {
        const i64 size = static_cast<i64>(CHUNK_SIZE) << l;
        const i64vec3 a = floorDiv(lo, size), b = floorDiv(hi, size);
        for (i64 z = a.z; z <= b.z; ++z) for (i64 y = a.y; y <= b.y; ++y) for (i64 x = a.x; x <= b.x; ++x)
            if (const auto it = levels_[l].chunks.find({x, y, z}); it != levels_[l].chunks.end() && it->second.ready && it->second.storm < it->second.stormNeeded) return false;
    }
    return true;
}

void World::sandMoved() {
    sandMoves_ = true;
    for (int l = 0; l < settings_.levels; ++l) queueStale(l, camera_);
}

// Puts the chunks that are behind the dunes into the queue, after everything that is still missing, and sorts it.
void World::queueStale(int l, dvec3 camera) {
    Level& level = levels_[l];
    const double chunkVoxels = static_cast<double>(static_cast<i64>(CHUNK_SIZE) << l);
    if (sandMoves_ || waterMoves_ || stormMoves_) {
        level.queue.erase(std::remove_if(level.queue.begin(), level.queue.end(), [](const Queued& q) { return q.priority >= STALE; }), level.queue.end());
        for (auto& [key, e] : level.chunks) {
            if (!e.ready || e.submitted) continue; // a running job is looked at when it is done
            e.stale = behind(l, key, e);
            if (!e.stale) continue;
            const double dist = glm::length((dvec3(key) + 0.5) * chunkVoxels - camera);
            level.queue.push_back({STALE + static_cast<float>(dist / (1.0 + 0.6 * l)), key});
        }
    }
    std::sort(level.queue.begin(), level.queue.end(), [](const Queued& a, const Queued& b) { return a.priority > b.priority; });
}

// A level-0 chunk the player worked on was made again because the dunes moved (D-G51): what differs from the old ground
// is the player's and stays, the rest follows the sand.
void World::keepEdits(const i64vec3& key, Entry& e, std::shared_ptr<Chunk> fresh, MaterialId uniform) {
    Modified& m = modified_[key];
    auto merged = std::make_shared<Chunk>();
    const bool floods = e.waterMoves || e.seaMoves;
    const auto over = floods ? levels_[0].chunks.find(key + i64vec3(0, 1, 0)) : levels_[0].chunks.end();
    const Entry* above = over != levels_[0].chunks.end() && over->second.ready ? &over->second : nullptr;
    for (int z = 0; z < CHUNK_SIZE; ++z)
        for (int x = 0; x < CHUNK_SIZE; ++x) {
            MaterialId top = above ? above->chunk ? above->chunk->get(x, 0, z) : above->uniform : AIR;
            for (int y = CHUNK_SIZE - 1; y >= 0; --y) {
                const MaterialId now = m.chunk->get(x, y, z), was = m.base ? m.base->get(x, y, z) : m.baseUniform;
                MaterialId v = now != was ? now : fresh ? fresh->get(x, y, z) : uniform;
                if (v == AIR && floods && materials_.isWater(top)) v = top; // a flood runs into pits (D-W51), and stays there
                merged->set(x, y, z, top = v);
            }
        }
    merged->optimize();
    m.chunk = merged;
    m.base = std::move(fresh), m.baseUniform = uniform;
    m.sandShift = e.sandShift, m.sandGap = e.sandGap;
    m.water = e.water, m.waterMoves = e.waterMoves, m.seaMoves = e.seaMoves;
    m.storm = e.storm;
    e.chunk = std::move(merged);
}

void World::submitChunk(int l, const i64vec3& key, float priority) {
    auto inFlight = inFlight_;
    (*inFlight)++;
    static constexpr const char* CATEGORY[MAX_LEVELS] = {"Chunk L0", "Chunk L1", "Chunk L2", "Chunk L3",
                                                         "Chunk L4", "Chunk L5", "Chunk L6", "Chunk L7"};
    jobs_.submit(
        priority,
        [this, l, key, inFlight] {
            WorldGenerator::Result r = generator_.generate(l, key);
            {
                std::lock_guard lock(completedMutex_);
                completed_.push_back({l, key, std::move(r)});
            }
            (*inFlight)--;
        },
        CATEGORY[std::min(l, MAX_LEVELS - 1)]);
}

// Chunks need the hydrology tiles below and around them, a second of work each (D-G60). Left to the chunks, all workers wait
// for the same tile and then for the next one. So the tiles get jobs of their own: those the boxes need side by side, and
// before the camera comes near the next ones, those too.
void World::prepareGround(dvec3 camera) {
    const dvec2 at(camera.x, camera.z);
    const double toVox = 1.0 / generator_.voxelSize();
    if (glm::length(at - preparedAt_) < 100.0 * toVox) return;
    preparedAt_ = at;
    const int top = settings_.levels - 1;
    // Caves, wonders and places ask up to 700 m beyond the coarsest box.
    const double box = 0.5 * std::max(settings_.grid.x, settings_.grid.z) * static_cast<double>(static_cast<i64>(CHUNK_SIZE) << top);
    const double need = box + 700.0 * toVox, ahead = need + 800.0 * toVox;
    const std::vector<Hydrology::TileRef> tiles = generator_.hydrology().unbuiltTiles(at.x, at.y, ahead);
    std::lock_guard lock(groundMutex_);
    groundWanted_ = {at.x, ahead, at.y};
    for (const Hydrology::TileRef& t : tiles) {
        const std::pair<i64, i64> id(t.x, t.z);
        // What the boxes need comes before all chunks: near ones ask far away as well (trails to wonders). The next ones on the way
        // take their turn among the chunks of the coarsest level, early enough. One that comes into need while it waits gets a
        // second job, whichever is first does the work.
        const bool now = t.distance < need;
        if (!now && std::find(groundQueued_.begin(), groundQueued_.end(), id) != groundQueued_.end()) continue;
        groundQueued_.push_back(id);
        const float priority = static_cast<float>(t.distance / (1.0 + 0.6 * top)) - (now ? 1e6f : static_cast<float>(150.0 * toVox));
        auto inFlight = inFlight_;
        (*inFlight)++;
        jobs_.submit(priority, [this, t, id, inFlight] {
            bool wanted = false;
            {
                std::lock_guard lock(groundMutex_);
                const auto it = std::find(groundQueued_.begin(), groundQueued_.end(), id);
                wanted = it != groundQueued_.end();
                std::erase(groundQueued_, id);
                wanted = wanted && generator_.hydrology().touches(t, groundWanted_.x, groundWanted_.z, groundWanted_.y); // the camera may have gone
            }
            if (wanted) generator_.hydrology().prepare(t);
            (*inFlight)--;
        }, "Hydrologie");
    }
}

// Hands the nearest queued chunks of all levels to the job system, only as many as the workers finish in about two
// updates (D-T11). Before, every chunk of a new box was submitted at once: flying fast queued hundreds of thousands
// of jobs, most of them for boxes the camera had long left, while the chunks in front of it waited.
void World::dispatch() {
    const size_t budget = 8 * static_cast<size_t>(jobs_.threadCount()) + 2 * lastCompleted_;
    while (static_cast<size_t>(std::max(inFlight_->load(), 0)) < budget) {
        int best = -1;
        for (int l = 0; l < settings_.levels; ++l) {
            Level& level = levels_[l];
            while (!level.queue.empty()) { // drop stale entries
                const Queued& q = level.queue.back();
                auto it = level.chunks.find(q.key);
                if (it != level.chunks.end() && (!it->second.ready || it->second.stale) && !it->second.submitted) break;
                level.queue.pop_back();
            }
            if (!level.queue.empty() && (best < 0 || level.queue.back().priority < levels_[best].queue.back().priority))
                best = l;
        }
        if (best < 0) return;
        Level& level = levels_[best];
        const Queued q = level.queue.back();
        level.queue.pop_back();
        level.chunks[q.key].submitted = true;
        submitChunk(best, q.key, q.priority);
    }
}

void World::commit(int l) {
    Level& level = levels_[l];
    level.committedMin = level.targetMin;
    level.hasCommitted = true;
    std::fill(level.slots.begin(), level.slots.end(), SLOT_MISSING);
    for (i64 z = 0; z < settings_.grid.z; ++z)
        for (i64 y = 0; y < settings_.grid.y; ++y)
            for (i64 x = 0; x < settings_.grid.x; ++x) {
                const i64vec3 key = level.committedMin + i64vec3(x, y, z);
                auto it = level.chunks.find(key);
                if (it != level.chunks.end()) level.slots[slotIndex(key)] = slotValue(it->second);
            }
    gpu_.uploadGrid(l, level.slots, level.committedMin);
    level.gridDirty = false;
    // Evict everything outside the box: also chunks still waiting in the queue (never generated); running jobs are
    // discarded when they finish.
    for (auto it = level.chunks.begin(); it != level.chunks.end();) {
        if ((it->second.ready || !it->second.submitted) && !inBox(it->first, level.committedMin)) {
            releaseGpu(it->second);
            it = level.chunks.erase(it);
        } else {
            ++it;
        }
    }
}

World::Demand World::gpuDemand() const {
    Demand d;
    for (int l = 0; l < settings_.levels; ++l) {
        const Level& level = levels_[l];
        if (!level.hasCommitted) continue;
        for (const auto& [key, e] : level.chunks) {
            if (!e.ready || !e.chunk || !inBox(key, level.committedMin)) continue;
            d.records[l]++;
            d.bricks[l] += static_cast<size_t>(e.chunk->denseBrickCount());
            if (e.gpu == ChunkGpuSink::INVALID) d.missing++;
        }
    }
    return d;
}

size_t World::notShownInRegion(int l, dvec3 camera, double radiusXZ, double radiusY, double nearFraction) const {
    const Level& level = levels_[l];
    if (!level.hasCommitted) return 0;
    const double cv = static_cast<double>(CHUNK_SIZE << l);
    const double k = radiusXZ / radiusY, r = radiusXZ * nearFraction;
    size_t n = 0;
    for (i64 z = 0; z < settings_.grid.z; ++z)
        for (i64 y = 0; y < settings_.grid.y; ++y)
            for (i64 x = 0; x < settings_.grid.x; ++x) {
                const i64vec3 key = level.committedMin + i64vec3(x, y, z);
                const dvec3 d = (dvec3(key) + 0.5) * cv - camera;
                if (glm::length(dvec3(d.x, d.y * k, d.z)) > r) continue;
                auto it = level.chunks.find(key);
                if (it == level.chunks.end() || slotValue(it->second) == SLOT_MISSING) n++;
            }
    return n;
}

World::LevelView World::levelView(int l) const {
    const Level& level = levels_[l];
    return {level.committedMin, level.hasCommitted};
}

MaterialId World::voxel(i64vec3 p, bool* loaded) const {
    const i64vec3 key = floorDiv(p, static_cast<i64>(CHUNK_SIZE));
    const auto& chunks = levels_[0].chunks;
    auto it = chunks.find(key);
    if (it == chunks.end() || !it->second.ready) {
        if (loaded) *loaded = false;
        return AIR;
    }
    if (loaded) *loaded = true;
    const Entry& e = it->second;
    if (!e.chunk) return e.uniform;
    const i64vec3 local = p - key * static_cast<i64>(CHUNK_SIZE);
    return e.chunk->get(static_cast<int>(local.x), static_cast<int>(local.y), static_cast<int>(local.z));
}

const Chunk* World::chunk0(i64vec3 key, MaterialId& uniform, bool& loaded) const {
    const auto& chunks = levels_[0].chunks;
    auto it = chunks.find(key);
    uniform = AIR;
    loaded = it != chunks.end() && it->second.ready;
    if (!loaded) return nullptr;
    uniform = it->second.uniform;
    return it->second.chunk.get();
}

bool World::isSolid(i64vec3 p) const { return materials_.isSolid(voxel(p)); }

bool World::isIce(i64vec3 p, MaterialId m) const {
    const u32 f = materials_.flags(m);
    if (!hasIce_) return false;
    const double vs = generator_.voxelSize(), altitude = static_cast<double>(p.y) * vs;
    if ((f & (MAT_FLOWS | MAT_FALL)) == MAT_FLOWS && frost_.sea.isSea(altitude)) { // floes (D-W45)
        if (!frost_.sea.carries({p.x, p.z}, vs)) return false;
    } else if (!frost_.carries(f, static_cast<float>(altitude))) return false;
    if ((f & MAT_FALL) != 0) return true; // a frozen waterfall is ice all through
    const u32 above = materials_.flags(voxel(p + i64vec3(0, 1, 0)));
    return (above & (MAT_FREEZES | MAT_FLOWS | MAT_LIQUID)) == 0;
}

bool World::blocks(i64vec3 p, bool ice) const {
    const MaterialId m = voxel(p);
    if (materials_.isSolid(m)) return !isBrush(p, m);
    return ice && hasIce_ && (materials_.flags(m) & (MAT_FREEZES | MAT_FLOWS)) != 0 && isIce(p, m);
}

bool World::isBrush(i64vec3 p, MaterialId m) const {
    if ((materials_.flags(m) & MAT_FOLIAGE) == 0) return false;
    const int reach = static_cast<int>(BRUSH_HEIGHT / generator_.voxelSize());
    for (int i = 1; i <= reach; ++i) {
        const MaterialId below = voxel(p - i64vec3(0, i, 0));
        if (materials_.isSolid(below) && (materials_.flags(below) & MAT_FOLIAGE) == 0) return true;
        if (materials_.isLiquid(below)) return false;
    }
    return false;
}

float World::brushShare(dvec3 min, dvec3 max) const {
    int hits = 0;
    for (int i = 0; i < 12; ++i) {
        const dvec3 f((i % 2 + 0.5) / 2.0, (i / 4 + 0.5) / 3.0, (i / 2 % 2 + 0.5) / 2.0);
        const i64vec3 v = floorToVoxel(glm::mix(min, max, f));
        hits += isBrush(v, voxel(v));
    }
    return static_cast<float>(hits) / 12.0f;
}

bool World::isLoadedAround(dvec3 p) const {
    bool loaded = false;
    voxel(floorToVoxel(p), &loaded);
    return loaded && levels_[0].hasCommitted;
}

std::optional<RayHit> World::raycast(dvec3 origin, dvec3 dir, double maxDistance) const {
    dir = glm::normalize(dir);
    i64vec3 cell = floorToVoxel(origin);
    const i64vec3 step(dir.x > 0 ? 1 : -1, dir.y > 0 ? 1 : -1, dir.z > 0 ? 1 : -1);
    const dvec3 inv(1.0 / (std::abs(dir.x) > 1e-12 ? dir.x : 1e-12), 1.0 / (std::abs(dir.y) > 1e-12 ? dir.y : 1e-12),
                    1.0 / (std::abs(dir.z) > 1e-12 ? dir.z : 1e-12));
    dvec3 tMax = (dvec3(cell) + glm::max(dvec3(step), 0.0) - origin) * inv;
    const dvec3 tDelta = glm::abs(inv);
    ivec3 normal(0);
    double t = 0;
    while (t <= maxDistance) {
        const MaterialId m = voxel(cell);
        if (m != AIR && !materials_.isLiquid(m) && (materials_.flags(m) & MAT_ICICLE) == 0) return RayHit{cell, normal, t, m};
        int axis = tMax.x < tMax.y ? (tMax.x < tMax.z ? 0 : 2) : (tMax.y < tMax.z ? 1 : 2);
        t = tMax[axis];
        tMax[axis] += tDelta[axis];
        cell[axis] += step[axis];
        normal = ivec3(0);
        normal[axis] = static_cast<int>(-step[axis]);
    }
    return std::nullopt;
}

void World::refreshEntry(int l, const i64vec3& key, Entry& e) {
    Level& level = levels_[l];
    releaseGpu(e);
    MaterialId uniform;
    if (e.chunk && e.chunk->optimize() && e.chunk->isUniform(uniform) && l > 0) {
        e.chunk.reset();
        e.uniform = uniform;
    }
    ensureGpu(l, key, e);
    if (level.hasCommitted && inBox(key, level.committedMin)) level.slots[slotIndex(key)] = slotValue(e);
}

void World::downsampleInto(Chunk& coarse, int l, const i64vec3& coarseKey, const i64vec3& key0, const Chunk& fine) {
    const int factor = 1 << l;
    const int extent = CHUNK_SIZE / factor; // coarse voxels covered by one level-0 chunk
    if (extent < 1) return;
    const i64vec3 off = (key0 - coarseKey * static_cast<i64>(factor)) * static_cast<i64>(extent);
    for (int z = 0; z < extent; ++z)
        for (int y = 0; y < extent; ++y)
            for (int x = 0; x < extent; ++x) {
                std::array<std::pair<MaterialId, int>, 8> counts{};
                int solid = 0;
                for (int dz = 0; dz < factor; ++dz)
                    for (int dy = 0; dy < factor; ++dy)
                        for (int dx = 0; dx < factor; ++dx) {
                            const MaterialId m = fine.get(x * factor + dx, y * factor + dy, z * factor + dz);
                            if (m == AIR) continue;
                            solid++;
                            for (auto& c : counts) {
                                if (c.second == 0) c.first = m;
                                if (c.first == m) {
                                    c.second++;
                                    break;
                                }
                            }
                        }
                MaterialId result = AIR;
                if (solid * 2 >= factor * factor * factor) {
                    int best = 0;
                    for (const auto& c : counts)
                        if (c.second > best) {
                            best = c.second;
                            result = c.first;
                        }
                }
                coarse.set(static_cast<int>(off.x) + x, static_cast<int>(off.y) + y, static_cast<int>(off.z) + z, result);
            }
}

void World::applyModifications(int l, const i64vec3& key, Entry& e) {
    const i64 factor = i64(1) << l;
    bool changed = false;
    for (const auto& [key0, edit] : modified_) {
        if (floorDiv(key0, factor) != key) continue;
        if (!e.chunk) {
            e.chunk = std::make_shared<Chunk>();
            if (e.uniform != AIR)
                for (int z = 0; z < CHUNK_SIZE; ++z)
                    for (int y = 0; y < CHUNK_SIZE; ++y)
                        for (int x = 0; x < CHUNK_SIZE; ++x) e.chunk->set(x, y, z, e.uniform);
        }
        downsampleInto(*e.chunk, l, key, key0, *edit.chunk);
        changed = true;
    }
    if (changed) {
        MaterialId uniform;
        if (e.chunk->optimize() && e.chunk->isUniform(uniform)) {
            e.chunk.reset();
            e.uniform = uniform;
        }
    }
}

void World::editSphere(dvec3 center, float radius, MaterialId material) {
    const i64vec3 lo = floorToVoxel(center - dvec3(radius));
    const i64vec3 hi = floorToVoxel(center + dvec3(radius));
    const i64vec3 k0 = floorDiv(lo, static_cast<i64>(CHUNK_SIZE)), k1 = floorDiv(hi, static_cast<i64>(CHUNK_SIZE));
    Level& level0 = levels_[0];
    std::vector<i64vec3> touched;
    for (i64 kz = k0.z; kz <= k1.z; ++kz)
        for (i64 ky = k0.y; ky <= k1.y; ++ky)
            for (i64 kx = k0.x; kx <= k1.x; ++kx) {
                const i64vec3 key(kx, ky, kz);
                auto it = level0.chunks.find(key);
                if (it == level0.chunks.end() || !it->second.ready) continue;
                Entry& e = it->second;
                Modified before; // the ground without the player's work, where dunes will move it (D-G51)
                const bool keep = (e.sandGap >= 0.0f || e.waterMoves || e.seaMoves || stormMoves_) && !modified_.count(key);
                if (keep) before = {nullptr, e.chunk ? std::shared_ptr<const Chunk>(e.chunk->clone()) : nullptr, e.uniform, e.sandShift, e.sandGap, e.water, e.waterMoves, e.seaMoves, e.storm, true};
                if (!e.chunk) {
                    e.chunk = std::make_shared<Chunk>();
                    if (e.uniform != AIR)
                        for (int z = 0; z < CHUNK_SIZE; ++z)
                            for (int y = 0; y < CHUNK_SIZE; ++y)
                                for (int x = 0; x < CHUNK_SIZE; ++x) e.chunk->set(x, y, z, e.uniform);
                }
                bool changed = false;
                const i64vec3 base = key * static_cast<i64>(CHUNK_SIZE);
                for (int z = 0; z < CHUNK_SIZE; ++z)
                    for (int y = 0; y < CHUNK_SIZE; ++y)
                        for (int x = 0; x < CHUNK_SIZE; ++x) {
                            const dvec3 p = dvec3(base + i64vec3(x, y, z)) + 0.5;
                            if (glm::length(p - center) > radius) continue;
                            const MaterialId cur = e.chunk->get(x, y, z);
                            if (material == AIR) {
                                if (cur == AIR) continue;
                            } else if (cur != AIR && !materials_.isPlant(cur) && !materials_.isLiquid(cur)) {
                                continue;
                            }
                            e.chunk->set(x, y, z, material);
                            changed = true;
                        }
                if (!changed) continue;
                if (keep) modified_[key] = std::move(before);
                modified_[key].chunk = e.chunk;
                refreshEntry(0, key, e);
                touched.push_back(key);
            }
    if (touched.empty()) return;
    gpu_.uploadGrid(0, level0.slots, level0.committedMin);

    // Propagate to coarser levels so edits stay visible from afar.
    for (int l = 1; l < settings_.levels; ++l) {
        Level& level = levels_[l];
        const i64 factor = i64(1) << l;
        bool any = false;
        for (const i64vec3& key0 : touched) {
            const i64vec3 key = floorDiv(key0, factor);
            auto it = level.chunks.find(key);
            if (it == level.chunks.end() || !it->second.ready) continue;
            Entry& e = it->second;
            if (!e.chunk) {
                e.chunk = std::make_shared<Chunk>();
                if (e.uniform != AIR)
                    for (int z = 0; z < CHUNK_SIZE; ++z)
                        for (int y = 0; y < CHUNK_SIZE; ++y)
                            for (int x = 0; x < CHUNK_SIZE; ++x) e.chunk->set(x, y, z, e.uniform);
            }
            downsampleInto(*e.chunk, l, key, key0, *modified_[key0].chunk);
            refreshEntry(l, key, e);
            any = true;
        }
        if (any) gpu_.uploadGrid(l, level.slots, level.committedMin);
    }
}

World::Stats World::stats() const {
    Stats s;
    for (int l = 0; l < settings_.levels; ++l) {
        s.chunks[l] = levels_[l].chunks.size();
        s.committedLevels += levels_[l].hasCommitted;
        s.waitingForGpu += levels_[l].gpuRetry.size();
        s.syncedLevels += levels_[l].hasCommitted && levels_[l].hasTarget && levels_[l].committedMin == levels_[l].targetMin;
    }
    s.gpuChunks = gpuChunks_;
    s.chunksGenerated = chunksGenerated_;
    for (const Level& level : levels_) s.queuedChunks += level.queue.size(); // may hold a few stale entries
    s.chunkJobs = static_cast<size_t>(std::max(inFlight_->load(), 0));
    s.pendingJobs = jobs_.pending() + s.queuedChunks;
    s.modifiedChunks = modified_.size();
    if (sandMoves_ || waterMoves_ || stormMoves_)
        for (const Level& level : levels_)
            for (const auto& [key, e] : level.chunks) s.staleChunks += e.stale;
    return s;
}

} // namespace vox
