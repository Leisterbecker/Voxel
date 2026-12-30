#pragma once
// Work on far land in the background (D-G61): whoever asks the generator about land nobody has looked at yet waits for its
// hydrology tiles, about a second each. The main thread must not do that, so a jump first works out where it leads and what
// the first frames there will ask for, and the traveller is moved once that is known.

#include "core/JobSystem.hpp"
#include "world/Orography.hpp"
#include "world/WorldGenerator.hpp"

#include <atomic>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace game {

using namespace vox;

struct Landing {
    dvec3 position{0};  // level-0 voxels
    double lift = 0.0;  // metres above
    std::string name;   // for the log, empty = none
    Orography::Heights air{}; // the mountains around for wind and clouds, empty = read on arrival
};
// Runs in a job; throws if there is no such place. `dropped`: nobody waits any more, long searches look at it.
using LandingFn = std::function<Landing(const WorldGenerator&, const std::atomic<bool>& dropped)>;
struct Destination {
    LandingFn where;
    std::optional<dvec2> at{}; // level-0 voxels, where known: the ground there is worked out side by side from the start
    bool near = false;         // the mountains around are known already
};
Destination toPoint(dvec3 position, double lift); // exactly there
Destination toGround(dvec2 at, double lift = 2.0); // on the ground or the water
Destination toPlace(std::string name, dvec3 from); // the nearest place of this name or kind within 20 km

// The places around a point; land nobody knows yet is worked out tile by tile, and given up once `alive` is false.
std::vector<PointOfInterest> placesAround(const WorldGenerator& gen, dvec3 at, double radius, const std::atomic<bool>& alive);

class GroundJobs {
public:
    // Result of a query, filled by a job; read `value` once `done` is true.
    template <class T> struct Query {
        std::atomic<bool> done{false}, dropped{false};
        T value{};
        std::string error;
    };
    template <class T> using Ref = std::shared_ptr<Query<T>>;

    explicit GroundJobs(JobSystem& jobs) : jobs_(jobs) {}
    ~GroundJobs() { stop(); }

    template <class T> Ref<T> ask(const WorldGenerator& gen, float priority, std::function<T(const WorldGenerator&, const std::atomic<bool>& alive)> fn, const char* category) {
        auto q = std::make_shared<Query<T>>();
        auto s = shared_;
        s->inFlight++;
        jobs_.submit(priority, [q, s, g = &gen, fn = std::move(fn)] {
            if (s->alive) {
                try {
                    q->value = fn(*g, s->alive);
                } catch (const std::exception& e) {
                    q->error = e.what();
                }
            }
            q->done = true;
            s->inFlight--;
        }, category);
        return q;
    }
    // Where a jump leads; done when the ground there is worked out as well.
    Ref<Landing> land(const WorldGenerator& gen, Destination to);
    static void drop(Ref<Landing>& landing); // nobody waits for it any more
    // Waits for all jobs: before the generator goes. Queued ones return at once.
    void stop();

private:
    void prepare(const WorldGenerator& gen, dvec2 at, const Ref<Landing>& landing);
    struct Shared {
        std::atomic<bool> alive{true};
        std::atomic<int> inFlight{0};
    };
    JobSystem& jobs_;
    std::shared_ptr<Shared> shared_ = std::make_shared<Shared>();
    std::vector<std::weak_ptr<Query<Landing>>> landings_; // under way
};

} // namespace game
