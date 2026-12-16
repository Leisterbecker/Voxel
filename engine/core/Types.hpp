#pragma once
// Basic types used everywhere in the engine.
#include <cstdint>
#include <cstddef>
#include <glm/glm.hpp>
#include <glm/gtc/type_precision.hpp>

namespace vox {

using i8 = std::int8_t;
using i16 = std::int16_t;
using i32 = std::int32_t;
using i64 = std::int64_t;
using u8 = std::uint8_t;
using u16 = std::uint16_t;
using u32 = std::uint32_t;
using u64 = std::uint64_t;

using glm::vec2;
using glm::vec3;
using glm::vec4;
using glm::ivec2;
using glm::ivec3;
using glm::ivec4;
using glm::uvec3;
using glm::uvec4;
using glm::dvec2;
using glm::dvec3;
using glm::mat4;
using i64vec3 = glm::i64vec3;
using i64vec2 = glm::i64vec2;

// Floor division / modulo for signed integers (rounds toward -infinity).
template <typename T>
constexpr T floorDiv(T a, T b) {
    T q = a / b;
    return (a % b != 0 && ((a < 0) != (b < 0))) ? q - 1 : q;
}
template <typename T>
constexpr T floorMod(T a, T b) {
    T m = a % b;
    return (m != 0 && ((m < 0) != (b < 0))) ? m + b : m;
}
inline i64vec3 floorDiv(i64vec3 a, i64 b) {
    return {floorDiv(a.x, b), floorDiv(a.y, b), floorDiv(a.z, b)};
}
inline i64vec3 floorMod(i64vec3 a, i64 b) {
    return {floorMod(a.x, b), floorMod(a.y, b), floorMod(a.z, b)};
}
inline i64vec3 floorToVoxel(dvec3 p) {
    return {static_cast<i64>(std::floor(p.x)), static_cast<i64>(std::floor(p.y)),
            static_cast<i64>(std::floor(p.z))};
}

} // namespace vox
