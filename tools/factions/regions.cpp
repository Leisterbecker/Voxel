// regions outdir [targetKm2] : surface overview of the whole planet for the factions concept (Voxel: factions).
// Reads only the planet map (D-G17/D-G18), no voxels. Computes a coarse drainage (priority flood on 2-km cells:
// big lakes and main rivers - an estimate, not the real hydrology of D-G25/D-G27), habitat groups per cell
// (climate class + mountains, seas by shelf and water temperature) and splits them into regions of similar size
// along natural borders (multi-source Dijkstra, expensive across habitat changes, ridges and water).
// Writes outdir/base.ppm (climate x relief, lakes, rivers, borders), outdir/regions.ppm (flat habitat colours),
// outdir/labels.txt (x y id per region, for ImageMagick) and prints the region table (markdown).
#include "core/Paths.hpp"
#include "world/Planet.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <map>
#include <numeric>
#include <queue>
#include <set>
#include <string>
#include <vector>

using namespace vox;

namespace {

enum Group : int {
    G_ICE, G_TUNDRA, G_TAIGA, G_TEMPERATE, G_SUBTROP, G_STEPPE, G_DESERT, G_SAVANNA, G_RAINFOREST, G_MOUNTAIN,
    G_SHELF_COLD, G_SHELF_WARM, G_OCEAN, G_COUNT
};
const char* kGroupName[G_COUNT] = {"Eis",        "Tundra",           "Taiga (boreal)",  "Gemäßigt",        "Feuchte Subtropen",
                                   "Steppe",     "Wüste",            "Savanne",         "Regenwald",       "Hochgebirge",
                                   "Schelfmeer kalt", "Schelfmeer warm", "Ozean"};
const vec3 kGroupColor[G_COUNT] = {{0.93f, 0.95f, 1.0f}, {0.62f, 0.68f, 0.66f}, {0.20f, 0.42f, 0.36f}, {0.36f, 0.62f, 0.30f},
                                   {0.58f, 0.76f, 0.28f}, {0.83f, 0.77f, 0.47f}, {0.96f, 0.87f, 0.58f}, {0.86f, 0.62f, 0.28f},
                                   {0.07f, 0.42f, 0.14f}, {0.55f, 0.45f, 0.40f}, {0.45f, 0.62f, 0.75f}, {0.30f, 0.66f, 0.72f},
                                   {0.12f, 0.24f, 0.45f}};
bool isSea(int g) { return g >= G_SHELF_COLD; }

struct Region {
    int id = 0, group = 0, cells = 0, seedCell = 0;
    double sumX = 0, sumZ = 0, sumElev = 0, maxElev = -1e9, sumTemp = 0, sumPrec = 0;
    double latMin = 90, latMax = -90;
    int coastCells = 0, lakeCells = 0, riverCells = 0, mountainCells = 0;
    std::map<int, int> classes; // climate classes on land
    std::set<int> neighbors;
};

} // namespace

int main(int argc, char** argv) {
    if (argc < 2) {
        std::fprintf(stderr, "regions outdir [targetKm2]\n");
        return 1;
    }
    const std::string out = argv[1];
    const double targetKm2 = argc > 2 ? std::atof(argv[2]) : 250000.0;
    const auto wg = nlohmann::json::parse(paths::readText(paths::asset("worldgen.json")), nullptr, true, true);
    const PlanetMap pm(wg.value("planet", nlohmann::json::object()), wg.value("seed", 1337));
    const int W = pm.width(), H = pm.height();
    const double cellKm = pm.cellMeters() / 1000.0, cellKm2 = cellKm * cellKm;
    const size_t N = static_cast<size_t>(W) * H;
    auto idx = [&](int i, int j) {
        i = ((i % W) + W) % W, j = ((j % H) + H) % H;
        return static_cast<size_t>(i) + static_cast<size_t>(j) * W;
    };
    std::printf("Planet %d x %d cells, %.1f km\n", W, H, cellKm);

    // --- Drainage: priority flood from the sea, then D8 flow on the filled surface.
    std::vector<float> elev(N), fill(N);
    for (int j = 0; j < H; ++j)
        for (int i = 0; i < W; ++i) elev[idx(i, j)] = pm.elevation(i, j);
    std::vector<u8> done(N, 0);
    std::vector<int> down(N, -1);
    using QE = std::pair<float, int>;
    std::priority_queue<QE, std::vector<QE>, std::greater<QE>> pq;
    for (size_t k = 0; k < N; ++k)
        if (elev[k] <= 0.0f) fill[k] = elev[k], done[k] = 1, pq.push({0.0f, static_cast<int>(k)});
    std::vector<int> order; // land cells in flood order (upstream last)
    order.reserve(N);
    const int di[8] = {1, -1, 0, 0, 1, 1, -1, -1}, dj[8] = {0, 0, 1, -1, 1, -1, 1, -1};
    while (!pq.empty()) {
        auto [h, k] = pq.top();
        pq.pop();
        const int i = k % W, j = k / W;
        for (int d = 0; d < 8; ++d) {
            const size_t n = idx(i + di[d], j + dj[d]);
            if (done[n]) continue;
            done[n] = 1;
            fill[n] = std::max(elev[n], h + 0.01f);
            down[n] = k;
            order.push_back(static_cast<int>(n));
            pq.push({fill[n], static_cast<int>(n)});
        }
    }
    std::vector<float> flow(N, 0.0f); // runoff km^2 equivalent (precipitation above evaporation)
    for (size_t k = 0; k < N; ++k)
        if (elev[k] > 0.0f) {
            const int i = k % W, j = static_cast<int>(k / W);
            const float evap = std::max(0.0f, 300.0f + 25.0f * pm.temperature(i, j));
            flow[k] = static_cast<float>(cellKm2) * std::max(0.0f, pm.precipitation(i, j) - evap) / 1000.0f;
        }
    for (auto it = order.rbegin(); it != order.rend(); ++it)
        if (down[*it] >= 0) flow[down[*it]] += flow[*it];
    std::vector<u8> lake(N, 0), river(N, 0);
    for (size_t k = 0; k < N; ++k) {
        if (elev[k] <= 0.0f) continue;
        // Basin: a lake only where enough water flows in to balance evaporation from the surface, else a salt pan.
        if (flow[k] > 1500.0f && fill[k] - elev[k] < 1.0f) river[k] = flow[k] > 8000.0f ? 2 : 1; // ~km^2 of effective runoff
    }
    // Decide per basin (connected cells filled > 15 m): lake if the outflow is large against the surface
    // (evaporation ~ 1 m/a), salt pan in dry country, else a dry hollow. Rivers are not drawn inside basins.
    {
        std::vector<int> bas(N, -1);
        for (size_t s0 = 0; s0 < N; ++s0) {
            if (bas[s0] >= 0 || elev[s0] <= 0.0f || fill[s0] - elev[s0] <= 15.0f) continue;
            std::vector<int> cells, st{static_cast<int>(s0)};
            bas[s0] = static_cast<int>(s0);
            float maxFlow = 0, prec = 0;
            while (!st.empty()) {
                const int k = st.back();
                st.pop_back();
                cells.push_back(k);
                maxFlow = std::max(maxFlow, flow[k]), prec += pm.precipitation(k % W, k / W);
                for (int d = 0; d < 8; ++d) {
                    const size_t n = idx(k % W + di[d], k / W + dj[d]);
                    if (bas[n] < 0 && elev[n] > 0.0f && fill[n] - elev[n] > 15.0f) bas[n] = static_cast<int>(s0), st.push_back(static_cast<int>(n));
                }
            }
            const double areaKm2 = cells.size() * cellKm2;
            prec /= cells.size();
            const u8 kind = cells.size() < 3 ? 0 : (maxFlow > 0.8 * areaKm2 ? 1 : (prec < 500.0f ? 3 : 0));
            for (int k : cells) lake[k] = kind, river[k] = 0;
        }
    }
    // --- Local relief (max - min within ~10 km) for mountains.
    std::vector<float> rowMax(N), rowMin(N), relief(N);
    const int R = 5;
    for (int j = 0; j < H; ++j)
        for (int i = 0; i < W; ++i) {
            float a = -1e9f, b = 1e9f;
            for (int d = -R; d <= R; ++d) a = std::max(a, elev[idx(i + d, j)]), b = std::min(b, elev[idx(i + d, j)]);
            rowMax[idx(i, j)] = a, rowMin[idx(i, j)] = b;
        }
    for (int j = 0; j < H; ++j)
        for (int i = 0; i < W; ++i) {
            float a = -1e9f, b = 1e9f;
            for (int d = -R; d <= R; ++d) a = std::max(a, rowMax[idx(i, j + d)]), b = std::min(b, rowMin[idx(i, j + d)]);
            relief[idx(i, j)] = a - b;
        }

    // --- Habitat group per cell.
    std::vector<u8> grp(N);
    for (int j = 0; j < H; ++j)
        for (int i = 0; i < W; ++i) {
            const size_t k = idx(i, j);
            const float e = elev[k], t = pm.temperature(i, j);
            int g;
            if (e <= 0.0f) {
                const float coast = pm.coastDistanceKm((i + 0.5) * pm.cellMeters(), (j + 0.5) * pm.cellMeters());
                g = (e > -250.0f || coast < 60.0f) ? (t + pm.seasonality(i, j) > 18.0f ? G_SHELF_WARM : G_SHELF_COLD) : G_OCEAN;
            } else {
                const int c = PlanetMap::climateClass(t, pm.seasonality(i, j), pm.precipitation(i, j));
                static const int map[PlanetMap::CLIMATE_CLASSES] = {G_ICE,    G_TUNDRA, G_TAIGA,  G_TEMPERATE, G_TEMPERATE,
                                                                    G_SUBTROP, G_STEPPE, G_DESERT, G_SAVANNA,   G_RAINFOREST};
                g = map[c];
                if (c != 0 && (e > 2200.0f || (e > 1000.0f && relief[k] > 900.0f))) g = G_MOUNTAIN;
            }
            grp[k] = static_cast<u8>(g);
        }
    // Majority filter (radius 3) against speckles; sea/land stays as is.
    {
        std::vector<u8> g2 = grp;
        for (int j = 0; j < H; ++j)
            for (int i = 0; i < W; ++i) {
                const size_t k = idx(i, j);
                int cnt[G_COUNT] = {};
                for (int b = -3; b <= 3; ++b)
                    for (int a = -3; a <= 3; ++a) {
                        const size_t n = idx(i + a, j + b);
                        if (isSea(grp[n]) == isSea(grp[k])) ++cnt[grp[n]];
                    }
                g2[k] = static_cast<u8>(std::max_element(cnt, cnt + G_COUNT) - cnt);
            }
        grp.swap(g2);
    }

    // --- Connected components of equal group (4-neighbourhood), seeds per component by area.
    std::vector<int> comp(N, -1);
    std::vector<std::vector<int>> comps;
    for (size_t s = 0; s < N; ++s) {
        if (comp[s] >= 0) continue;
        const int c = static_cast<int>(comps.size());
        comps.emplace_back();
        std::vector<int> stack{static_cast<int>(s)};
        comp[s] = c;
        while (!stack.empty()) {
            const int k = stack.back();
            stack.pop_back();
            comps[c].push_back(k);
            const int i = k % W, j = k / W;
            for (int d = 0; d < 4; ++d) {
                const size_t n = idx(i + di[d], j + dj[d]);
                if (comp[n] < 0 && grp[n] == grp[s]) comp[n] = c, stack.push_back(static_cast<int>(n));
            }
        }
    }
    const double minKm2 = targetKm2 * 0.12;
    std::vector<int> seeds;
    for (const auto& cc : comps) {
        const int g = grp[cc[0]];
        const double area = cc.size() * cellKm2;
        const double target = g == G_OCEAN ? targetKm2 * 6.0 : isSea(g) ? targetKm2 * 1.5 : targetKm2;
        if (area < (isSea(g) ? minKm2 * 3 : minKm2)) continue;
        const int n = std::max(1, static_cast<int>(std::lround(area / target)));
        // Farthest point sampling (torus distance) on a subsample.
        std::vector<int> pts;
        const size_t stride = std::max<size_t>(1, cc.size() / 4000);
        for (size_t q = 0; q < cc.size(); q += stride) pts.push_back(cc[q]);
        auto dist2 = [&](int a, int b) {
            double dx = std::abs(a % W - b % W), dz = std::abs(a / W - b / W);
            dx = std::min(dx, W - dx), dz = std::min(dz, H - dz);
            return dx * dx + dz * dz;
        };
        // First seed: the point closest to the component centroid of the subsample (approx.).
        std::vector<double> md(pts.size(), 1e30);
        int cur = pts[pts.size() / 2];
        for (int s = 0; s < n; ++s) {
            seeds.push_back(cur);
            double best = -1;
            int bi = cur;
            for (size_t q = 0; q < pts.size(); ++q) {
                md[q] = std::min(md[q], dist2(pts[q], cur));
                if (md[q] > best) best = md[q], bi = pts[q];
            }
            cur = bi;
        }
    }
    // Lloyd-ish relaxation is skipped; Dijkstra below shapes the regions.
    std::printf("%zu components, %zu seeds\n", comps.size(), seeds.size());

    // --- Multi-source Dijkstra.
    std::vector<int> reg(N, -1);
    std::vector<float> cost(N, 1e30f);
    using QD = std::pair<float, int>;
    std::priority_queue<QD, std::vector<QD>, std::greater<QD>> dq;
    for (size_t s = 0; s < seeds.size(); ++s) cost[seeds[s]] = 0, reg[seeds[s]] = static_cast<int>(s), dq.push({0.0f, seeds[s]});
    std::vector<u8> fixed(N, 0);
    while (!dq.empty()) {
        auto [c, k] = dq.top();
        dq.pop();
        if (fixed[k]) continue;
        fixed[k] = 1;
        const int i = k % W, j = k / W, r = reg[k];
        const int sg = grp[seeds[r]];
        for (int d = 0; d < 8; ++d) {
            const size_t n = idx(i + di[d], j + dj[d]);
            if (fixed[n]) continue;
            float step = d < 4 ? 1.0f : 1.4142f;
            float m = 1.0f;
            if (grp[n] != sg) m += isSea(grp[n]) != isSea(sg) ? 60.0f : 12.0f; // habitat change; land/sea is a hard border
            m += std::abs(elev[n] - elev[k]) / 60.0f;                            // ridges
            if (river[n] == 2 && !isSea(sg)) m += 2.0f;                         // big rivers as soft borders
            const float nc = c + step * m;
            if (nc < cost[n]) cost[n] = nc, reg[n] = r, dq.push({nc, static_cast<int>(n)});
        }
    }

    // --- Statistics.
    std::vector<Region> regs(seeds.size());
    for (size_t r = 0; r < seeds.size(); ++r) regs[r].group = grp[seeds[r]], regs[r].seedCell = seeds[r];
    for (int j = 0; j < H; ++j) {
        const double lat = pm.latitudeOfRow(j + 0.5);
        for (int i = 0; i < W; ++i) {
            const size_t k = idx(i, j);
            const int r = reg[k];
            if (r < 0) continue;
            Region& g = regs[r];
            ++g.cells;
            // centroid on the torus around the seed
            const int si = g.seedCell % W, sj = g.seedCell / W;
            double dx = i - si, dz = j - sj;
            if (dx > W / 2) dx -= W;
            if (dx < -W / 2) dx += W;
            if (dz > H / 2) dz -= H;
            if (dz < -H / 2) dz += H;
            g.sumX += dx, g.sumZ += dz;
            g.latMin = std::min(g.latMin, lat), g.latMax = std::max(g.latMax, lat);
            g.sumTemp += pm.temperature(i, j), g.sumPrec += pm.precipitation(i, j);
            if (elev[k] > 0) {
                g.sumElev += elev[k], g.maxElev = std::max<double>(g.maxElev, elev[k]);
                ++g.classes[PlanetMap::climateClass(pm.temperature(i, j), pm.seasonality(i, j), pm.precipitation(i, j))];
                g.lakeCells += lake[k] == 1, g.riverCells += river[k] ? 1 : 0, g.mountainCells += grp[k] == G_MOUNTAIN;
            }
            for (int d = 0; d < 4; ++d) {
                const size_t n = idx(i + di[d], j + dj[d]);
                if (reg[n] != r && reg[n] >= 0) {
                    g.neighbors.insert(reg[n]);
                    if ((elev[n] <= 0) != (elev[k] <= 0) && elev[k] > 0) ++g.coastCells;
                }
            }
        }
    }
    // Number the regions: land first, from north to south by latitude of the centroid, then seas.
    std::vector<int> ord(regs.size());
    for (size_t r = 0; r < regs.size(); ++r) ord[r] = static_cast<int>(r);
    auto cz = [&](const Region& g) {
        const double j = g.seedCell / W + g.sumZ / std::max(1, g.cells);
        return pm.latitudeOfRow(j);
    };
    std::stable_sort(ord.begin(), ord.end(), [&](int a, int b) {
        const bool sa = isSea(regs[a].group), sb = isSea(regs[b].group);
        if (sa != sb) return !sa;
        return cz(regs[a]) > cz(regs[b]);
    });
    for (size_t q = 0; q < ord.size(); ++q) regs[ord[q]].id = static_cast<int>(q) + 1;

    // --- Images (1 px per cell).
    const ivec2 start = pm.startCell();
    std::vector<u8> base(N * 3), flat(N * 3);
    for (int j = 0; j < H; ++j)
        for (int i = 0; i < W; ++i) {
            const size_t k = idx(i, j);
            const float e = elev[k];
            vec3 c;
            if (e <= 0.0f) {
                const float t = std::clamp(-e / 5000.0f, 0.0f, 1.0f);
                c = glm::mix(vec3(0.42f, 0.62f, 0.78f), vec3(0.06f, 0.14f, 0.32f), std::sqrt(t));
            } else {
                static const vec3 pal[PlanetMap::CLIMATE_CLASSES] = {{0.95f, 0.97f, 1.0f}, {0.66f, 0.70f, 0.62f}, {0.16f, 0.38f, 0.30f}, {0.52f, 0.60f, 0.30f},
                                                                     {0.33f, 0.62f, 0.28f}, {0.58f, 0.78f, 0.25f}, {0.86f, 0.78f, 0.47f}, {0.97f, 0.88f, 0.60f},
                                                                     {0.88f, 0.60f, 0.25f}, {0.04f, 0.40f, 0.12f}};
                c = pal[PlanetMap::climateClass(pm.temperature(i, j), pm.seasonality(i, j), pm.precipitation(i, j))];
                // hypsometric: lighten/grey high ground
                const float hgt = std::clamp(e / 4500.0f, 0.0f, 1.0f);
                c = glm::mix(c, vec3(0.72f, 0.66f, 0.60f), hgt * 0.6f);
                // hillshade from the NW
                const float dzdx = (elev[idx(i + 1, j)] - elev[idx(i - 1, j)]) / (2.0f * 2000.0f);
                const float dzdz = (elev[idx(i, j + 1)] - elev[idx(i, j - 1)]) / (2.0f * 2000.0f);
                const float shade = std::clamp(1.0f - 6.0f * (dzdx + dzdz), 0.45f, 1.35f);
                c *= shade;
                if (lake[k] == 1) c = vec3(0.25f, 0.55f, 0.95f);
                else if (lake[k] == 3) c = vec3(0.93f, 0.92f, 0.86f);
                else {
                    // rivers drawn 2-3 cells wide so they survive downscaling
                    int rv = 0;
                    for (int b = -1; b <= 1; ++b)
                        for (int a = -1; a <= 1; ++a) {
                            const int q = river[idx(i + a, j + b)];
                            if (q == 2 || (q == 1 && a == 0 && b == 0) || (q == 1 && (a == 0) != (b == 0))) rv = std::max(rv, q);
                        }
                    if (rv) c = rv == 2 ? vec3(0.12f, 0.35f, 0.85f) : vec3(0.30f, 0.50f, 0.88f);
                }
            }
            vec3 f = reg[k] >= 0 ? kGroupColor[regs[reg[k]].group] : vec3(0);
            if (e > 0 && lake[k] == 1) f = vec3(0.25f, 0.55f, 0.95f);
            // borders
            bool border = false;
            for (int d = 0; d < 2 && !border; ++d) border = reg[idx(i + di[d * 2], j + dj[d * 2])] != reg[k];
            if (border) c = isSea(grp[k]) ? vec3(0.75f) : vec3(0.08f), f = vec3(0.1f);
            // latitude lines every 15 degrees (dotted)
            const double l0 = pm.latitudeOfRow(j), l1 = pm.latitudeOfRow(j + 1);
            for (int q = -75; q <= 75; q += 15)
                if ((l0 - q) * (l1 - q) <= 0 && l0 != l1 && (i / 6) % 2 == 0) c = glm::mix(c, vec3(1), 0.5f), f = glm::mix(f, vec3(1), 0.5f);
            // start marker
            const int sx = std::abs(i - start.x), sz = std::abs(j - start.y);
            if ((sx <= 12 && sz <= 2) || (sz <= 12 && sx <= 2)) c = f = vec3(1, 0, 0);
            for (int q = 0; q < 3; ++q) {
                base[k * 3 + q] = static_cast<u8>(std::clamp(c[q], 0.0f, 1.0f) * 255);
                flat[k * 3 + q] = static_cast<u8>(std::clamp(f[q], 0.0f, 1.0f) * 255);
            }
        }
    auto writePPM = [&](const std::string& p, const std::vector<u8>& d) {
        FILE* fp = std::fopen(p.c_str(), "wb");
        std::fprintf(fp, "P6 %d %d 255\n", W, H);
        std::fwrite(d.data(), 1, d.size(), fp);
        std::fclose(fp);
    };
    writePPM(out + "/base.ppm", base);
    writePPM(out + "/regions.ppm", flat);
    FILE* lf = std::fopen((out + "/labels.txt").c_str(), "w");
    for (const Region& g : regs) {
        const double x = std::fmod(g.seedCell % W + g.sumX / std::max(1, g.cells) + W, W);
        const double z = std::fmod(g.seedCell / W + g.sumZ / std::max(1, g.cells) + H, H);
        std::fprintf(lf, "%d %d %d %d\n", static_cast<int>(x), static_cast<int>(z), g.id, isSea(g.group) ? 1 : 0);
    }
    std::fclose(lf);

    // --- Table.
    std::vector<const Region*> byId(regs.size());
    for (const Region& g : regs) byId[g.id - 1] = &g;
    std::printf("\n| Nr | Lebensraum | Fläche (Tkm²) | Breite | Höhe Ø/max (m) | T Ø (°C) | Nied. (mm) | Klima (Anteile) | Gebirge | Küste | Seen | Nachbarn |\n");
    std::printf("|---|---|---|---|---|---|---|---|---|---|---|---|\n");
    double landTotal = 0;
    for (const Region* g : byId) {
        const double area = g->cells * cellKm2;
        const int land = std::accumulate(g->classes.begin(), g->classes.end(), 0, [](int s, const auto& p) { return s + p.second; });
        if (!isSea(g->group)) landTotal += area;
        std::string cl;
        std::vector<std::pair<int, int>> cs(g->classes.begin(), g->classes.end());
        std::sort(cs.begin(), cs.end(), [](auto a, auto b) { return a.second > b.second; });
        for (const auto& [c, n] : cs)
            if (n * 10 >= land) cl += std::string(cl.empty() ? "" : ", ") + PlanetMap::climateClassName(c) + " " + std::to_string(100 * n / std::max(1, land)) + "%";
        std::string nb;
        for (int n : g->neighbors) nb += std::string(nb.empty() ? "" : " ") + std::to_string(regs[n].id);
        auto latStr = [](double a) {
            char b[16];
            std::snprintf(b, sizeof b, "%.0f°%s", std::abs(a), a >= 0 ? "N" : "S");
            return std::string(b);
        };
        std::printf("| %d | %s | %.0f | %s–%s | %.0f/%.0f | %.1f | %.0f | %s | %d%% | %s | %s | %s |\n", g->id, kGroupName[g->group], area / 1000.0,
                    latStr(g->latMin).c_str(), latStr(g->latMax).c_str(), land ? g->sumElev / land : 0.0, land ? g->maxElev : 0.0,
                    g->sumTemp / g->cells, g->sumPrec / g->cells, cl.c_str(), land ? 100 * g->mountainCells / land : 0,
                    g->coastCells > 20 ? "ja" : "–", g->lakeCells > 10 ? std::to_string(g->lakeCells * 4 / 1000).append(" Tkm²").c_str() : "–", nb.c_str());
    }
    // Optional markers (outdir/chasms.txt from tools/factions/chasms.cpp: "i j name").
    if (FILE* cf = std::fopen((out + "/chasms.txt").c_str(), "r")) {
        int ci, cj;
        char name[128];
        while (std::fscanf(cf, "%d %d %127[^\n]", &ci, &cj, name) == 3)
            std::printf("\n%s: Zelle %d,%d, %.0f°%s, Gebiet %d", name, ci, cj, std::abs(pm.latitudeOfRow(cj)), pm.latitudeOfRow(cj) >= 0 ? "N" : "S",
                        regs[reg[idx(ci, cj)]].id);
        std::fclose(cf);
        std::printf("\n");
    }
    std::printf("\nLand in Regionen: %.0f Tkm²; Start (Mühlbach) in Region %d\n", landTotal / 1000.0, regs[reg[idx(start.x, start.y)]].id);
    return 0;
}
