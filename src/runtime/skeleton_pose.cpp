#include "skeleton_pose.h"
#include "mod_session.h"
#include "pal4mods/host.h"
#include "pal4mods/skeleton_pose.h"

#include <cmath>
#include <cstring>
#include <cstddef>

namespace pal4::inject {
namespace {
// Public RW 3.7 x86 HAnim layout. Only the standard, uncompressed scheme.
struct Node { int id,index,flags; void* frame; };
struct Transform { float q[4], t[3]; };
struct Frame { void* keys[2]; Transform transform; };
struct Interp {
    void* anim; float time; void* unused[6];
    int capacity,stride,keySize,count,sub,offset; void* parent; void* methods[4];
};
struct Hierarchy {
    int flags,count; void* matrices[2]; Node* nodes; void* root;
    void* parent; int offset; Interp* interpolator;
};
static_assert(sizeof(Interp)==76 && sizeof(Frame)==36 && offsetof(Hierarchy,interpolator)==32);
using Update=int(__cdecl*)(Hierarchy*);
Update original=nullptr;
constexpr int limit=256;

int __cdecl Evaluate(Hierarchy* h) {
    auto* a=h->interpolator;
    const int n=h->count;
    if (!a || !h->nodes || n<2 || n>limit || a->count!=n || a->stride!=sizeof(Frame)
        || a->keySize!=36 || a->sub || !std::isfinite(a->time)) return original(h);
    auto* frames=reinterpret_cast<Frame*>(a+1);
    Pal4BoneV1 bones[limit];
    Transform saved[limit];
    int stack[limit], depth=0, parent=-1;
    for(int i=0;i<n;++i) {
        const auto& node=h->nodes[i];
        if(node.index!=i || (parent<0 && i)) return original(h);
        auto& b=bones[i];
        b.id=node.id; b.parent=parent;
        saved[i]=frames[i].transform;
        std::memcpy(b.q,saved[i].q,sizeof(b.q));
        std::memcpy(b.t,saved[i].t,sizeof(b.t));
        if(node.flags&2) stack[depth++]=parent;
        parent=(node.flags&1) ? (depth ? stack[--depth] : -1) : i;
    }
    const Pal4SkeletonPoseV1 payload{sizeof(payload),static_cast<uint32_t>(n),
        reinterpret_cast<uintptr_t>(h),reinterpret_cast<uintptr_t>(a->anim),a->time,bones};
    DispatchModEvent(PAL4_MOD_EVENT_SKELETON_POSE,PAL4_MOD_BEFORE,0,0,&payload);
    bool changed=false;
    for(int i=0;i<n;++i) {
        const auto& b=bones[i];
        if (!std::memcmp(b.q,saved[i].q,sizeof(b.q)) && !std::memcmp(b.t,saved[i].t,sizeof(b.t))) continue;
        float norm=0; for(float c:b.q) norm+=c*c;
        if (!(norm>.5f && norm<1.5f && std::abs(b.t[0])<1e5f &&
              std::abs(b.t[1])<1e5f && std::abs(b.t[2])<1e5f)) continue;
        auto& frame=frames[i].transform;
        const float scale=1.f/std::sqrt(norm);
        for(int k=0;k<4;++k) frame.q[k]=b.q[k]*scale;
        std::memcpy(frame.t,b.t,sizeof(b.t));
        changed=true;
    }
    const int result=original(h);
    if(changed) for(int i=0;i<n;++i) frames[i].transform=saved[i];
    return result;
}
}
void* SkeletonPoseEntry(){ return reinterpret_cast<void*>(&Evaluate); }
void SetSkeletonPoseOriginal(void* fn){ original=reinterpret_cast<Update>(fn); }
}
