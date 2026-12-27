// figures outdir : concept figures of the peoples (Voxel: factions) in the game's figure grid (2.5 cm voxels like the
// player body, D-P1). Each figure is a list of signed-distance shapes (body first, then clothing as outer layers,
// then painted details), voxelized and rendered on the CPU (orthographic 3/4 view, sun with shadows, voxel AO).
// Writes outdir/<id>.ppm (full figure), outdir/<id>_head.ppm (face close-up) and outdir/scale.ppm (all at one scale).
// Standalone: needs only glm (include path of the engine build).
#include <glm/glm.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <string>
#include <vector>

using glm::vec2;
using glm::vec3;
using glm::vec4;

namespace {

constexpr float V = 0.025f; // voxel size (m), like the player body
constexpr float U = V * 0.5f; // finer head voxels (1.25 cm), option for the heads
bool g_fine = false;        // build face details for the finer head voxels

enum Op { ADD, PAINT, CUT };
enum Kind { BOX, ELL, CONE, FRUST };
struct Prim {
    Kind k = BOX;
    vec3 a{0}, b{0};
    float r0 = 0, r1 = 0, round = 0;
};
float sdf(const Prim& p, vec3 q) {
    switch (p.k) {
    case BOX: {
        const vec3 d = glm::abs(q - p.a) - (p.b - p.round);
        return glm::length(glm::max(d, 0.0f)) + std::min(std::max(d.x, std::max(d.y, d.z)), 0.0f) - p.round;
    }
    case ELL: {
        const vec3 r = glm::max(p.b, vec3(1e-4f));
        return (glm::length((q - p.a) / r) - 1.0f) * std::min(r.x, std::min(r.y, r.z));
    }
    case CONE: { // round cone a -> b, radius r0 -> r1
        const vec3 ba = p.b - p.a;
        const float t = std::clamp(glm::dot(q - p.a, ba) / std::max(1e-8f, glm::dot(ba, ba)), 0.0f, 1.0f);
        return glm::length(q - p.a - ba * t) - glm::mix(p.r0, p.r1, t);
    }
    case FRUST: { // vertical frustum: a = bottom centre, b.y = top y, b.z = depth/width ratio; r0 bottom, r1 top
        const float t = std::clamp((q.y - p.a.y) / std::max(1e-6f, p.b.y - p.a.y), 0.0f, 1.0f);
        const vec2 d(q.x - p.a.x, (q.z - p.a.z) / std::max(0.05f, p.b.z));
        const float rad = glm::length(d) - glm::mix(p.r0, p.r1, t);
        return std::max(rad, std::max(p.a.y - q.y, q.y - p.b.y));
    }
    }
    return 1;
}

struct Shape {
    Prim p;
    bool hasSub = false;
    Prim sub;
    Op op = ADD;
    int col = 0;
    std::vector<vec4> clips; // keep where dot(n, q) + d <= 0
    float shearZ = 0, shearY0 = 0, shearY1 = 1; // stoop: local z shifted forward by shearZ * t^2 above shearY0
    vec3 offset{0};                              // placement in a scene
};
// Local position of a world point for a shape (scene offset, stoop).
vec3 localQ(const Shape& s, vec3 q) {
    vec3 p = q - s.offset;
    if (s.shearZ != 0) {
        const float t = std::clamp((p.y - s.shearY0) / (s.shearY1 - s.shearY0), 0.0f, 1.0f);
        p.z -= s.shearZ * t * t;
    }
    return p;
}
// Conservative world bounds of a shape.
void shapeBounds(const Shape& s, vec3& lo, vec3& hi) {
    const Prim& p = s.p;
    switch (p.k) {
    case BOX: lo = p.a - p.b, hi = p.a + p.b; break;
    case ELL: lo = p.a - p.b, hi = p.a + p.b; break;
    case CONE: {
        const float r = std::max(p.r0, p.r1);
        lo = glm::min(p.a, p.b) - r, hi = glm::max(p.a, p.b) + r;
        break;
    }
    case FRUST: {
        const float r = std::max(p.r0, p.r1);
        lo = vec3(p.a.x - r, p.a.y, p.a.z - r * std::max(1.0f, p.b.z)), hi = vec3(p.a.x + r, p.b.y, p.a.z + r * std::max(1.0f, p.b.z));
        break;
    }
    }
    lo += s.offset - vec3(0.01f), hi += s.offset + vec3(0.01f);
    hi.z += std::max(0.0f, s.shearZ), lo.z += std::min(0.0f, s.shearZ);
}

struct Figure {
    std::string id, label;
    std::vector<vec3> pal{vec3(0)};
    std::vector<bool> glow{false};
    std::vector<Shape> shapes;
    float height = 1.8f;
    vec3 lo{-0.55f, -0.01f, -0.45f}, hi{0.55f, 2.1f, 0.45f};
    float headLo = 1.5f, headHi = 1.8f; // close-up window (y)
    vec3 fineLo{1e9f}, fineHi{-1e9f};    // region of the head part (finer voxels), empty = none
    float view = 0.55f;                  // half width of the full-figure render (m)

    int col(const char* hex, bool emissive = false) {
        unsigned r = 0, g = 0, b = 0;
        std::sscanf(hex + 1, "%02x%02x%02x", &r, &g, &b);
        pal.push_back(vec3(r, g, b) / 255.0f);
        glow.push_back(emissive);
        return static_cast<int>(pal.size()) - 1;
    }
    int colv(vec3 rgb, bool emissive = false) {
        pal.push_back(glm::clamp(rgb, vec3(0), vec3(1)));
        glow.push_back(emissive);
        return static_cast<int>(pal.size()) - 1;
    }
    float shearZ = 0, shearY0 = 0, shearY1 = 1; // stoop for the shapes added from now on
    Shape& add(Prim p, int c, Op op = ADD) {
        shapes.push_back({p, false, {}, op, c, {}, shearZ, shearY0, shearY1, vec3(0)});
        return shapes.back();
    }
    float stoopAt(float y) const {
        if (shearZ == 0) return 0;
        const float t = std::clamp((y - shearY0) / (shearY1 - shearY0), 0.0f, 1.0f);
        return shearZ * t * t;
    }
};

Prim box(vec3 c, vec3 h, float r = 0) { return {BOX, c, h, 0, 0, r}; }
Prim ell(vec3 c, vec3 r) { return {ELL, c, r, 0, 0, 0}; }
Prim cone(vec3 a, vec3 b, float r0, float r1) { return {CONE, a, b, r0, r1, 0}; }
Prim frust(float y0, float y1, float r0, float r1, float depth = 1.0f, vec3 c = vec3(0)) {
    return {FRUST, vec3(c.x, y0, c.z), vec3(0, y1, depth), r0, r1, 0};
}
vec4 below(float y) { return {0, 1, 0, -y}; }  // keep y <= y
vec4 above(float y) { return {0, -1, 0, y}; }  // keep y >= y
vec4 front(float z) { return {0, 0, -1, z}; }  // keep z >= z
vec4 behind(float z) { return {0, 0, 1, -z}; } // keep z <= z

// ---------------------------------------------------------------- humanoid skeleton and body
struct Body {
    float H = 1.75f;      // height
    float heads = 6.8f;   // height in head heights (stylisation)
    float legShare = 0.47f;
    float shoulder = 0.46f, hip = 0.36f, depth = 0.24f;
    float limb = 1.1f;    // limb thickness factor
    float belly = 0.2f;   // 0 flat .. 1 big
    float armOut = 0.10f; // A-pose (rad)
    float neckFwd = 0.0f, neckDrop = 0.0f; // hunched posture: head forward and down (m)
    float armFwd = 0.0f;                    // hands forward (m), for stooped figures
    // derived
    float h = 0, chinY = 0, shoulderY = 0, waistY = 0, hipY = 0;
    vec3 shL, shR, elL, elR, wrL, wrR, hpL, hpR, knL, knR, anL, anR;
    vec3 headC;
    void build() {
        h = H / heads;
        chinY = H - h;
        shoulderY = chinY - 0.045f * H;
        hipY = H * legShare;
        waistY = hipY + (shoulderY - hipY) * 0.36f;
        const float sx = shoulder * 0.5f - 0.045f * limb;
        shL = vec3(-sx, shoulderY - 0.035f, 0), shR = vec3(sx, shoulderY - 0.035f, 0);
        const float upper = (shoulderY - hipY) * 0.62f + 0.02f, fore = upper * 0.88f;
        const vec3 dl(-std::sin(armOut), -std::cos(armOut), 0.03f), dr(std::sin(armOut), -std::cos(armOut), 0.03f);
        elL = shL + dl * upper, elR = shR + dr * upper;
        wrL = elL + vec3(dl.x * 0.8f, dl.y, 0.08f) * fore, wrR = elR + vec3(dr.x * 0.8f, dr.y, 0.08f) * fore;
        elL.z += 0.5f * armFwd, elR.z += 0.5f * armFwd, wrL.z += armFwd, wrR.z += armFwd;
        const float hx = hip * 0.5f - 0.075f * limb;
        hpL = vec3(-hx, hipY, 0), hpR = vec3(hx, hipY, 0);
        anL = vec3(-hx - 0.02f, 0.075f, 0), anR = vec3(hx + 0.02f, 0.075f, 0);
        knL = glm::mix(hpL, anL, 0.5f) + vec3(0, 0, 0.015f), knR = glm::mix(hpR, anR, 0.5f) + vec3(0, 0, 0.015f);
        headC = vec3(0, chinY + 0.5f * h - neckDrop, neckFwd);
    }
};

// Individual variation (seed 0 = the standard figure of a people): height, shoulders, hips, depth, limbs, belly, head.
uint32_t g_varSeed = 0;
float varRand(int k) {
    uint32_t h = g_varSeed * 2654435761u ^ static_cast<uint32_t>(k) * 40503u;
    h ^= h >> 15, h *= 0x2c1b3c6du, h ^= h >> 12, h *= 0x297a2d39u, h ^= h >> 15;
    return (h & 0xFFFF) / 32767.5f - 1.0f; // -1..1
}
void vary(Body& b) {
    if (!g_varSeed) return;
    b.H *= 1.0f + 0.055f * varRand(1);
    b.shoulder *= 1.0f + 0.09f * varRand(2);
    b.hip *= 1.0f + 0.08f * varRand(3);
    b.depth *= 1.0f + 0.10f * varRand(4);
    b.limb *= 1.0f + 0.12f * varRand(5);
    b.belly = std::clamp(b.belly + 0.45f * varRand(6), 0.0f, 1.0f);
    b.heads += 0.25f * varRand(7);
}

// Individual colour variation of a palette entry (skin, cloth), only for varied individuals.
void tint(std::vector<vec3>& pal, int idx, float amount, int k) {
    if (!g_varSeed) return;
    pal[idx] = glm::clamp(pal[idx] * vec3(1.0f + amount * varRand(k), 1.0f + amount * varRand(k + 1), 1.0f + amount * varRand(k + 2)), vec3(0), vec3(1));
}

struct Face {
    int skin = 0, hair = 0, eyes = 0, brows = 0, mouth = 0;
    int eyeWhite = 0;       // != 0: two-voxel eyes with a light part
    float nose = 1.0f;      // length factor
    float noseWidth = 1.0f;
    float ears = 1.0f;
    bool pointedEars = false;
    float earUp = 0.10f, earOut = 0.16f; // tip of pointed ears (m per unit of `ears`)
    float jaw = 1.0f;       // jaw width
    float browHeavy = 0.0f; // 0..1: bulging brow ridge (dwarves)
    float faceWidth = 1.0f;
};

// Body in skin (covered later by clothing).
void body(Figure& f, const Body& b, int skin) {
    const float L = b.limb;
    for (int s = 0; s < 2; ++s) {
        const vec3 hp = s ? b.hpR : b.hpL, kn = s ? b.knR : b.knL, an = s ? b.anR : b.anL;
        const vec3 sh = s ? b.shR : b.shL, el = s ? b.elR : b.elL, wr = s ? b.wrR : b.wrL;
        f.add(cone(hp, kn, 0.078f * L, 0.056f * L), skin);
        f.add(cone(kn, an, 0.056f * L, 0.040f * L), skin);
        f.add(box(vec3(an.x, 0.035f, 0.045f), vec3(0.045f * L, 0.035f, 0.11f), 0.02f), skin); // foot
        f.add(cone(sh, el, 0.052f * L, 0.040f * L), skin);
        f.add(cone(el, wr, 0.040f * L, 0.031f * L), skin);
        const vec3 hd = glm::normalize(wr - el);
        f.add(box(wr + hd * 0.05f * L, vec3(0.022f * L, 0.05f * L, 0.04f * L), 0.015f), skin); // hand
    }
    // pelvis and torso
    f.add(box(vec3(0, b.hipY + 0.03f, 0), vec3(b.hip * 0.5f, 0.10f, b.depth * 0.48f), 0.05f), skin);
    f.add(frust(b.waistY - 0.06f, b.shoulderY - 0.03f, b.hip * 0.46f, b.shoulder * 0.5f - 0.03f, b.depth / b.shoulder * 1.05f), skin);
    f.add(frust(b.shoulderY - 0.05f, b.shoulderY + 0.01f, b.shoulder * 0.5f - 0.06f, 0.07f, b.depth / b.shoulder * 1.1f), skin);
    f.add(ell(vec3(0, b.shoulderY - 0.045f, 0), vec3(b.shoulder * 0.5f, 0.055f, b.depth * 0.5f)), skin); // shoulders
    f.add(cone(vec3(0, b.shoulderY - 0.04f, 0), vec3(0, b.headC.y - 0.5f * b.h + 0.03f, b.headC.z - 0.01f), 0.055f * L, 0.05f * L), skin); // neck
    if (b.belly > 0.02f) f.add(ell(vec3(0, b.waistY + 0.01f, b.depth * 0.08f * b.belly), vec3(b.hip * 0.46f + 0.02f * b.belly, 0.15f, b.depth * (0.42f + 0.28f * b.belly))), skin);
}

void head(Figure& f, const Body& b, const Face& fc) {
    const float h = b.h, W = fc.faceWidth;
    const vec3 c = b.headC;
    f.add(ell(c + vec3(0, 0.05f * h, -0.02f * h), vec3(0.37f * h * W, 0.50f * h, 0.46f * h)), fc.skin);
    f.add(box(c + vec3(0, -0.20f * h, 0.06f * h), vec3(0.27f * h * W * fc.jaw, 0.22f * h, 0.30f * h), 0.11f * h), fc.skin);
    const float fz = 0.40f * h; // face plane
    if (fc.browHeavy > 0)
        f.add(box(c + vec3(0, 0.13f * h, fz + 0.01f), vec3(0.30f * h * W, 0.05f * h, 0.04f + 0.02f * fc.browHeavy), 0.02f), fc.skin);
    // nose
    f.add(box(c + vec3(0, -0.03f * h, fz + 0.02f * fc.nose), vec3(0.055f * h * fc.noseWidth + 0.3f * V, 0.11f * h * (0.8f + 0.2f * fc.nose), 0.025f * fc.nose + 0.01f), 0.01f),
          fc.skin);
    // ears
    for (int s = -1; s <= 1; s += 2) {
        if (fc.pointedEars)
            f.add(cone(c + vec3(s * 0.34f * h * W, 0.02f * h, -0.02f * h), c + vec3(s * (0.34f * h * W + fc.earOut * fc.ears), fc.earUp * fc.ears, -0.06f * h - 0.04f * fc.ears), 0.16f * h, 0.015f), fc.skin);
        else
            f.add(ell(c + vec3(s * 0.36f * h * W, 0.0f, -0.02f * h), vec3(0.05f * h, 0.12f * h * fc.ears, 0.08f * h * fc.ears)), fc.skin);
    }
    const float eyeY = c.y + 0.06f * h, eyeX = 0.15f * h * W;
    if (g_fine) { // finer head voxels: eye white and iris, lids, shaped brows, nostrils, two lips
        const vec3 sk = f.pal[fc.skin];
        const int lid = f.colv(sk * 0.72f), nostril = f.colv(sk * 0.5f), lip = f.colv(glm::mix(sk, vec3(0.62f, 0.30f, 0.28f), 0.35f) * 0.92f);
        const int white = fc.eyeWhite ? fc.eyeWhite : f.col("#e6e0d4");
        const float big = fc.eyeWhite ? 1.5f : 1.0f, d = 0.07f * h;
        const float zf = c.z + fz;
        for (int s = -1; s <= 1; s += 2) {
            f.add(box(vec3(s * eyeX, eyeY, zf), vec3(1.5f * U * big, 1.0f * U * big, d)), white, PAINT);
            f.add(box(vec3(s * (eyeX - 0.3f * U), eyeY - 0.2f * U, zf), vec3(0.55f * U * big, 1.0f * U * big, d)), fc.eyes, PAINT);
            f.add(box(vec3(s * eyeX, eyeY + (1.0f * big + 0.6f) * U, zf), vec3(1.6f * U * big, 0.5f * U, d)), lid, PAINT);
            f.add(box(vec3(s * (eyeX + 0.4f * U), eyeY + 0.12f * h + (big - 1) * 2 * U, zf), vec3(2.1f * U, 0.5f * U, 0.2f * h)), fc.brows, PAINT);
            f.add(box(vec3(s * (eyeX - 1.6f * U), eyeY + 0.12f * h - 0.6f * U + (big - 1) * 2 * U, zf), vec3(0.6f * U, 0.5f * U, 0.2f * h)), fc.brows, PAINT);
            const float noseBot = c.y - 0.03f * h - 0.11f * h * (0.8f + 0.2f * fc.nose);
            f.add(box(vec3(s * 1.0f * U, noseBot + 0.5f * U, zf + 0.025f * fc.nose + 0.03f), vec3(0.5f * U, 0.5f * U, 0.06f * h)), nostril, PAINT);
        }
        f.add(box(vec3(0, c.y - 0.25f * h, zf), vec3(0.08f * h * W, 0.5f * U, 0.2f * h)), fc.mouth, PAINT);
        f.add(box(vec3(0, c.y - 0.25f * h - U, zf), vec3(0.055f * h * W, 0.5f * U, 0.2f * h)), lip, PAINT);
        return;
    }
    // painted features (deep boxes recolour the surface voxels of the face)
    for (int s = -1; s <= 1; s += 2) {
        if (fc.eyeWhite) {
            f.add(box(vec3(s * (eyeX + 0.3f * V), eyeY + 0.3f * V, c.z + fz), vec3(0.75f * V, 0.9f * V, 0.12f * h)), fc.eyeWhite, PAINT);
            f.add(box(vec3(s * (eyeX - 0.2f * V), eyeY, c.z + fz), vec3(0.5f * V, 0.5f * V, 0.12f * h)), fc.eyes, PAINT);
        } else {
            f.add(box(vec3(s * eyeX, eyeY, c.z + fz), vec3(0.55f * V, 0.55f * V, 0.2f * h)), fc.eyes, PAINT);
        }
        f.add(box(vec3(s * eyeX, eyeY + 0.12f * h + (fc.eyeWhite ? V : 0), c.z + fz), vec3(0.09f * h, 0.5f * V, 0.25f * h)), fc.brows, PAINT);
    }
    f.add(box(vec3(0, c.y - 0.26f * h, c.z + fz), vec3(0.09f * h * W, 0.5f * V, 0.25f * h)), fc.mouth, PAINT);
}

// Hair helpers
void hairCap(Figure& f, const Body& b, int c, float fringe = 0.15f, float back = -0.25f, float thick = 0.06f) {
    const float h = b.h;
    const vec3 hc = b.headC + vec3(0, 0.06f * h, -0.03f * h);
    const vec3 r(0.37f * h + thick * h, 0.50f * h + thick * h, 0.47f * h + thick * h);
    f.add(ell(hc, r), c).clips = {above(b.headC.y + fringe * h)};
    f.add(ell(hc, r), c).clips = {behind(-0.08f * h), above(b.headC.y + back * h)};
}
void beard(Figure& f, const Body& b, int c, float size = 1.0f, float len = 0.0f, float width = 1.0f) {
    const float h = b.h;
    const vec3 c0 = b.headC + vec3(0, -0.27f * h, 0.12f * h);
    f.add(ell(c0, vec3(0.33f * h * width, 0.30f * h * size, 0.32f * h * std::sqrt(width))), c).clips = {below(b.headC.y - 0.12f * h + (width - 1.0f) * 0.1f * h), front(-0.05f * h)};
    f.add(box(b.headC + vec3(0, -0.17f * h, 0.42f * h), vec3(0.14f * h * width, 0.035f * h * width, 0.05f * h), 0.01f), c); // moustache
    if (len > 0) f.add(cone(c0 + vec3(0, -0.1f * h, 0.05f * h), c0 + vec3(0, -0.1f * h - len, 0.14f * h + 0.05f * len), 0.26f * h * width, 0.14f * h * width), c);
}

// Clothing helpers (outer layers, slightly bigger than the body)
void shirt(Figure& f, const Body& b, int c, float sleeve = 1.0f, float e = 0.012f) {
    const float L = b.limb;
    if (b.belly > 0.02f) f.add(ell(vec3(0, b.waistY + 0.01f, b.depth * 0.08f * b.belly), vec3(b.hip * 0.46f + 0.02f * b.belly + e, 0.15f + e, b.depth * (0.42f + 0.28f * b.belly) + e)), c);
    f.add(frust(b.waistY - 0.08f, b.shoulderY - 0.03f, b.hip * 0.48f + e, b.shoulder * 0.5f - 0.03f + e, b.depth / b.shoulder * 1.1f), c);
    f.add(frust(b.shoulderY - 0.05f, b.shoulderY + 0.015f, b.shoulder * 0.5f - 0.06f + e, 0.075f + e, b.depth / b.shoulder * 1.15f), c); // trapezius slope
    f.add(ell(vec3(0, b.shoulderY - 0.045f, 0), vec3(b.shoulder * 0.5f + e, 0.058f + e, b.depth * 0.5f + e)), c);
    for (int s = 0; s < 2; ++s) {
        const vec3 sh = s ? b.shR : b.shL, el = s ? b.elR : b.elL, wr = s ? b.wrR : b.wrL;
        if (sleeve > 0) f.add(cone(sh, el, 0.052f * L + e, 0.041f * L + e), c);
        if (sleeve > 0.5f) f.add(cone(el, glm::mix(el, wr, std::min(1.0f, (sleeve - 0.5f) * 2.0f)), 0.041f * L + e, 0.033f * L + e), c);
    }
}
void trousers(Figure& f, const Body& b, int c, float to = 1.0f, float e = 0.010f) {
    const float L = b.limb;
    f.add(box(vec3(0, b.hipY + 0.02f, 0), vec3(b.hip * 0.5f + e, 0.10f, b.depth * 0.48f + e), 0.05f), c);
    for (int s = 0; s < 2; ++s) {
        const vec3 hp = s ? b.hpR : b.hpL, kn = s ? b.knR : b.knL, an = s ? b.anR : b.anL;
        f.add(cone(hp, kn, 0.078f * L + e, 0.057f * L + e), c);
        if (to > 0.5f) f.add(cone(kn, glm::mix(kn, an, (to - 0.5f) * 2.0f), 0.057f * L + e, 0.043f * L + e), c);
    }
}
void boots(Figure& f, const Body& b, int c, float shaft = 0.25f, float e = 0.016f) {
    const float L = b.limb;
    for (int s = 0; s < 2; ++s) {
        const vec3 kn = s ? b.knR : b.knL, an = s ? b.anR : b.anL;
        f.add(cone(an, glm::mix(an, kn, shaft), 0.043f * L + e, 0.050f * L + e), c);
        f.add(box(vec3(an.x, 0.04f, 0.05f), vec3(0.05f * L + e * 0.6f, 0.042f, 0.12f + e * 0.5f), 0.025f), c);
    }
}
void skirt(Figure& f, const Body& b, int c, float bottom, float flare, float e = 0.02f) {
    f.add(frust(bottom, b.waistY + 0.02f, b.hip * 0.5f + e + flare, b.hip * 0.46f + e, b.depth / b.hip * 1.25f), c);
}
void belt(Figure& f, const Body& b, int c, float y, float w = 0.035f, float e = 0.025f) {
    e += 0.035f * b.belly;
    f.add(frust(y - w, y + w, b.hip * 0.49f + e, b.hip * 0.49f + e, b.depth / b.hip * 1.2f + 0.3f * b.belly), c);
}
void gloves(Figure& f, const Body& b, int c, float cuff = 0.3f) {
    for (int s = 0; s < 2; ++s) {
        const vec3 el = s ? b.elR : b.elL, wr = s ? b.wrR : b.wrL;
        const vec3 hd = glm::normalize(wr - el);
        f.add(cone(glm::mix(wr, el, cuff), wr, 0.044f * b.limb, 0.04f * b.limb), c);
        f.add(box(wr + hd * 0.05f * b.limb, vec3(0.03f * b.limb, 0.055f * b.limb, 0.047f * b.limb), 0.02f), c);
    }
}
// horizontal stripes painted every `period` voxels (quilting, knitted, striped cloth)
void stripes(Figure& f, int c, float y0, float y1, float period, vec3 lo, vec3 hi) {
    for (float y = y0; y < y1; y += period) f.add(box(vec3((lo.x + hi.x) * 0.5f, y, (lo.z + hi.z) * 0.5f), vec3((hi.x - lo.x) * 0.5f, 0.45f * V, (hi.z - lo.z) * 0.5f)), c, PAINT);
}
// vertical stripes painted every `period` along x
void vstripes(Figure& f, int c, float x0, float x1, float period, float w, vec3 lo, vec3 hi) {
    for (float x = x0; x < x1; x += period) f.add(box(vec3(x, (lo.y + hi.y) * 0.5f, (lo.z + hi.z) * 0.5f), vec3(w * 0.5f, (hi.y - lo.y) * 0.5f, (hi.z - lo.z) * 0.5f)), c, PAINT);
}
// mail: checker of dark voxels over a region
void mail(Figure& f, int c, vec3 lo, vec3 hi) {
    for (float y = lo.y; y < hi.y; y += 2 * V)
        for (float x = lo.x; x < hi.x; x += 2 * V)
            f.add(box(vec3(x + ((int)std::lround(y / V / 2) % 2) * V, y, (lo.z + hi.z) * 0.5f), vec3(0.45f * V, 0.45f * V, (hi.z - lo.z) * 0.5f)), c, PAINT);
}

// ---------------------------------------------------------------- the figures
std::vector<Figure> makeFigures() {
    std::vector<Figure> out;
    auto setHead = [](Figure& f, const Body& b) {
        f.height = b.H;
        f.headLo = b.headC.y - 0.6f * b.h - 0.06f;
        f.headHi = b.headC.y + 0.5f * b.h + 0.10f;
        f.hi.y = b.H + 0.25f;
        f.fineLo = b.headC - vec3(0.8f * b.h, 0.62f * b.h, 0.8f * b.h);
        f.fineHi = b.headC + vec3(0.8f * b.h, 0.75f * b.h, 0.9f * b.h);
    };

    { // Landvolk, Mann: linen shirt, green wool tunic, hose, turnshoes, hood with shoulder cape (down)
        Figure f{"land_m", "Haldinger (Mann)"};
        Body b; b.H = 1.76f; vary(b); b.build(); setHead(f, b);
        Face fc; fc.skin = f.col("#d9a47f"); fc.hair = f.col("#5a3a20"); fc.eyes = f.col("#2a2420"); fc.brows = fc.hair; fc.mouth = f.col("#9a5a48");
        body(f, b, fc.skin);
        head(f, b, fc);
        hairCap(f, b, fc.hair, 0.16f, -0.28f);
        beard(f, b, fc.hair, 0.7f);
        const int linen = f.col("#cdbf9a"), tunic = f.col("#5b6e3a"), trim = f.col("#3b4726"), hose = f.col("#6a5440"), shoe = f.col("#3b2a1c"),
                  beltC = f.col("#3a2716"), hood = f.col("#8a5a30");
        trousers(f, b, hose);
        shirt(f, b, linen, 1.0f);
        shirt(f, b, tunic, 0.75f, 0.022f);
        skirt(f, b, tunic, b.hipY - 0.20f, 0.03f);
        f.add(frust(b.hipY - 0.20f, b.hipY - 0.17f, b.hip * 0.5f + 0.055f, b.hip * 0.5f + 0.05f, b.depth / b.hip * 1.25f), trim);
        belt(f, b, beltC, b.waistY - 0.02f);
        f.add(box(vec3(0.10f, b.waistY - 0.09f, 0.10f), vec3(0.035f, 0.05f, 0.02f), 0.01f), beltC); // pouch
        boots(f, b, shoe, 0.08f);
        // hood down: shoulder cape and gathered hood at the back of the neck, liripipe tail
        f.add(frust(b.shoulderY - 0.15f, b.shoulderY + 0.04f, b.shoulder * 0.5f + 0.05f, 0.09f, 0.75f), hood);
        f.add(ell(vec3(0, b.chinY + 0.02f, -0.11f), vec3(0.11f, 0.08f, 0.07f)), hood);
        f.add(cone(vec3(0, b.chinY, -0.15f), vec3(0, b.waistY, -0.17f), 0.03f, 0.012f), hood);
        out.push_back(f);
    }
    { // Landvolk, Frau: dress, apron, laced bodice, linen coif, long braid
        Figure f{"land_f", "Haldinger (Frau)"};
        Body b; b.H = 1.66f; b.shoulder = 0.41f; b.hip = 0.39f; b.depth = 0.22f; b.limb = 1.0f; vary(b); b.build(); setHead(f, b);
        Face fc; fc.skin = f.col("#e0ae8a"); fc.hair = f.col("#8a5a2a"); fc.eyes = f.col("#3a4a3a"); fc.brows = fc.hair; fc.mouth = f.col("#8a4a44");
        fc.jaw = 0.85f; fc.nose = 0.7f;
        body(f, b, fc.skin);
        head(f, b, fc);
        hairCap(f, b, fc.hair, 0.12f, -0.30f);
        f.add(cone(b.headC + vec3(0, -0.1f * b.h, -0.42f * b.h), vec3(0, b.waistY + 0.05f, -0.16f), 0.035f, 0.02f), fc.hair); // braid
        const int dress = f.col("#8c3b2e"), bodice = f.col("#4a2a22"), apron = f.col("#d8cfb5"), coif = f.col("#ece4d0"), shoe = f.col("#3b2a1c"),
                  lace = f.col("#d8cfb5");
        shirt(f, b, apron, 0.85f);                  // chemise sleeves
        shirt(f, b, dress, 0.0f, 0.02f);            // dress body
        f.add(frust(b.waistY - 0.05f, b.shoulderY - 0.06f, b.hip * 0.47f + 0.035f, b.shoulder * 0.5f - 0.03f + 0.03f, b.depth / b.shoulder * 1.15f), bodice);
        for (float y = b.waistY; y < b.shoulderY - 0.08f; y += 3 * V) f.add(box(vec3(0, y, 0.2f), vec3(0.03f, 0.45f * V, 0.1f)), lace, PAINT);
        skirt(f, b, dress, 0.03f, 0.13f);
        f.add(box(vec3(0, b.hipY - 0.15f, 0.14f), vec3(0.13f, b.waistY - (b.hipY - 0.15f) * 0.5f - 0.1f, 0.03f), 0.01f), apron).clips = {below(b.waistY)};
        boots(f, b, shoe, 0.05f);
        // coif: linen cap over the crown, tied under the chin
        f.add(ell(b.headC + vec3(0, 0.12f * b.h, -0.06f * b.h), vec3(0.43f * b.h, 0.45f * b.h, 0.52f * b.h)), coif).clips = {above(b.headC.y + 0.05f * b.h), behind(0.3f * b.h)};
        out.push_back(f);
    }
    { // Landvolk, Waffenknecht: quilted gambeson, mail coif, kettle hat (armour over clothing)
        Figure f{"land_soldier", "Haldinger (Rüstung)"};
        Body b; b.H = 1.78f; b.shoulder = 0.48f; vary(b); b.build(); setHead(f, b);
        Face fc; fc.skin = f.col("#c99474"); fc.hair = f.col("#3a2a1a"); fc.eyes = f.col("#2a2420"); fc.brows = fc.hair; fc.mouth = f.col("#8a5040");
        body(f, b, fc.skin);
        head(f, b, fc);
        beard(f, b, fc.hair, 0.8f);
        const int gamb = f.col("#b8a27a"), quilt = f.col("#9a845e"), mailC = f.col("#8a8d90"), mailD = f.col("#5a5d62"), hat = f.col("#6a6e72"),
                  hose = f.col("#4a4a52"), shoe = f.col("#3b2a1c"), beltC = f.col("#3a2716"), surcoat = f.col("#2d4a7a"), sur2 = f.col("#c9a13a");
        trousers(f, b, hose);
        shirt(f, b, gamb, 1.0f, 0.03f);
        skirt(f, b, gamb, b.hipY - 0.22f, 0.03f, 0.03f);
        stripes(f, quilt, b.hipY - 0.22f, b.shoulderY, 3 * V, vec3(-0.5f, 0, -0.3f), vec3(0.5f, 0, 0.3f));
        // tabard in the colours of the lord
        f.add(box(vec3(0, (b.hipY - 0.18f + b.shoulderY) * 0.5f, 0.0f), vec3(0.15f, (b.shoulderY - b.hipY + 0.18f) * 0.5f, b.depth * 0.5f + 0.05f), 0.01f), surcoat);
        f.add(box(vec3(0, b.waistY + 0.10f, 0.2f), vec3(0.03f, 0.08f, 0.1f)), sur2, PAINT);
        f.add(box(vec3(0, b.waistY + 0.12f, 0.2f), vec3(0.07f, 0.025f, 0.1f)), sur2, PAINT);
        belt(f, b, beltC, b.waistY - 0.03f, 0.03f, 0.06f);
        gloves(f, b, beltC);
        boots(f, b, shoe, 0.3f);
        // mail coif: hood of mail around face and over the shoulders
        f.add(ell(b.headC + vec3(0, 0.02f * b.h, -0.04f * b.h), vec3(0.47f * b.h, 0.58f * b.h, 0.55f * b.h)), mailC).hasSub = true;
        f.shapes.back().sub = box(b.headC + vec3(0, -0.04f * b.h, 0.5f * b.h), vec3(0.27f * b.h, 0.30f * b.h, 0.3f * b.h), 0.05f);
        f.add(frust(b.shoulderY - 0.10f, b.chinY + 0.04f, b.shoulder * 0.5f + 0.02f, 0.13f, 0.8f), mailC);
        mail(f, mailD, vec3(-0.4f, b.shoulderY - 0.10f, -0.4f), vec3(0.4f, b.H, 0.4f));
        // kettle hat: dome and broad brim
        f.add(ell(b.headC + vec3(0, 0.25f * b.h, -0.03f * b.h), vec3(0.47f * b.h, 0.40f * b.h, 0.53f * b.h)), hat).clips = {above(b.headC.y + 0.18f * b.h)};
        f.add(frust(b.headC.y + 0.16f * b.h, b.headC.y + 0.22f * b.h, 0.80f * b.h, 0.75f * b.h, 1.0f, vec3(0, 0, -0.03f * b.h)), hat);
        out.push_back(f);
    }
    { // Eisvolk: stocky, round broad face, knee-length fur parka with ruff, chin tattoo
        Figure f{"ice", "Nauri"};
        Body b; b.H = 1.68f; b.heads = 6.4f; b.shoulder = 0.50f; b.hip = 0.40f; b.depth = 0.27f; b.limb = 1.25f; b.belly = 0.35f; vary(b); b.build(); setHead(f, b);
        Face fc; fc.skin = f.col("#c99a72"); fc.hair = f.col("#1e1a18"); fc.eyes = f.col("#1a1410"); fc.brows = fc.hair; fc.mouth = f.col("#8a5040");
        fc.faceWidth = 1.12f; fc.nose = 0.6f; fc.noseWidth = 1.3f; fc.jaw = 1.1f;
        body(f, b, fc.skin);
        head(f, b, fc);
        hairCap(f, b, fc.hair, 0.12f, -0.3f);
        const int tat = f.col("#4a4058");
        for (int s = -1; s <= 1; ++s) f.add(box(vec3(s * 0.05f * b.h, b.headC.y - 0.38f * b.h, 0.4f * b.h), vec3(0.45f * V, 0.08f * b.h, 0.3f * b.h)), tat, PAINT);
        const int fur = f.col("#bfae94"), furD = f.col("#8a7a62"), ruff = f.col("#eeeae0"), boot = f.col("#6a5a48"), mitt = f.col("#5a4a3a");
        trousers(f, b, furD);
        shirt(f, b, fur, 1.0f, 0.04f);
        skirt(f, b, fur, b.knL.y - 0.02f, 0.06f, 0.05f);
        f.add(frust(b.knL.y - 0.04f, b.knL.y + 0.03f, b.hip * 0.5f + 0.13f, b.hip * 0.5f + 0.12f, b.depth / b.hip * 1.25f), ruff); // hem trim
        belt(f, b, furD, b.waistY - 0.02f, 0.03f, 0.07f);
        gloves(f, b, mitt, 0.45f);
        for (int s = 0; s < 2; ++s) { // cuffs
            const vec3 el = s ? b.elR : b.elL, wr = s ? b.wrR : b.wrL;
            f.add(cone(glm::mix(wr, el, 0.45f), glm::mix(wr, el, 0.30f), 0.065f * b.limb, 0.065f * b.limb), ruff);
        }
        boots(f, b, boot, 0.55f, 0.03f);
        // hood up with a big ruff ring around the face
        f.add(ell(b.headC + vec3(0, 0.04f * b.h, -0.06f * b.h), vec3(0.52f * b.h, 0.62f * b.h, 0.58f * b.h)), fur).hasSub = true;
        f.shapes.back().sub = ell(b.headC + vec3(0, -0.05f * b.h, 0.55f * b.h), vec3(0.33f * b.h, 0.42f * b.h, 0.45f * b.h));
        f.add(ell(b.headC + vec3(0, -0.04f * b.h, 0.30f * b.h), vec3(0.58f * b.h, 0.66f * b.h, 0.22f * b.h)), ruff).hasSub = true;
        f.shapes.back().sub = ell(b.headC + vec3(0, -0.05f * b.h, 0.5f * b.h), vec3(0.34f * b.h, 0.43f * b.h, 0.5f * b.h));
        out.push_back(f);
    }
    { // Wüstenvolk: tall and slender, layered robe, indigo turban and veil, kohl, brass sash
        Figure f{"desert", "Tamareth"};
        Body b; b.H = 1.83f; b.heads = 7.0f; b.shoulder = 0.43f; b.hip = 0.33f; b.depth = 0.21f; b.limb = 0.95f; b.legShare = 0.49f; b.belly = 0.1f; vary(b); b.build(); setHead(f, b);
        Face fc; fc.skin = f.col("#8d5a3b"); fc.hair = f.col("#1a1210"); fc.eyes = f.col("#1a1210"); fc.brows = fc.hair; fc.mouth = f.col("#5a3022");
        fc.faceWidth = 0.92f; fc.nose = 1.3f; fc.noseWidth = 0.8f;
        body(f, b, fc.skin);
        head(f, b, fc);
        const int kohl = f.col("#141010");
        for (int s = -1; s <= 1; s += 2) f.add(box(vec3(s * (0.15f * b.h * 0.92f + 1.2f * V), b.headC.y + 0.06f * b.h, 0.4f * b.h), vec3(0.5f * V, 0.45f * V, 0.2f * b.h)), kohl, PAINT);
        const int robe = f.col("#e8dcc0"), robeD = f.col("#c8b894"), indigo = f.col("#2d3e6e"), sash = f.col("#b0823a"), sandal = f.col("#6a4a2a");
        shirt(f, b, robe, 1.0f, 0.03f);
        skirt(f, b, robe, 0.07f, 0.08f, 0.03f);
        // open outer coat in indigo: back and sides, open at the front
        f.add(frust(0.25f, b.shoulderY + 0.01f, b.hip * 0.5f + 0.10f, b.shoulder * 0.5f + 0.025f, b.depth / b.shoulder * 1.3f), indigo).hasSub = true;
        f.shapes.back().sub = box(vec3(0, 1.0f, 0.3f), vec3(0.09f, 1.2f, 0.2f));
        belt(f, b, sash, b.waistY - 0.02f, 0.05f, 0.04f);
        f.add(box(vec3(0.08f, b.waistY - 0.18f, 0.13f), vec3(0.03f, 0.14f, 0.012f)), sash); // hanging sash end
        boots(f, b, sandal, 0.0f, 0.004f);
        // turban (wrapped, larger than the head) and veil over the lower face
        f.add(ell(b.headC + vec3(0, 0.30f * b.h, -0.04f * b.h), vec3(0.50f * b.h, 0.38f * b.h, 0.56f * b.h)), indigo).clips = {above(b.headC.y + 0.12f * b.h)};
        stripes(f, robeD, b.headC.y + 0.2f * b.h, b.H + 0.1f, 2.5f * V, vec3(-0.3f, 0, -0.3f), vec3(0.3f, 0, 0.3f));
        f.add(ell(b.headC + vec3(0, -0.18f * b.h, 0.02f * b.h), vec3(0.45f * b.h, 0.42f * b.h, 0.53f * b.h)), indigo).clips = {below(b.headC.y - 0.04f * b.h)};
        f.add(frust(b.shoulderY - 0.02f, b.chinY + 0.02f, 0.13f, 0.11f, 0.9f), indigo);
        out.push_back(f);
    }
    { // Seevolk: wiry, tanned, bandana, striped sleeveless shirt, sash, breeches, barefoot, tattoos, earring
        Figure f{"sea", "Piraten (Gruppe)"};
        Body b; b.H = 1.74f; b.shoulder = 0.48f; b.hip = 0.34f; b.limb = 1.08f; b.belly = 0.1f; vary(b); b.build(); setHead(f, b);
        Face fc; fc.skin = f.col("#b9805a"); fc.hair = f.col("#2a1e14"); fc.eyes = f.col("#2a3a4a"); fc.brows = fc.hair; fc.mouth = f.col("#7a4030");
        fc.nose = 1.1f;
        body(f, b, fc.skin);
        head(f, b, fc);
        hairCap(f, b, fc.hair, 0.1f, -0.4f);
        f.add(cone(b.headC + vec3(0, -0.15f * b.h, -0.42f * b.h), b.headC + vec3(0, -0.7f * b.h, -0.48f * b.h), 0.04f, 0.025f), fc.hair); // queue
        beard(f, b, fc.hair, 0.55f);
        const int white = f.col("#e0dccf"), blue = f.col("#2e4a6e"), red = f.col("#9a2b23"), breech = f.col("#3b4552"), gold = f.col("#d8b040"), ink = f.col("#2a3a5a");
        trousers(f, b, breech, 0.75f, 0.03f);
        shirt(f, b, white, 0.0f, 0.012f);
        stripes(f, blue, b.waistY - 0.08f, b.shoulderY + 0.06f, 3 * V, vec3(-0.17f, 0, -0.3f), vec3(0.17f, 0, 0.3f));
        belt(f, b, red, b.waistY - 0.04f, 0.055f, 0.035f);
        f.add(box(vec3(-0.11f, b.hipY - 0.04f, 0.10f), vec3(0.03f, 0.13f, 0.012f)), red);
        // bandana with knot tail
        f.add(ell(b.headC + vec3(0, 0.08f * b.h, -0.03f * b.h), vec3(0.42f * b.h, 0.52f * b.h, 0.50f * b.h)), red).clips = {above(b.headC.y + 0.17f * b.h)};
        f.add(cone(b.headC + vec3(0.05f, 0.25f * b.h, -0.45f * b.h), b.headC + vec3(0.10f, -0.2f * b.h, -0.55f * b.h), 0.025f, 0.012f), red);
        f.add(box(b.headC + vec3(-0.36f * b.h, -0.12f * b.h, -0.02f * b.h), vec3(0.6f * V, 0.6f * V, 0.6f * V)), gold); // earring
        // forearm tattoos
        for (int s = 0; s < 2; ++s) {
            const vec3 el = s ? b.elR : b.elL, wr = s ? b.wrR : b.wrL;
            for (float t = 0.25f; t < 0.8f; t += 0.18f) f.add(ell(glm::mix(el, wr, t), vec3(0.05f, 0.012f, 0.05f)), ink, PAINT);
        }
        out.push_back(f);
    }
    { // Volk unter Tage: small, slim, pale, big light eyes, deep hood and cape, wrapped legs, glow lantern
        Figure f{"under", "Hollen"};
        Body b; b.H = 1.60f; b.heads = 6.5f; b.shoulder = 0.41f; b.hip = 0.32f; b.depth = 0.21f; b.limb = 0.95f; b.belly = 0.05f; vary(b); b.build(); setHead(f, b);
        Face fc; fc.skin = f.col("#d4cec8"); fc.hair = f.col("#cfc8bc"); fc.eyes = f.col("#20262a"); fc.eyeWhite = f.col("#a8b4b8"); fc.brows = f.col("#b8b0a4");
        fc.mouth = f.col("#9a8a88"); fc.nose = 0.7f; fc.ears = 1.3f;
        body(f, b, fc.skin);
        head(f, b, fc);
        const int leather = f.col("#6e5a48"), cloth = f.col("#8a7a66"), wrap = f.col("#a89880"), wrapD = f.col("#7a6a58"), glow = f.col("#7fe39a", true), lamp = f.col("#4a3a2a");
        trousers(f, b, wrap, 1.0f);
        for (float y = 0.1f; y < b.hipY - 0.1f; y += 3 * V) f.add(box(vec3(0, y, 0), vec3(0.4f, 0.45f * V, 0.3f)), wrapD, PAINT);
        shirt(f, b, cloth, 1.0f, 0.02f);
        skirt(f, b, cloth, b.knL.y + 0.05f, 0.04f);
        boots(f, b, leather, 0.15f, 0.012f);
        belt(f, b, leather, b.waistY - 0.03f);
        // deep hood and cape
        f.add(ell(b.headC + vec3(0, 0.06f * b.h, -0.02f * b.h), vec3(0.50f * b.h, 0.60f * b.h, 0.60f * b.h)), leather).hasSub = true;
        f.shapes.back().sub = ell(b.headC + vec3(0, -0.04f * b.h, 0.50f * b.h), vec3(0.36f * b.h, 0.46f * b.h, 0.5f * b.h));
        f.add(frust(b.waistY + 0.02f, b.chinY + 0.02f, b.shoulder * 0.5f + 0.09f, 0.12f, 0.85f), leather);
        // glow lantern in the right hand
        const vec3 hand = b.wrR + glm::normalize(b.wrR - b.elR) * 0.09f;
        f.add(cone(hand, hand + vec3(0, -0.06f, 0), 0.006f, 0.006f), lamp);
        f.add(ell(hand + vec3(0, -0.11f, 0), vec3(0.04f, 0.05f, 0.04f)), glow);
        f.add(box(hand + vec3(0, -0.06f, 0), vec3(0.03f, 0.008f, 0.03f)), lamp);
        out.push_back(f);
    }
    { // Volk am Schlund: lean, climbing harness, moss jerkin, rope coil, leather cap with crystal goggles, braid
        Figure f{"chasm", "Hollen am Schlund"};
        Body b; b.H = 1.71f; b.shoulder = 0.45f; b.hip = 0.34f; b.limb = 1.05f; b.belly = 0.05f; vary(b); b.build(); setHead(f, b);
        Face fc; fc.skin = f.col("#c4906a"); fc.hair = f.col("#6a4a2a"); fc.eyes = f.col("#2a3a2a"); fc.brows = fc.hair; fc.mouth = f.col("#8a5040");
        body(f, b, fc.skin);
        head(f, b, fc);
        hairCap(f, b, fc.hair, 0.1f, -0.3f);
        f.add(cone(b.headC + vec3(0, 0.0f, -0.45f * b.h), vec3(0.0f, b.shoulderY - 0.2f, -0.16f), 0.03f, 0.018f), fc.hair);
        const int moss = f.col("#4f6a3a"), linen = f.col("#b8a888"), strap = f.col("#4a3423"), brass = f.col("#b8903a"), rope = f.col("#a88a5a"),
                  ropeD = f.col("#7a6038"), cap = f.col("#5a4028"), crystal = f.col("#7ac8e8", true), trous = f.col("#5a5040");
        trousers(f, b, trous);
        shirt(f, b, linen, 1.0f);
        shirt(f, b, moss, 0.0f, 0.025f);
        skirt(f, b, moss, b.hipY - 0.08f, 0.02f);
        boots(f, b, strap, 0.45f);
        gloves(f, b, strap, 0.2f);
        // harness: belt, leg loops, two shoulder straps crossing the chest
        belt(f, b, strap, b.waistY - 0.03f, 0.03f, 0.045f);
        for (int s = -1; s <= 1; s += 2) {
            f.add(cone(vec3(s * 0.11f, b.shoulderY + 0.02f, 0.13f), vec3(-s * 0.09f, b.waistY - 0.02f, 0.14f), 0.018f, 0.018f), strap);
            f.add(cone(vec3(s * 0.11f, b.shoulderY + 0.02f, -0.12f), vec3(s * 0.11f, b.waistY, -0.13f), 0.018f, 0.018f), strap);
            const vec3 hp = s > 0 ? b.hpR : b.hpL, kn = s > 0 ? b.knR : b.knL;
            f.add(frust(glm::mix(hp, kn, 0.25f).y - 0.02f, glm::mix(hp, kn, 0.25f).y + 0.02f, 0.098f, 0.098f, 1.0f, glm::mix(hp, kn, 0.25f)), strap);
        }
        f.add(box(vec3(0, b.waistY - 0.03f, 0.17f), vec3(0.025f, 0.025f, 0.015f)), brass);
        // rope coil on the left hip (ring)
        f.add(ell(vec3(-0.22f, b.hipY + 0.02f, 0.0f), vec3(0.035f, 0.14f, 0.14f)), rope).hasSub = true;
        f.shapes.back().sub = ell(vec3(-0.22f, b.hipY + 0.02f, 0.0f), vec3(0.1f, 0.09f, 0.09f));
        stripes(f, ropeD, b.hipY - 0.12f, b.hipY + 0.16f, 2 * V, vec3(-0.27f, 0, -0.16f), vec3(-0.17f, 0, 0.16f));
        // leather cap with crystal goggles on the forehead
        f.add(ell(b.headC + vec3(0, 0.12f * b.h, -0.04f * b.h), vec3(0.43f * b.h, 0.46f * b.h, 0.51f * b.h)), cap).clips = {above(b.headC.y + 0.2f * b.h)};
        for (int s = -1; s <= 1; s += 2) f.add(ell(b.headC + vec3(s * 0.15f * b.h, 0.30f * b.h, 0.42f * b.h), vec3(0.08f * b.h, 0.07f * b.h, 0.06f * b.h)), crystal);
        f.add(frust(b.headC.y + 0.27f * b.h, b.headC.y + 0.33f * b.h, 0.45f * b.h, 0.45f * b.h, 1.12f, vec3(0, 0, -0.04f * b.h)), strap);
        out.push_back(f);
    }
    { // Die Verderbten (Zirkel): tall and gaunt, bald with runes, glowing veins, high collar, violet robe, crystal growth
        Figure f{"corrupt", "Die Verderbten"};
        Body b; b.H = 1.88f; b.heads = 7.3f; b.shoulder = 0.41f; b.hip = 0.30f; b.depth = 0.19f; b.limb = 0.84f; b.belly = 0.0f; b.legShare = 0.48f; vary(b); b.build(); setHead(f, b);
        Face fc; fc.skin = f.col("#cfc3c8"); fc.hair = fc.skin; fc.eyes = f.col("#d080ff", true); fc.brows = f.col("#8a7a88"); fc.mouth = f.col("#6a5060");
        fc.faceWidth = 0.88f; fc.nose = 1.2f; fc.noseWidth = 0.7f; fc.jaw = 0.8f;
        body(f, b, fc.skin);
        head(f, b, fc);
        const int vein = f.col("#b060f0", true), robe = f.col("#2b1d38"), robeD = f.col("#1a1024"), gold = f.col("#c9a13a"), crystal = f.col("#9a6ae0", true);
        for (int s = -1; s <= 1; s += 2) { // veins on temple and cheek
            f.add(box(vec3(s * 0.30f * b.h, b.headC.y + 0.25f * b.h, 0.1f * b.h), vec3(0.2f, 0.45f * V, 0.45f * V)), vein, PAINT);
            f.add(box(vec3(s * 0.24f * b.h, b.headC.y - 0.12f * b.h, 0.35f * b.h), vec3(0.3f * V, 0.10f * b.h, 0.2f)), vein, PAINT);
        }
        f.add(box(vec3(0, b.headC.y + 0.38f * b.h, 0), vec3(0.45f * V, 0.1f, 0.4f)), gold, PAINT); // rune line over the skull
        shirt(f, b, robe, 1.0f, 0.03f);
        skirt(f, b, robe, 0.01f, 0.18f, 0.03f);
        f.add(box(vec3(0, 0.6f, 0.3f), vec3(0.03f, 0.6f, 0.2f)), gold, PAINT).clips = {below(b.shoulderY - 0.05f)};
        belt(f, b, robeD, b.waistY, 0.03f, 0.04f);
        // wide sleeves
        for (int s = 0; s < 2; ++s) {
            const vec3 el = s ? b.elR : b.elL, wr = s ? b.wrR : b.wrL;
            f.add(cone(el, glm::mix(el, wr, 0.85f), 0.05f, 0.085f), robe);
        }
        // high collar with gold rim
        f.add(frust(b.shoulderY - 0.04f, b.headC.y + 0.15f * b.h, 0.15f, 0.19f, 0.9f, vec3(0, 0, -0.03f)), robe).clips = {behind(0.02f)};
        f.shapes.back().hasSub = true;
        f.shapes.back().sub = frust(b.shoulderY - 0.1f, b.H, 0.11f, 0.15f, 0.9f, vec3(0, 0, 0.0f));
        f.add(frust(b.headC.y + 0.12f * b.h, b.headC.y + 0.15f * b.h, 0.195f, 0.195f, 0.9f, vec3(0, 0, -0.03f)), gold).clips = {behind(0.02f)};
        f.shapes.back().hasSub = true;
        f.shapes.back().sub = frust(b.shoulderY, b.H, 0.15f, 0.17f, 0.9f, vec3(0, 0, 0.0f));
        // crystal growth out of the left shoulder, veins on the hand
        f.add(cone(b.shL + vec3(-0.02f, 0.03f, 0), b.shL + vec3(-0.08f, 0.20f, -0.03f), 0.04f, 0.008f), crystal);
        f.add(cone(b.shL + vec3(0.02f, 0.02f, 0.02f), b.shL + vec3(0.01f, 0.16f, 0.06f), 0.03f, 0.006f), crystal);
        f.add(cone(b.shL + vec3(-0.04f, 0.0f, -0.05f), b.shL + vec3(-0.14f, 0.09f, -0.1f), 0.03f, 0.006f), crystal);
        // floating shards by the right hand
        f.add(ell(b.wrR + vec3(0.12f, 0.05f, 0.08f), vec3(0.015f, 0.04f, 0.015f)), crystal);
        f.add(ell(b.wrR + vec3(0.18f, 0.16f, 0.0f), vec3(0.012f, 0.03f, 0.012f)), crystal);
        out.push_back(f);
    }
    { // Zwerge A: short, very broad, big head and nose, long braided beard with rings, mail under a leather apron
        Figure f{"dwarf_a", "Torvarn"};
        Body b; b.H = 1.38f; b.heads = 4.6f; b.legShare = 0.36f; b.shoulder = 0.62f; b.hip = 0.48f; b.depth = 0.36f; b.limb = 1.6f; b.belly = 0.75f; b.armOut = 0.16f; vary(b); b.build(); setHead(f, b);
        Face fc; fc.skin = f.col("#d49c7a"); fc.hair = f.col("#7a3e1f"); fc.eyes = f.col("#20262a"); fc.brows = fc.hair; fc.mouth = fc.hair;
        fc.nose = 2.0f; fc.noseWidth = 1.5f; fc.browHeavy = 1.0f; fc.faceWidth = 1.1f; fc.jaw = 1.1f;
        body(f, b, fc.skin);
        head(f, b, fc);
        hairCap(f, b, fc.hair, 0.30f, -0.4f, 0.07f);
        f.add(cone(b.headC + vec3(0, 0.0f, -0.5f * b.h), vec3(0, b.shoulderY - 0.15f, -0.22f), 0.045f, 0.03f), fc.hair);
        const int mailC = f.col("#8a8d90"), mailD = f.col("#5a5d62"), apron = f.col("#6a4a2e"), shirtC = f.col("#7a2a22"), trous = f.col("#4a3a2a"),
                  boot = f.col("#2e2118"), beltC = f.col("#3a2716"), brass = f.col("#c9a13a");
        trousers(f, b, trous);
        shirt(f, b, shirtC, 1.0f);
        shirt(f, b, mailC, 0.6f, 0.025f);
        skirt(f, b, mailC, b.hipY - 0.06f, 0.03f);
        mail(f, mailD, vec3(-0.5f, b.hipY - 0.06f, -0.4f), vec3(0.5f, b.shoulderY + 0.1f, 0.4f));
        f.add(box(vec3(0, (b.knL.y + b.waistY) * 0.5f, b.depth * (0.5f + 0.22f * b.belly) + 0.03f), vec3(0.17f, (b.waistY - b.knL.y) * 0.5f, 0.02f), 0.01f), apron);
        belt(f, b, beltC, b.waistY - 0.02f, 0.05f, 0.05f);
        f.add(box(vec3(0, b.waistY - 0.02f, b.depth * (0.5f + 0.25f * b.belly) + 0.07f), vec3(0.05f, 0.045f, 0.015f), 0.01f), brass);
        boots(f, b, boot, 0.45f, 0.03f);
        gloves(f, b, beltC, 0.35f);
        // long beard with two braids and brass rings
        beard(f, b, fc.hair, 1.6f, 0.30f, 1.35f);
        for (int s = -1; s <= 1; s += 2) { // sideburns into the hair, two thick braids down past the belt
            f.add(box(b.headC + vec3(s * 0.36f * b.h, -0.12f * b.h, 0.08f * b.h), vec3(0.07f * b.h, 0.25f * b.h, 0.22f * b.h), 0.03f), fc.hair);
            const vec3 a0 = b.headC + vec3(s * 0.20f * b.h, -0.55f * b.h, 0.32f * b.h), a1 = vec3(s * 0.09f, b.hipY - 0.02f, b.depth * 0.5f + 0.14f);
            f.add(cone(a0, a1, 0.045f, 0.028f), fc.hair);
            f.add(ell(glm::mix(a0, a1, 0.6f), vec3(0.04f, 0.02f, 0.04f)), brass);
            f.add(ell(glm::mix(a0, a1, 0.85f), vec3(0.035f, 0.018f, 0.035f)), brass);
        }
        out.push_back(f);
    }
    { // Zwerge B: even more massive, dark plate, closed face mask with eye slit and crystal studs, pale beard below
        Figure f{"dwarf_b", "Vaskar"};
        Body b; b.H = 1.32f; b.heads = 4.4f; b.legShare = 0.35f; b.shoulder = 0.64f; b.hip = 0.50f; b.depth = 0.38f; b.limb = 1.65f; b.belly = 0.6f; b.armOut = 0.2f; vary(b); b.build(); setHead(f, b);
        Face fc; fc.skin = f.col("#b89a8a"); fc.hair = f.col("#c8c4bc"); fc.eyes = f.col("#20262a"); fc.brows = fc.hair; fc.mouth = fc.hair;
        fc.nose = 1.2f; fc.faceWidth = 1.1f;
        body(f, b, fc.skin);
        head(f, b, fc);
        const int plate = f.col("#3a3d44"), plateL = f.col("#5a5e66"), dark = f.col("#141416"), crystal = f.col("#6fd0ff", true), trous = f.col("#2a2a30"), beltC = f.col("#2a2018");
        beard(f, b, fc.hair, 1.7f, 0.36f, 1.4f);
        trousers(f, b, trous);
        shirt(f, b, plate, 1.0f, 0.04f);
        skirt(f, b, plate, b.hipY - 0.10f, 0.05f, 0.04f);
        stripes(f, plateL, b.hipY - 0.1f, b.hipY + 0.05f, 2.5f * V, vec3(-0.5f, 0, -0.4f), vec3(0.5f, 0, 0.4f)); // lames
        boots(f, b, plate, 0.6f, 0.04f);
        gloves(f, b, plate, 0.5f);
        belt(f, b, beltC, b.waistY - 0.02f, 0.04f, 0.07f);
        for (int s = -1; s <= 1; s += 2) { // layered pauldrons
            f.add(ell(vec3(s * (b.shoulder * 0.5f - 0.02f), b.shoulderY - 0.02f, 0), vec3(0.13f, 0.09f, 0.15f)), plate);
            f.add(ell(vec3(s * (b.shoulder * 0.5f + 0.01f), b.shoulderY - 0.08f, 0), vec3(0.12f, 0.06f, 0.14f)), plateL);
            f.add(ell(vec3(s * (b.shoulder * 0.5f - 0.02f), b.shoulderY + 0.06f, 0.05f), vec3(0.018f, 0.018f, 0.018f)), crystal);
        }
        // closed helm with face mask down to the moustache; beard flows out below
        f.add(box(b.headC + vec3(0, 0.10f * b.h, 0.0f), vec3(0.46f * b.h, 0.46f * b.h, 0.52f * b.h), 0.22f * b.h), plate).clips = {above(b.headC.y - 0.12f * b.h)};
        f.add(ell(b.headC + vec3(0, 0.45f * b.h, -0.02f * b.h), vec3(0.40f * b.h, 0.25f * b.h, 0.45f * b.h)), plate);
        f.add(box(b.headC + vec3(0, 0.55f * b.h, 0.0f), vec3(0.04f, 0.18f * b.h, 0.50f * b.h), 0.02f), plateL);
        f.add(box(b.headC + vec3(0, 0.06f * b.h, 0.52f * b.h), vec3(0.32f * b.h, 0.035f * b.h, 0.1f)), dark, PAINT);
        f.add(box(b.headC + vec3(0, 0.25f * b.h, 0.5f * b.h), vec3(0.4f * V, 0.12f * b.h, 0.1f)), plateL, PAINT);
        f.add(ell(b.headC + vec3(0, 0.62f * b.h, 0.15f * b.h), vec3(0.02f, 0.02f, 0.02f)), crystal);
        out.push_back(f);
    }
    { // Orlen: the smaller dwarf people of the foothills, living close to humans: shorter, rounder, trimmed forked beard,
      // leather cap with brass goggles, mustard waistcoat over a green shirt with rolled sleeves, tool apron, striped stockings
        Figure f{"orlen", "Orlen"};
        Body b; b.H = 1.22f; b.heads = 4.4f; b.legShare = 0.37f; b.shoulder = 0.50f; b.hip = 0.42f; b.depth = 0.31f; b.limb = 1.35f; b.belly = 0.6f; b.armOut = 0.18f;
        vary(b); b.build(); setHead(f, b);
        Face fc; fc.skin = f.col("#e0a888"); fc.hair = f.col("#4a2e1a"); fc.eyes = f.col("#2a3a2a"); fc.brows = fc.hair; fc.mouth = fc.hair;
        fc.nose = 1.8f; fc.noseWidth = 1.5f; fc.browHeavy = 0.6f; fc.faceWidth = 1.1f; fc.jaw = 1.05f;
        body(f, b, fc.skin);
        head(f, b, fc);
        hairCap(f, b, fc.hair, 0.28f, -0.4f, 0.06f);
        beard(f, b, fc.hair, 1.2f, 0.0f, 1.2f);
        for (int s = -1; s <= 1; s += 2) // forked beard
            f.add(cone(b.headC + vec3(s * 0.12f * b.h, -0.5f * b.h, 0.3f * b.h), b.headC + vec3(s * 0.2f * b.h, -1.05f * b.h, 0.42f * b.h), 0.09f * b.h, 0.03f), fc.hair);
        const int shirtC = f.col("#3a6a3a"), vest = f.col("#c89a30"), apron = f.col("#6a4a2e"), brass = f.col("#c9a13a"), glass = f.col("#6ab0c0"), cap = f.col("#5a3a22"),
                  trous = f.col("#5a4a6a"), stock = f.col("#d8cfb5"), stockD = f.col("#a83a2a"), boot = f.col("#3a2a1e"), iron = f.col("#7a7a78"), wood = f.col("#8a6a40");
        trousers(f, b, trous, 0.6f);
        for (int s = 0; s < 2; ++s) {
            const vec3 kn = s ? b.knR : b.knL, an = s ? b.anR : b.anL;
            f.add(cone(an, glm::mix(an, kn, 0.85f), 0.045f * b.limb, 0.055f * b.limb), stock);
            for (float t = 0.1f; t < 0.85f; t += 0.16f) f.add(ell(glm::mix(an, kn, t), vec3(0.08f * b.limb, 0.5f * V, 0.08f * b.limb)), stockD, PAINT);
        }
        shirt(f, b, shirtC, 0.7f);
        shirt(f, b, vest, 0.0f, 0.025f);
        f.add(box(vec3(0, (b.waistY + b.shoulderY) * 0.5f, 0.3f), vec3(0.03f, (b.shoulderY - b.waistY) * 0.5f, 0.3f)), shirtC, PAINT);
        for (int k = 0; k < 3; ++k) f.add(box(vec3(0.045f, b.waistY + 0.05f + k * 0.06f, b.depth * (0.5f + 0.25f * b.belly) + 0.04f), vec3(0.5f * V, 0.5f * V, 0.5f * V)), brass);
        f.add(box(vec3(0, (b.knL.y + b.waistY) * 0.5f + 0.02f, b.depth * (0.5f + 0.25f * b.belly) + 0.03f), vec3(0.15f, (b.waistY - b.knL.y) * 0.5f, 0.018f), 0.01f), apron);
        // tools in the apron pocket: hammer and tongs
        f.add(cone(vec3(0.08f, b.waistY - 0.12f, 0.29f), vec3(0.09f, b.waistY + 0.02f, 0.29f), 0.008f, 0.008f), wood);
        f.add(box(vec3(0.09f, b.waistY + 0.03f, 0.29f), vec3(0.03f, 0.012f, 0.012f)), iron);
        f.add(cone(vec3(-0.07f, b.waistY - 0.12f, 0.29f), vec3(-0.09f, b.waistY + 0.01f, 0.29f), 0.005f, 0.005f), iron);
        belt(f, b, apron, b.waistY - 0.02f, 0.025f, 0.03f);
        boots(f, b, boot, 0.2f, 0.025f);
        // leather cap with brass goggles pushed up
        f.add(ell(b.headC + vec3(0, 0.16f * b.h, -0.04f * b.h), vec3(0.42f * b.h, 0.44f * b.h, 0.50f * b.h)), cap).clips = {above(b.headC.y + 0.24f * b.h)};
        f.add(frust(b.headC.y + 0.30f * b.h, b.headC.y + 0.36f * b.h, 0.44f * b.h, 0.44f * b.h, 1.12f, vec3(0, 0, -0.04f * b.h)), brass);
        for (int s = -1; s <= 1; s += 2) {
            f.add(frust(b.headC.y + 0.26f * b.h, b.headC.y + 0.40f * b.h, 0.075f * b.h + 0.01f, 0.075f * b.h + 0.01f, 1.0f, vec3(s * 0.16f * b.h, 0, b.headC.z + 0.42f * b.h)), brass);
            f.add(ell(vec3(s * 0.16f * b.h, b.headC.y + 0.33f * b.h, b.headC.z + 0.47f * b.h), vec3(0.07f * b.h, 0.07f * b.h, 0.02f)), glass);
        }
        out.push_back(f);
    }
    { // Aurdun: the dwarf people believed lost; archaic bronze armour with verdigris, faintly glowing runes, a gold half mask,
      // tall crested helm, very long white beard braided with gold rings, faded teal cloak
        Figure f{"aurdun", "Aurdun (verloren geglaubt)"};
        Body b; b.H = 1.42f; b.heads = 4.6f; b.legShare = 0.36f; b.shoulder = 0.60f; b.hip = 0.47f; b.depth = 0.35f; b.limb = 1.55f; b.belly = 0.5f; b.armOut = 0.17f;
        vary(b); b.build(); setHead(f, b);
        f.hi.y = b.H + 0.45f;
        Face fc; fc.skin = f.col("#d8c4b4"); fc.hair = f.col("#e8e4dc"); fc.eyes = f.col("#7ad8d0", true); fc.brows = fc.hair; fc.mouth = fc.hair;
        fc.nose = 1.2f; fc.browHeavy = 0.0f; fc.faceWidth = 1.1f; fc.jaw = 1.1f;
        body(f, b, fc.skin);
        head(f, b, fc);
        const int bronze = f.col("#9a7a3a"), bronzeD = f.col("#6a5228"), verd = f.col("#5a9a80"), gold = f.col("#dab448"), rune = f.col("#8fe8d8", true), cloak = f.col("#2a5a5a"),
                  cloakD = f.col("#1e4040"), trous = f.col("#3a3a3a");
        trousers(f, b, trous);
        shirt(f, b, bronze, 1.0f, 0.04f);
        skirt(f, b, bronze, b.hipY - 0.12f, 0.05f, 0.045f);
        stripes(f, bronzeD, b.hipY - 0.12f, b.hipY + 0.06f, 2.5f * V, vec3(-0.5f, 0, -0.5f), vec3(0.5f, 0, 0.5f));
        for (vec3 p : {vec3(-0.2f, b.waistY + 0.1f, 0.25f), vec3(0.22f, b.waistY - 0.05f, 0.2f), vec3(0.1f, b.hipY - 0.05f, 0.25f), vec3(-0.25f, b.shoulderY - 0.05f, 0.0f)})
            f.add(ell(p, vec3(0.06f, 0.05f, 0.4f)), verd, PAINT);
        for (float y = b.waistY + 0.02f; y < b.shoulderY - 0.05f; y += 0.07f) // rune lines on the breastplate
            f.add(box(vec3(0, y, 0.3f), vec3(0.09f, 0.4f * V, 0.15f)), rune, PAINT);
        for (int s = -1; s <= 1; s += 2) {
            f.add(ell(vec3(s * (b.shoulder * 0.5f - 0.02f), b.shoulderY - 0.02f, 0), vec3(0.15f, 0.10f, 0.17f)), bronze);
            f.add(ell(vec3(s * (b.shoulder * 0.5f + 0.01f), b.shoulderY - 0.09f, 0), vec3(0.14f, 0.06f, 0.16f)), gold);
        }
        belt(f, b, gold, b.waistY - 0.02f, 0.035f, 0.06f);
        gloves(f, b, bronze, 0.5f);
        boots(f, b, bronze, 0.5f, 0.04f);
        f.add(frust(b.knL.y, b.shoulderY + 0.04f, b.hip * 0.5f + 0.14f, b.shoulder * 0.5f + 0.02f, 0.95f), cloak).clips = {behind(-0.04f)};
        stripes(f, cloakD, b.knL.y, b.shoulderY, 4 * V, vec3(-0.6f, 0, -0.6f), vec3(0.6f, 0, 0.0f));
        beard(f, b, fc.hair, 1.8f, 0.42f, 1.45f);
        for (int s = -1; s <= 1; s += 2) {
            const vec3 a0 = b.headC + vec3(s * 0.22f * b.h, -0.6f * b.h, 0.35f * b.h), a1 = vec3(s * 0.12f, b.hipY - 0.12f, b.depth * 0.5f + 0.2f);
            f.add(cone(a0, a1, 0.04f, 0.025f), fc.hair);
            for (float t : {0.35f, 0.6f, 0.85f}) f.add(ell(glm::mix(a0, a1, t), vec3(0.035f, 0.018f, 0.035f)), gold);
        }
        // helm with a tall crest, gold half mask with eye holes
        f.add(ell(b.headC + vec3(0, 0.18f * b.h, -0.03f * b.h), vec3(0.47f * b.h, 0.45f * b.h, 0.53f * b.h)), bronze).clips = {above(b.headC.y + 0.0f)};
        f.add(box(b.headC + vec3(0, 0.75f * b.h, -0.12f * b.h), vec3(0.03f, 0.28f * b.h, 0.45f * b.h), 0.03f), gold);
        f.add(ell(b.headC + vec3(0, -0.02f * b.h, 0.20f * b.h), vec3(0.44f * b.h, 0.24f * b.h, 0.46f * b.h)), gold).clips = {front(b.headC.z + 0.1f * b.h)};
        for (int s = -1; s <= 1; s += 2) f.add(ell(vec3(s * 0.15f * b.h, b.headC.y + 0.06f * b.h, b.headC.z + 0.5f * b.h), vec3(0.06f * b.h, 0.04f * b.h, 0.15f * b.h)), 0, CUT);
        for (int s = -1; s <= 1; s += 2) f.add(ell(vec3(s * 0.15f * b.h, b.headC.y + 0.06f * b.h, b.headC.z + 0.36f * b.h), vec3(0.03f * b.h, 0.025f * b.h, 0.03f * b.h)), fc.eyes);
        out.push_back(f);
    }
    { // Morrdan (extinct), reconstruction: rune-smiths of the tower mages, very technical and magical. Dark steel and brass
      // plates with rivets, glowing rune core in the chest, mechanical right arm with pistons and a claw, engine pack with
      // glowing rune coils and pipes, brass monocle lens, beard in metal cuffs, shaved sides with studs, glowing apron runes
        Figure f{"morrdan", "Morrdan (Rekonstruktion)"};
        Body b; b.H = 1.42f; b.heads = 4.6f; b.legShare = 0.36f; b.shoulder = 0.60f; b.hip = 0.47f; b.depth = 0.35f; b.limb = 1.55f; b.belly = 0.5f; b.armOut = 0.17f;
        vary(b); b.build(); setHead(f, b);
        f.lo.z = -0.7f, f.hi.z = 0.6f, f.lo.x = -0.7f, f.hi.x = 0.7f;
        f.view = 0.65f;
        Face fc; fc.skin = f.col("#c89a7a"); fc.hair = f.col("#2a2420"); fc.eyes = f.col("#2a2420"); fc.brows = fc.hair; fc.mouth = fc.hair;
        fc.nose = 1.7f; fc.browHeavy = 0.8f; fc.faceWidth = 1.1f; fc.jaw = 1.1f;
        body(f, b, fc.skin);
        head(f, b, fc);
        const int steel = f.col("#4a4e56"), steelL = f.col("#6a707a"), brass = f.col("#c09438"), copper = f.col("#b8683a"), glow = f.col("#7ae0ff", true),
                  glowV = f.col("#b08cff", true), leather = f.col("#4a3424"), rivet = f.col("#d8c070"), dark = f.col("#1e1e22");
        const float h = b.h;
        // hair: crest on top, shaved sides with studs; beard braided in metal cuffs
        f.add(box(b.headC + vec3(0, 0.40f * h, -0.08f * h), vec3(0.10f * h, 0.14f * h, 0.42f * h), 0.03f), fc.hair);
        for (int s = -1; s <= 1; s += 2)
            for (int k = 0; k < 3; ++k) f.add(box(b.headC + vec3(s * 0.37f * h, 0.20f * h, -0.15f * h + k * 0.12f * h), vec3(0.5f * V, 0.5f * V, 0.5f * V)), steelL);
        beard(f, b, fc.hair, 1.4f, 0.26f, 1.2f);
        for (float t : {0.55f, 0.9f}) {
            const vec3 c0 = b.headC + vec3(0, -0.27f * h, 0.12f * h);
            const vec3 p = c0 + vec3(0, -0.1f * h - t * 0.26f, 0.14f * h + 0.05f * t * 0.26f);
            f.add(frust(p.y - 0.018f, p.y + 0.018f, 0.20f * h * 1.2f * (1.0f - 0.45f * t), 0.20f * h * 1.2f * (1.0f - 0.45f * t), 1.0f, vec3(0, 0, p.z)), brass);
        }
        // brass monocle lens over the left eye, strap around the head
        f.add(frust(b.headC.y - 0.02f * h, b.headC.y + 0.14f * h, 0.10f * h, 0.10f * h, 0.6f, vec3(-0.15f * h, 0, b.headC.z + 0.46f * h)), brass);
        f.add(ell(vec3(-0.15f * h, b.headC.y + 0.06f * h, b.headC.z + 0.47f * h), vec3(0.07f * h, 0.07f * h, 0.03f)), glow);
        f.add(frust(b.headC.y + 0.08f * h, b.headC.y + 0.12f * h, 0.43f * h, 0.43f * h, 1.1f, vec3(0, 0, -0.03f * h)), leather).clips = {behind(b.headC.z + 0.3f * h)};
        // armour: steel shirt, brass breastplate with a glowing rune core, riveted pauldrons
        trousers(f, b, leather);
        shirt(f, b, steel, 1.0f, 0.035f);
        skirt(f, b, steel, b.hipY - 0.10f, 0.04f, 0.04f);
        stripes(f, steelL, b.hipY - 0.1f, b.hipY + 0.05f, 2.5f * V, vec3(-0.5f, 0, -0.5f), vec3(0.5f, 0, 0.5f));
        f.add(ell(vec3(0, b.waistY + 0.16f, b.depth * 0.25f), vec3(b.shoulder * 0.33f, 0.17f, b.depth * 0.38f)), brass).clips = {front(b.depth * 0.1f)};
        const float coreZ = b.depth * 0.63f;
        f.add(ell(vec3(0, b.waistY + 0.16f, coreZ), vec3(0.085f, 0.085f, 0.035f)), steelL).hasSub = true;
        f.shapes.back().sub = ell(vec3(0, b.waistY + 0.16f, coreZ), vec3(0.055f, 0.055f, 0.1f));
        f.add(ell(vec3(0, b.waistY + 0.16f, coreZ - 0.01f), vec3(0.056f, 0.056f, 0.03f)), glow);
        for (int k = 0; k < 8; ++k) {
            const float a = k * 0.785f;
            f.add(box(vec3(std::cos(a) * 0.07f, b.waistY + 0.16f + std::sin(a) * 0.07f, coreZ), vec3(0.5f * V, 0.5f * V, 0.06f)), rivet, PAINT);
        }
        for (int s = -1; s <= 1; s += 2) {
            f.add(ell(vec3(s * (b.shoulder * 0.5f - 0.02f), b.shoulderY - 0.02f, 0), vec3(0.15f, 0.10f, 0.17f)), steel);
            f.add(ell(vec3(s * (b.shoulder * 0.5f + 0.0f), b.shoulderY - 0.08f, 0), vec3(0.14f, 0.05f, 0.16f)), brass);
        }
        // leather apron with glowing rune lines, tool belt
        f.add(box(vec3(0, (b.knL.y + b.waistY) * 0.5f, b.depth * (0.5f + 0.22f * b.belly) + 0.04f), vec3(0.14f, (b.waistY - b.knL.y) * 0.5f, 0.018f), 0.01f), leather);
        for (int k = 0; k < 3; ++k) f.add(box(vec3(0, b.knL.y + 0.06f + k * 0.06f, 0.4f), vec3(0.07f - k * 0.015f, 0.4f * V, 0.12f)), glowV, PAINT);
        belt(f, b, leather, b.waistY - 0.03f, 0.04f, 0.06f);
        for (int k = 0; k < 3; ++k) f.add(cone(vec3(-0.22f + k * 0.04f, b.waistY - 0.12f, 0.18f), vec3(-0.22f + k * 0.04f, b.waistY - 0.03f, 0.2f), 0.012f, 0.008f), k == 1 ? copper : steelL);
        boots(f, b, steel, 0.5f, 0.045f);
        gloves(f, b, leather, 0.4f); // left hand
        // mechanical right arm: segments, joints, pistons, claw
        {
            const vec3 sh = b.shR, el = b.elR, wr = b.wrR;
            f.add(cone(sh, el, 0.075f, 0.06f), steelL);
            f.add(cone(el, wr, 0.06f, 0.05f), steel);
            f.add(ell(el, vec3(0.075f, 0.075f, 0.075f)), brass);
            f.add(ell(wr, vec3(0.06f, 0.06f, 0.06f)), brass);
            f.add(cone(glm::mix(sh, el, 0.2f) + vec3(0, 0, 0.08f), glm::mix(el, wr, 0.5f) + vec3(0, 0, 0.07f), 0.014f, 0.014f), copper);
            f.add(cone(glm::mix(sh, el, 0.3f) + vec3(0.06f, 0, -0.05f), glm::mix(el, wr, 0.6f) + vec3(0.05f, 0, -0.04f), 0.012f, 0.012f), copper);
            for (float t : {0.3f, 0.6f}) f.add(frust(glm::mix(el, wr, t).y - 0.012f, glm::mix(el, wr, t).y + 0.012f, 0.066f, 0.066f, 1.0f, glm::mix(el, wr, t)), glow);
            const vec3 hd = glm::normalize(wr - el);
            for (int k = -1; k <= 1; ++k)
                f.add(cone(wr + hd * 0.05f + vec3(k * 0.035f, 0, k == 0 ? -0.03f : 0.02f), wr + hd * 0.16f + vec3(k * 0.045f, 0, 0.05f), 0.02f, 0.008f), steelL);
        }
        // engine pack on the back: casing, glowing rune coils, two pipes
        f.add(box(vec3(0, b.waistY + 0.20f, -b.depth * 0.5f - 0.12f), vec3(0.17f, 0.21f, 0.10f), 0.03f), steel);
        for (int k = 0; k < 3; ++k) {
            const float y = b.waistY + 0.08f + k * 0.1f;
            f.add(frust(y - 0.02f, y + 0.02f, 0.075f, 0.075f, 1.0f, vec3(0, 0, -b.depth * 0.5f - 0.22f)), k == 1 ? glowV : glow);
        }
        f.add(frust(b.waistY + 0.03f, b.waistY + 0.37f, 0.06f, 0.06f, 1.0f, vec3(0, 0, -b.depth * 0.5f - 0.22f)), brass);
        for (int s = -1; s <= 1; s += 2) {
            f.add(cone(vec3(s * 0.12f, b.waistY + 0.38f, -b.depth * 0.5f - 0.12f), vec3(s * 0.14f, b.shoulderY + 0.28f, -b.depth * 0.5f - 0.16f), 0.03f, 0.028f), copper);
            f.add(frust(b.shoulderY + 0.26f, b.shoulderY + 0.31f, 0.045f, 0.045f, 1.0f, vec3(s * 0.14f, 0, -b.depth * 0.5f - 0.16f)), dark);
        }
        out.push_back(f);
    }
    { // Morrdan (extinct): only as statues and reliefs in ruins. Angular, stepped armour, square braided beard, rune staff;
      // rendered as a weathered stone statue on a pedestal with moss and cracks
        Figure f{"morrdan_statue", "Morrdan (Standbild)"};
        f.lo.z = -0.5f, f.hi.z = 0.8f;
        Body b; b.H = 1.45f; b.heads = 4.6f; b.legShare = 0.36f; b.shoulder = 0.60f; b.hip = 0.48f; b.depth = 0.36f; b.limb = 1.55f; b.belly = 0.5f; b.armOut = 0.12f;
        vary(b); b.build();
        const float lift = 0.30f; // pedestal height
        const int stone = f.col("#8a8780"), stoneD = f.col("#6a6862"), stoneL = f.col("#a8a59c"), moss = f.col("#4a6a2e"), crack = f.col("#3a3834");
        f.add(box(vec3(0, lift * 0.5f, 0), vec3(0.42f, lift * 0.5f, 0.36f), 0.01f), stoneD);
        f.add(box(vec3(0, lift - 0.02f, 0), vec3(0.45f, 0.02f, 0.39f)), stoneL);
        Figure body0{"tmp", "tmp"};
        Face fc; fc.skin = stone; fc.hair = stone; fc.eyes = stoneD; fc.brows = stone; fc.mouth = stoneD; fc.nose = 1.6f; fc.browHeavy = 1.0f; fc.faceWidth = 1.1f;
        // build the dwarf on its own, then place it on the pedestal
        Figure d{"d", "d"};
        d.pal = f.pal, d.glow = f.glow;
        setHead(d, b);
        body(d, b, stone);
        head(d, b, fc);
        hairCap(d, b, stone, 0.3f, -0.4f, 0.07f);
        trousers(d, b, stone);
        shirt(d, b, stoneL, 1.0f, 0.04f);
        // stepped plates: three tiers on chest and skirt
        for (int k = 0; k < 3; ++k) {
            const float y0 = b.waistY + 0.04f + k * 0.08f;
            d.add(box(vec3(0, y0, b.depth * 0.5f + 0.05f), vec3(0.20f - k * 0.04f, 0.035f, 0.03f)), stone);
        }
        d.add(frust(b.hipY - 0.12f, b.waistY, b.hip * 0.5f + 0.09f, b.hip * 0.5f + 0.05f, b.depth / b.hip * 1.25f), stoneL);
        stripes(d, stoneD, b.hipY - 0.12f, b.waistY, 3 * V, vec3(-0.5f, 0, -0.5f), vec3(0.5f, 0, 0.5f));
        for (int s = -1; s <= 1; s += 2) d.add(box(vec3(s * (b.shoulder * 0.5f), b.shoulderY - 0.03f, 0), vec3(0.11f, 0.07f, 0.15f), 0.01f), stone);
        boots(d, b, stone, 0.4f, 0.04f);
        // square beard of stacked braids
        for (int k = 0; k < 4; ++k) d.add(box(b.headC + vec3(0, -0.55f * b.h - k * 0.09f, 0.32f * b.h), vec3(0.26f * b.h - k * 0.025f, 0.045f, 0.10f), 0.01f), k % 2 ? stoneD : stone);
        // flat helm with a square visor brow
        d.add(box(b.headC + vec3(0, 0.36f * b.h, -0.02f * b.h), vec3(0.46f * b.h, 0.18f * b.h, 0.52f * b.h), 0.02f), stoneD);
        d.add(box(b.headC + vec3(0, 0.22f * b.h, 0.48f * b.h), vec3(0.42f * b.h, 0.05f * b.h, 0.06f * b.h), 0.01f), stoneD);
        // rune staff held upright in front
        d.add(cone(vec3(0.0f, 0.0f, b.depth * 0.5f + 0.32f), vec3(0.0f, b.H + 0.1f, b.depth * 0.5f + 0.32f), 0.025f, 0.025f), stoneD);
        d.add(box(vec3(0.0f, b.H + 0.12f, b.depth * 0.5f + 0.32f), vec3(0.06f, 0.06f, 0.06f), 0.01f), stone);
        for (int s = 0; s < 2; ++s) { // arms bent to the staff (forearms point forward)
            const vec3 el = s ? b.elR : b.elL;
            d.add(cone(el, vec3(s ? 0.05f : -0.05f, el.y + 0.05f, b.depth * 0.5f + 0.30f), 0.05f * b.limb, 0.045f * b.limb), stone);
        }
        // weathering: moss on the tops, cracks, a broken-off corner
        d.add(ell(b.headC + vec3(0.05f, 0.5f * b.h, 0), vec3(0.2f, 0.06f, 0.2f)), moss, PAINT);
        d.add(ell(vec3(-0.25f, b.shoulderY + 0.03f, 0), vec3(0.12f, 0.05f, 0.15f)), moss, PAINT);
        d.add(ell(vec3(0.2f, lift * 0.0f + 0.05f, 0.1f), vec3(0.2f, 0.08f, 0.3f)), moss, PAINT);
        d.add(box(vec3(0.08f, b.waistY + 0.1f, 0.3f), vec3(0.4f * V, 0.18f, 0.2f)), crack, PAINT);
        d.add(box(vec3(-0.12f, b.knL.y, 0.3f), vec3(0.4f * V, 0.12f, 0.2f)), crack, PAINT);
        d.add(ell(b.shR + vec3(0.12f, 0.08f, 0.05f), vec3(0.09f, 0.09f, 0.09f)), 0, CUT);
        f.pal = d.pal, f.glow = d.glow;
        for (Shape sh : d.shapes) {
            sh.offset.y += lift;
            f.shapes.push_back(sh);
        }
        (void)body0;
        f.height = b.H + lift;
        f.hi.y = b.H + lift + 0.35f;
        f.headLo = b.headC.y + lift - 0.6f * b.h - 0.06f, f.headHi = b.headC.y + lift + 0.6f * b.h + 0.1f;
        f.fineLo = d.fineLo + vec3(0, lift, 0), f.fineHi = d.fineHi + vec3(0, lift, 0);
        out.push_back(f);
    }
    { // Kobold: small, big head, big pointed ears, long nose, red pointed cap, smock, bare big feet
        Figure f{"kobold", "Kobold"};
        Body b; b.H = 0.80f; b.heads = 3.2f; b.legShare = 0.30f; b.shoulder = 0.24f; b.hip = 0.21f; b.depth = 0.14f; b.limb = 0.6f; b.belly = 0.3f; b.armOut = 0.2f; vary(b); b.build(); setHead(f, b);
        f.hi.y = 1.25f;
        f.headHi = 1.2f;
        Face fc; fc.skin = f.col("#c98f62"); fc.hair = f.col("#5a3a22"); fc.eyes = f.col("#101010"); fc.brows = fc.hair; fc.mouth = f.col("#5a2a1a");
        fc.nose = 2.4f; fc.noseWidth = 1.0f; fc.ears = 0.9f; fc.pointedEars = true; fc.jaw = 1.05f;
        body(f, b, fc.skin);
        head(f, b, fc);
        const int smock = f.col("#7a6a4a"), smockD = f.col("#5a4a32"), capC = f.col("#a8302a"), rope = f.col("#4a3a22");
        shirt(f, b, smock, 0.7f, 0.012f);
        skirt(f, b, smock, b.knL.y - 0.02f, 0.04f, 0.015f);
        belt(f, b, rope, b.waistY - 0.01f, 0.015f, 0.02f);
        f.add(frust(b.knL.y - 0.025f, b.knL.y - 0.005f, b.hip * 0.5f + 0.06f, b.hip * 0.5f + 0.055f, b.depth / b.hip * 1.25f), smockD);
        // red pointed cap, tip bent back
        f.add(frust(b.headC.y + 0.26f * b.h, b.headC.y + 0.36f * b.h, 0.44f * b.h, 0.40f * b.h, 1.08f, vec3(0, 0, -0.04f * b.h)), capC);
        f.add(cone(b.headC + vec3(0, 0.34f * b.h, -0.04f * b.h), b.headC + vec3(0, 0.95f * b.h, -0.35f * b.h), 0.38f * b.h, 0.10f * b.h), capC);
        f.add(cone(b.headC + vec3(0, 0.95f * b.h, -0.35f * b.h), b.headC + vec3(0, 0.80f * b.h, -0.75f * b.h), 0.10f * b.h, 0.03f), capC);
        out.push_back(f);
    }


    { // Seyrin: seafaring people; weathered, long open sea coat with brass buttons, white shirt, sash, high boots, knit cap, queue
        Figure f{"seyrin", "Seyrin"};
        Body b; b.H = 1.78f; vary(b); b.build(); setHead(f, b);
        Face fc; fc.skin = f.col("#c08a62"); fc.hair = f.col("#2e2218"); fc.eyes = f.col("#2a4a5a"); fc.brows = fc.hair; fc.mouth = f.col("#7a4434"); fc.nose = 1.15f;
        body(f, b, fc.skin);
        head(f, b, fc);
        hairCap(f, b, fc.hair, 0.12f, -0.35f);
        f.add(cone(b.headC + vec3(0, -0.1f * b.h, -0.45f * b.h), vec3(0, b.shoulderY - 0.18f, b.headC.z - 0.17f), 0.035f, 0.02f), fc.hair);
        beard(f, b, fc.hair, 0.75f);
        const int coat = f.col("#1f4a5a"), coatL = f.col("#2e6070"), shirtC = f.col("#e4ddcc"), sash = f.col("#b8402a"), brass = f.col("#c9a13a"), boot = f.col("#2a1e16"),
                  trous = f.col("#8a7a60"), cap = f.col("#a84a2a"), capD = f.col("#7a3420"), shell = f.col("#f0e8dc");
        trousers(f, b, trous);
        shirt(f, b, shirtC, 1.0f);
        // long coat, open at the front, turned-back cuffs
        shirt(f, b, coat, 0.95f, 0.03f);
        f.add(frust(b.knL.y - 0.02f, b.waistY + 0.02f, b.hip * 0.5f + 0.10f, b.hip * 0.5f + 0.04f, b.depth / b.hip * 1.3f), coat).hasSub = true;
        f.shapes.back().sub = box(vec3(0, 0.6f, 0.3f), vec3(0.08f, 0.6f, 0.2f));
        f.add(box(vec3(0, (b.waistY + b.shoulderY) * 0.5f, 0.3f), vec3(0.07f, (b.shoulderY - b.waistY) * 0.5f - 0.02f, 0.2f)), shirtC, PAINT);
        for (int s = -1; s <= 1; s += 2)
            for (int k = 0; k < 4; ++k) f.add(box(vec3(s * 0.09f, b.waistY + 0.04f + k * 0.07f, b.depth * 0.5f + 0.05f), vec3(0.6f * V, 0.6f * V, 0.6f * V)), brass);
        for (int s = 0; s < 2; ++s) {
            const vec3 el = s ? b.elR : b.elL, wr = s ? b.wrR : b.wrL;
            f.add(cone(glm::mix(el, wr, 0.62f), glm::mix(el, wr, 0.82f), 0.058f * b.limb, 0.058f * b.limb), coatL);
        }
        belt(f, b, sash, b.waistY - 0.03f, 0.045f, 0.045f);
        boots(f, b, boot, 0.6f, 0.025f);
        // knit cap with turned-up brim, earring, shell necklace
        f.add(ell(b.headC + vec3(0, 0.12f * b.h, -0.05f * b.h), vec3(0.43f * b.h, 0.50f * b.h, 0.52f * b.h)), cap).clips = {above(b.headC.y + 0.22f * b.h)};
        f.add(frust(b.headC.y + 0.20f * b.h, b.headC.y + 0.30f * b.h, 0.46f * b.h, 0.45f * b.h, 1.1f, vec3(0, 0, -0.04f * b.h)), capD);
        f.add(box(b.headC + vec3(-0.37f * b.h, -0.12f * b.h, -0.02f * b.h), vec3(0.6f * V, 0.6f * V, 0.6f * V)), brass);
        for (int i = -2; i <= 2; ++i) f.add(ell(vec3(i * 0.035f, b.shoulderY - 0.03f - 0.012f * std::abs(i), b.depth * 0.5f + 0.03f), vec3(0.014f, 0.014f, 0.01f)), shell);
        out.push_back(f);
    }
    { // Brennoren: hill and forest clans; long red hair in braids, big moustache, freckles, check cloak with a brooch, torc,
      // tunic and trousers with cross-garters
        Figure f{"brennor", "Brennoren"};
        Body b; b.H = 1.77f; b.shoulder = 0.48f; b.limb = 1.15f; vary(b); b.build(); setHead(f, b);
        Face fc; fc.skin = f.col("#e8b896"); fc.hair = f.col("#a8502a"); fc.eyes = f.col("#3a5a4a"); fc.brows = fc.hair; fc.mouth = f.col("#a0605a"); fc.nose = 1.1f;
        body(f, b, fc.skin);
        head(f, b, fc);
        hairCap(f, b, fc.hair, 0.16f, -0.45f, 0.08f);
        for (int s = -1; s <= 1; s += 2) f.add(cone(b.headC + vec3(s * 0.38f * b.h, -0.1f * b.h, 0.0f), vec3(s * 0.12f, b.shoulderY - 0.16f, 0.08f), 0.03f, 0.02f), fc.hair); // braids
        f.add(box(b.headC + vec3(0, -0.20f * b.h, 0.43f * b.h), vec3(0.22f * b.h, 0.045f * b.h, 0.05f * b.h), 0.01f), fc.hair);   // moustache
        for (int s = -1; s <= 1; s += 2) f.add(cone(b.headC + vec3(s * 0.2f * b.h, -0.2f * b.h, 0.43f * b.h), b.headC + vec3(s * 0.26f * b.h, -0.42f * b.h, 0.42f * b.h), 0.018f, 0.01f), fc.hair);
        const int freck = f.col("#c88a66");
        for (vec2 q : {vec2(-0.2f, -0.05f), vec2(0.18f, -0.08f), vec2(-0.12f, -0.12f), vec2(0.22f, -0.02f)})
            f.add(box(vec3(q.x * b.h, b.headC.y + q.y * b.h, b.headC.z + 0.4f * b.h), vec3(0.4f * V, 0.4f * V, 0.1f)), freck, PAINT);
        const int tunic = f.col("#7a6a3a"), cloak = f.col("#3e5a2a"), checkA = f.col("#a88a3a"), checkB = f.col("#2a3a1e"), trous = f.col("#8a5a3a"),
                  garter = f.col("#3a2a1a"), gold = f.col("#d0a43a"), shoe = f.col("#4a3424");
        trousers(f, b, trous);
        for (int s = 0; s < 2; ++s) { // cross-garters
            const vec3 kn = s ? b.knR : b.knL, an = s ? b.anR : b.anL;
            for (float t = 0.15f; t < 0.9f; t += 0.18f) f.add(ell(glm::mix(an, kn, t), vec3(0.07f * b.limb, 0.45f * V, 0.07f * b.limb)), garter, PAINT);
        }
        shirt(f, b, tunic, 0.9f, 0.015f);
        skirt(f, b, tunic, b.hipY - 0.15f, 0.03f);
        belt(f, b, garter, b.waistY - 0.03f);
        boots(f, b, shoe, 0.06f);
        // check cloak over the back and left shoulder, pinned with a round brooch on the right
        f.add(frust(b.hipY - 0.10f, b.shoulderY + 0.03f, b.hip * 0.5f + 0.11f, b.shoulder * 0.5f + 0.035f, b.depth / b.shoulder * 1.25f), cloak).clips = {behind(0.02f)};
        f.add(ell(b.shL + vec3(0, 0.0f, 0.02f), vec3(0.11f, 0.08f, 0.14f)), cloak);
        stripes(f, checkA, b.hipY - 0.1f, b.shoulderY + 0.06f, 4 * V, vec3(-0.4f, 0, -0.35f), vec3(0.4f, 0, 0.1f));
        vstripes(f, checkB, -0.4f, 0.4f, 4 * V, V, vec3(0, b.hipY - 0.1f, -0.35f), vec3(0, b.shoulderY + 0.1f, 0.1f));
        f.add(ell(vec3(0.13f, b.shoulderY - 0.04f, b.depth * 0.5f + 0.03f), vec3(0.035f, 0.035f, 0.015f)), gold);
        // torc
        f.add(frust(b.shoulderY - 0.01f, b.shoulderY + 0.02f, 0.085f, 0.085f, 0.95f, vec3(0, 0, 0.01f)), gold).hasSub = true;
        f.shapes.back().sub = frust(b.shoulderY - 0.1f, b.shoulderY + 0.1f, 0.06f, 0.06f, 0.95f, vec3(0, 0, 0.01f));
        out.push_back(f);
    }
    { // Ruvaner: river traders and craftsmen of the towns; doublet with padded sleeves, two-tone hose, chaperon hat with a
      // falling tail, purse and keys, clean-shaven, bob of dark hair
        Figure f{"ruvan", "Ruvaner"};
        Body b; b.H = 1.74f; b.belly = 0.35f; vary(b); b.build(); setHead(f, b);
        Face fc; fc.skin = f.col("#dcaa86"); fc.hair = f.col("#2a2018"); fc.eyes = f.col("#3a3020"); fc.brows = fc.hair; fc.mouth = f.col("#9a5a4a"); fc.jaw = 0.95f;
        body(f, b, fc.skin);
        head(f, b, fc);
        hairCap(f, b, fc.hair, 0.1f, -0.15f, 0.07f);
        const int doublet = f.col("#7a2032"), sleeve = f.col("#a8304a"), hoseA = f.col("#2a4a6a"), hoseB = f.col("#d8c8a0"), hat = f.col("#3a2a4a"), shoe = f.col("#2a1e16"),
                  purse = f.col("#6a4a2a"), brass = f.col("#c9a13a"), shirtC = f.col("#e8e0cc");
        // two-tone hose
        trousers(f, b, hoseA);
        f.add(cone(b.hpR, b.knR, 0.078f * b.limb + 0.011f, 0.057f * b.limb + 0.011f), hoseB);
        f.add(cone(b.knR, b.anR, 0.057f * b.limb + 0.011f, 0.043f * b.limb + 0.011f), hoseB);
        shirt(f, b, shirtC, 1.0f);
        shirt(f, b, doublet, 0.5f, 0.025f);
        skirt(f, b, doublet, b.hipY - 0.06f, 0.05f);
        for (int s = 0; s < 2; ++s) { // padded upper sleeves
            const vec3 sh = s ? b.shR : b.shL, el = s ? b.elR : b.elL;
            f.add(ell(glm::mix(sh, el, 0.45f), vec3(0.09f, 0.15f, 0.09f)), sleeve);
        }
        stripes(f, sleeve, b.hipY - 0.04f, b.shoulderY, 3 * V, vec3(-0.25f, 0, -0.3f), vec3(0.25f, 0, 0.3f));
        belt(f, b, purse, b.waistY - 0.02f, 0.02f, 0.03f);
        f.add(box(vec3(-0.12f, b.waistY - 0.10f, 0.12f), vec3(0.045f, 0.06f, 0.025f), 0.015f), purse);
        f.add(ell(vec3(0.12f, b.waistY - 0.10f, 0.13f), vec3(0.02f, 0.04f, 0.01f)), brass);
        boots(f, b, shoe, 0.05f, 0.008f);
        for (int s = 0; s < 2; ++s) { const vec3 an = s ? b.anR : b.anL; f.add(cone(vec3(an.x, 0.03f, 0.1f), vec3(an.x, 0.02f, 0.26f), 0.04f, 0.01f), shoe); }
        // chaperon: rolled brim, draped top, tail falling to the shoulder
        f.add(frust(b.headC.y + 0.18f * b.h, b.headC.y + 0.34f * b.h, 0.50f * b.h, 0.48f * b.h, 1.08f, vec3(0, 0, -0.03f * b.h)), hat);
        f.add(ell(b.headC + vec3(0.08f * b.h, 0.42f * b.h, -0.05f * b.h), vec3(0.42f * b.h, 0.18f * b.h, 0.45f * b.h)), hat);
        f.add(cone(b.headC + vec3(0.30f * b.h, 0.35f * b.h, -0.1f * b.h), vec3(0.22f, b.shoulderY - 0.05f, -0.05f), 0.04f, 0.03f), hat);
        out.push_back(f);
    }
    { // Teyren: horse breeders and riders of the marches; riding coat split at the sides, short cape, high riding boots with
      // spurs, gauntlets, broad hat with a band; long braided hair, drooping moustache
        Figure f{"teyren", "Teyren"};
        Body b; b.H = 1.80f; b.shoulder = 0.47f; vary(b); b.build(); setHead(f, b);
        Face fc; fc.skin = f.col("#d0a07a"); fc.hair = f.col("#6a5030"); fc.eyes = f.col("#4a5a6a"); fc.brows = fc.hair; fc.mouth = f.col("#8a5040"); fc.nose = 1.2f;
        body(f, b, fc.skin);
        head(f, b, fc);
        hairCap(f, b, fc.hair, 0.15f, -0.35f);
        f.add(cone(b.headC + vec3(0, -0.15f * b.h, -0.45f * b.h), vec3(0, b.waistY + 0.1f, b.headC.z - 0.17f), 0.035f, 0.02f), fc.hair);
        for (int s = -1; s <= 1; s += 2) f.add(cone(b.headC + vec3(s * 0.08f * b.h, -0.18f * b.h, 0.44f * b.h), b.headC + vec3(s * 0.22f * b.h, -0.45f * b.h, 0.40f * b.h), 0.02f, 0.01f), fc.hair);
        const int coat = f.col("#4a5a70"), coatD = f.col("#323e50"), ochre = f.col("#b88a3a"), boot = f.col("#2a1c14"), gaunt = f.col("#6a4a2a"), hat = f.col("#3a2e24"),
                  trous = f.col("#c8b890"), iron = f.col("#8a8a88");
        trousers(f, b, trous);
        shirt(f, b, coat, 1.0f, 0.03f);
        // coat to the knee, split at the sides for riding
        f.add(frust(b.knL.y + 0.02f, b.waistY + 0.02f, b.hip * 0.5f + 0.08f, b.hip * 0.5f + 0.04f, b.depth / b.hip * 1.3f), coat).hasSub = true;
        f.shapes.back().sub = box(vec3(0, b.knL.y + 0.15f, 0), vec3(0.6f, 0.15f, 0.025f));
        f.add(frust(b.knL.y + 0.02f, b.knL.y + 0.06f, b.hip * 0.5f + 0.085f, b.hip * 0.5f + 0.083f, b.depth / b.hip * 1.3f), ochre);
        stripes(f, ochre, b.shoulderY - 0.15f, b.shoulderY - 0.12f, 1.0f, vec3(-0.3f, 0, -0.3f), vec3(0.3f, 0, 0.3f));
        belt(f, b, gaunt, b.waistY - 0.03f, 0.03f, 0.045f);
        boots(f, b, boot, 0.85f, 0.03f);
        for (int s = 0; s < 2; ++s) { const vec3 an = s ? b.anR : b.anL; f.add(cone(vec3(an.x, 0.07f, -0.06f), vec3(an.x, 0.06f, -0.13f), 0.012f, 0.008f), iron); }
        gloves(f, b, gaunt, 0.45f);
        // short cape over the shoulders
        f.add(frust(b.shoulderY - 0.25f, b.shoulderY + 0.04f, b.shoulder * 0.5f + 0.09f, 0.12f, 0.85f), coatD).clips = {behind(0.05f)};
        // broad hat with band
        f.add(ell(b.headC + vec3(0, 0.30f * b.h, -0.03f * b.h), vec3(0.44f * b.h, 0.32f * b.h, 0.50f * b.h)), hat).clips = {above(b.headC.y + 0.22f * b.h)};
        f.add(frust(b.headC.y + 0.20f * b.h, b.headC.y + 0.25f * b.h, 0.95f * b.h, 0.92f * b.h, 1.0f, vec3(0, 0, -0.03f * b.h)), hat);
        f.add(frust(b.headC.y + 0.25f * b.h, b.headC.y + 0.31f * b.h, 0.47f * b.h, 0.46f * b.h, 1.08f, vec3(0, 0, -0.03f * b.h)), ochre);
        out.push_back(f);
    }
    { // Azhur: desert nomads; warm brown skin, dotted face tattoos, layered earth-coloured wraps, head wrap with a tail,
      // bead strings, leather bandolier, sandals
        Figure f{"azhur", "Azhur"};
        Body b; b.H = 1.80f; b.shoulder = 0.44f; b.limb = 1.0f; b.belly = 0.05f; b.legShare = 0.48f; vary(b); b.build(); setHead(f, b);
        Face fc; fc.skin = f.col("#9a6440"); fc.hair = f.col("#1a1410"); fc.eyes = f.col("#1a1410"); fc.brows = fc.hair; fc.mouth = f.col("#5a3022"); fc.nose = 1.2f; fc.faceWidth = 0.95f;
        body(f, b, fc.skin);
        head(f, b, fc);
        beard(f, b, fc.hair, 0.6f);
        const int dot = f.col("#2a3a5a");
        for (int k = -1; k <= 1; ++k) f.add(box(vec3(k * 0.06f * b.h, b.headC.y - 0.40f * b.h, b.headC.z + 0.38f * b.h), vec3(0.4f * V, 0.4f * V, 0.1f)), dot, PAINT);
        f.add(box(vec3(0, b.headC.y + 0.22f * b.h, b.headC.z + 0.42f * b.h), vec3(0.4f * V, 0.4f * V, 0.1f)), dot, PAINT);
        const int robe = f.col("#c8a070"), wrapA = f.col("#a0502a"), wrapB = f.col("#6a4a2a"), bead = f.col("#3a8a8a"), bead2 = f.col("#d8b040"), leather = f.col("#5a3a22"),
                  sandal = f.col("#5a3a22");
        shirt(f, b, robe, 1.0f, 0.025f);
        skirt(f, b, robe, b.knL.y - 0.18f, 0.06f, 0.025f);
        // wraps: a rust shawl over one shoulder, layered sash
        f.add(cone(b.shL + vec3(0, 0.04f, 0), vec3(0.16f, b.waistY - 0.02f, 0.0f), 0.10f, 0.08f), wrapA);
        belt(f, b, wrapB, b.waistY - 0.04f, 0.06f, 0.04f);
        stripes(f, wrapA, b.waistY - 0.1f, b.waistY + 0.02f, 3 * V, vec3(-0.3f, 0, -0.3f), vec3(0.3f, 0, 0.3f));
        f.add(cone(vec3(-0.18f, b.shoulderY, 0.12f), vec3(0.17f, b.waistY, 0.15f), 0.02f, 0.02f), leather); // bandolier
        for (int i = -3; i <= 3; ++i) f.add(ell(vec3(i * 0.03f, b.shoulderY - 0.04f - 0.015f * std::abs(i), b.depth * 0.5f + 0.03f), vec3(0.012f, 0.012f, 0.01f)), i % 2 ? bead : bead2);
        boots(f, b, sandal, 0.0f, 0.004f);
        // head wrap with a tail down the back
        f.add(ell(b.headC + vec3(0, 0.22f * b.h, -0.04f * b.h), vec3(0.47f * b.h, 0.40f * b.h, 0.53f * b.h)), wrapA).clips = {above(b.headC.y + 0.12f * b.h)};
        stripes(f, wrapB, b.headC.y + 0.18f * b.h, b.H + 0.1f, 3 * V, vec3(-0.3f, 0, -0.3f), vec3(0.3f, 0, 0.3f));
        f.add(cone(b.headC + vec3(0, 0.2f * b.h, -0.48f * b.h), vec3(0.04f, b.waistY + 0.05f, b.headC.z - 0.2f), 0.06f, 0.04f), wrapA);
        out.push_back(f);
    }
    { // Halyten: salt and rock dwellers; stocky, olive skin, tight pale headcloth, slit visor of dark glass against the glare,
      // salt-crusted pale clothes, leather apron, wrapped forearms
        Figure f{"halyt", "Halyten"};
        Body b; b.H = 1.68f; b.shoulder = 0.49f; b.hip = 0.39f; b.depth = 0.26f; b.limb = 1.2f; vary(b); b.build(); setHead(f, b);
        Face fc; fc.skin = f.col("#a88460"); fc.hair = f.col("#2a2218"); fc.eyes = f.col("#1a1410"); fc.brows = fc.hair; fc.mouth = f.col("#6a4030"); fc.jaw = 1.1f;
        body(f, b, fc.skin);
        head(f, b, fc);
        beard(f, b, fc.hair, 0.65f);
        const int cloth = f.col("#e0dccf"), salt = f.col("#f4f2ea"), apron = f.col("#7a5a3a"), wrap = f.col("#b8ab90"), visor = f.col("#20262a"), frame = f.col("#6a5a46"),
                  boot = f.col("#5a4430");
        trousers(f, b, cloth);
        shirt(f, b, cloth, 1.0f, 0.02f);
        skirt(f, b, cloth, b.knL.y + 0.05f, 0.04f);
        for (vec3 p : {vec3(-0.12f, b.knL.y + 0.08f, 0.15f), vec3(0.15f, b.knL.y + 0.1f, 0.1f), vec3(0.05f, b.hipY - 0.2f, 0.18f), vec3(-0.18f, 0.25f, 0.05f)})
            f.add(ell(p, vec3(0.07f, 0.05f, 0.4f)), salt, PAINT);
        f.add(box(vec3(0, (b.knL.y + b.shoulderY) * 0.5f - 0.05f, b.depth * (0.5f + 0.22f * b.belly) + 0.03f), vec3(0.15f, (b.shoulderY - b.knL.y) * 0.5f - 0.05f, 0.018f), 0.01f), apron);
        for (int s = 0; s < 2; ++s) {
            const vec3 el = s ? b.elR : b.elL, wr = s ? b.wrR : b.wrL;
            f.add(cone(el, wr, 0.05f * b.limb, 0.042f * b.limb), wrap);
            for (float t = 0.1f; t < 1.0f; t += 0.18f) f.add(ell(glm::mix(el, wr, t), vec3(0.06f, 0.4f * V, 0.06f)), frame, PAINT);
        }
        boots(f, b, boot, 0.3f, 0.02f);
        // tight headcloth over head and neck, slit visor
        f.add(ell(b.headC + vec3(0, 0.08f * b.h, -0.04f * b.h), vec3(0.44f * b.h, 0.54f * b.h, 0.52f * b.h)), cloth).hasSub = true;
        f.shapes.back().sub = box(b.headC + vec3(0, -0.12f * b.h, 0.5f * b.h), vec3(0.28f * b.h, 0.32f * b.h, 0.25f * b.h), 0.04f);
        f.add(frust(b.shoulderY - 0.03f, b.chinY + 0.05f, 0.14f, 0.12f, 0.95f), cloth);
        f.add(box(b.headC + vec3(0, 0.07f * b.h, 0.47f * b.h), vec3(0.34f * b.h, 0.07f * b.h, 0.03f), 0.01f), frame);
        f.add(box(b.headC + vec3(0, 0.07f * b.h, 0.47f * b.h + 0.02f), vec3(0.30f * b.h, 0.025f * b.h, 0.02f)), visor, PAINT);
        out.push_back(f);
    }
    { // Kaerlen: tundra herders; round face, fur-trimmed felt coat in dark blue with bright woven bands (red, yellow) at hem,
      // cuffs and collar, fur cap with a tall crown, boots with upturned toes
        Figure f{"kaerl", "Kaerlen"};
        Body b; b.H = 1.66f; b.heads = 6.5f; b.shoulder = 0.48f; b.hip = 0.40f; b.depth = 0.26f; b.limb = 1.2f; b.belly = 0.3f; vary(b); b.build(); setHead(f, b);
        Face fc; fc.skin = f.col("#d0a47e"); fc.hair = f.col("#2a2018"); fc.eyes = f.col("#1a1410"); fc.brows = fc.hair; fc.mouth = f.col("#8a5040"); fc.faceWidth = 1.1f; fc.nose = 0.8f;
        body(f, b, fc.skin);
        head(f, b, fc);
        hairCap(f, b, fc.hair, 0.1f, -0.3f);
        const int coat = f.col("#2a3a6a"), red = f.col("#c03028"), yellow = f.col("#e0b030"), green = f.col("#2a7a4a"), fur = f.col("#d8ccb4"), boot = f.col("#8a6a4a"),
                  cap = f.col("#c03028"), trous = f.col("#5a4a3a");
        trousers(f, b, trous);
        shirt(f, b, coat, 1.0f, 0.035f);
        skirt(f, b, coat, b.knL.y - 0.08f, 0.07f, 0.04f);
        // woven bands
        stripes(f, red, b.knL.y - 0.07f, b.knL.y - 0.03f, 2 * V, vec3(-0.5f, 0, -0.5f), vec3(0.5f, 0, 0.5f));
        stripes(f, yellow, b.knL.y - 0.02f, b.knL.y + 0.0f, 2 * V, vec3(-0.5f, 0, -0.5f), vec3(0.5f, 0, 0.5f));
        stripes(f, green, b.knL.y + 0.01f, b.knL.y + 0.03f, 2 * V, vec3(-0.5f, 0, -0.5f), vec3(0.5f, 0, 0.5f));
        f.add(box(vec3(0, (b.knL.y + b.shoulderY) * 0.5f, 0.3f), vec3(0.03f, (b.shoulderY - b.knL.y) * 0.5f, 0.2f)), red, PAINT);
        f.add(box(vec3(0.035f, (b.knL.y + b.shoulderY) * 0.5f, 0.3f), vec3(0.4f * V, (b.shoulderY - b.knL.y) * 0.5f, 0.2f)), yellow, PAINT);
        for (int s = 0; s < 2; ++s) {
            const vec3 el = s ? b.elR : b.elL, wr = s ? b.wrR : b.wrL;
            f.add(cone(glm::mix(el, wr, 0.70f), glm::mix(el, wr, 0.85f), 0.062f * b.limb, 0.062f * b.limb), red);
        }
        f.add(frust(b.shoulderY - 0.02f, b.chinY + 0.03f, 0.15f, 0.13f, 0.9f), fur);
        belt(f, b, red, b.waistY - 0.03f, 0.03f, 0.06f);
        boots(f, b, boot, 0.4f, 0.03f);
        for (int s = 0; s < 2; ++s) { const vec3 an = s ? b.anR : b.anL; f.add(cone(vec3(an.x, 0.04f, 0.14f), vec3(an.x, 0.09f, 0.22f), 0.035f, 0.012f), boot); }
        // fur cap with a tall cloth crown and a tassel
        f.add(frust(b.headC.y + 0.12f * b.h, b.headC.y + 0.32f * b.h, 0.50f * b.h, 0.48f * b.h, 1.08f, vec3(0, 0, -0.03f * b.h)), fur);
        f.add(frust(b.headC.y + 0.30f * b.h, b.headC.y + 0.85f * b.h, 0.42f * b.h, 0.30f * b.h, 1.0f, vec3(0, 0, -0.04f * b.h)), cap);
        f.add(ell(b.headC + vec3(0, 0.92f * b.h, -0.04f * b.h), vec3(0.10f * b.h, 0.10f * b.h, 0.10f * b.h)), yellow);
        out.push_back(f);
    }
    { // Skarren: fjord and mountain clans; tall and broad, long braided hair and beard, wool tunic, fur mantle pinned with a
      // brooch, leg wraps, broad belt with a knife
        Figure f{"skarr", "Skarren"};
        Body b; b.H = 1.86f; b.shoulder = 0.52f; b.hip = 0.39f; b.depth = 0.26f; b.limb = 1.25f; b.belly = 0.3f; vary(b); b.build(); setHead(f, b);
        Face fc; fc.skin = f.col("#e0b494"); fc.hair = f.col("#c8a868"); fc.eyes = f.col("#4a6a8a"); fc.brows = fc.hair; fc.mouth = f.col("#a0605a"); fc.nose = 1.2f; fc.jaw = 1.1f;
        body(f, b, fc.skin);
        head(f, b, fc);
        hairCap(f, b, fc.hair, 0.2f, -0.5f, 0.07f);
        f.add(box(b.headC + vec3(0, -0.2f * b.h, -0.45f * b.h), vec3(0.3f * b.h, 0.35f * b.h, 0.06f * b.h), 0.03f), fc.hair);
        beard(f, b, fc.hair, 1.2f, 0.14f, 1.1f);
        for (int s = -1; s <= 1; s += 2) f.add(cone(b.headC + vec3(s * 0.40f * b.h, -0.05f * b.h, 0.0f), vec3(s * 0.15f, b.shoulderY - 0.20f, 0.09f), 0.028f, 0.02f), fc.hair);
        const int tunic = f.col("#5a6670"), tunicD = f.col("#3a4450"), fur = f.col("#5a4a3a"), furL = f.col("#7a6650"), wrap = f.col("#8a7a62"), wrapD = f.col("#5a4a3a"),
                  belt2 = f.col("#3a2a1e"), silver = f.col("#c0c4c8"), trous = f.col("#4a4a40");
        trousers(f, b, trous);
        for (int s = 0; s < 2; ++s) {
            const vec3 kn = s ? b.knR : b.knL, an = s ? b.anR : b.anL;
            f.add(cone(an, kn, 0.052f * b.limb, 0.062f * b.limb), wrap);
            for (float t = 0.08f; t < 1.0f; t += 0.14f) f.add(ell(glm::mix(an, kn, t), vec3(0.08f * b.limb, 0.45f * V, 0.08f * b.limb)), wrapD, PAINT);
        }
        shirt(f, b, tunic, 1.0f, 0.02f);
        skirt(f, b, tunic, b.hipY - 0.2f, 0.04f);
        f.add(frust(b.hipY - 0.2f, b.hipY - 0.17f, b.hip * 0.5f + 0.065f, b.hip * 0.5f + 0.06f, b.depth / b.hip * 1.25f), tunicD);
        belt(f, b, belt2, b.waistY - 0.04f, 0.04f, 0.04f);
        f.add(box(vec3(0.14f, b.waistY - 0.14f, 0.13f), vec3(0.02f, 0.09f, 0.015f), 0.005f), belt2);
        boots(f, b, belt2, 0.1f);
        // fur mantle over the shoulders, round silver brooch
        f.add(frust(b.waistY - 0.05f, b.shoulderY + 0.06f, b.shoulder * 0.5f + 0.10f, 0.13f, 0.9f), fur).clips = {behind(0.03f)};
        f.add(ell(vec3(0, b.shoulderY + 0.01f, 0), vec3(b.shoulder * 0.5f + 0.06f, 0.09f, b.depth * 0.5f + 0.06f)), fur);
        stripes(f, furL, b.waistY, b.shoulderY + 0.1f, 3 * V, vec3(-0.5f, 0, -0.5f), vec3(0.5f, 0, 0.0f));
        f.add(ell(vec3(-0.13f, b.shoulderY - 0.02f, b.depth * 0.5f + 0.07f), vec3(0.04f, 0.04f, 0.015f)), silver);
        out.push_back(f);
    }
    { // Saruwen: warm river deltas and savanna; dark skin, white dot body paint, many beaded braids, wrap skirt in vivid
      // patterns, light open vest, broad bead collar, bracelets, barefoot
        Figure f{"saruw", "Saruwen"};
        Body b; b.H = 1.79f; b.shoulder = 0.46f; b.hip = 0.35f; b.limb = 1.05f; b.belly = 0.05f; b.legShare = 0.49f; vary(b); b.build(); setHead(f, b);
        Face fc; fc.skin = f.col("#5a3624"); fc.hair = f.col("#16100c"); fc.eyes = f.col("#120c08"); fc.brows = fc.hair; fc.mouth = f.col("#3a2018"); fc.nose = 1.0f; fc.noseWidth = 1.3f;
        body(f, b, fc.skin);
        head(f, b, fc);
        hairCap(f, b, fc.hair, 0.22f, -0.2f, 0.09f);
        const int beadA = f.col("#e0b030"), beadB = f.col("#2a8a8a"), beadC = f.col("#c03a28"), white = f.col("#ece6d8"), wrapA = f.col("#d86a20"), wrapB = f.col("#1a6a5a"),
                  vest = f.col("#c8b080"), gold = f.col("#d0a43a");
        for (int k = 0; k < 10; ++k) { // beaded braids
            const float a = -1.3f + k * 0.29f;
            const vec3 root = b.headC + vec3(std::sin(a) * 0.38f * b.h, 0.15f * b.h, -std::cos(a) * 0.40f * b.h);
            const vec3 tip = root + vec3(std::sin(a) * 0.05f, -0.30f - 0.04f * (k % 3), -0.03f);
            f.add(cone(root, tip, 0.018f, 0.014f), fc.hair);
            f.add(ell(tip, vec3(0.016f, 0.016f, 0.016f)), k % 3 == 0 ? beadA : k % 3 == 1 ? beadB : beadC);
        }
        for (vec2 q : {vec2(-0.16f, 0.24f), vec2(0.16f, 0.24f), vec2(-0.22f, -0.08f), vec2(0.22f, -0.08f), vec2(0, 0.3f)})
            f.add(box(vec3(q.x * b.h, b.headC.y + q.y * b.h, b.headC.z + 0.4f * b.h), vec3(0.4f * V, 0.4f * V, 0.1f)), white, PAINT);
        for (int s = 0; s < 2; ++s) { // arm paint and bracelets
            const vec3 sh = s ? b.shR : b.shL, el = s ? b.elR : b.elL, wr = s ? b.wrR : b.wrL;
            for (float t = 0.3f; t < 0.8f; t += 0.2f) f.add(ell(glm::mix(sh, el, t) + vec3(0, 0, 0.05f), vec3(0.03f, 0.4f * V, 0.03f)), white, PAINT);
            f.add(cone(glm::mix(el, wr, 0.85f), glm::mix(el, wr, 0.95f), 0.042f * b.limb, 0.04f * b.limb), gold);
        }
        // wrap skirt with a pattern, light open vest, broad bead collar
        skirt(f, b, wrapA, b.anL.y + 0.12f, 0.06f, 0.02f);
        stripes(f, wrapB, b.anL.y + 0.15f, b.waistY, 5 * V, vec3(-0.5f, 0, -0.5f), vec3(0.5f, 0, 0.5f));
        vstripes(f, beadA, -0.4f, 0.4f, 6 * V, V, vec3(0, b.anL.y + 0.15f, -0.5f), vec3(0, b.hipY - 0.1f, 0.5f));
        f.add(frust(b.waistY - 0.02f, b.shoulderY - 0.02f, b.hip * 0.48f + 0.02f, b.shoulder * 0.5f - 0.01f, b.depth / b.shoulder * 1.15f), vest).hasSub = true;
        f.shapes.back().sub = box(vec3(0, (b.waistY + b.shoulderY) * 0.5f, 0.3f), vec3(0.09f, 0.5f, 0.2f));
        f.add(frust(b.shoulderY - 0.09f, b.shoulderY + 0.03f, 0.21f, 0.10f, 0.9f), beadB);
        stripes(f, beadA, b.shoulderY - 0.08f, b.shoulderY + 0.03f, 2 * V, vec3(-0.3f, 0, -0.3f), vec3(0.3f, 0, 0.3f));
        stripes(f, beadC, b.shoulderY - 0.07f, b.shoulderY - 0.05f, 1.0f, vec3(-0.3f, 0, -0.3f), vec3(0.3f, 0, 0.3f));
        out.push_back(f);
    }
    { // Aldren: high mountain herders and pass keepers; ruddy weathered cheeks, felt hat with ear flaps, striped poncho in deep
      // red with cream and black bands, thick trousers, sturdy boots, a staff
        Figure f{"aldren", "Aldren"};
        Body b; b.H = 1.70f; b.shoulder = 0.47f; b.hip = 0.38f; b.depth = 0.26f; b.limb = 1.15f; b.belly = 0.2f; vary(b); b.build(); setHead(f, b);
        Face fc; fc.skin = f.col("#b48460"); fc.hair = f.col("#1e1812"); fc.eyes = f.col("#1a1410"); fc.brows = fc.hair; fc.mouth = f.col("#7a4034"); fc.nose = 1.3f; fc.faceWidth = 1.05f;
        body(f, b, fc.skin);
        head(f, b, fc);
        hairCap(f, b, fc.hair, 0.1f, -0.3f);
        const int cheek = f.col("#b86a50");
        for (int s = -1; s <= 1; s += 2) f.add(box(vec3(s * 0.22f * b.h, b.headC.y - 0.10f * b.h, b.headC.z + 0.38f * b.h), vec3(0.05f * b.h, 0.04f * b.h, 0.1f)), cheek, PAINT);
        const int poncho = f.col("#8a2028"), cream = f.col("#e4d8c0"), black = f.col("#1e1a1a"), trous = f.col("#5a4a3a"), boot = f.col("#3a2a1e"), felt = f.col("#4a3a30"),
                  wood = f.col("#6a4a2a");
        trousers(f, b, trous, 1.0f, 0.02f);
        shirt(f, b, trous, 1.0f, 0.02f);
        boots(f, b, boot, 0.35f, 0.035f);
        // poncho: wide, falls over the arms to the hip
        f.add(frust(b.hipY - 0.06f, b.shoulderY + 0.05f, b.shoulder * 0.5f + 0.17f, 0.13f, 0.75f), poncho);
        for (float y : {b.hipY + 0.02f, b.waistY + 0.10f, b.shoulderY - 0.08f}) {
            stripes(f, cream, y, y + 0.03f, 1.0f, vec3(-0.6f, 0, -0.6f), vec3(0.6f, 0, 0.6f));
            stripes(f, black, y + 0.025f, y + 0.04f, 1.0f, vec3(-0.6f, 0, -0.6f), vec3(0.6f, 0, 0.6f));
        }
        for (float x = -0.38f; x < 0.39f; x += 0.05f) f.add(cone(vec3(x, b.hipY - 0.06f, 0.0f), vec3(x, b.hipY - 0.12f, 0.0f), 0.012f, 0.008f), cream); // fringe (front/back approx.)
        // felt hat with ear flaps and a small brim
        f.add(ell(b.headC + vec3(0, 0.22f * b.h, -0.03f * b.h), vec3(0.46f * b.h, 0.40f * b.h, 0.52f * b.h)), felt).clips = {above(b.headC.y + 0.12f * b.h)};
        f.add(frust(b.headC.y + 0.12f * b.h, b.headC.y + 0.17f * b.h, 0.62f * b.h, 0.6f * b.h, 1.0f, vec3(0, 0.0f, 0.02f * b.h)), felt).clips = {front(b.headC.z)};
        for (int s = -1; s <= 1; s += 2) f.add(box(b.headC + vec3(s * 0.42f * b.h, -0.08f * b.h, -0.03f * b.h), vec3(0.05f * b.h, 0.25f * b.h, 0.20f * b.h), 0.02f), felt);
        stripes(f, poncho, b.headC.y + 0.22f * b.h, b.headC.y + 0.30f * b.h, 1.0f, vec3(-0.3f, 0, -0.3f), vec3(0.3f, 0, 0.3f));
        // staff in the right hand
        const vec3 hand = b.wrR + glm::normalize(b.wrR - b.elR) * 0.06f;
        f.add(cone(vec3(hand.x + 0.02f, 0.0f, hand.z + 0.02f), vec3(hand.x - 0.02f, b.H + 0.05f, hand.z), 0.018f, 0.016f), wood);
        out.push_back(f);
    }
    { // Orks: much bigger and bulkier than humans, wild; ash-olive skin, head low between huge shoulders and a trapezius
      // hump, massive arms, underbite with big tusks, wild black mane with braids, war paint, scars; patchwork armour
      // scavenged from the old battlefields, torn fur, trophies of teeth and bone
        Figure f{"orc", "Orks"};
        Body b; b.H = 2.30f; b.heads = 6.6f; b.legShare = 0.46f; b.shoulder = 0.88f; b.hip = 0.56f; b.depth = 0.44f; b.limb = 2.15f; b.belly = 0.4f;
        b.armOut = 0.30f; b.neckFwd = 0.16f; b.neckDrop = 0.10f; b.armFwd = 0.30f; vary(b); b.build(); setHead(f, b);
        f.lo.x = -0.9f, f.hi.x = 0.9f, f.lo.z = -0.6f, f.hi.z = 1.0f;
        f.view = 0.85f;
        f.shearZ = 0.36f, f.shearY0 = b.hipY - 0.1f, f.shearY1 = b.H; // stooped: upper body leans forward
        f.fineLo.z += f.stoopAt(b.headC.y), f.fineHi.z += f.stoopAt(b.headC.y);
        Face fc; fc.skin = f.col("#68724c"); fc.hair = f.col("#16140e"); fc.eyes = f.col("#d0a020"); fc.eyeWhite = 0; fc.brows = f.col("#2e3420"); fc.mouth = f.col("#241a12");
        fc.jaw = 1.6f; fc.browHeavy = 1.0f; fc.nose = 0.9f; fc.noseWidth = 1.9f; fc.pointedEars = true; fc.ears = 0.6f; fc.faceWidth = 1.2f;
        body(f, b, fc.skin);
        const int skinD = f.col("#545d3c");
        // trapezius hump and huge shoulder muscles, forearms like clubs
        f.add(ell(vec3(0, b.shoulderY - 0.04f, -0.07f), vec3(b.shoulder * 0.34f, 0.14f, b.depth * 0.45f)), fc.skin);
        for (int s = 0; s < 2; ++s) {
            const vec3 sh = s ? b.shR : b.shL, el = s ? b.elR : b.elL, wr = s ? b.wrR : b.wrL;
            f.add(ell(sh + vec3(0, -0.02f, 0), vec3(0.17f, 0.15f, 0.16f)), fc.skin);                 // deltoid
            f.add(ell(glm::mix(sh, el, 0.55f), vec3(0.13f, 0.17f, 0.13f)), fc.skin);                 // biceps
            f.add(ell(glm::mix(el, wr, 0.35f), vec3(0.11f, 0.14f, 0.11f)), fc.skin);                 // forearm
            const vec3 hd = glm::normalize(wr - el);
            f.add(box(wr + hd * 0.08f, vec3(0.06f, 0.09f, 0.08f), 0.03f), fc.skin);                   // big hands
        }
        head(f, b, fc);
        const int tusk = f.col("#ece2c6"), scar = f.col("#8f9a6c"), paint = f.col("#9a2a1c"), hide = f.col("#7a5a3a"), hideD = f.col("#4a3424"),
                  rust = f.col("#8a5530"), iron = f.col("#55524e"), fur = f.col("#3a3026"), furL = f.col("#5a4a38"), bone = f.col("#dccfb0"), wrap = f.col("#6a3a26");
        const float h = b.h;
        for (int s = -1; s <= 1; s += 2) { // big tusks out of the lower jaw
            f.add(cone(b.headC + vec3(s * 0.15f * h, -0.38f * h, 0.42f * h), b.headC + vec3(s * 0.22f * h, -0.02f * h, 0.56f * h), 0.03f, 0.009f), tusk);
            // war paint: red stripes over the eyes and down the cheeks
            f.add(box(vec3(s * 0.17f * h, b.headC.y - 0.05f * h, b.headC.z + 0.4f * h), vec3(0.6f * V, 0.22f * h, 0.15f * h)), paint, PAINT);
        }
        f.add(box(vec3(0, b.headC.y + 0.20f * h, b.headC.z + 0.4f * h), vec3(0.30f * h, 0.6f * V, 0.2f * h)), paint, PAINT);
        // wild mane: thick crest, braids and loose strands down the back and over the shoulders
        f.add(ell(b.headC + vec3(0, 0.26f * h, -0.18f * h), vec3(0.22f * h, 0.30f * h, 0.45f * h)), fc.hair).clips = {above(b.headC.y + 0.30f * h)};
        for (int k = 0; k < 7; ++k) { // spiky tufts standing up and back
            const float z = 0.25f * h - k * 0.12f * h, x = (k % 2 ? 1.0f : -1.0f) * 0.05f * h;
            f.add(cone(b.headC + vec3(x, 0.45f * h, z), b.headC + vec3(x * 3.0f, 0.75f * h + 0.05f * (k % 3) * h, z - 0.25f * h), 0.035f, 0.008f), fc.hair);
        }
        for (int k = 0; k < 9; ++k) {
            const float a = -1.2f + k * 0.3f;
            const vec3 root = b.headC + vec3(std::sin(a) * 0.30f * h, 0.30f * h, -std::cos(a) * 0.30f * h);
            const vec3 tip = vec3(std::sin(a) * 0.30f, b.shoulderY - 0.18f - 0.06f * (k % 3), b.headC.z - 0.25f - 0.08f * std::cos(a));
            f.add(cone(root, tip, 0.045f, 0.018f), fc.hair);
            if (k % 3 == 1) f.add(ell(glm::mix(root, tip, 0.7f), vec3(0.03f, 0.02f, 0.03f)), bone);
        }
        f.add(box(b.headC + vec3(0.13f * h, 0.0f, 0.42f * h), vec3(0.4f * V, 0.25f * h, 0.2f)), scar, PAINT); // scar over the eye
        // legs: wrapped, fur boots; leather kilt of strips
        trousers(f, b, hideD, 0.75f, 0.025f);
        skirt(f, b, hide, b.knL.y + 0.22f, 0.03f, 0.04f);
        for (float x = -0.32f; x < 0.33f; x += 0.08f) f.add(box(vec3(x, b.knL.y + 0.22f, 0), vec3(0.018f, 0.07f, 0.5f)), 0, CUT);
        boots(f, b, fur, 0.5f, 0.04f);
        for (int s = 0; s < 2; ++s) {
            const vec3 kn = s ? b.knR : b.knL, an = s ? b.anR : b.anL;
            for (float t = 0.55f; t < 1.0f; t += 0.15f) f.add(ell(glm::mix(an, kn, t), vec3(0.11f, 0.45f * V, 0.11f)), wrap, PAINT);
        }
        belt(f, b, hideD, b.waistY - 0.04f, 0.07f, 0.06f);
        f.add(ell(vec3(0, b.waistY - 0.04f, b.depth * (0.5f + 0.25f * b.belly) + 0.09f), vec3(0.09f, 0.08f, 0.04f)), bone); // skull buckle
        f.add(box(vec3(0, b.waistY - 0.03f, b.depth * (0.5f + 0.25f * b.belly) + 0.13f), vec3(0.05f, 0.015f, 0.01f)), hideD, PAINT);
        // armour: rusted scrap plate on the chest (asymmetric), one huge pauldron with spikes, torn fur over the other shoulder
        f.add(ell(vec3(-0.06f, b.waistY + 0.26f, b.depth * 0.22f), vec3(b.shoulder * 0.30f, 0.24f, b.depth * 0.45f)), rust).clips = {front(0.02f)};
        mail(f, iron, vec3(-0.4f, b.waistY + 0.05f, 0.0f), vec3(0.2f, b.waistY + 0.5f, 0.5f));
        f.add(cone(vec3(-0.25f, b.waistY + 0.05f, 0.25f), vec3(0.2f, b.shoulderY - 0.02f, 0.2f), 0.025f, 0.025f), hideD); // strap
        f.add(ell(b.shL + vec3(-0.04f, 0.06f, 0), vec3(0.24f, 0.17f, 0.25f)), iron);
        f.add(ell(b.shL + vec3(-0.07f, -0.04f, 0), vec3(0.22f, 0.10f, 0.24f)), rust);
        for (int k = 0; k < 3; ++k)
            f.add(cone(b.shL + vec3(-0.08f + 0.06f * k, 0.18f, -0.08f + 0.08f * k), b.shL + vec3(-0.20f + 0.08f * k, 0.48f, -0.14f + 0.1f * k), 0.035f, 0.006f), iron);
        f.add(ell(b.shR + vec3(0.02f, 0.06f, -0.02f), vec3(0.22f, 0.15f, 0.24f)), fur);
        f.add(ell(vec3(0.05f, b.shoulderY - 0.10f, -0.20f), vec3(0.42f, 0.30f, 0.12f)), fur).clips = {behind(-0.1f)}; // fur over the back
        for (float x = -0.35f; x < 0.4f; x += 0.07f) f.add(box(vec3(x, b.shoulderY - 0.38f, -0.25f), vec3(0.02f, 0.08f, 0.2f)), 0, CUT);
        stripes(f, furL, b.shoulderY - 0.35f, b.shoulderY + 0.2f, 3 * V, vec3(0.1f, 0, -0.4f), vec3(0.6f, 0, 0.3f));
        // wilder: bone spikes along the spine, a skull on the hip, claws, chain
        for (int k = 0; k < 5; ++k) {
            const float y = b.shoulderY - 0.05f - k * 0.13f;
            f.add(cone(vec3(0, y, -b.depth * 0.5f - 0.02f), vec3(0, y + 0.10f, -b.depth * 0.5f - 0.20f + 0.02f * k), 0.035f, 0.006f), bone);
        }
        f.add(ell(vec3(0.30f, b.hipY + 0.02f, 0.18f), vec3(0.07f, 0.08f, 0.07f)), bone);
        f.add(box(vec3(0.30f, b.hipY + 0.03f, 0.25f), vec3(0.04f, 0.012f, 0.01f)), hideD, PAINT);
        for (int s = 0; s < 2; ++s) {
            const vec3 el = s ? b.elR : b.elL, wr = s ? b.wrR : b.wrL;
            const vec3 hd = glm::normalize(wr - el);
            for (int k = -1; k <= 1; ++k) f.add(cone(wr + hd * 0.15f + vec3(k * 0.03f, 0, 0.05f), wr + hd * 0.22f + vec3(k * 0.035f, 0, 0.09f), 0.015f, 0.004f), bone);
        }
        for (int k = 0; k < 6; ++k) f.add(ell(vec3(-0.30f + k * 0.03f, b.hipY - 0.05f - 0.03f * std::sin(k * 0.6f), 0.28f), vec3(0.018f, 0.012f, 0.012f)), iron);
        // trophies: necklace of teeth and finger bones
        for (int i = -4; i <= 4; ++i)
            f.add(cone(vec3(i * 0.045f, b.shoulderY - 0.04f - 0.016f * std::abs(i), b.depth * 0.5f + 0.06f), vec3(i * 0.05f, b.shoulderY - 0.13f - 0.012f * std::abs(i), b.depth * 0.5f + 0.08f), 0.016f, 0.006f), bone);
        // bracers of wrapped leather and iron bands, scars and paint on the arms
        for (int s = 0; s < 2; ++s) {
            const vec3 sh = s ? b.shR : b.shL, el = s ? b.elR : b.elL, wr = s ? b.wrR : b.wrL;
            f.add(cone(glm::mix(el, wr, 0.45f), glm::mix(el, wr, 0.92f), 0.10f, 0.085f), hideD);
            f.add(ell(glm::mix(el, wr, 0.6f), vec3(0.11f, 0.02f, 0.11f)), iron);
            f.add(ell(glm::mix(el, wr, 0.8f), vec3(0.10f, 0.02f, 0.10f)), iron);
            f.add(ell(glm::mix(sh, el, 0.65f), vec3(0.15f, 0.5f * V, 0.15f)), scar, PAINT);
            f.add(ell(glm::mix(sh, el, 0.45f), vec3(0.16f, 0.6f * V, 0.16f)), paint, PAINT);
            f.add(ell(glm::mix(sh, el, 0.35f), vec3(0.16f, 0.6f * V, 0.16f)), skinD, PAINT);
        }
        out.push_back(f);
    }
    { // kleine, verformte Orks: shorter, heavily stooped, lopsided: a hump on one shoulder, one club arm, growths, one big tusk,
      // a squinting and a bulging eye, patchy hair; rags and rope
        Figure f{"orc_small", "Orks (klein, verformt)"};
        Body b; b.H = 1.55f; b.heads = 5.0f; b.legShare = 0.40f; b.shoulder = 0.60f; b.hip = 0.44f; b.depth = 0.38f; b.limb = 1.5f; b.belly = 0.55f;
        b.armOut = 0.28f; b.neckFwd = 0.12f; b.neckDrop = 0.09f; b.armFwd = 0.25f; vary(b); b.build(); setHead(f, b);
        f.lo.x = -0.8f, f.hi.x = 0.8f, f.lo.z = -0.6f, f.hi.z = 0.9f;
        f.view = 0.7f;
        f.shearZ = 0.30f, f.shearY0 = b.hipY - 0.05f, f.shearY1 = b.H;
        f.fineLo.z += f.stoopAt(b.headC.y), f.fineHi.z += f.stoopAt(b.headC.y);
        Face fc; fc.skin = f.col("#7a7a56"); fc.hair = f.col("#1e1a12"); fc.eyes = f.col("#c89a20"); fc.brows = f.col("#3a3a26"); fc.mouth = f.col("#241a12");
        fc.jaw = 1.5f; fc.browHeavy = 1.0f; fc.nose = 1.2f; fc.noseWidth = 1.6f; fc.pointedEars = true; fc.ears = 0.7f; fc.earUp = 0.04f; fc.faceWidth = 1.15f;
        body(f, b, fc.skin);
        tint(f.pal, fc.skin, 0.12f, 20);
        const int lump = f.col("#686a48"), tusk = f.col("#e4d8b8"), rag = f.col("#5a4a36"), ragD = f.col("#3a3024"), rope = f.col("#8a7448"), wrap = f.col("#9a8a6a"),
                  white = f.col("#d8d0b0");
        const float h = b.h;
        // lopsided: hump on the right shoulder, club-like right arm, thin left arm stays
        f.add(ell(b.shR + vec3(-0.05f, 0.10f, -0.08f), vec3(0.20f, 0.17f, 0.20f)), fc.skin);
        f.add(ell(vec3(0, b.shoulderY - 0.03f, -0.10f), vec3(b.shoulder * 0.30f, 0.12f, b.depth * 0.42f)), fc.skin);
        f.add(ell(glm::mix(b.shR, b.elR, 0.5f), vec3(0.11f, 0.15f, 0.11f)), fc.skin);
        f.add(ell(glm::mix(b.elR, b.wrR, 0.5f), vec3(0.10f, 0.14f, 0.10f)), fc.skin);
        f.add(box(b.wrR + glm::normalize(b.wrR - b.elR) * 0.07f, vec3(0.06f, 0.08f, 0.07f), 0.03f), fc.skin);
        head(f, b, fc);
        for (vec3 p : {b.headC + vec3(0.25f * h, 0.30f * h, 0.1f * h), b.headC + vec3(-0.32f * h, 0.1f * h, -0.1f * h), b.shR + vec3(0.02f, 0.2f, -0.12f),
                       vec3(-0.12f, b.waistY + 0.15f, -b.depth * 0.5f), vec3(0.18f, b.waistY + 0.05f, b.depth * 0.45f)})
            f.add(ell(p, vec3(0.05f, 0.045f, 0.05f)), lump);
        // one big tusk left, a broken stump right; bulging left eye, squinting right eye
        f.add(cone(b.headC + vec3(-0.14f * h, -0.38f * h, 0.42f * h), b.headC + vec3(-0.22f * h, 0.02f * h, 0.58f * h), 0.03f, 0.01f), tusk);
        f.add(cone(b.headC + vec3(0.14f * h, -0.38f * h, 0.42f * h), b.headC + vec3(0.15f * h, -0.25f * h, 0.47f * h), 0.025f, 0.02f), tusk);
        f.add(ell(b.headC + vec3(-0.15f * h, 0.06f * h, 0.38f * h), vec3(0.06f * h, 0.06f * h, 0.05f * h)), white);
        f.add(ell(b.headC + vec3(-0.15f * h, 0.06f * h, 0.42f * h), vec3(0.025f, 0.025f, 0.02f)), fc.eyes);
        f.add(box(vec3(0.15f * h, b.headC.y + 0.06f * h, b.headC.z + 0.4f * h), vec3(0.06f * h, 0.4f * V, 0.1f)), fc.brows, PAINT);
        for (int k = 0; k < 4; ++k) // patchy hair strands
            f.add(cone(b.headC + vec3(-0.15f * h + k * 0.1f * h, 0.42f * h, -0.1f * h - k * 0.05f * h), b.headC + vec3(-0.25f * h + k * 0.15f * h, 0.25f * h, -0.55f * h), 0.025f, 0.01f), fc.hair);
        // rags: loincloth, rope belt, torn shirt on one side, wrapped feet
        trousers(f, b, ragD, 0.55f, 0.02f);
        skirt(f, b, rag, b.knL.y + 0.15f, 0.04f, 0.03f);
        for (float x = -0.3f; x < 0.31f; x += 0.07f) f.add(box(vec3(x, b.knL.y + 0.15f, 0), vec3(0.015f, 0.06f, 0.5f)), 0, CUT);
        f.add(frust(b.waistY - 0.05f, b.shoulderY - 0.02f, b.hip * 0.5f + 0.04f, b.shoulder * 0.5f - 0.02f, b.depth / b.shoulder * 1.3f), rag).clips = {{1, 0, 0, 0.02f}};
        belt(f, b, rope, b.waistY - 0.04f, 0.025f, 0.06f);
        for (int s = 0; s < 2; ++s) {
            const vec3 kn = s ? b.knR : b.knL, an = s ? b.anR : b.anL;
            f.add(cone(an, glm::mix(an, kn, 0.4f), 0.07f * b.limb * 0.6f, 0.07f * b.limb * 0.6f), wrap);
            f.add(box(vec3(an.x, 0.04f, 0.05f), vec3(0.075f, 0.045f, 0.13f), 0.03f), wrap);
        }
        out.push_back(f);
    }
    { // Goblins: small, wiry, thin limbs, long pointed nose and chin, big ears, yellow eyes; ragged hooded cape
        Figure f{"goblin", "Goblins"};
        Body b; b.H = 1.12f; b.heads = 4.2f; b.legShare = 0.42f; b.shoulder = 0.30f; b.hip = 0.24f; b.depth = 0.17f; b.limb = 0.62f; b.belly = 0.25f;
        b.armOut = 0.25f; b.neckFwd = 0.05f; b.neckDrop = 0.03f; vary(b); b.build(); setHead(f, b);
        Face fc; fc.skin = f.col("#8c8f52"); fc.hair = f.col("#2a2418"); fc.eyes = f.col("#101008"); fc.eyeWhite = f.col("#e8c030"); fc.brows = f.col("#4a4a28");
        fc.mouth = f.col("#3a2018"); fc.nose = 2.6f; fc.noseWidth = 0.8f; fc.pointedEars = true; fc.ears = 0.9f; fc.earUp = 0.17f; fc.earOut = 0.08f; fc.jaw = 0.75f; fc.faceWidth = 0.95f;
        body(f, b, fc.skin);
        head(f, b, fc);
        f.add(cone(b.headC + vec3(0, -0.45f * b.h, 0.25f * b.h), b.headC + vec3(0, -0.62f * b.h, 0.42f * b.h), 0.05f, 0.015f), fc.skin); // pointed chin
        const int rag = f.col("#6a3a2a"), ragD = f.col("#4a2a1e"), wrap = f.col("#8a7a5a"), beltC = f.col("#3a2a1a"), brass = f.col("#b8903a"), teeth = f.col("#e0d8b8");
        tint(f.pal, fc.skin, 0.14f, 20), tint(f.pal, rag, 0.35f, 30), tint(f.pal, ragD, 0.3f, 40), tint(f.pal, wrap, 0.25f, 50);
        f.add(box(b.headC + vec3(0, -0.27f * b.h, 0.42f * b.h), vec3(0.12f * b.h, 0.4f * V, 0.1f)), teeth, PAINT);
        trousers(f, b, wrap, 1.0f, 0.008f);
        stripes(f, ragD, 0.05f, b.hipY, 2.5f * V, vec3(-0.3f, 0, -0.2f), vec3(0.3f, 0, 0.2f));
        shirt(f, b, rag, 0.6f, 0.012f);
        skirt(f, b, rag, b.hipY - 0.12f, 0.03f, 0.015f);
        belt(f, b, beltC, b.waistY - 0.02f, 0.02f, 0.02f);
        f.add(box(vec3(0.09f, b.waistY - 0.07f, 0.08f), vec3(0.025f, 0.035f, 0.02f), 0.008f), beltC);
        // ragged hooded cape, hood down, torn hem
        f.add(frust(b.waistY - 0.05f, b.shoulderY + 0.02f, b.shoulder * 0.5f + 0.06f, 0.08f, 0.9f, vec3(0, 0, b.headC.z * 0.3f)), ragD);
        for (float x = -0.2f; x < 0.21f; x += 0.05f) f.add(box(vec3(x, b.waistY - 0.05f, 0), vec3(0.012f, 0.03f, 0.3f)), 0, CUT);
        f.add(ell(vec3(0, b.chinY - 0.02f, b.headC.z - 0.1f), vec3(0.08f, 0.06f, 0.06f)), ragD);
        f.add(box(b.headC + vec3(-0.36f * b.h, -0.05f * b.h, -0.05f * b.h), vec3(0.6f * V, 0.6f * V, 0.6f * V)), brass);
        out.push_back(f);
    }
    { // Rattenvolk (own design): hunched, rat head with long snout, round ears, whiskers, beady eyes, long bare tail;
      // ragged cloak, bandages, vials with a sickly glow (they carry the plagues of the battlefields)
        Figure f{"rat", "Rattenvolk"};
        Body b; b.H = 1.50f; b.heads = 5.2f; b.legShare = 0.43f; b.shoulder = 0.40f; b.hip = 0.34f; b.depth = 0.27f; b.limb = 0.9f; b.belly = 0.3f;
        b.armOut = 0.30f; b.neckFwd = 0.12f; b.neckDrop = 0.07f; vary(b); b.build(); setHead(f, b);
        f.lo.z = -0.9f;
        f.fineLo = b.headC - vec3(0.7f * b.h, 0.7f * b.h, 0.7f * b.h);
        f.fineHi = b.headC + vec3(0.7f * b.h, 0.8f * b.h, 1.2f * b.h);
        const int furC = f.col("#6e6258"), furL = f.col("#9a8c7e"), pink = f.col("#c8908a"), pinkD = f.col("#a87070"), eye = f.col("#1a0a0a"), tooth = f.col("#e8d890"),
                  whisk = f.col("#2a2420"), cloak = f.col("#3e463a"), cloakD = f.col("#2a3028"), band = f.col("#cfc4a8"), strap = f.col("#3a2a1e"),
                  vial = f.col("#a8e060", true);
        body(f, b, furC);
        const vec3 c = b.headC;
        const float h = b.h;
        f.add(ell(c + vec3(0, 0.05f * h, -0.05f * h), vec3(0.42f * h, 0.45f * h, 0.50f * h)), furC);           // skull
        f.add(cone(c + vec3(0, -0.02f * h, 0.15f * h), c + vec3(0, -0.20f * h, 0.95f * h), 0.34f * h, 0.09f * h), furC); // snout
        f.add(ell(c + vec3(0, -0.10f * h, 0.20f * h), vec3(0.30f * h, 0.25f * h, 0.35f * h)), furL).clips = {below(c.y - 0.12f * h)}; // light chin
        f.add(ell(c + vec3(0, -0.19f * h, 1.0f * h), vec3(0.07f * h, 0.06f * h, 0.05f * h)), pink);              // nose
        f.add(box(c + vec3(0, -0.36f * h, 0.85f * h), vec3(0.04f * h, 0.07f * h, 0.03f * h)), tooth);            // incisors
        for (int s = -1; s <= 1; s += 2) {
            f.add(ell(c + vec3(s * 0.30f * h, 0.42f * h, -0.08f * h), vec3(0.18f * h, 0.20f * h, 0.05f * h)), pink);  // round ears
            f.add(ell(c + vec3(s * 0.30f * h, 0.42f * h, -0.05f * h), vec3(0.13f * h, 0.15f * h, 0.03f * h)), pinkD, PAINT);
            f.add(ell(c + vec3(s * 0.27f * h, 0.12f * h, 0.33f * h), vec3(0.045f * h, 0.045f * h, 0.045f * h)), eye);
            for (int w = -1; w <= 1; ++w)
                f.add(cone(c + vec3(s * 0.10f * h, -0.15f * h + w * 0.04f * h, 0.85f * h), c + vec3(s * 0.55f * h, -0.12f * h + w * 0.12f * h, 0.75f * h), 0.006f, 0.004f), whisk);
        }
        // hands and feet pink, tail
        for (int s = 0; s < 2; ++s) {
            const vec3 el = s ? b.elR : b.elL, wr = s ? b.wrR : b.wrL;
            const vec3 hd = glm::normalize(wr - el);
            f.add(box(wr + hd * 0.05f, vec3(0.022f, 0.05f, 0.04f), 0.015f), pink);
            const vec3 an = s ? b.anR : b.anL;
            f.add(box(vec3(an.x, 0.03f, 0.08f), vec3(0.04f, 0.03f, 0.14f), 0.02f), pink);
        }
        f.add(cone(vec3(0, b.hipY - 0.02f, -b.depth * 0.45f), vec3(0.05f, 0.22f, -0.42f), 0.04f, 0.028f), pink);
        f.add(cone(vec3(0.05f, 0.22f, -0.42f), vec3(0.18f, 0.03f, -0.72f), 0.028f, 0.012f), pink);
        f.add(cone(vec3(0.18f, 0.03f, -0.72f), vec3(0.34f, 0.03f, -0.82f), 0.012f, 0.005f), pink);
        // clothing: ragged cloak with hood down, bandages, belt with glowing vials
        trousers(f, b, cloakD, 0.7f, 0.015f);
        shirt(f, b, cloakD, 0.5f, 0.015f);
        f.add(frust(b.hipY - 0.05f, b.shoulderY + 0.02f, b.hip * 0.5f + 0.05f, b.shoulder * 0.5f - 0.01f, 0.85f), cloak).hasSub = true;
        f.shapes.back().sub = box(vec3(0, 0.7f, 0.35f), vec3(0.11f, 0.8f, 0.2f));
        for (float x = -0.3f; x < 0.31f; x += 0.06f) f.add(box(vec3(x, b.hipY - 0.05f, 0), vec3(0.015f, 0.05f, 0.4f)), 0, CUT);
        f.add(ell(vec3(0, b.shoulderY + 0.01f, -0.09f), vec3(0.13f, 0.07f, 0.08f)), cloak); // hood down
        for (int s = 0; s < 2; ++s) {
            const vec3 el = s ? b.elR : b.elL, wr = s ? b.wrR : b.wrL;
            f.add(cone(glm::mix(el, wr, 0.2f), glm::mix(el, wr, 0.9f), 0.04f * b.limb + 0.01f, 0.033f * b.limb + 0.01f), band);
            for (float t = 0.25f; t < 0.9f; t += 0.2f) f.add(ell(glm::mix(el, wr, t), vec3(0.06f, 0.4f * V, 0.06f)), strap, PAINT);
        }
        belt(f, b, strap, b.waistY - 0.03f, 0.025f, 0.03f);
        for (int i = 0; i < 3; ++i) f.add(cone(vec3(-0.05f + i * 0.07f, b.waistY - 0.10f, b.depth * (0.5f + 0.25f * b.belly) + 0.04f), vec3(-0.05f + i * 0.07f, b.waistY - 0.03f, b.depth * (0.5f + 0.25f * b.belly) + 0.04f), 0.018f, 0.012f), vial);
        out.push_back(f);
    }
    { // Trolle (fairy-tale, Nordic folk tales): huge, hunched, stone-grey skin with lichen, enormous nose, tiny eyes, moss and
      // ferns and a small tree growing on the back, long arms, short legs, tail with a tuft, sack-cloth loincloth
        Figure f{"troll", "Trolle"};
        f.height = 4.3f; f.lo = vec3(-1.9f, -0.01f, -1.8f); f.hi = vec3(1.9f, 4.9f, 1.9f); f.headLo = 2.4f; f.headHi = 4.5f;
        const int skin = f.col("#7a7468"), skinD = f.col("#5a554c"), lichen = f.col("#9aa070"), moss = f.col("#4a6a2a"), mossD = f.col("#34501e"), fern = f.col("#5a8a34"),
                  bark = f.col("#4a3a2a"), leaf = f.col("#3a6a2a"), eye = f.col("#1a1208"), mouth = f.col("#2a1a14"), tooth = f.col("#d8ccb0"), sack = f.col("#8a7650"),
                  sackD = f.col("#6a5a3a"), nail = f.col("#3a3028");
        // legs: short and thick
        for (int s = -1; s <= 1; s += 2) {
            f.add(cone(vec3(s * 0.42f, 1.25f, -0.05f), vec3(s * 0.48f, 0.65f, 0.05f), 0.36f, 0.30f), skin);
            f.add(cone(vec3(s * 0.48f, 0.65f, 0.05f), vec3(s * 0.50f, 0.15f, 0.0f), 0.30f, 0.24f), skin);
            f.add(box(vec3(s * 0.52f, 0.12f, 0.15f), vec3(0.24f, 0.12f, 0.36f), 0.1f), skinD);
        }
        // body: hunched mass, belly, hump
        f.add(ell(vec3(0, 1.55f, 0.05f), vec3(0.85f, 0.65f, 0.70f)), skin);                // pelvis and belly
        f.add(ell(vec3(0, 2.45f, -0.05f), vec3(1.05f, 0.85f, 0.80f)), skin);               // chest
        f.add(ell(vec3(0, 2.95f, -0.45f), vec3(0.85f, 0.65f, 0.65f)), skin);               // hump
        f.add(ell(vec3(0, 1.75f, 0.42f), vec3(0.72f, 0.55f, 0.48f)), skin);                // belly front
        // arms: long, down to the knees, huge hands
        for (int s = -1; s <= 1; s += 2) {
            const vec3 sh(s * 1.0f, 2.85f, 0.05f), el(s * 1.35f, 1.9f, 0.25f), wr(s * 1.40f, 1.0f, 0.45f);
            f.add(cone(sh, el, 0.34f, 0.27f), skin);
            f.add(cone(el, wr, 0.27f, 0.22f), skin);
            f.add(ell(wr + vec3(0, -0.22f, 0.04f), vec3(0.22f, 0.28f, 0.26f)), skin);
            for (int k = -1; k <= 1; ++k) f.add(cone(wr + vec3(k * 0.1f, -0.4f, 0.12f), wr + vec3(k * 0.1f, -0.52f, 0.22f), 0.07f, 0.04f), nail);
        }
        // head: low and forward, big ears, enormous nose, small eyes, wide mouth with two teeth
        const vec3 hc(0, 3.15f, 0.75f);
        f.add(ell(hc, vec3(0.55f, 0.55f, 0.55f)), skin);
        f.add(ell(hc + vec3(0, -0.30f, 0.15f), vec3(0.58f, 0.35f, 0.45f)), skin);          // jaw
        f.add(cone(hc + vec3(0, 0.05f, 0.45f), hc + vec3(0, -0.55f, 1.05f), 0.24f, 0.17f), skin); // nose
        f.add(ell(hc + vec3(0, -0.58f, 1.06f), vec3(0.20f, 0.17f, 0.19f)), skin);
        f.add(ell(hc + vec3(0.06f, 0.0f, 0.62f), vec3(0.05f, 0.05f, 0.05f)), lichen);       // wart
        for (int s = -1; s <= 1; s += 2) {
            f.add(ell(hc + vec3(s * 0.58f, 0.05f, -0.05f), vec3(0.12f, 0.28f, 0.20f)), skin);
            f.add(box(hc + vec3(s * 0.20f, 0.12f, 0.52f), vec3(0.03f, 0.03f, 0.2f)), eye, PAINT);
            f.add(box(hc + vec3(s * 0.20f, 0.22f, 0.5f), vec3(0.11f, 0.03f, 0.2f)), mossD, PAINT); // brows of moss
            f.add(cone(hc + vec3(s * 0.22f, -0.50f, 0.52f), hc + vec3(s * 0.25f, -0.30f, 0.58f), 0.05f, 0.025f), tooth);
        }
        f.add(box(hc + vec3(0, -0.45f, 0.55f), vec3(0.30f, 0.025f, 0.2f)), mouth, PAINT);
        // moss hair, ferns and a little tree on the back, lichen spots on the skin
        f.add(ell(hc + vec3(0, 0.25f, -0.10f), vec3(0.6f, 0.40f, 0.6f)), moss).clips = {above(hc.y + 0.18f)};
        f.add(ell(vec3(0, 3.1f, -0.55f), vec3(0.95f, 0.55f, 0.65f)), moss).clips = {above(3.05f)};
        f.add(ell(vec3(0.1f, 2.6f, -0.82f), vec3(0.8f, 0.6f, 0.4f)), mossD).clips = {behind(-0.7f)};
        for (vec3 p : {vec3(-0.5f, 3.4f, -0.5f), vec3(0.45f, 3.35f, -0.65f), vec3(-0.2f, 3.5f, -0.75f), vec3(0.7f, 3.15f, -0.35f)})
            for (int k = 0; k < 4; ++k) {
                const float a = k * 1.57f + p.x;
                f.add(cone(p, p + vec3(std::cos(a) * 0.28f, 0.30f, std::sin(a) * 0.28f), 0.05f, 0.01f), fern);
            }
        f.add(cone(vec3(0.25f, 3.3f, -0.75f), vec3(0.32f, 4.2f, -0.85f), 0.06f, 0.03f), bark);  // small birch-like tree
        f.add(ell(vec3(0.32f, 4.35f, -0.85f), vec3(0.30f, 0.32f, 0.28f)), leaf);
        f.add(ell(vec3(0.15f, 4.15f, -0.95f), vec3(0.2f, 0.2f, 0.2f)), leaf);
        for (vec3 p : {vec3(0.6f, 2.3f, 0.6f), vec3(-0.7f, 2.0f, 0.4f), vec3(-0.3f, 1.4f, 0.75f), vec3(0.9f, 1.5f, 0.3f), vec3(-1.3f, 1.6f, 0.4f), vec3(0.45f, 0.6f, 0.3f)})
            f.add(ell(p, vec3(0.14f, 0.12f, 0.6f)), lichen, PAINT);
        // loincloth of sack-cloth with a rope belt
        f.add(frust(0.95f, 1.75f, 0.95f, 0.88f, 0.95f, vec3(0, 0, 0.12f)), sack);
        for (float x = -0.9f; x < 0.95f; x += 0.22f) f.add(box(vec3(x, 0.95f, 0.1f), vec3(0.05f, 0.08f, 1.2f)), 0, CUT);
        f.add(frust(1.62f, 1.72f, 0.92f, 0.92f, 0.98f, vec3(0, 0, 0.12f)), sackD);
        // tail with a tuft
        f.add(cone(vec3(0, 1.3f, -0.6f), vec3(0.2f, 0.6f, -1.25f), 0.12f, 0.06f), skin);
        f.add(cone(vec3(0.2f, 0.6f, -1.25f), vec3(0.5f, 0.25f, -1.5f), 0.06f, 0.04f), skin);
        f.add(ell(vec3(0.55f, 0.2f, -1.55f), vec3(0.16f, 0.16f, 0.16f)), mossD);
        out.push_back(f);
    }

    // ------------------------------------------------------------ new peoples (2026-12-27)
    auto limbsOf = [](const Body& b, int s, vec3& sh, vec3& el, vec3& wr, vec3& hp, vec3& kn, vec3& an) {
        sh = s ? b.shR : b.shL, el = s ? b.elR : b.elL, wr = s ? b.wrR : b.wrL, hp = s ? b.hpR : b.hpL, kn = s ? b.knR : b.knL, an = s ? b.anR : b.anL;
    };
    { // Vyrden (forest keepers): tall, long pointed ears, bark-tinged skin with bark lines, mossy hair with leaves, twig crown,
      // layered leaf cloak shading from green to autumn colours
        Figure f{"vyrden", "Vyrden"};
        Body b; b.H = 1.95f; b.heads = 7.2f; b.shoulder = 0.44f; b.hip = 0.34f; b.depth = 0.22f; b.limb = 0.98f; b.belly = 0.0f; b.legShare = 0.49f; vary(b); b.build(); setHead(f, b);
        f.hi.y = b.H + 0.45f;
        Face fc; fc.skin = f.col("#b8b496"); fc.hair = f.col("#4a6a2a"); fc.eyes = f.col("#c89020"); fc.brows = f.col("#3a4a22"); fc.mouth = f.col("#6a5a40");
        fc.pointedEars = true; fc.ears = 0.9f; fc.earUp = 0.12f; fc.earOut = 0.12f; fc.faceWidth = 0.9f; fc.jaw = 0.85f; fc.nose = 1.1f; fc.noseWidth = 0.8f;
        body(f, b, fc.skin);
        head(f, b, fc);
        const int bark = f.col("#6a5a42"), leafA = f.col("#3e6a2a"), leafB = f.col("#7a8a2a"), leafC = f.col("#b8742a"), leafD = f.col("#8a3a1e"), twig = f.col("#4a3a2a"),
                  under = f.col("#5a5a3a"), wrap = f.col("#7a6a4a");
        hairCap(f, b, fc.hair, 0.18f, -0.5f, 0.08f);
        f.add(box(b.headC + vec3(0, -0.4f * b.h, -0.42f * b.h), vec3(0.3f * b.h, 0.6f * b.h, 0.06f * b.h), 0.03f), fc.hair);
        for (int k = 0; k < 6; ++k) f.add(ell(b.headC + vec3(-0.3f * b.h + k * 0.12f * b.h, 0.35f * b.h, -0.2f * b.h), vec3(0.05f, 0.025f, 0.04f)), k % 2 ? leafB : leafA);
        for (int s = -1; s <= 1; s += 2) { // twig crown
            f.add(cone(b.headC + vec3(s * 0.2f * b.h, 0.42f * b.h, 0), b.headC + vec3(s * 0.45f * b.h, 1.0f * b.h, -0.1f * b.h), 0.012f, 0.006f), twig);
            f.add(cone(b.headC + vec3(s * 0.33f * b.h, 0.7f * b.h, -0.05f * b.h), b.headC + vec3(s * 0.15f * b.h, 1.05f * b.h, -0.05f * b.h), 0.008f, 0.004f), twig);
        }
        for (int s = 0; s < 2; ++s) {
            vec3 sh, el, wr, hp, kn, an; limbsOf(b, s, sh, el, wr, hp, kn, an);
            for (float t = 0.2f; t < 0.9f; t += 0.22f) f.add(ell(glm::mix(el, wr, t), vec3(0.05f, 0.5f * V, 0.05f)), bark, PAINT);
        }
        trousers(f, b, under);
        shirt(f, b, under, 0.6f, 0.015f);
        for (int s = 0; s < 2; ++s) { vec3 sh, el, wr, hp, kn, an; limbsOf(b, s, sh, el, wr, hp, kn, an); f.add(cone(an, glm::mix(an, kn, 0.6f), 0.045f, 0.055f), wrap); }
        // leaf cloak: layered shingles, colours from green (top) to autumn (hem)
        f.add(frust(b.knL.y - 0.1f, b.shoulderY + 0.05f, b.hip * 0.5f + 0.13f, b.shoulder * 0.5f + 0.03f, 1.0f), leafA).hasSub = true;
        f.shapes.back().sub = box(vec3(0, 0.8f, 0.35f), vec3(0.1f, 0.9f, 0.2f));
        const int bands[4] = {leafA, leafB, leafC, leafD};
        for (int k = 0; k < 4; ++k) {
            const float y1 = b.shoulderY - k * (b.shoulderY - b.knL.y + 0.1f) / 4.0f, y0 = y1 - (b.shoulderY - b.knL.y + 0.1f) / 4.0f;
            f.add(box(vec3(0, (y0 + y1) * 0.5f, 0), vec3(0.6f, (y1 - y0) * 0.5f, 0.6f)), bands[k], PAINT);
            stripes(f, twig, y0 + 0.02f, y1, 3 * V, vec3(-0.4f, 0, -0.4f), vec3(0.4f, 0, 0.0f));
        }
        boots(f, b, bark, 0.05f, 0.008f);
        out.push_back(f);
    }
    { // Nereth (sea people): teal skin with a pale belly, fin crest, gill slits, big dark eyes, webbed hands, fin ridges on the
      // forearms, fin feet; seaweed sash, shell and coral jewellery, coral spear
        Figure f{"nereth", "Nereth"};
        Body b; b.H = 1.82f; b.shoulder = 0.46f; b.hip = 0.34f; b.limb = 1.0f; b.belly = 0.0f; vary(b); b.build(); setHead(f, b);
        Face fc; fc.skin = f.col("#3a8a8a"); fc.hair = fc.skin; fc.eyes = f.col("#0a1418"); fc.eyeWhite = f.col("#2a4a5a"); fc.brows = f.col("#2a6a6a"); fc.mouth = f.col("#1e4a4a");
        fc.nose = 0.5f; fc.ears = 0.6f; fc.faceWidth = 1.0f;
        body(f, b, fc.skin);
        head(f, b, fc);
        const int belly = f.col("#a8d0c4"), fin = f.col("#2a6a8a"), finL = f.col("#6ab0c8"), gill = f.col("#1a3a40"), weed = f.col("#4a6a2a"), shell = f.col("#f0e0d0"),
                  coral = f.col("#e06a50"), pearl = f.col("#e8f0f0");
        f.add(ell(vec3(0, b.waistY + 0.1f, b.depth * 0.2f), vec3(b.hip * 0.4f, 0.3f, b.depth * 0.38f)), belly).clips = {front(b.depth * 0.2f)};
        f.add(box(b.headC + vec3(0, 0.45f * b.h, -0.1f * b.h), vec3(0.015f, 0.25f * b.h, 0.5f * b.h), 0.01f), fin);
        f.add(cone(b.headC + vec3(0, 0.3f * b.h, -0.5f * b.h), vec3(0, b.shoulderY - 0.2f, -0.14f), 0.02f, 0.01f), fin);
        for (int s = -1; s <= 1; s += 2) {
            for (int k = 0; k < 3; ++k) f.add(box(vec3(s * 0.33f * b.h, b.headC.y - 0.3f * b.h - k * 0.07f * b.h, b.headC.z), vec3(0.1f, 0.4f * V, 0.12f * b.h)), gill, PAINT);
            f.add(ell(b.headC + vec3(s * 0.42f * b.h, 0.05f * b.h, -0.1f * b.h), vec3(0.02f, 0.15f * b.h, 0.18f * b.h)), finL); // ear fins
        }
        for (int s = 0; s < 2; ++s) {
            vec3 sh, el, wr, hp, kn, an; limbsOf(b, s, sh, el, wr, hp, kn, an);
            const vec3 hd = glm::normalize(wr - el);
            f.add(box(glm::mix(el, wr, 0.5f) + vec3(s ? 0.04f : -0.04f, 0, -0.03f), vec3(0.012f, 0.10f, 0.05f), 0.01f), fin);
            f.add(box(wr + hd * 0.07f, vec3(0.022f, 0.07f, 0.065f), 0.02f), finL); // webbed hand
            f.add(box(vec3(an.x, 0.025f, 0.10f), vec3(0.05f, 0.022f, 0.17f), 0.02f), fin);  // fin feet
        }
        belt(f, b, weed, b.waistY - 0.04f, 0.04f, 0.03f);
        for (float x = -0.15f; x < 0.16f; x += 0.05f) f.add(cone(vec3(x, b.waistY - 0.06f, b.depth * 0.5f + 0.02f), vec3(x * 1.2f, b.hipY - 0.18f, b.depth * 0.5f + 0.04f), 0.015f, 0.008f), weed);
        for (int i = -3; i <= 3; ++i) f.add(ell(vec3(i * 0.035f, b.shoulderY - 0.03f - 0.012f * std::abs(i), b.depth * 0.5f + 0.02f), vec3(0.016f, 0.014f, 0.01f)), i == 0 ? pearl : shell);
        const vec3 hand = b.wrR + glm::normalize(b.wrR - b.elR) * 0.06f;
        f.add(cone(vec3(hand.x + 0.02f, 0.0f, hand.z + 0.02f), vec3(hand.x - 0.02f, b.H + 0.15f, hand.z), 0.016f, 0.014f), coral);
        f.add(cone(vec3(hand.x - 0.02f, b.H + 0.15f, hand.z), vec3(hand.x - 0.03f, b.H + 0.30f, hand.z), 0.03f, 0.004f), coral);
        out.push_back(f);
    }
    { // Kessari (lizard people): slightly stooped, long flat scaled snout, spine crest, stripes, thick long tail, claws; woven reed
      // wrap, bone and feather ornaments
        Figure f{"kessari", "Kessari"};
        Body b; b.H = 1.85f; b.heads = 6.4f; b.shoulder = 0.48f; b.hip = 0.38f; b.depth = 0.30f; b.limb = 1.15f; b.belly = 0.1f; b.neckFwd = 0.10f; b.neckDrop = 0.04f; b.armFwd = 0.12f;
        vary(b); b.build(); setHead(f, b);
        f.lo.z = -1.2f; f.shearZ = 0.15f, f.shearY0 = b.hipY, f.shearY1 = b.H;
        f.fineLo.z += f.stoopAt(b.headC.y), f.fineHi.z += f.stoopAt(b.headC.y) + 0.1f;
        const int scale = f.col("#5a7a3a"), scaleD = f.col("#3a5228"), bellyC = f.col("#c8c088"), eye = f.col("#d8a020"), spine = f.col("#a8502a"), reed = f.col("#b8a060"),
                  reedD = f.col("#8a7040"), bone = f.col("#e0d4b8"), feather = f.col("#2a6a8a"), claw = f.col("#2a2420");
        body(f, b, scale);
        const vec3 c = b.headC; const float h = b.h;
        f.add(ell(c + vec3(0, 0.05f * h, -0.05f * h), vec3(0.36f * h, 0.38f * h, 0.45f * h)), scale);
        f.add(box(c + vec3(0, -0.10f * h, 0.55f * h), vec3(0.22f * h, 0.14f * h, 0.45f * h), 0.06f * h), scale);
        f.add(box(c + vec3(0, -0.22f * h, 0.5f * h), vec3(0.2f * h, 0.05f * h, 0.42f * h), 0.03f), bellyC);
        for (int s = -1; s <= 1; s += 2) {
            f.add(ell(c + vec3(s * 0.26f * h, 0.12f * h, 0.22f * h), vec3(0.06f * h, 0.06f * h, 0.06f * h)), eye);
            f.add(box(c + vec3(s * 0.26f * h, 0.12f * h, 0.27f * h), vec3(0.5f * V, 0.05f * h, 0.03f)), claw, PAINT);
        }
        f.add(box(c + vec3(0, -0.17f * h, 0.7f * h), vec3(0.23f * h, 0.4f * V, 0.4f * h)), claw, PAINT);
        for (int k = 0; k < 9; ++k) { // spine crest from head down the back
            const float y = c.y + 0.4f * h - k * 0.11f;
            const float z = (k == 0 ? c.z : -b.depth * 0.5f) - 0.02f;
            f.add(cone(vec3(0, y, z), vec3(0, y + 0.06f, z - 0.07f), 0.022f, 0.004f), spine);
        }
        stripes(f, scaleD, 0.1f, b.H, 6 * V, vec3(-0.5f, 0, -0.6f), vec3(0.5f, 0, 0.05f));
        f.add(ell(vec3(0, b.waistY + 0.12f, b.depth * 0.2f), vec3(b.hip * 0.38f, 0.28f, b.depth * 0.36f)), bellyC).clips = {front(b.depth * 0.25f)};
        // tail
        f.add(cone(vec3(0, b.hipY, -b.depth * 0.4f), vec3(0.05f, 0.45f, -0.6f), 0.12f, 0.08f), scale);
        f.add(cone(vec3(0.05f, 0.45f, -0.6f), vec3(0.15f, 0.1f, -1.05f), 0.08f, 0.02f), scale);
        for (int s = 0; s < 2; ++s) {
            vec3 sh, el, wr, hp, kn, an; limbsOf(b, s, sh, el, wr, hp, kn, an);
            const vec3 hd = glm::normalize(wr - el);
            for (int k = -1; k <= 1; ++k) f.add(cone(wr + hd * 0.08f + vec3(k * 0.025f, 0, 0.02f), wr + hd * 0.15f + vec3(k * 0.03f, 0, 0.05f), 0.01f, 0.003f), claw);
            for (int k = -1; k <= 1; ++k) f.add(cone(vec3(an.x + k * 0.03f, 0.02f, 0.12f), vec3(an.x + k * 0.04f, 0.01f, 0.2f), 0.012f, 0.003f), claw);
        }
        // woven reed wrap and ornaments
        skirt(f, b, reed, b.knL.y + 0.12f, 0.04f, 0.03f);
        vstripes(f, reedD, -0.4f, 0.4f, 3 * V, V, vec3(0, b.knL.y + 0.12f, -0.5f), vec3(0, b.waistY, 0.5f));
        f.add(cone(vec3(-0.2f, b.shoulderY, 0.14f), vec3(0.18f, b.waistY - 0.02f, 0.16f), 0.018f, 0.018f), reedD);
        for (int i = -3; i <= 3; ++i) f.add(cone(vec3(i * 0.04f, b.shoulderY - 0.04f, b.depth * 0.5f + 0.03f), vec3(i * 0.045f, b.shoulderY - 0.12f, b.depth * 0.5f + 0.05f), 0.012f, 0.004f), bone);
        f.add(cone(c + vec3(0.2f * h, 0.35f * h, -0.2f * h), c + vec3(0.35f * h, 0.9f * h, -0.45f * h), 0.02f, 0.006f), feather);
        out.push_back(f);
    }
    { // Kyrrha (bird people): light, beaked head, feather crest, big folded wings on the back, separate arms, talon feet;
      // light leather harness; hawk colours
        Figure f{"kyrrha", "Kyrrha"};
        Body b; b.H = 1.62f; b.heads = 6.2f; b.shoulder = 0.40f; b.hip = 0.30f; b.depth = 0.26f; b.limb = 0.85f; b.belly = 0.0f; vary(b); b.build(); setHead(f, b);
        f.lo.x = -0.8f, f.hi.x = 0.8f, f.lo.z = -0.7f; f.view = 0.75f; f.hi.y = b.H + 0.5f;
        const int feather = f.col("#8a5a30"), featherD = f.col("#4a2e18"), breast = f.col("#e8dcc4"), beak = f.col("#e0b030"), eye = f.col("#1a1208"), eyeRing = f.col("#f0d040"),
                  talon = f.col("#e0b030"), harness = f.col("#4a3424"), rust = f.col("#b8602a");
        body(f, b, feather);
        const vec3 c = b.headC; const float h = b.h;
        f.add(ell(c, vec3(0.36f * h, 0.42f * h, 0.45f * h)), feather);
        f.add(ell(c + vec3(0, -0.15f * h, 0.15f * h), vec3(0.30f * h, 0.30f * h, 0.38f * h)), breast).clips = {below(c.y - 0.05f * h)};
        f.add(cone(c + vec3(0, 0.0f, 0.35f * h), c + vec3(0, -0.22f * h, 0.85f * h), 0.13f * h, 0.02f), beak);
        for (int s = -1; s <= 1; s += 2) {
            f.add(ell(c + vec3(s * 0.25f * h, 0.08f * h, 0.24f * h), vec3(0.07f * h, 0.07f * h, 0.06f * h)), eyeRing);
            f.add(ell(c + vec3(s * 0.28f * h, 0.08f * h, 0.27f * h), vec3(0.035f * h, 0.035f * h, 0.03f * h)), eye);
        }
        for (int k = 0; k < 5; ++k) f.add(cone(c + vec3(0, 0.3f * h, -0.1f * h - k * 0.08f * h), c + vec3(0, 0.75f * h - k * 0.06f * h, -0.5f * h - k * 0.08f * h), 0.03f, 0.006f), k % 2 ? rust : featherD);
        f.add(ell(vec3(0, b.waistY + 0.12f, b.depth * 0.18f), vec3(b.hip * 0.42f, 0.3f, b.depth * 0.4f)), breast).clips = {front(b.depth * 0.2f)};
        stripes(f, featherD, b.waistY - 0.1f, b.shoulderY, 3 * V, vec3(-0.14f, 0, 0.0f), vec3(0.14f, 0, 0.5f));
        // folded wings on the back: long tapered sheets from the shoulder blades to below the knees
        for (int s = -1; s <= 1; s += 2) {
            const vec3 root(s * 0.12f, b.shoulderY + 0.02f, -b.depth * 0.5f - 0.02f), tip(s * 0.22f, b.knL.y - 0.15f, -b.depth * 0.5f - 0.12f);
            f.add(cone(root, glm::mix(root, tip, 0.35f) + vec3(s * 0.1f, 0.1f, -0.04f), 0.08f, 0.09f), feather);
            f.add(cone(glm::mix(root, tip, 0.35f) + vec3(s * 0.1f, 0.1f, -0.04f), tip, 0.09f, 0.03f), featherD);
        }
        stripes(f, rust, b.knL.y - 0.15f, b.shoulderY + 0.15f, 4 * V, vec3(-0.5f, 0, -0.6f), vec3(0.5f, 0, -b.depth * 0.5f - 0.04f));
        for (int s = 0; s < 2; ++s) {
            vec3 sh, el, wr, hp, kn, an; limbsOf(b, s, sh, el, wr, hp, kn, an);
            f.add(cone(an, an + vec3(0, 0.2f, 0), 0.03f, 0.03f), talon);
            for (int k = -1; k <= 1; ++k) f.add(cone(vec3(an.x, 0.02f, 0.02f), vec3(an.x + k * 0.05f, 0.0f, 0.12f), 0.015f, 0.006f), talon);
            f.add(cone(vec3(an.x, 0.02f, 0.0f), vec3(an.x, 0.0f, -0.08f), 0.012f, 0.005f), talon);
        }
        f.add(cone(vec3(-0.15f, b.shoulderY - 0.02f, 0.12f), vec3(0.15f, b.waistY, 0.14f), 0.014f, 0.014f), harness);
        f.add(cone(vec3(0.15f, b.shoulderY - 0.02f, 0.12f), vec3(-0.15f, b.waistY, 0.14f), 0.014f, 0.014f), harness);
        belt(f, b, harness, b.waistY - 0.03f, 0.02f, 0.02f);
        out.push_back(f);
    }
    { // Thursen (giants): stately, grey-blue stone-tinged skin, long grey braided beard, wool robe, fur, broad belt, carved stone ornaments
        Figure f{"thursen", "Thursen (Riesen)"};
        Body b; b.H = 3.80f; b.heads = 7.0f; b.shoulder = 1.10f; b.hip = 0.82f; b.depth = 0.58f; b.limb = 2.5f; b.belly = 0.4f; b.armOut = 0.12f; vary(b); b.build(); setHead(f, b);
        f.lo = vec3(-1.4f, -0.01f, -1.0f), f.hi = vec3(1.4f, b.H + 0.3f, 1.0f);
        f.fineLo = vec3(1e9f), f.fineHi = vec3(-1e9f);
        Face fc; fc.skin = f.col("#9aa0a8"); fc.hair = f.col("#b8b4ac"); fc.eyes = f.col("#2a3a5a"); fc.brows = fc.hair; fc.mouth = f.col("#5a5a60");
        fc.nose = 1.4f; fc.browHeavy = 1.0f; fc.jaw = 1.15f;
        body(f, b, fc.skin);
        head(f, b, fc);
        hairCap(f, b, fc.hair, 0.25f, -0.45f, 0.06f);
        beard(f, b, fc.hair, 1.5f, 0.75f, 1.3f);
        const int robe = f.col("#4a5a7a"), robeD = f.col("#34405a"), fur = f.col("#7a6a5a"), beltC = f.col("#4a3424"), stone = f.col("#d8d0c0"), rune = f.col("#3a6a9a");
        shirt(f, b, robe, 1.0f, 0.05f);
        skirt(f, b, robe, 0.12f, 0.15f, 0.05f);
        stripes(f, robeD, 0.12f, 0.35f, 4 * V, vec3(-1.2f, 0, -1.2f), vec3(1.2f, 0, 1.2f));
        f.add(frust(b.waistY - 0.1f, b.shoulderY + 0.12f, b.shoulder * 0.5f + 0.15f, 0.3f, 0.85f), fur).clips = {behind(0.05f)};
        f.add(ell(vec3(0, b.shoulderY + 0.02f, 0), vec3(b.shoulder * 0.5f + 0.1f, 0.15f, b.depth * 0.5f + 0.1f)), fur);
        belt(f, b, beltC, b.waistY - 0.06f, 0.08f, 0.1f);
        f.add(box(vec3(0, b.waistY - 0.06f, b.depth * (0.5f + 0.25f * b.belly) + 0.16f), vec3(0.12f, 0.1f, 0.03f), 0.02f), stone);
        f.add(box(vec3(0, b.waistY - 0.06f, b.depth * (0.5f + 0.25f * b.belly) + 0.2f), vec3(0.06f, 0.06f, 0.02f)), rune, PAINT);
        boots(f, b, fur, 0.3f, 0.06f);
        out.push_back(f);
    }
    { // Hurnen (horned folk): broad, red-brown skin, heavy brow, curving ram horns, braids with beads, fur cloak, harness, hoof boots
        Figure f{"hurnen", "Hurnen"};
        Body b; b.H = 2.00f; b.heads = 6.8f; b.shoulder = 0.58f; b.hip = 0.42f; b.depth = 0.30f; b.limb = 1.4f; b.belly = 0.2f; vary(b); b.build(); setHead(f, b);
        f.lo.x = -0.75f, f.hi.x = 0.75f; f.view = 0.7f;
        Face fc; fc.skin = f.col("#9a5a3a"); fc.hair = f.col("#2a1a12"); fc.eyes = f.col("#d8a020"); fc.brows = fc.hair; fc.mouth = f.col("#4a2a1a");
        fc.browHeavy = 1.0f; fc.nose = 1.3f; fc.noseWidth = 1.6f; fc.jaw = 1.2f;
        body(f, b, fc.skin);
        head(f, b, fc);
        hairCap(f, b, fc.hair, 0.3f, -0.5f, 0.06f);
        const int horn = f.col("#d8c8a0"), hornD = f.col("#9a8a6a"), fur = f.col("#6a4a2e"), furL = f.col("#9a7a52"), leather = f.col("#3a2418"), bead = f.col("#3a8a8a"),
                  hoof = f.col("#2a2420"), paint = f.col("#e8e0d0");
        for (int s = -1; s <= 1; s += 2) { // ram horns: curl back, down and forward
            vec3 p = b.headC + vec3(s * 0.25f * b.h, 0.35f * b.h, 0.0f);
            const vec3 dirs[5] = {vec3(s * 0.4f, 0.6f, -0.5f), vec3(s * 0.6f, -0.1f, -0.7f), vec3(s * 0.5f, -0.8f, -0.1f), vec3(s * 0.3f, -0.4f, 0.7f), vec3(s * 0.1f, 0.3f, 0.8f)};
            float r = 0.06f;
            for (int k = 0; k < 5; ++k) {
                const vec3 q = p + glm::normalize(dirs[k]) * 0.11f;
                f.add(cone(p, q, r, r * 0.82f), k % 2 ? hornD : horn);
                p = q, r *= 0.82f;
            }
            f.add(cone(b.headC + vec3(s * 0.3f * b.h, -0.1f * b.h, -0.2f * b.h), vec3(s * 0.12f, b.shoulderY - 0.12f, 0.1f), 0.025f, 0.018f), fc.hair);
            f.add(ell(vec3(s * 0.12f, b.shoulderY - 0.1f, 0.1f), vec3(0.022f, 0.022f, 0.022f)), bead);
            f.add(box(vec3(s * 0.15f * b.h, b.headC.y - 0.1f * b.h, b.headC.z + 0.4f * b.h), vec3(0.4f * V, 0.15f * b.h, 0.1f)), paint, PAINT);
        }
        trousers(f, b, leather, 0.7f);
        skirt(f, b, fur, b.knL.y + 0.1f, 0.05f, 0.03f);
        f.add(frust(b.knL.y - 0.05f, b.shoulderY + 0.06f, b.hip * 0.5f + 0.14f, b.shoulder * 0.5f + 0.04f, 0.9f), fur).clips = {behind(0.0f)};
        stripes(f, furL, b.knL.y, b.shoulderY + 0.1f, 3 * V, vec3(-0.6f, 0, -0.6f), vec3(0.6f, 0, 0.0f));
        f.add(cone(vec3(-0.22f, b.shoulderY, 0.15f), vec3(0.2f, b.waistY - 0.02f, 0.17f), 0.022f, 0.022f), leather);
        belt(f, b, leather, b.waistY - 0.04f, 0.04f, 0.04f);
        for (int s = 0; s < 2; ++s) { // hoof-like boots
            vec3 sh, el, wr, hp, kn, an; limbsOf(b, s, sh, el, wr, hp, kn, an);
            f.add(cone(an, glm::mix(an, kn, 0.4f), 0.075f, 0.085f), furL);
            f.add(box(vec3(an.x, 0.05f, 0.04f), vec3(0.08f, 0.05f, 0.10f), 0.03f), hoof);
        }
        out.push_back(f);
    }
    { // Ignarr (deep fire people): stocky, obsidian skin with glowing cracks, glowing eyes, ridge crest instead of hair; hide apron,
      // forge gloves
        Figure f{"ignarr", "Ignarr"};
        Body b; b.H = 1.75f; b.heads = 6.2f; b.shoulder = 0.54f; b.hip = 0.42f; b.depth = 0.30f; b.limb = 1.4f; b.belly = 0.2f; vary(b); b.build(); setHead(f, b);
        Face fc; fc.skin = f.col("#3a3230"); fc.hair = fc.skin; fc.eyes = f.col("#ff8a20", true); fc.brows = f.col("#2a2220"); fc.mouth = f.col("#ff6a10", true);
        fc.browHeavy = 1.0f; fc.nose = 1.0f; fc.jaw = 1.15f;
        body(f, b, fc.skin);
        head(f, b, fc);
        const int crack = f.col("#ff7a18", true), crackY = f.col("#ffc040", true), ridge = f.col("#2a2422"), hide = f.col("#8a3a1e"), hideD = f.col("#5a2614"), glove = f.col("#2a1c14");
        for (int k = 0; k < 4; ++k) f.add(box(b.headC + vec3(0, 0.38f * b.h, 0.25f * b.h - k * 0.2f * b.h), vec3(0.04f, 0.1f * b.h + 0.02f * k, 0.06f * b.h), 0.01f), ridge);
        // glowing cracks: zigzag lines over body, arms and face
        for (int k = 0; k < 7; ++k) {
            const float y = 0.35f + k * 0.18f, x = (k % 2 ? 0.08f : -0.1f);
            f.add(cone(vec3(x, y, 0.4f), vec3(-x * 0.6f, y + 0.12f, 0.4f), 0.01f, 0.01f), k % 3 ? crack : crackY, PAINT).clips = {front(0.0f)};
        }
        for (int s = 0; s < 2; ++s) {
            vec3 sh, el, wr, hp, kn, an; limbsOf(b, s, sh, el, wr, hp, kn, an);
            f.add(cone(glm::mix(sh, el, 0.2f) + vec3(0, 0, 0.06f), glm::mix(el, wr, 0.4f) + vec3(0.02f, 0, 0.05f), 0.012f, 0.012f), crack, PAINT);
        }
        f.add(cone(b.headC + vec3(0.15f * b.h, 0.25f * b.h, 0.4f * b.h), b.headC + vec3(0.25f * b.h, -0.2f * b.h, 0.4f * b.h), 0.008f, 0.008f), crack, PAINT);
        trousers(f, b, hideD, 0.6f);
        f.add(box(vec3(0, (b.knL.y + b.shoulderY) * 0.5f - 0.05f, b.depth * (0.5f + 0.25f * b.belly) + 0.02f), vec3(0.17f, (b.shoulderY - b.knL.y) * 0.5f - 0.05f, 0.02f), 0.01f), hide);
        stripes(f, hideD, b.knL.y, b.shoulderY - 0.1f, 5 * V, vec3(-0.2f, 0, 0.2f), vec3(0.2f, 0, 0.4f));
        belt(f, b, hideD, b.waistY - 0.03f, 0.03f, 0.04f);
        gloves(f, b, glove, 0.55f);
        boots(f, b, glove, 0.35f, 0.03f);
        out.push_back(f);
    }
    { // Sirrith (crystal-born): angular shards instead of limbs, faceted head, inner glowing core, crystal spikes; no clothing
        Figure f{"sirrith", "Sirrith"};
        Body b; b.H = 1.90f; b.heads = 7.0f; b.shoulder = 0.46f; b.hip = 0.30f; b.depth = 0.24f; b.limb = 0.9f; b.belly = 0.0f; vary(b); b.build(); setHead(f, b);
        f.hi.y = b.H + 0.4f;
        const int cA = f.col("#a8c8e8"), cB = f.col("#8a7ad0"), cC = f.col("#d0e8f8"), core = f.col("#c0a0ff", true), coreB = f.col("#80e0ff", true);
        for (int s = 0; s < 2; ++s) { // limbs as tapered shards
            vec3 sh, el, wr, hp, kn, an; limbsOf(b, s, sh, el, wr, hp, kn, an);
            f.add(cone(hp, kn, 0.07f, 0.035f), s ? cA : cB);
            f.add(cone(kn + vec3(0, 0.03f, 0), an, 0.06f, 0.02f), cC);
            f.add(cone(an + vec3(0, 0.05f, -0.02f), vec3(an.x, 0.0f, 0.12f), 0.035f, 0.01f), cA);
            f.add(cone(sh, el, 0.06f, 0.03f), s ? cB : cA);
            f.add(cone(el + vec3(0, 0.02f, 0), wr + glm::normalize(wr - el) * 0.12f, 0.05f, 0.006f), cC);
        }
        f.add(cone(vec3(0, b.hipY - 0.05f, 0), vec3(0, b.shoulderY + 0.02f, 0), 0.10f, 0.20f), cA); // torso: inverted shard
        f.add(cone(vec3(0, b.hipY + 0.05f, 0.03f), vec3(0, b.shoulderY - 0.05f, 0.06f), 0.06f, 0.14f), cB).clips = {front(0.05f)};
        f.add(ell(vec3(0, b.waistY + 0.12f, 0.05f), vec3(0.06f, 0.09f, 0.06f)), core);
        f.add(ell(vec3(0, b.waistY + 0.12f, 0.12f), vec3(0.035f, 0.05f, 0.03f)), coreB);
        const vec3 c = b.headC; const float h = b.h;
        f.add(cone(c + vec3(0, -0.5f * h, 0), c + vec3(0, 0.55f * h, 0), 0.06f, 0.0f), cC);
        f.add(ell(c, vec3(0.30f * h, 0.42f * h, 0.34f * h)), cA);
        for (int s = -1; s <= 1; s += 2) f.add(ell(c + vec3(s * 0.12f * h, 0.05f * h, 0.3f * h), vec3(0.05f * h, 0.03f * h, 0.03f)), coreB);
        for (int k = 0; k < 7; ++k) { // spikes on head, shoulders and back
            const float a = k * 0.9f;
            f.add(cone(c + vec3(std::cos(a) * 0.15f * h, 0.3f * h, std::sin(a) * 0.15f * h - 0.05f), c + vec3(std::cos(a) * 0.35f * h, 0.9f * h + 0.05f * (k % 3), std::sin(a) * 0.3f * h - 0.15f), 0.03f, 0.0f), k % 2 ? cB : cC);
        }
        for (int s = -1; s <= 1; s += 2)
            for (int k = 0; k < 3; ++k)
                f.add(cone(vec3(s * (0.16f + 0.04f * k), b.shoulderY - 0.02f - 0.08f * k, -0.05f), vec3(s * (0.30f + 0.05f * k), b.shoulderY + 0.22f - 0.06f * k, -0.15f), 0.035f, 0.0f), k % 2 ? cB : cA);
        out.push_back(f);
    }
    { // Olmar (grotto people): pale pink-white, blind smooth face, feathery red external gills, long tail, webbed hands;
      // cave-weed loincloth, fish spear and net
        Figure f{"olmar", "Olmar"};
        Body b; b.H = 1.50f; b.heads = 5.8f; b.shoulder = 0.38f; b.hip = 0.32f; b.depth = 0.24f; b.limb = 0.9f; b.belly = 0.15f; b.neckFwd = 0.06f; b.armFwd = 0.08f;
        vary(b); b.build(); setHead(f, b);
        f.lo.z = -1.0f;
        const int skin = f.col("#e8d0c8"), skinD = f.col("#d0b0a8"), gill = f.col("#d04a5a"), gillD = f.col("#a03040"), weed = f.col("#5a6a4a"), wood = f.col("#8a7a62"),
                  bone = f.col("#e8e0d0"), net = f.col("#7a6a52");
        body(f, b, skin);
        const vec3 c = b.headC; const float h = b.h;
        f.add(ell(c + vec3(0, 0.0f, 0.12f * h), vec3(0.32f * h, 0.32f * h, 0.55f * h)), skin);             // flat long head
        f.add(box(c + vec3(0, -0.2f * h, 0.45f * h), vec3(0.15f * h, 0.4f * V, 0.15f * h)), skinD, PAINT);   // mouth line
        for (int s = -1; s <= 1; s += 2)
            for (int k = 0; k < 3; ++k) // three feathery gills per side
                f.add(cone(c + vec3(s * 0.28f * h, -0.12f * h + k * 0.1f * h, -0.1f * h), c + vec3(s * 0.6f * h, -0.05f * h + k * 0.18f * h, -0.3f * h), 0.035f, 0.012f), k % 2 ? gillD : gill);
        f.add(cone(vec3(0, b.hipY, -b.depth * 0.4f), vec3(0, 0.25f, -0.55f), 0.09f, 0.05f), skin);
        f.add(cone(vec3(0, 0.25f, -0.55f), vec3(0.1f, 0.03f, -0.9f), 0.05f, 0.01f), skin);
        f.add(box(vec3(0.05f, 0.15f, -0.72f), vec3(0.01f, 0.08f, 0.15f), 0.01f), skinD);
        for (int s = 0; s < 2; ++s) {
            vec3 sh, el, wr, hp, kn, an; limbsOf(b, s, sh, el, wr, hp, kn, an);
            f.add(box(wr + glm::normalize(wr - el) * 0.06f, vec3(0.02f, 0.06f, 0.055f), 0.02f), skinD);
            f.add(box(vec3(an.x, 0.02f, 0.08f), vec3(0.05f, 0.02f, 0.13f), 0.015f), skinD);
        }
        skirt(f, b, weed, b.knL.y + 0.1f, 0.03f, 0.02f);
        for (float x = -0.2f; x < 0.21f; x += 0.05f) f.add(box(vec3(x, b.knL.y + 0.1f, 0), vec3(0.012f, 0.06f, 0.4f)), 0, CUT);
        belt(f, b, net, b.waistY - 0.03f, 0.015f, 0.02f);
        const vec3 hand = b.wrR + glm::normalize(b.wrR - b.elR) * 0.06f;
        f.add(cone(vec3(hand.x, 0.0f, hand.z + 0.02f), vec3(hand.x, b.H + 0.05f, hand.z), 0.012f, 0.012f), wood);
        for (int k = -1; k <= 1; ++k) f.add(cone(vec3(hand.x, b.H + 0.05f, hand.z), vec3(hand.x + k * 0.03f, b.H + 0.18f, hand.z), 0.008f, 0.002f), bone);
        f.add(ell(vec3(-0.18f, b.hipY - 0.05f, 0.05f), vec3(0.05f, 0.12f, 0.1f)), net);
        out.push_back(f);
    }
    { // Talpen (mole people): small and round, dark velvet fur, pink star nose, tiny eyes, huge pink digging hands with claws; harness, dirt
        Figure f{"talpen", "Talpen"};
        Body b; b.H = 1.20f; b.heads = 4.0f; b.legShare = 0.30f; b.shoulder = 0.50f; b.hip = 0.42f; b.depth = 0.36f; b.limb = 1.3f; b.belly = 0.6f; b.neckFwd = 0.06f; b.armOut = 0.35f;
        vary(b); b.build(); setHead(f, b);
        f.lo.x = -0.7f, f.hi.x = 0.7f; f.view = 0.6f;
        const int fur = f.col("#2e2a2e"), furL = f.col("#4a4448"), pink = f.col("#e0a0a0"), pinkD = f.col("#c07878"), claw = f.col("#e8e0d0"), eye = f.col("#0a0a0a"),
                  leather = f.col("#6a4a2e"), dirt = f.col("#5a4430");
        body(f, b, fur);
        const vec3 c = b.headC; const float h = b.h;
        f.add(ell(c + vec3(0, -0.05f * h, 0.05f * h), vec3(0.40f * h, 0.42f * h, 0.50f * h)), fur);
        f.add(cone(c + vec3(0, -0.08f * h, 0.3f * h), c + vec3(0, -0.12f * h, 0.62f * h), 0.16f * h, 0.10f * h), furL);
        for (int k = 0; k < 10; ++k) { // star nose
            const float a = k * 0.628f;
            f.add(cone(c + vec3(0, -0.12f * h, 0.62f * h), c + vec3(std::cos(a) * 0.14f * h, -0.12f * h + std::sin(a) * 0.14f * h, 0.68f * h), 0.025f, 0.012f), pink);
        }
        for (int s = -1; s <= 1; s += 2) f.add(ell(c + vec3(s * 0.2f * h, 0.08f * h, 0.36f * h), vec3(0.012f, 0.012f, 0.01f)), eye);
        f.add(ell(vec3(0, b.waistY + 0.1f, b.depth * 0.2f), vec3(b.hip * 0.42f, 0.25f, b.depth * 0.4f)), furL).clips = {front(b.depth * 0.25f)};
        for (int s = 0; s < 2; ++s) {
            vec3 sh, el, wr, hp, kn, an; limbsOf(b, s, sh, el, wr, hp, kn, an);
            const vec3 hd = glm::normalize(wr - el), side(s ? 1.0f : -1.0f, 0, 0);
            f.add(box(wr + hd * 0.08f + side * 0.03f, vec3(0.05f, 0.10f, 0.09f), 0.03f), pink); // huge spade hands
            for (int k = -2; k <= 2; ++k) f.add(cone(wr + hd * 0.17f + side * 0.03f + vec3(0, 0, k * 0.035f), wr + hd * 0.27f + side * 0.05f + vec3(0, 0, k * 0.04f), 0.014f, 0.004f), claw);
            f.add(box(vec3(an.x, 0.03f, 0.06f), vec3(0.06f, 0.03f, 0.11f), 0.02f), pinkD);
        }
        f.add(cone(vec3(-0.2f, b.shoulderY, 0.18f), vec3(0.18f, b.waistY, 0.24f), 0.018f, 0.018f), leather);
        belt(f, b, leather, b.waistY - 0.04f, 0.025f, 0.06f);
        for (vec3 p : {vec3(0.1f, 0.2f, 0.2f), vec3(-0.15f, b.hipY, 0.25f), vec3(0.2f, b.waistY + 0.1f, 0.2f)}) f.add(ell(p, vec3(0.07f, 0.05f, 0.4f)), dirt, PAINT);
        out.push_back(f);
    }
    { // Umbren (shadow people): tall, slender, almost black, pale glowing eyes, smoke wisps trailing from head and shoulders
        Figure f{"umbren", "Umbren"};
        Body b; b.H = 1.95f; b.heads = 7.6f; b.shoulder = 0.40f; b.hip = 0.28f; b.depth = 0.18f; b.limb = 0.8f; b.belly = 0.0f; b.legShare = 0.5f; vary(b); b.build(); setHead(f, b);
        f.hi.y = b.H + 0.5f;
        Face fc; fc.skin = f.col("#141418"); fc.hair = fc.skin; fc.eyes = f.col("#d8e8ff", true); fc.brows = fc.skin; fc.mouth = fc.skin; fc.nose = 0.4f; fc.ears = 0.3f; fc.faceWidth = 0.85f;
        body(f, b, fc.skin);
        head(f, b, fc);
        const int smoke = f.col("#24242c"), smokeL = f.col("#34343e"), robe = f.col("#1c1c22");
        skirt(f, b, robe, 0.05f, 0.12f, 0.02f);
        for (float x = -0.25f; x < 0.26f; x += 0.06f) f.add(box(vec3(x, 0.05f, 0), vec3(0.018f, 0.15f, 0.4f)), 0, CUT);
        uint32_t seed = 12345;
        auto rnd = [&]() { seed = seed * 1664525u + 1013904223u; return (seed >> 8) / 16777216.0f; };
        for (int k = 0; k < 40; ++k) { // wisps: drifting blobs above and behind head and shoulders
            const vec3 base = k < 20 ? b.headC + vec3(0, 0.3f * b.h, -0.1f) : vec3((rnd() - 0.5f) * b.shoulder, b.shoulderY, -0.1f);
            const vec3 p = base + vec3((rnd() - 0.5f) * 0.22f, rnd() * 0.22f, -rnd() * 0.25f);
            f.add(ell(p, vec3(0.02f + rnd() * 0.03f)), k % 3 ? smoke : smokeL);
        }
        out.push_back(f);
    }
    { // Vhoss (deep-sea people): hunched, blue-black skin with glowing spots, glowing lure on a stalk from the forehead, wide mouth
      // with needle teeth, big pale eyes, fin limbs
        Figure f{"vhoss", "Vhoss"};
        Body b; b.H = 1.70f; b.heads = 5.2f; b.shoulder = 0.48f; b.hip = 0.36f; b.depth = 0.32f; b.limb = 1.05f; b.belly = 0.4f; b.neckFwd = 0.1f; b.neckDrop = 0.06f; b.armFwd = 0.12f;
        vary(b); b.build(); setHead(f, b);
        f.hi.y = b.H + 0.5f; f.hi.z = 0.9f;
        f.fineHi.z += 0.3f;
        const int skin = f.col("#1a2238"), skinL = f.col("#2a3450"), spot = f.col("#60f0e0", true), lure = f.col("#a0ffe0", true), tooth = f.col("#e8f0f0"), eye = f.col("#c8d8e0"),
                  pupil = f.col("#0a0a10"), fin = f.col("#2a3a60");
        body(f, b, skin);
        const vec3 c = b.headC; const float h = b.h;
        f.add(ell(c + vec3(0, 0.0f, 0.05f * h), vec3(0.45f * h, 0.40f * h, 0.45f * h)), skin);
        f.add(box(c + vec3(0, -0.22f * h, 0.30f * h), vec3(0.38f * h, 0.05f * h, 0.2f * h), 0.02f), 0, CUT); // wide mouth
        for (int k = -4; k <= 4; ++k) {
            f.add(cone(c + vec3(k * 0.08f * h, -0.17f * h, 0.42f * h - 0.02f * std::abs(k) * h), c + vec3(k * 0.08f * h, -0.27f * h, 0.44f * h - 0.02f * std::abs(k) * h), 0.008f, 0.002f), tooth);
            f.add(cone(c + vec3(k * 0.08f * h + 0.04f * h, -0.28f * h, 0.42f * h - 0.02f * std::abs(k) * h), c + vec3(k * 0.08f * h + 0.04f * h, -0.19f * h, 0.44f * h - 0.02f * std::abs(k) * h), 0.008f, 0.002f), tooth);
        }
        for (int s = -1; s <= 1; s += 2) {
            f.add(ell(c + vec3(s * 0.22f * h, 0.12f * h, 0.33f * h), vec3(0.09f * h, 0.09f * h, 0.06f * h)), eye);
            f.add(ell(c + vec3(s * 0.22f * h, 0.12f * h, 0.38f * h), vec3(0.04f * h, 0.04f * h, 0.03f * h)), pupil);
        }
        f.add(cone(c + vec3(0, 0.35f * h, 0.2f * h), c + vec3(0, 0.9f * h, 0.7f * h), 0.015f, 0.01f), skinL);
        f.add(cone(c + vec3(0, 0.9f * h, 0.7f * h), c + vec3(0, 0.75f * h, 1.0f * h), 0.01f, 0.008f), skinL);
        f.add(ell(c + vec3(0, 0.7f * h, 1.02f * h), vec3(0.05f, 0.05f, 0.05f)), lure);
        uint32_t seed = 777;
        auto rnd = [&]() { seed = seed * 1664525u + 1013904223u; return (seed >> 8) / 16777216.0f; };
        for (int k = 0; k < 36; ++k) { // glowing spots along the sides
            const float y = 0.2f + rnd() * (b.shoulderY - 0.2f), sgn = k % 2 ? 1.0f : -1.0f;
            f.add(box(vec3(sgn * 0.5f, y, (rnd() - 0.3f) * 0.3f), vec3(0.5f, 0.5f * V, 0.5f * V)), spot, PAINT).clips = {{-sgn, 0, 0, 0.05f}};
        }
        for (int s = 0; s < 2; ++s) {
            vec3 sh, el, wr, hp, kn, an; limbsOf(b, s, sh, el, wr, hp, kn, an);
            f.add(box(glm::mix(el, wr, 0.5f) + vec3(s ? 0.05f : -0.05f, 0, -0.02f), vec3(0.012f, 0.12f, 0.06f), 0.01f), fin);
            f.add(box(wr + glm::normalize(wr - el) * 0.07f, vec3(0.02f, 0.07f, 0.06f), 0.02f), fin);
            f.add(box(vec3(an.x, 0.025f, 0.09f), vec3(0.05f, 0.02f, 0.15f), 0.02f), fin);
        }
        out.push_back(f);
    }
    { // Nöcken (water spirits from folk tales): pale green-blue, waterweed hair to the ground, reed crown, dripping streaks,
      // tattered grey-green coat
        Figure f{"noeck", "Nöcken"};
        Body b; b.H = 1.72f; b.heads = 7.0f; b.shoulder = 0.42f; b.hip = 0.32f; b.limb = 0.95f; b.belly = 0.0f; vary(b); b.build(); setHead(f, b);
        f.hi.y = b.H + 0.4f;
        Face fc; fc.skin = f.col("#a8c8bc"); fc.hair = f.col("#3a6a4a"); fc.eyes = f.col("#e0f0f0"); fc.brows = f.col("#2a5a3a"); fc.mouth = f.col("#5a7a70"); fc.nose = 1.0f; fc.jaw = 0.9f;
        body(f, b, fc.skin);
        head(f, b, fc);
        const int hairD = f.col("#2a5034"), coat = f.col("#5a6a5a"), coatD = f.col("#3e4a3e"), drip = f.col("#7ab8d8"), reed = f.col("#a8a050"), reedD = f.col("#6a7a3a");
        hairCap(f, b, fc.hair, 0.15f, -0.4f, 0.06f);
        for (int k = 0; k < 9; ++k) { // long waterweed hair down to the ground
            const float a = -1.6f + k * 0.4f;
            const vec3 root = b.headC + vec3(std::sin(a) * 0.38f * b.h, 0.1f * b.h, -std::cos(a) * 0.40f * b.h);
            const vec3 tip(std::sin(a) * 0.26f, b.knL.y + 0.05f + 0.06f * (k % 3), -0.14f - std::cos(a) * 0.10f);
            f.add(cone(root, glm::mix(root, tip, 0.5f) + vec3(std::sin(a) * 0.05f, 0, -0.05f), 0.03f, 0.025f), k % 2 ? fc.hair : hairD);
            f.add(cone(glm::mix(root, tip, 0.5f) + vec3(std::sin(a) * 0.05f, 0, -0.05f), tip, 0.025f, 0.01f), k % 2 ? hairD : fc.hair);
        }
        for (int k = 0; k < 7; ++k) f.add(cone(b.headC + vec3(-0.3f * b.h + k * 0.1f * b.h, 0.35f * b.h, 0.1f * b.h - 0.05f * std::abs(k - 3) * b.h), b.headC + vec3(-0.35f * b.h + k * 0.12f * b.h, 0.85f * b.h, 0.0f), 0.01f, 0.004f), k % 2 ? reed : reedD);
        shirt(f, b, coat, 1.0f, 0.025f);
        skirt(f, b, coat, b.knL.y - 0.1f, 0.06f, 0.025f);
        stripes(f, coatD, b.knL.y, b.shoulderY, 5 * V, vec3(-0.5f, 0, -0.5f), vec3(0.5f, 0, 0.5f));
        for (vec3 p : {vec3(0.08f, b.waistY, 0.2f), vec3(-0.1f, b.hipY - 0.1f, 0.2f), vec3(0.15f, b.knL.y + 0.1f, 0.2f), vec3(-0.02f, b.shoulderY - 0.1f, 0.2f)})
            f.add(box(p, vec3(0.4f * V, 0.08f, 0.3f)), drip, PAINT);
        out.push_back(f);
    }
    { // Karkinen (crab people): wide and low, big carapace on the back, small head under its rim with eye stalks, one big claw
      // and one small, extra small legs; salvaged rope, lantern and a brass compass
        Figure f{"karkin", "Karkinen"};
        Body b; b.H = 1.40f; b.heads = 4.5f; b.legShare = 0.40f; b.shoulder = 0.56f; b.hip = 0.48f; b.depth = 0.40f; b.limb = 1.3f; b.belly = 0.3f; b.neckFwd = 0.1f; b.neckDrop = 0.08f;
        b.armOut = 0.4f; vary(b); b.build(); setHead(f, b);
        f.lo.x = -0.9f, f.hi.x = 0.9f; f.view = 0.85f;
        const int shell = f.col("#c04a2a"), shellD = f.col("#8a2e1a"), shellL = f.col("#e0805a"), under = f.col("#e8c8a0"), eye = f.col("#101010"), rope = f.col("#a88a5a"),
                  brass = f.col("#c9a13a"), glass = f.col("#ffd070", true);
        body(f, b, under);
        const vec3 c = b.headC; const float h = b.h;
        f.add(ell(c + vec3(0, -0.05f * h, 0.1f * h), vec3(0.35f * h, 0.28f * h, 0.35f * h)), under);
        for (int s = -1; s <= 1; s += 2) {
            f.add(cone(c + vec3(s * 0.12f * h, 0.15f * h, 0.25f * h), c + vec3(s * 0.2f * h, 0.55f * h, 0.35f * h), 0.018f, 0.014f), shellL);
            f.add(ell(c + vec3(s * 0.2f * h, 0.58f * h, 0.35f * h), vec3(0.025f, 0.025f, 0.025f)), eye);
        }
        for (int k = 0; k < 4; ++k) f.add(cone(c + vec3(-0.08f * h + k * 0.05f * h, -0.25f * h, 0.35f * h), c + vec3(-0.08f * h + k * 0.05f * h, -0.4f * h, 0.42f * h), 0.012f, 0.004f), shellL);
        // carapace over the back and shoulders
        f.add(ell(vec3(0, b.shoulderY - 0.05f, -0.06f), vec3(b.shoulder * 0.62f, 0.28f, b.depth * 0.75f)), shell).clips = {above(b.waistY - 0.05f)};
        f.add(ell(vec3(0, b.shoulderY - 0.05f, -0.06f), vec3(b.shoulder * 0.64f, 0.06f, b.depth * 0.77f)), shellD).clips = {above(b.waistY - 0.05f)};
        for (int k = -2; k <= 2; ++k) f.add(cone(vec3(k * 0.12f, b.shoulderY + 0.15f, -0.15f), vec3(k * 0.14f, b.shoulderY + 0.25f, -0.25f), 0.03f, 0.004f), shellD);
        stripes(f, shellL, b.waistY, b.shoulderY + 0.3f, 4 * V, vec3(-0.6f, 0, -0.6f), vec3(0.6f, 0, -0.1f));
        // claws: the right one big
        for (int s = 0; s < 2; ++s) {
            vec3 sh, el, wr, hp, kn, an; limbsOf(b, s, sh, el, wr, hp, kn, an);
            const float k = s ? 1.6f : 0.9f;
            const vec3 hd = glm::normalize(wr - el);
            f.add(cone(sh, el, 0.06f * k, 0.05f * k), shell);
            f.add(cone(el, wr, 0.05f * k, 0.045f * k), shell);
            f.add(ell(wr + hd * 0.08f * k, vec3(0.06f, 0.09f, 0.06f) * k), shell);
            f.add(cone(wr + hd * 0.12f * k + vec3(0, 0, 0.03f * k), wr + hd * 0.25f * k + vec3(0, 0, 0.06f * k), 0.035f * k, 0.008f), shellD);
            f.add(cone(wr + hd * 0.12f * k + vec3(0, 0, -0.03f * k), wr + hd * 0.22f * k + vec3(0, 0, -0.01f * k), 0.028f * k, 0.008f), shellD);
            for (int l = 0; l < 2; ++l) { // small extra legs at the sides
                const float sg = s ? 1.0f : -1.0f;
                const vec3 root(sg * 0.22f, b.hipY + 0.08f + l * 0.08f, -0.05f - l * 0.08f);
                f.add(cone(root, root + vec3(sg * 0.2f, 0.06f, 0), 0.025f, 0.02f), shell);
                f.add(cone(root + vec3(sg * 0.2f, 0.06f, 0), vec3(sg * 0.5f, 0.0f, root.z - 0.05f), 0.02f, 0.006f), shellD);
            }
            f.add(box(vec3(an.x, 0.03f, 0.05f), vec3(0.06f, 0.03f, 0.10f), 0.02f), shellD);
        }
        trousers(f, b, shellD, 1.0f, 0.02f);
        belt(f, b, rope, b.waistY - 0.03f, 0.03f, 0.08f);
        f.add(ell(vec3(-0.2f, b.hipY - 0.02f, 0.12f), vec3(0.04f, 0.04f, 0.015f)), brass);
        f.add(box(vec3(0.24f, b.hipY - 0.08f, 0.12f), vec3(0.035f, 0.05f, 0.035f), 0.01f), brass);
        f.add(box(vec3(0.24f, b.hipY - 0.08f, 0.12f), vec3(0.025f, 0.035f, 0.04f)), glass);
        out.push_back(f);
    }
    { // Selkhar (seal people, human form): grey-white skin, large dark eyes, sealskin cloak with the seal's head as a hood,
      // spotted fur, bare feet, shell beads
        Figure f{"selkhar", "Selkhar"};
        Body b; b.H = 1.74f; b.heads = 6.8f; b.shoulder = 0.44f; b.hip = 0.38f; b.limb = 1.05f; b.belly = 0.25f; vary(b); b.build(); setHead(f, b);
        f.lo.z = -0.7f;
        Face fc; fc.skin = f.col("#d8d4cc"); fc.hair = f.col("#2a2a2e"); fc.eyes = f.col("#0a0a0e"); fc.eyeWhite = f.col("#1a1a22"); fc.brows = fc.hair; fc.mouth = f.col("#7a6a6a");
        fc.nose = 0.8f; fc.faceWidth = 1.05f;
        body(f, b, fc.skin);
        head(f, b, fc);
        hairCap(f, b, fc.hair, 0.15f, -0.4f, 0.05f);
        const int pelt = f.col("#6a6a6e"), peltD = f.col("#3a3a40"), peltL = f.col("#a8a8aa"), under = f.col("#b0a890"), shell = f.col("#f0e8dc"), nose = f.col("#1a1a1e");
        shirt(f, b, under, 0.6f, 0.015f);
        skirt(f, b, under, b.knL.y + 0.05f, 0.04f, 0.02f);
        // sealskin cloak, hood = seal head with eyes and whiskers on top of the head
        f.add(frust(0.15f, b.shoulderY + 0.05f, b.hip * 0.5f + 0.14f, b.shoulder * 0.5f + 0.04f, 1.0f), pelt).clips = {behind(0.03f)};
        f.add(ell(vec3(0, b.shoulderY + 0.02f, 0), vec3(b.shoulder * 0.5f + 0.06f, 0.08f, b.depth * 0.5f + 0.06f)), pelt);
        f.add(ell(b.headC + vec3(0, 0.30f * b.h, -0.05f * b.h), vec3(0.45f * b.h, 0.32f * b.h, 0.55f * b.h)), pelt).clips = {above(b.headC.y + 0.18f * b.h)};
        f.add(ell(b.headC + vec3(0, 0.42f * b.h, 0.45f * b.h), vec3(0.22f * b.h, 0.16f * b.h, 0.25f * b.h)), pelt);
        f.add(ell(b.headC + vec3(0, 0.42f * b.h, 0.70f * b.h), vec3(0.06f * b.h, 0.05f * b.h, 0.03f)), nose);
        for (int s = -1; s <= 1; s += 2) f.add(ell(b.headC + vec3(s * 0.15f * b.h, 0.52f * b.h, 0.55f * b.h), vec3(0.04f * b.h, 0.04f * b.h, 0.03f)), nose);
        uint32_t seed = 4242;
        auto rnd = [&]() { seed = seed * 1664525u + 1013904223u; return (seed >> 8) / 16777216.0f; };
        for (int k = 0; k < 40; ++k)
            f.add(ell(vec3((rnd() - 0.5f) * 0.6f, 0.15f + rnd() * (b.shoulderY - 0.1f), -0.3f), vec3(0.02f + 0.015f * rnd(), 0.015f + 0.01f * rnd(), 0.5f)), k % 3 ? peltD : peltL, PAINT);
        for (int i = -3; i <= 3; ++i) f.add(ell(vec3(i * 0.035f, b.shoulderY - 0.04f - 0.012f * std::abs(i), b.depth * 0.5f + 0.03f), vec3(0.014f, 0.014f, 0.01f)), shell);
        out.push_back(f);
    }
    { // small fungus being: stem body, red cap with white spots, gills, tiny arms, root feet
        Figure f{"fungus_s", "Pilzwesen (klein)"};
        f.height = 0.66f; f.lo = vec3(-0.35f, -0.01f, -0.35f); f.hi = vec3(0.35f, 0.9f, 0.35f); f.headLo = 0.2f; f.headHi = 0.75f;
        const int stem = f.col("#e4dccb"), stemD = f.col("#c8bca4"), cap = f.col("#b8322a"), spot = f.col("#f0ece0"), gill = f.col("#d8cab0"), eye = f.col("#1a1410"),
                  mouth = f.col("#6a5040");
        f.add(cone(vec3(0, 0.05f, 0), vec3(0, 0.42f, 0), 0.10f, 0.075f), stem);
        f.add(ell(vec3(0, 0.16f, 0), vec3(0.12f, 0.12f, 0.11f)), stem);
        for (int s = -1; s <= 1; s += 2) {
            f.add(cone(vec3(s * 0.06f, 0.05f, 0.02f), vec3(s * 0.12f, 0.01f, 0.07f), 0.04f, 0.02f), stemD);
            f.add(cone(vec3(s * 0.09f, 0.28f, 0.0f), vec3(s * 0.19f, 0.18f, 0.06f), 0.025f, 0.018f), stem);
        }
        f.add(ell(vec3(0, 0.50f, -0.01f), vec3(0.27f, 0.17f, 0.27f)), cap).clips = {above(0.44f)};
        f.add(ell(vec3(0, 0.44f, -0.01f), vec3(0.26f, 0.03f, 0.26f)), gill);
        for (vec3 p : {vec3(0.0f, 0.66f, 0.05f), vec3(0.15f, 0.58f, 0.15f), vec3(-0.17f, 0.57f, 0.1f), vec3(0.1f, 0.6f, -0.15f), vec3(-0.12f, 0.61f, -0.12f), vec3(0.22f, 0.52f, -0.04f), vec3(-0.06f, 0.55f, 0.22f)})
            f.add(ell(p, vec3(0.03f, 0.03f, 0.03f)), spot, PAINT);
        for (int s = -1; s <= 1; s += 2) f.add(box(vec3(s * 0.03f, 0.35f, 0.1f), vec3(0.55f * V, 0.6f * V, 0.1f)), eye, PAINT);
        f.add(box(vec3(0, 0.30f, 0.1f), vec3(0.02f, 0.45f * V, 0.1f)), mouth, PAINT);
        out.push_back(f);
    }
    { // small fungus being, glowing variant: brown cap with glowing rim and gills, spore sac
        Figure f{"fungus_g", "Pilzwesen (Leucht)"};
        f.height = 0.58f; f.lo = vec3(-0.35f, -0.01f, -0.35f); f.hi = vec3(0.35f, 0.85f, 0.35f); f.headLo = 0.15f; f.headHi = 0.7f;
        const int stem = f.col("#cfc4ae"), cap = f.col("#6a4a30"), glow = f.col("#8fe8a0", true), eye = f.col("#8fe8a0", true), sac = f.col("#b0a080");
        f.add(cone(vec3(0, 0.05f, 0), vec3(0, 0.36f, 0), 0.08f, 0.06f), stem);
        f.add(ell(vec3(0, 0.15f, 0), vec3(0.10f, 0.11f, 0.10f)), stem);
        for (int s = -1; s <= 1; s += 2) {
            f.add(cone(vec3(s * 0.05f, 0.05f, 0.02f), vec3(s * 0.1f, 0.01f, 0.06f), 0.035f, 0.018f), stem);
            f.add(cone(vec3(s * 0.07f, 0.24f, 0.0f), vec3(s * 0.15f, 0.14f, 0.07f), 0.02f, 0.015f), stem);
        }
        f.add(ell(vec3(0, 0.12f, -0.11f), vec3(0.08f, 0.09f, 0.07f)), sac);
        f.add(cone(vec3(0, 0.38f, 0), vec3(0, 0.52f, -0.02f), 0.22f, 0.06f), cap); // conical cap
        f.add(frust(0.36f, 0.39f, 0.225f, 0.215f), glow);
        for (int s = -1; s <= 1; s += 2) f.add(box(vec3(s * 0.025f, 0.30f, 0.08f), vec3(0.55f * V, 0.55f * V, 0.1f)), eye, PAINT);
        out.push_back(f);
    }
    { // large fungus being: ancient, slow, moss and small fungi on it, glowing gills, a face in the stem
        Figure f{"fungus_l", "Großes Pilzwesen"};
        f.height = 5.5f; f.lo = vec3(-2.4f, -0.01f, -2.4f); f.hi = vec3(2.4f, 6.0f, 2.4f); f.headLo = 1.0f; f.headHi = 4.0f;
        const int stem = f.col("#cbbfa6"), stemD = f.col("#9a8e76"), cap = f.col("#7a5a3a"), capL = f.col("#9a7a50"), gill = f.col("#e8c070", true), moss = f.col("#4a6a2a"),
                  small = f.col("#c8a050"), eye = f.col("#e8c070", true), dark = f.col("#3a2e22");
        f.add(cone(vec3(0, 0.0f, 0), vec3(0, 3.8f, 0), 0.95f, 0.65f), stem);
        for (int s = 0; s < 5; ++s) { // root feet
            const float a = s * 1.2566f + 0.3f;
            f.add(cone(vec3(std::cos(a) * 0.6f, 0.6f, std::sin(a) * 0.6f), vec3(std::cos(a) * 1.45f, 0.0f, std::sin(a) * 1.45f), 0.38f, 0.15f), stemD);
        }
        for (int s = -1; s <= 1; s += 2) f.add(cone(vec3(s * 0.65f, 2.6f, 0.1f), vec3(s * 1.4f, 1.5f, 0.5f), 0.22f, 0.14f), stem); // arms
        f.add(ell(vec3(0, 4.25f, 0), vec3(2.3f, 1.25f, 2.3f)), cap).clips = {above(3.75f)};
        f.add(ell(vec3(0, 3.78f, 0), vec3(2.25f, 0.12f, 2.25f)), gill);
        stripes(f, capL, 4.0f, 5.4f, 0.12f, vec3(-2.5f, 0, -2.5f), vec3(2.5f, 0, 2.5f));
        f.add(ell(vec3(0.6f, 5.25f, 0.4f), vec3(0.9f, 0.35f, 0.8f)), moss).clips = {above(5.0f)};
        for (vec3 p : {vec3(-0.8f, 0.6f, 0.75f), vec3(0.9f, 1.2f, 0.55f), vec3(-0.6f, 2.0f, 0.55f), vec3(0.3f, 0.3f, 1.2f)}) {
            f.add(cone(p, p + vec3(0, 0.15f, 0.08f), 0.04f, 0.04f), stemD);
            f.add(ell(p + vec3(0, 0.18f, 0.08f), vec3(0.13f, 0.06f, 0.13f)), small);
        }
        // face: deep eye hollows with a glow, mouth crack
        for (int s = -1; s <= 1; s += 2) {
            f.add(ell(vec3(s * 0.26f, 3.0f, 0.7f), vec3(0.13f, 0.09f, 0.2f)), 0, CUT);
            f.add(ell(vec3(s * 0.26f, 3.0f, 0.58f), vec3(0.07f, 0.05f, 0.05f)), eye);
        }
        f.add(box(vec3(0, 2.6f, 0.75f), vec3(0.25f, 0.025f, 0.2f)), dark, PAINT);
        out.push_back(f);
    }
    return out;
}

// Copies a figure into a scene at `offset` (palette merged).
void placeInto(Figure& scene, const Figure& src, vec3 offset) {
    const int base = static_cast<int>(scene.pal.size()) - 1;
    for (size_t i = 1; i < src.pal.size(); ++i) scene.pal.push_back(src.pal[i]), scene.glow.push_back(src.glow[i]);
    for (Shape sh : src.shapes) {
        if (sh.col) sh.col += base;
        sh.offset += offset;
        scene.shapes.push_back(sh);
    }
}

// ---------------------------------------------------------------- voxels and rendering
struct Grid {
    vec3 origin;
    float vs = V; // voxel size of the grid
    vec3 fineLo{1e9f}, fineHi{-1e9f};
    bool fine(vec3 p) const { return p.x >= fineLo.x && p.y >= fineLo.y && p.z >= fineLo.z && p.x <= fineHi.x && p.y <= fineHi.y && p.z <= fineHi.z; }
    int nx = 0, ny = 0, nz = 0;
    std::vector<uint8_t> c;
    int at(int i, int j, int k) const {
        if (i < 0 || j < 0 || k < 0 || i >= nx || j >= ny || k >= nz) return 0;
        return c[(static_cast<size_t>(k) * ny + j) * nx + i];
    }
};

int sampleList(const Figure& f, const std::vector<int>& list, vec3 q) {
    int col = 0;
    for (int si : list) {
        const Shape& s = f.shapes[si];
        if (s.op == PAINT && col == 0) continue;
        const vec3 p = localQ(s, q);
        if (sdf(s.p, p) > 0) continue;
        bool ok = true;
        for (const vec4& cl : s.clips) ok = ok && glm::dot(vec3(cl), p) + cl.w <= 0;
        if (!ok) continue;
        if (s.hasSub && sdf(s.sub, p) <= 0) continue;
        col = s.op == CUT ? 0 : s.col;
    }
    return col;
}
std::vector<vec3> g_boundsLo, g_boundsHi; // per shape of the figure being voxelized
std::vector<int> shapesIn(const Figure& f, vec3 lo, vec3 hi) {
    std::vector<int> list;
    for (size_t i = 0; i < f.shapes.size(); ++i)
        if (g_boundsLo[i].x <= hi.x && g_boundsHi[i].x >= lo.x && g_boundsLo[i].y <= hi.y && g_boundsHi[i].y >= lo.y && g_boundsLo[i].z <= hi.z && g_boundsHi[i].z >= lo.z)
            list.push_back(static_cast<int>(i));
    return list;
}
void computeBounds(const Figure& f) {
    g_boundsLo.resize(f.shapes.size()), g_boundsHi.resize(f.shapes.size());
    for (size_t i = 0; i < f.shapes.size(); ++i) shapeBounds(f.shapes[i], g_boundsLo[i], g_boundsHi[i]);
}
int sampleAt(const Figure& f, vec3 q) { return sampleList(f, shapesIn(f, q, q), q); }

Grid voxelize(const Figure& f);
// Figure with a finer head part: grid of U voxels; inside the head region sampled at U, elsewhere copied from the V grid.
Grid voxelizeFine(const Figure& f) {
    const Grid coarse = voxelize(f);
    computeBounds(f);
    Grid g;
    g.origin = coarse.origin, g.vs = U, g.fineLo = f.fineLo, g.fineHi = f.fineHi;
    g.nx = coarse.nx * 2, g.ny = coarse.ny * 2, g.nz = coarse.nz * 2;
    g.c.assign(static_cast<size_t>(g.nx) * g.ny * g.nz, 0);
    for (int k = 0; k < g.nz; ++k)
        for (int j = 0; j < g.ny; ++j)
            for (int i = 0; i < g.nx; ++i) {
                const vec3 q = g.origin + (vec3(i, j, k) + 0.5f) * U;
                g.c[(static_cast<size_t>(k) * g.ny + j) * g.nx + i] = static_cast<uint8_t>(g.fine(q) ? sampleAt(f, q) : coarse.at(i / 2, j / 2, k / 2));
            }
    return g;
}

Grid voxelize(const Figure& f) {
    Grid g;
    g.origin = f.lo;
    g.nx = static_cast<int>(std::ceil((f.hi.x - f.lo.x) / V));
    g.ny = static_cast<int>(std::ceil((f.hi.y - f.lo.y) / V));
    g.nz = static_cast<int>(std::ceil((f.hi.z - f.lo.z) / V));
    g.c.assign(static_cast<size_t>(g.nx) * g.ny * g.nz, 0);
    computeBounds(f);
    constexpr int B = 8; // blocks of 8^3 voxels with the shapes that can touch them
    for (int bk = 0; bk < g.nz; bk += B)
        for (int bj = 0; bj < g.ny; bj += B)
            for (int bi = 0; bi < g.nx; bi += B) {
                const vec3 lo = g.origin + vec3(bi, bj, bk) * V, hi = g.origin + vec3(bi + B, bj + B, bk + B) * V;
                const std::vector<int> list = shapesIn(f, lo, hi);
                if (list.empty()) continue;
                for (int k = bk; k < std::min(bk + B, g.nz); ++k)
                    for (int j = bj; j < std::min(bj + B, g.ny); ++j)
                        for (int i = bi; i < std::min(bi + B, g.nx); ++i)
                            g.c[(static_cast<size_t>(k) * g.ny + j) * g.nx + i] =
                                static_cast<uint8_t>(sampleList(f, list, g.origin + (vec3(i, j, k) + 0.5f) * V));
            }
    return g;
}

struct Hit {
    int i, j, k, axis, sign;
    float t;
};
// Amanatides-Woo through the grid; returns false if nothing is hit.
bool trace(const Grid& g, vec3 o, vec3 d, Hit& h, float tMax = 1e9f) {
    const vec3 lo = g.origin, hi = g.origin + vec3(g.nx, g.ny, g.nz) * g.vs;
    float t0 = 0, t1 = tMax;
    for (int a = 0; a < 3; ++a) {
        if (std::abs(d[a]) < 1e-9f) {
            if (o[a] < lo[a] || o[a] > hi[a]) return false;
            continue;
        }
        float ta = (lo[a] - o[a]) / d[a], tb = (hi[a] - o[a]) / d[a];
        if (ta > tb) std::swap(ta, tb);
        t0 = std::max(t0, ta), t1 = std::min(t1, tb);
    }
    if (t0 > t1) return false;
    const vec3 p = o + d * (t0 + 1e-5f);
    int ijk[3], step[3];
    float tNext[3], tDelta[3];
    int axis = 0;
    for (int a = 0; a < 3; ++a) {
        const int n = a == 0 ? g.nx : a == 1 ? g.ny : g.nz;
        ijk[a] = std::clamp(static_cast<int>(std::floor((p[a] - lo[a]) / g.vs)), 0, n - 1);
        step[a] = d[a] > 0 ? 1 : -1;
        const float edge = lo[a] + (ijk[a] + (d[a] > 0 ? 1 : 0)) * g.vs;
        tNext[a] = std::abs(d[a]) < 1e-9f ? 1e30f : t0 + (edge - p[a]) / d[a];
        tDelta[a] = std::abs(d[a]) < 1e-9f ? 1e30f : g.vs / std::abs(d[a]);
    }
    // entry axis: the slab that set t0
    float best = -1e30f;
    for (int a = 0; a < 3; ++a) {
        if (std::abs(d[a]) < 1e-9f) continue;
        const float ta = ((d[a] > 0 ? lo[a] : hi[a]) - o[a]) / d[a];
        if (ta > best) best = ta, axis = a;
    }
    float t = t0;
    for (int n = 0; n < 2000; ++n) {
        if (g.at(ijk[0], ijk[1], ijk[2])) {
            h = {ijk[0], ijk[1], ijk[2], axis, -step[axis], t};
            return true;
        }
        axis = tNext[0] < tNext[1] ? (tNext[0] < tNext[2] ? 0 : 2) : (tNext[1] < tNext[2] ? 1 : 2);
        t = tNext[axis];
        if (t > t1) return false;
        ijk[axis] += step[axis];
        tNext[axis] += tDelta[axis];
        const int nmax = axis == 0 ? g.nx : axis == 1 ? g.ny : g.nz;
        if (ijk[axis] < 0 || ijk[axis] >= nmax) return false;
    }
    return false;
}

uint32_t hash3(int i, int j, int k) {
    uint32_t h = static_cast<uint32_t>(i) * 73856093u ^ static_cast<uint32_t>(j) * 19349663u ^ static_cast<uint32_t>(k) * 83492791u;
    h ^= h >> 13, h *= 0x5bd1e995u, h ^= h >> 15;
    return h;
}

struct Image {
    int w = 0, h = 0;
    std::vector<vec3> px;
    void save(const std::string& path) const {
        FILE* f = std::fopen(path.c_str(), "wb");
        std::fprintf(f, "P6 %d %d 255\n", w, h);
        for (const vec3& c : px)
            for (int q = 0; q < 3; ++q) std::fputc(static_cast<int>(std::clamp(c[q], 0.0f, 1.0f) * 255.0f + 0.5f), f);
        std::fclose(f);
    }
};

// Orthographic 3/4 view of the grid: window [x0, x1] x [y0, y1] in metres around the figure axis, `scale` px per metre.
Image render(const Figure& f, const Grid& g, float y0, float y1, float halfW, float scale, float az = -0.5f, float el = 0.18f) {
    Image im;
    im.w = static_cast<int>(2 * halfW * scale), im.h = static_cast<int>((y1 - y0) * scale);
    im.px.assign(static_cast<size_t>(im.w) * im.h, vec3(0.91f, 0.90f, 0.87f));
    const vec3 fwd = -glm::normalize(vec3(std::sin(az) * std::cos(el), std::sin(el), std::cos(az) * std::cos(el)));
    const vec3 right = glm::normalize(glm::cross(fwd, vec3(0, 1, 0))), up = glm::cross(right, fwd);
    const vec3 L = glm::normalize(vec3(-0.45f, 0.85f, 0.55f));
    const vec3 centre(0, (y0 + y1) * 0.5f, 0);
    for (int py = 0; py < im.h; ++py)
        for (int pxi = 0; pxi < im.w; ++pxi) {
            const vec3 p = centre + right * ((pxi + 0.5f - im.w * 0.5f) / scale) + up * ((im.h * 0.5f - py - 0.5f) / scale);
            const vec3 o = p - fwd * 10.0f;
            Hit h;
            vec3 colr;
            if (trace(g, o, fwd, h)) {
                const int c = g.at(h.i, h.j, h.k);
                vec3 n(0);
                n[h.axis] = static_cast<float>(h.sign);
                vec3 alb = f.pal[c];
                const vec3 hpos = g.origin + (vec3(h.i, h.j, h.k) + 0.5f) * g.vs;
                const bool fineHit = g.vs < V && g.fine(hpos);
                const int sc = (g.vs < V && !fineHit) ? 2 : 1; // coarse cells of a fine grid: 2x2x2 share colour and edges
                const float jit = ((hash3(h.i / sc, h.j / sc, h.k / sc) & 255) / 255.0f - 0.5f) * 0.07f;
                alb *= 1.0f + jit;
                if (f.glow[c]) {
                    colr = alb * 1.15f;
                } else {
                    const vec3 hp = o + fwd * h.t;
                    // shadow
                    Hit sh;
                    const bool shadow = glm::dot(n, L) > 0 && trace(g, hp + n * (0.51f * g.vs) + L * 0.002f, L, sh);
                    const float diff = std::max(0.0f, glm::dot(n, L)) * (shadow ? 0.0f : 1.0f);
                    // AO: neighbours of the cell in front of the face
                    int occ = 0;
                    int fi = h.i + (h.axis == 0 ? h.sign : 0), fj = h.j + (h.axis == 1 ? h.sign : 0), fk = h.k + (h.axis == 2 ? h.sign : 0);
                    for (int a = -1; a <= 1; ++a)
                        for (int b2 = -1; b2 <= 1; ++b2) {
                            if (!a && !b2) continue;
                            int di = 0, dj = 0, dk = 0;
                            if (h.axis == 0) dj = a, dk = b2;
                            else if (h.axis == 1) di = a, dk = b2;
                            else di = a, dj = b2;
                            occ += g.at(fi + di, fj + dj, fk + dk) ? 1 : 0;
                        }
                    const float ao = 1.0f - 0.075f * occ;
                    const float sky = 0.42f + 0.12f * n.y;
                    colr = alb * (sky * ao + 0.78f * diff);
                    // voxel edges
                    const vec3 local = (hp - g.origin) / (g.vs * sc);
                    float e = 1;
                    for (int a = 0; a < 3; ++a)
                        if (a != h.axis) {
                            const float fr = local[a] - std::floor(local[a]);
                            e = std::min(e, std::min(fr, 1.0f - fr));
                        }
                    if (e < 0.06f) colr *= 0.88f;
                }
            } else {
                // ground plane y = 0 with the figure's shadow
                if (fwd.y < 0) {
                    const float t = -o.y / fwd.y;
                    const vec3 gp = o + fwd * t;
                    if (std::abs(gp.x) < halfW * 1.4f && std::abs(gp.z) < halfW * 1.4f) {
                        Hit sh;
                        const bool shadow = trace(g, gp + vec3(0, 0.001f, 0), L, sh);
                        colr = shadow ? vec3(0.70f, 0.68f, 0.63f) : vec3(0.84f, 0.82f, 0.77f);
                    } else {
                        colr = vec3(0.91f, 0.90f, 0.87f);
                    }
                } else {
                    colr = vec3(0.91f, 0.90f, 0.87f);
                }
            }
            im.px[static_cast<size_t>(py) * im.w + pxi] = colr;
        }
    return im;
}

} // namespace

int main(int argc, char** argv) {
    if (argc < 2) {
        std::fprintf(stderr, "figures outdir\n");
        return 1;
    }
    const std::string out = argv[1];
    std::vector<Figure> figs = makeFigures();
    FILE* list = std::fopen((out + "/list.txt").c_str(), "w");
    for (Figure& f : figs) {
        const Grid g = voxelize(f);
        const bool big = f.id == "fungus_l" || f.id == "troll" || f.id == "thursen";
        const bool troll = f.id == "troll" || f.id == "thursen";
        const float halfW = troll ? 2.0f : big ? 2.6f : f.view;
        const float scale = troll ? 120.0f : big ? 60.0f : 220.0f;
        render(f, g, -0.05f, f.hi.y, halfW, scale).save(out + "/" + f.id + ".ppm");
        if (!big) {
            const float hw = (f.headHi - f.headLo) * 0.62f;
            render(f, g, f.headLo, f.headHi, hw, 1500.0f / (f.headHi - f.headLo) * 0.5f, -0.35f, 0.08f).save(out + "/" + f.id + "_head.ppm");
            render(f, g, -0.05f, f.hi.y, f.view, 220.0f, 0.0f, 0.05f).save(out + "/" + f.id + "_front.ppm");
            render(f, g, -0.05f, f.hi.y, 0.75f, 220.0f, -1.5f, 0.05f).save(out + "/" + f.id + "_side.ppm");
        }
        std::fprintf(list, "%s|%s|%.2f\n", f.id.c_str(), f.label.c_str(), f.height);
        std::printf("%-14s %3d x %3d x %3d voxels, %.2f m\n", f.id.c_str(), g.nx, g.ny, g.nz, f.height);
    }
    std::fclose(list);
    // finer head part (1.25 cm voxels): close-ups and full figures
    g_fine = true;
    for (Figure& f : makeFigures()) {
        if (f.fineLo.x > f.fineHi.x) continue;
        const Grid g = voxelizeFine(f);
        const float hw = (f.headHi - f.headLo) * 0.62f;
        render(f, g, f.headLo, f.headHi, hw, 1500.0f / (f.headHi - f.headLo) * 0.5f, -0.35f, 0.08f).save(out + "/" + f.id + "_headfine.ppm");
        render(f, g, -0.05f, f.hi.y, f.view, 220.0f).save(out + "/" + f.id + "_fine.ppm");
    }
    g_fine = false;
    // individual variation: five people of some peoples next to the standard figure
    FILE* vl = std::fopen((out + "/variants.txt").c_str(), "w");
    for (const char* id : {"land_m", "land_f", "sea", "ice", "desert", "dwarf_a"}) {
        std::fprintf(vl, "%s", id);
        for (uint32_t seed = 0; seed <= 5; ++seed) {
            g_varSeed = seed ? seed * 7919u + static_cast<uint32_t>(std::string(id).size()) : 0;
            for (Figure& f : makeFigures())
                if (f.id == id) {
                    const Grid g = voxelize(f);
                    render(f, g, -0.05f, 2.15f, 0.55f, 220.0f).save(out + "/" + f.id + "_v" + std::to_string(seed) + ".ppm");
                    std::fprintf(vl, " %.2f", f.height);
                }
        }
        std::fprintf(vl, "\n");
    }
    std::fclose(vl);
    g_varSeed = 0;
    // scene: orcs and goblins hanging around a camp fire
    {
        Figure scene{"camp", "Orks und Goblins"};
        scene.lo = vec3(-2.5f, -0.01f, -1.6f), scene.hi = vec3(2.5f, 2.75f, 2.2f);
        struct Place { const char* id; uint32_t seed; vec3 at; };
        const Place places[] = {{"orc", 0, vec3(-0.35f, 0, -0.55f)},    {"orc_small", 0, vec3(-1.45f, 0, 0.05f)}, {"orc_small", 3, vec3(1.55f, 0, -0.75f)},
                                {"goblin", 0, vec3(0.75f, 0, 0.45f)},   {"goblin", 11, vec3(1.35f, 0, 0.75f)},   {"goblin", 23, vec3(-0.95f, 0, 1.05f)},
                                {"goblin", 37, vec3(1.85f, 0, 0.35f)}};
        for (const Place& pl : places) {
            g_varSeed = pl.seed;
            for (Figure& f : makeFigures())
                if (f.id == pl.id) placeInto(scene, f, pl.at);
        }
        g_varSeed = 0;
        // camp fire: stone ring, logs, flames
        const int stone = scene.col("#6a6660"), log = scene.col("#4a3424"), ember = scene.col("#ff7a20", true), flame = scene.col("#ffb030", true),
                  flame2 = scene.col("#ffe070", true), ash = scene.col("#3a3634");
        const vec3 fire(0.25f, 0, 0.95f);
        for (int k = 0; k < 9; ++k) {
            const float a = k * 0.698f;
            scene.add(ell(fire + vec3(std::cos(a) * 0.33f, 0.04f, std::sin(a) * 0.33f), vec3(0.08f, 0.06f, 0.07f)), stone);
        }
        scene.add(ell(fire + vec3(0, 0.0f, 0), vec3(0.27f, 0.03f, 0.27f)), ash);
        for (int k = 0; k < 4; ++k) {
            const float a = k * 1.57f + 0.4f;
            scene.add(cone(fire + vec3(std::cos(a) * 0.30f, 0.03f, std::sin(a) * 0.30f), fire + vec3(0, 0.22f, 0), 0.04f, 0.03f), log);
        }
        scene.add(ell(fire + vec3(0, 0.06f, 0), vec3(0.14f, 0.05f, 0.14f)), ember);
        scene.add(cone(fire + vec3(0, 0.08f, 0), fire + vec3(0.02f, 0.55f, 0.0f), 0.12f, 0.015f), flame);
        scene.add(cone(fire + vec3(0.06f, 0.08f, 0.04f), fire + vec3(0.1f, 0.40f, 0.06f), 0.07f, 0.01f), flame2);
        scene.add(cone(fire + vec3(-0.07f, 0.08f, -0.02f), fire + vec3(-0.1f, 0.35f, -0.03f), 0.06f, 0.01f), flame2);
        const Grid g = voxelize(scene);
        render(scene, g, -0.75f, 2.7f, 2.6f, 160.0f, -0.35f, 0.22f).save(out + "/camp.ppm");
    }
    return 0;
}
