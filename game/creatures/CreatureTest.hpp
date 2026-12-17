#pragma once
// Headless creature test (--creature-test seconds): loads the world around --pos without a GPU, spawns creatures
// like the game (plus --creatures species:n), lets the player stand or walk (--move, --gait), and logs per second what
// every creature does (action, pose, distance to the player, sounds). See docs/CREATURES.md.
namespace game {
struct LaunchOptions;
}

namespace game::creatures {
int runCreatureTest(const LaunchOptions& options);
}
