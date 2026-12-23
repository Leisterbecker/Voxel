// farcover.cpp: tree cover and colour of the far field (D-R27) against real level-4 chunks, per biome.
//   TOOLS=/tmp docs/history/worldgen/tools/build.sh $PWD/docs/history/rendering/tools/farcover.cpp /tmp/farcover; cd build; /tmp/farcover X Z   (m)
#include "core/Paths.hpp"
#include "world/Materials.hpp"
#include "world/Structures.hpp"
#include "world/WorldGenerator.hpp"
#include "world/FarField.hpp"
#include <nlohmann/json.hpp>
#include <chrono>
#include <map>
#include <algorithm>
#include "world/Chunk.hpp"
#include <cstdio>
using namespace vox;
static nlohmann::json L(const std::string& n) { return nlohmann::json::parse(paths::readText(paths::asset(n)), nullptr, true, true); }
int main(int argc,char**argv){
 MaterialRegistry mats; mats.loadFromJson(L("materials.json")); StructureLibrary st; {auto j=L("structures.json"); st.load(j,mats,6,0.1f);}
 WorldGenerator gen(L("worldgen.json"),L("biomes.json"),L("caves.json"),L("underwater.json"),mats,st,0.1f,6);
 double X=atof(argv[1]),Z=atof(argv[2]); auto now=[]{return std::chrono::steady_clock::now();};
 auto ms=[&](auto t){return std::chrono::duration<double,std::milli>(now()-t).count();};


 struct A{int n=0;double real=0,far=0;vec3 cr{0},cf{0};std::map<std::string,int> lv;}; std::map<std::string,A> m;
 for(int j=-4;j<4;++j)for(int i=-4;i<4;++i){ i64 cx=i64(std::floor(X/51.2))+i*4, cz=i64(std::floor(Z/51.2))+j*4; i64 x0=cx*512,z0=cz*512;
  MapSample ms[1]; gen.sampleSurfaceGrid(x0+256,z0+256,1,1,1,ms); FarSample f[9]; gen.farGrid(x0-64,z0-64,3,320,f); FarSample&q=f[4];
  int top=int(std::floor(ms[0].height/512)); std::vector<int> col(1024,0); int tree=0,cnt=0; vec3 c(0);
  A&a=m[gen.biomeName(ms[0].biome)];
  for(int y=top+1;y>=top-2;--y){auto r=gen.generate(4,{cx,y,cz}); for(int z=0;z<32;++z)for(int x=0;x<32;++x){ if(col[x+z*32])continue; for(int v=31;v>=0;--v){MaterialId id=r.chunk?r.chunk->get(x,v,z):r.uniform; if(id==AIR)continue; col[x+z*32]=1; ++cnt; auto&M=mats.get(id); c+=M.color; if(M.name.find("leaves")!=std::string::npos||M.name.find("needles")!=std::string::npos){++tree;} a.lv[M.name]++; break;} } }
  if(!cnt)continue; ++a.n; a.real+=double(tree)/cnt; a.cr+=c/float(cnt); bool w=q.trees>0; a.far+=w?q.share:0; a.cf+=glm::mix(mats.get(q.ground).color,mats.get(q.other).color,q.share); }
 for(auto&[k,a]:m){ if(a.n<2)continue; float n=a.n; printf("M %-16s n%2d cover real %.2f far %.2f  col real %.3f %.3f %.3f far %.3f %.3f %.3f |",k.c_str(),a.n,a.real/n,a.far/n,a.cr.x/n,a.cr.y/n,a.cr.z/n,a.cf.x/n,a.cf.y/n,a.cf.z/n);
  std::vector<std::pair<int,std::string>> v; for(auto&[s,c]:a.lv)v.push_back({c,s}); std::sort(v.rbegin(),v.rend()); for(int i=0;i<5&&i<(int)v.size();++i)printf(" %s %.0f%%",v[i].second.c_str(),100.0*v[i].first/(1024*n)); puts("");}
}
