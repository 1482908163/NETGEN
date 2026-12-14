#pragma once
// Include after nglib.h, refine_pipeline.h and halo_projection.h.
#include "dual_topology.h"
#include <unordered_map>
namespace mesh_dual {
template<class Lookup>
std::unique_ptr<Compact> prepare(State &s,nglib::Ng_Mesh *mesh,int n,Lookup lookup,
                                 mesh_node::NodeResources *pool,int pipeline){
    if(8*s.g.size()!=std::size_t(n) || s.g.size()>(u64(1)<<27))return {};
    const auto next=Id(nglib::Ng_GetNP(mesh))+1;
    for(const auto &a:s.g)
        for(unsigned k=4;k<10;++k)
            if(a[k]<=s.old_np || a[k]>=s.first+s.inside)return {};
    // Use exactly the same CPU lease as ChildWriter, before starting the latter.
    bool parallel=false;
    auto sections=[&](auto edges,auto faces){
        bool early=false;
        const int cpu=pool && pipeline>=2 && pipeline<=4 && n>=4096
                    ? pool->try_refine_writer(pipeline==3,early):-1;
        if(cpu<0){edges();faces();return;}
        struct Lease{
            mesh_node::NodeResources *pool;int cpu;
            ~Lease(){pool->return_refine_writer(cpu);}
        } release{pool,cpu};
        std::exception_ptr error;
        std::thread worker([&]{
            try{
                cpu_set_t mask;CPU_ZERO(&mask);CPU_SET(cpu,&mask);
                if(sched_setaffinity(0,sizeof(mask),&mask))
                    throw std::runtime_error("dual refinement worker affinity");
                edges();
            }catch(...){error=std::current_exception();}
        });
        try{faces();}catch(...){worker.join();throw;}
        worker.join();
        if(error)std::rethrow_exception(error);
        parallel=true;
    };
    std::unique_ptr<Compact> plan;
    try{plan=std::make_unique<Compact>(sections,s.g,next,s.first,s.inside);}
    catch(const std::logic_error&){return {};}
    catch(const std::bad_alloc&){return {};}
    require_local_mesh_capacity(GlobalCount(next)-1+GlobalCount(plan->nnew),MPI_COMM_WORLD);
    // A history hit or an incomplete skin invalidates this plan. No new
    // volume point or child slot has been written yet, so fallback is safe.
    for(Id p=0;p<s.g.size();++p)
        for(unsigned b=0;b<25;++b)
            if(plan->surface(p,b)!=bool(lookup(label(s.g[p],b))))return {};
    auto &prof=scaling::Profiler::instance();
    prof.add_metric("dual_used",1);
    prof.add_metric("dual_points",plan->nnew);
    prof.add_metric("dual_plan_bytes",plan->array_bytes());
    prof.add_metric("dual_parallel",parallel?1:0);
    return plan;
}

template<class Lookup>
void generate(const State &s,const Compact &plan,nglib::Ng_Mesh *mesh,Lookup lookup,
              mesh_refine::ChildWriter *writer,mesh_halo::Projection *projection){
    const LocalTable slots;
    const Id count=Id(s.g.size());
    u64 next=u64(nglib::Ng_GetNP(mesh))+1;
    const u64 first=next;
    u64 serial=next;
    std::unordered_map<u64,int> oracle;
    for(Id i=0;i<8*count;++i){
        const Id p=i<count?i:(i-count)/7;
        const unsigned j=i<count?0:1+(i-count)%7;
        int v[10]{},domain=0;
        if(nglib::Ng_GetTetrahedronConnectivity(mesh,i+1,v,domain)!=nglib::NG_OK)
            throw std::runtime_error("dual refinement parent");
        const auto parent=child(s.g[p],j);
        for(int k=0;k<4;++k)if(v[k]!=int(parent[k]))
            throw std::runtime_error("dual refinement parent order");
        for(int e=0;e<6;++e){
            const unsigned b=slots.index[j][e];
            const bool skin=plan.surface(p,b);
            int mid=skin?lookup(label(s.g[p],b)):int(plan.id(p,b));
            if(s.check){
                const u64 k=key(v[edge[e][0]],v[edge[e][1]]);
                int expected=lookup(k);
                if(!expected){
                    auto it=oracle.emplace(k,serial);
                    if(it.second)++serial;
                    expected=it.first->second;
                }
                if(mid!=expected)throw std::runtime_error("dual first-visit ID mismatch");
            }
            if(mid<=0 || u64(mid)>next || (skin && u64(mid)>=first))
                throw std::runtime_error("dual non-contiguous midpoint");
            if(u64(mid)==next){
                double x[3],y[3];
                nglib::Ng_GetPoint(mesh,v[edge[e][0]],x);
                nglib::Ng_GetPoint(mesh,v[edge[e][1]],y);
                for(int k=0;k<3;++k)x[k]=0.5*(x[k]+y[k]);
                int actual=-1;
                nglib::Ng_AddPoint(mesh,x,actual);
                if(actual<=0 || u64(actual)!=next)throw std::runtime_error("dual point numbering");
                ++next;
            }
            v[4+e]=mid;
        }
        if(projection)projection->visit(i,v);
        if(writer)writer->append(v,domain);
        else for(int c=0;c<8;++c){
            int t[4];for(int k=0;k<4;++k)t[k]=v[tc[c][k]];
            if(!c)nglib::My_Ng_SetVolumeElement(mesh,i+1,t,domain);
            else nglib::Ng_AddVolumeElement(mesh,nglib::NG_TET,t,domain);
        }
    }
    if(next-first!=plan.nnew || (s.check && next!=serial))
        throw std::runtime_error("dual point total");
}
}
