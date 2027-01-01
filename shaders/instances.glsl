// Dynamic voxel instances (animals, NPCs; D-R3). Included after trace.glsl by raymarch.comp and farfield.comp.
//
// Each instance is a small voxel model (u16 materials, 2 per word) with an affine map between the render-origin
// space (level-0 voxels) and its model grid. Rays test the world-space bounding box, then walk the model grid with
// a DDA in model space; the ray parameter t is the same in both spaces (affine map), so instance and world hits
// compare directly. Instances are lit per frame and not accumulated (see shadeInstance in raymarch.comp).

struct VoxelInstanceGpu {
    vec4 worldToModel[3];
    vec4 modelToWorld[3];
    vec4 prevModelToWorld[3];
    vec4 boxMin; // w: model id
    vec4 boxMax; // w: instance id, -1 - id = weathered
};
const int MAX_INSTANCE_MODELS = 1024;
layout(std430, set = 0, binding = 23) readonly buffer InstanceModels {
    uvec4 modelInfo[MAX_INSTANCE_MODELS]; // xyz: size, w: first word
    uint modelWords[];
};
const int MAX_INSTANCES = 1024;
const int INSTANCE_GROUP = 8; // consecutive instances per group (spatially sorted on the CPU)
const int MAX_INSTANCE_GROUPS = MAX_INSTANCES / INSTANCE_GROUP;
layout(std430, set = 0, binding = 24) readonly buffer InstanceBuffer {
    VoxelInstanceGpu voxelInstances[MAX_INSTANCES];
    vec4 instanceGroups[]; // 2 per group: bounds min, max of its instances; from 2 * MAX_INSTANCE_GROUPS on the same
                           // for super groups of INSTANCE_GROUP consecutive groups
};

uint instanceId(int i) { float w = voxelInstances[i].boxMax.w; return uint((w < 0.0 ? -1.0 - w : w) + 0.5); }

struct InstanceHit {
    bool hit;
    float t;
    int index;      // instance
    ivec3 voxel;    // model voxel
    vec3 normal;    // world space
    vec3 modelPos;  // hit point in model space
    uint mat;
};

vec3 affinePoint(vec4 r[3], vec3 p) {
    vec4 h = vec4(p, 1.0);
    return vec3(dot(r[0], h), dot(r[1], h), dot(r[2], h));
}
vec3 affineDir(vec4 r[3], vec3 d) { return vec3(dot(r[0].xyz, d), dot(r[1].xyz, d), dot(r[2].xyz, d)); }

uint instanceVoxel(uvec4 info, ivec3 v) {
    uint i = uint(v.x) + uint(v.y) * info.x + uint(v.z) * info.x * info.y;
    return (modelWords[info.w + (i >> 1)] >> ((i & 1u) * 16u)) & 0xFFFFu;
}

// Ray vs box (tNear, tFar) with the entry axis.
vec2 instanceSlab(vec3 ro, vec3 invD, vec3 lo, vec3 hi, out int axis) {
    vec3 t0 = (lo - ro) * invD, t1 = (hi - ro) * invD;
    vec3 tn = min(t0, t1), tf = max(t0, t1);
    axis = tn.x > tn.y ? (tn.x > tn.z ? 0 : 2) : (tn.y > tn.z ? 1 : 2);
    return vec2(max(max(tn.x, tn.y), tn.z), min(min(tf.x, tf.y), tf.z));
}

// Nearest instance hit along ro + t rd with t in (tMin, tMax). `anyHit`: stop at the first (shadow rays).
// `skip`: instance index to ignore (-1 = none).
InstanceHit traceInstances(vec3 ro, vec3 rd, float tMin, float tMax, bool anyHit, int skip) {
    InstanceHit best;
    best.hit = false;
    best.t = tMax;
    int count = int(U.instances.x), groups = int(U.instances.y);
    vec3 invRd = 1.0 / rd;
    for (int si = 0; si * INSTANCE_GROUP < groups; ++si) {
     int sAxis;
     int sb = 2 * (MAX_INSTANCE_GROUPS + si);
     vec2 ts = instanceSlab(ro, invRd, instanceGroups[sb].xyz, instanceGroups[sb + 1].xyz, sAxis);
     if (ts.y < max(ts.x, tMin) || ts.x > best.t) continue;
     for (int gi = si * INSTANCE_GROUP; gi < min(si * INSTANCE_GROUP + INSTANCE_GROUP, groups); ++gi) {
      int gAxis;
      vec2 tg = instanceSlab(ro, invRd, instanceGroups[2 * gi].xyz, instanceGroups[2 * gi + 1].xyz, gAxis);
      if (tg.y < max(tg.x, tMin) || tg.x > best.t) continue;
      for (int i = gi * INSTANCE_GROUP; i < min(gi * INSTANCE_GROUP + INSTANCE_GROUP, count); ++i) {
        if (i == skip) continue;
        int axis;
        vec2 tb = instanceSlab(ro, invRd, voxelInstances[i].boxMin.xyz, voxelInstances[i].boxMax.xyz, axis);
        if (tb.y < max(tb.x, tMin) || tb.x > best.t) continue;
        // Model space: same t.
        vec4 w2m[3] = voxelInstances[i].worldToModel;
        vec3 o = affinePoint(w2m, ro), d = affineDir(w2m, rd);
        d += vec3(equal(d, vec3(0.0))) * 1e-7; // no 0 * inf in the DDA
        uvec4 info = modelInfo[uint(voxelInstances[i].boxMin.w + 0.5)];
        vec3 size = vec3(info.xyz);
        vec3 invD = 1.0 / d;
        vec2 tm = instanceSlab(o, invD, vec3(0.0), size, axis);
        float t = max(tm.x, tMin);
        float tEnd = min(tm.y, best.t);
        if (tEnd <= t) continue;
        // DDA through the model grid.
        vec3 p = o + d * t;
        ivec3 cell = clamp(ivec3(floor(p)), ivec3(0), ivec3(info.xyz) - 1);
        ivec3 stepDir = ivec3(sign(d));
        vec3 tDelta = abs(invD);
        vec3 tNext = (vec3(cell) + vec3(greaterThan(d, vec3(0.0))) - o) * invD;
        if (tm.x < tMin) axis = -1; // ray starts inside the box: no entry face
        int maxSteps = int(info.x + info.y + info.z) + 2;
        for (int s = 0; s < maxSteps; ++s) {
            uint m = instanceVoxel(info, cell);
            if (m != 0u) {
                best.hit = true;
                best.t = t;
                best.index = i;
                best.voxel = cell;
                best.mat = m;
                vec3 nm = vec3(0.0);
                if (axis >= 0) nm[axis] = -float(stepDir[axis]);
                else nm = -normalize(d);
                best.modelPos = o + d * t;
                best.normal = normalize(affineDir(voxelInstances[i].modelToWorld, nm));
                break;
            }
            axis = tNext.x < tNext.y ? (tNext.x < tNext.z ? 0 : 2) : (tNext.y < tNext.z ? 1 : 2);
            t = tNext[axis];
            if (t >= tEnd) break;
            cell[axis] += stepDir[axis];
            if (cell[axis] < 0 || cell[axis] >= int(info[axis])) break;
            tNext[axis] += tDelta[axis];
        }
        if (best.hit && anyHit) return best;
      }
     }
    }
    return best;
}

bool instanceOccludes(vec3 ro, vec3 rd, float tMax, int skip) {
    if (U.instances.x < 0.5) return false;
    return traceInstances(ro, rd, 0.0, tMax, true, skip).hit;
}

// Light from the listed emissive boxes (D-R2) at an instance point, without shadows (deterministic, per frame).
vec3 instanceLampLight(vec3 x, vec3 n) {
    vec3 sum = vec3(0.0);
    int count = int(U.lights.x);
    for (int i = 0; i < count; ++i) {
        EmissiveLight L = emissiveLights[i];
        vec3 c = 0.5 * (L.bmin.xyz + L.bmax.xyz), e = L.bmax.xyz - L.bmin.xyz;
        vec3 toL = c - x;
        float d2 = max(dot(toL, toL), dot(e, e) * 0.25 + 1.0);
        vec3 l = toL * inversesqrt(max(dot(toL, toL), 1e-4));
        float projArea = dot(abs(l), vec3(e.y * e.z, e.x * e.z, e.x * e.y));
        uint mat = uint(L.bmin.w + 0.5);
        sum += materials[mat].color.rgb * materials[mat].params.x * (max(dot(n, l), 0.0) * projArea / (3.14159265 * d2));
    }
    return sum;
}
