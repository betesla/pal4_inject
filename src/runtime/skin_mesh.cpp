#include "skeleton_pose.h"
#include "mod_session.h"
#include "pal4inject/ida_addresses.h"
#include "pal4mods/host.h"
#include "pal4mods/skin_mesh.h"
#include <windows.h>
#include <cstddef>
#include <cmath>
namespace pal4::inject {
namespace {
struct Morph { void* owner; float sphere[4]; float* vertices; float* normals; };
struct Geometry {
    char header[12]; unsigned short locked,refs; int triangles,count,targets;
    char data[64]; Morph* morph;
};
struct Atomic { char header[24]; Geometry* geometry; };
static_assert(offsetof(Geometry,morph)==92 && offsetof(Morph,vertices)==20);
using Draw=int(__cdecl*)(void*,Atomic**);
using Lookup=void*(__cdecl*)(Atomic*);
Draw draw=nullptr;
bool valid(const float* p,int n) {
    if(!p)return false;
    for(int i=0;i<n*3;++i) if(!(std::abs(p[i])<1e6f))return false;
    return true;
}
int __cdecl SkinNode(void* node,Atomic** param) {
    auto* atom=*param;
    auto* g=atom->geometry;
    if(g->targets!=1 || !g->morph || !g->morph->vertices || g->count<1 || g->count>65535)
        return draw(node,param);
    static const auto lookup=reinterpret_cast<Lookup>(ida::ResolveRuntimeAddress(
        reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr)),ida::kSkinHierarchy));
    auto* m=g->morph;
    auto *v=m->vertices,*n=m->normals;
    Pal4SkinMeshV1 msg{sizeof(msg),static_cast<uint32_t>(g->count),
        reinterpret_cast<uintptr_t>(lookup(atom)),reinterpret_cast<uintptr_t>(g),v,n,nullptr,nullptr};
    DispatchModEvent(PAL4_MOD_EVENT_SKIN_MESH,PAL4_MOD_BEFORE,0,0,&msg);
    if(!valid(msg.output,g->count))return draw(node,param);
    m->vertices=const_cast<float*>(msg.output);
    if(n && valid(msg.output_normals,g->count))m->normals=const_cast<float*>(msg.output_normals);
    g->locked|=6;
    const int result=draw(node,param);
    m->vertices=v; m->normals=n;
    g->locked|=6;
    return result;
}
}
void* SkinMeshEntry(){ return reinterpret_cast<void*>(&SkinNode); }
void SetSkinMeshOriginal(void* fn){ draw=reinterpret_cast<Draw>(fn); }
}
