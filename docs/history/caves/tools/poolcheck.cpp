// Flooded places in caves (D-H29): does any of their water stand beside or above air? Prints the first eight around a spot.
// Usage: poolcheck x y z radius (m)
#include "core/Hash.hpp"
#include "core/Paths.hpp"
#include "world/Chunk.hpp"
#include "world/Materials.hpp"
#include "world/Structures.hpp"
#include "world/WorldGenerator.hpp"
#include <nlohmann/json.hpp>
#include <cstdio>
#include <map>
using namespace vox;
static nlohmann::json L(const std::string& n) { return nlohmann::json::parse(paths::readText(paths::asset(n)), nullptr, true, true); }
int main(int c, char** v) { if (c < 5) return 1;
  MaterialRegistry m; m.loadFromJson(L("materials.json")); StructureLibrary st; st.load(L("structures.json"), m, 6, .1f);
  WorldGenerator g(L("worldgen.json"), L("biomes.json"), L("caves.json"), L("underwater.json"), m, st, .1f, 6);
  std::map<std::array<i64,3>, WorldGenerator::Result> cache;
  auto at=[&](i64vec3 p){ i64vec3 q(p.x>>5,p.y>>5,p.z>>5); auto i=cache.find({q.x,q.y,q.z}); if(i==cache.end()) i=cache.emplace(std::array<i64,3>{q.x,q.y,q.z},g.generate(0,q)).first; return i->second.chunk? i->second.chunk->get(int(p.x&31),int(p.y&31),int(p.z&31)) : i->second.uniform; };
  std::vector<CavePlaceInfo> ps; g.cavePlacesNear(dvec3(atof(v[1]),atof(v[2]),atof(v[3]))*10., atof(v[4])*10, ps);
  int pools=0; long water=0,leaks=0;
  for (auto& p: ps) { if (p.state!=CavePlaceKind::FLOODED) continue; ++pools; long w=0,l=0; i64vec3 o(glm::floor(p.position));
    for (int x=-60;x<=60;++x) for (int z=-60;z<=60;++z) for (int y=-14;y<=4;++y) { i64vec3 q=o+i64vec3(x,y,z); auto id=at(q); if(!id||!m.isWater(id)) continue; ++w;
      for (i64vec3 d: {i64vec3(1,0,0),i64vec3(-1,0,0),i64vec3(0,0,1),i64vec3(0,0,-1),i64vec3(0,-1,0)}) if (at(q+d)==AIR) {++l; printf("  q %lld %lld %lld d %lld %lld %lld n:",(long long)x,(long long)y,(long long)z,(long long)d.x,(long long)d.y,(long long)d.z); for (int yy=2;yy>=-3;--yy) printf(" %s",m.get(at(q+d+i64vec3(0,yy,0))).name.c_str()); puts(""); break;} }
    printf("%s %s %.1f %.1f %.1f water %ld leaks %ld\n", p.kind.c_str(), p.stateLabel.c_str(), p.position.x/10,p.position.y/10,p.position.z/10,w,l); water+=w,leaks+=l; cache.clear(); if (pools==8) break; }
  printf("pools %d water %ld leaks %ld\n", pools, water, leaks); }
