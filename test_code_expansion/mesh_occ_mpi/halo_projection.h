#pragma once
// Include after namespace-wrapped nglib.h. A handle is a pair of rank and
// 1-based owner-local ordinal; the actual global ID remains 64 bit.
#include "mesh_mpi_types.h"
#include "scaling_profiler.h"
#include <array>
#include <cstdint>
#include <cstdlib>
#include <limits>
#include <new>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace mesh_halo {
using Adjacency=std::map<int,std::list<int>>;
inline GlobalId key(int owner,GlobalId index) {
    return (GlobalId(owner)<<32) | index;
}
inline GlobalId bind_id(GlobalId ref,const std::vector<GlobalId>& base) {
    return base.at(std::uint64_t(ref)>>32)+std::uint32_t(ref);
}

// Project the final 1:8 refinement onto the interface. The boundary map is
// a superset of all points with remote holders. No interior child can acquire
// another boundary point after the surface pass.
struct Projection {
    std::array<unsigned char,1024> stencil{};
    std::vector<unsigned char> skin;
    std::vector<int> first,rest;
    int parents=0;
    void begin(int np,int n,const std::map<Barycentric,int,CompBarycentric>& boundary,
               const int (&children)[8][4]) {
        parents=n;
        skin.resize(std::size_t(np)+1);
        for(const auto &v:boundary) {
            if(v.second<=0 || v.second>np) mesh_audit::reject(MPI_COMM_WORLD,"halo_skin",0,&v.second,1,np);
            skin[v.second]=1;
        }
        for(unsigned mask=0;mask<stencil.size();++mask)
            for(int j=0;j<8;++j) {
                int count=0;
                for(int index:children[j]) count+=(mask>>index)&1u;
                if(count>=3) stencil[mask]|=1u<<j;
            }
    }
    void visit(int p,const int *vertices) {
        unsigned mask=0;
        for(unsigned k=0;k<10;++k) {
            const auto id=static_cast<unsigned>(vertices[k]);
            if(id<skin.size()) mask|=unsigned(skin[id])<<k;
        }
        unsigned hits=stencil[mask];
        if(hits&1u) first.push_back(p+1);
        for(hits&=~1u;hits;hits&=hits-1)
            rest.push_back(parents+7*p+__builtin_ctz(hits));
    }
};

// The order is source rank, then source element ID, then corner number.
// Preserve that order even when different neighbors finish at different times.
struct Cell { GlobalId vertex[4]; int slot,domain; };
struct Point { GlobalId ref; double xyz[3]; };
struct Packet { std::vector<Cell> cells; std::vector<Point> outside; };
struct Imported { GlobalId ref; int vertex[4],domain; };

class Plan {
    int mode,me,ranks;
    MPI_Comm comm;
    bool warmup;
    MPI_Request request=MPI_REQUEST_NULL;
    GlobalCount local[2]{};
    std::vector<GlobalCount> counts;
    std::vector<GlobalId> vertices,elements;
    std::vector<Point> points;
    std::vector<Imported> imported;
    scaling::Profiler &prof=scaling::Profiler::instance();

    static int bytes(std::size_t n,std::size_t width) {
        if(n>std::size_t(std::numeric_limits<int>::max())/width)
            throw std::overflow_error("halo message exceeds MPI count");
        return int(n*width);
    }
    void prefix() {
        scaling::StageScope phase("halo_prefix_wait","communication");
        const double start=MPI_Wtime();
        netgen_mpi_check(comm,MPI_Wait(&request,MPI_STATUS_IGNORE),"halo/prefix");
        prof.set_metric("halo_prefix_wait_seconds",MPI_Wtime()-start);
        std::vector<GlobalCount> v(ranks),e(ranks);
        for(int i=0;i<ranks;++i) {v[i]=counts[2*i];e[i]=counts[2*i+1];}
        vertices=checked_id_offsets(v,comm);
        elements=checked_id_offsets(e,comm);
    }
    void exchange(const std::vector<int>& peers,std::vector<Packet>& out,std::vector<Packet>& in) {
        // Neighbor membership comes from the same shared-point closure used
        // for vertex numbering. Exchange zero counts too. These tags are
        // disjoint from the rank tags of com_sr_datatype on this communicator.
        using Header=std::array<int,2>;
        std::vector<Header> send(ranks),recv(ranks);
        std::vector<MPI_Request> pending;
        pending.reserve(4*peers.size());
        auto post=[&](void *p,int n,int other,int tag,bool sending) {
            if(!n) return;
            pending.emplace_back();
            int rc=sending?MPI_Isend(p,n,MPI_BYTE,other,tag,comm,&pending.back())
                          :MPI_Irecv(p,n,MPI_BYTE,other,tag,comm,&pending.back());
            netgen_mpi_check(comm,rc,"halo/post");
        };
        auto drain=[&] {
            if(!pending.empty()) netgen_mpi_check(comm,MPI_Waitall(int(pending.size()),pending.data(),
                                      MPI_STATUSES_IGNORE),"halo/finish");
            pending.clear();
        };
        {
            scaling::StageScope phase("halo_neighbor_counts","communication");
            for(int p:peers) {
                send[p]={bytes(out[p].cells.size(),sizeof(Cell)),bytes(out[p].outside.size(),sizeof(Point))};
                post(recv[p].data(),2*sizeof(int),p,30001,false);
                post(send[p].data(),2*sizeof(int),p,30001,true);
            }
            drain();
            prof.add_communication("halo_neighbor_counts",peers.size(),peers.size(),
                                   peers.size()*2*sizeof(int),peers.size()*2*sizeof(int));
        }
        std::uint64_t tx=0,rx=0,ns=0,nr=0,sent=0,received=0,external=0;
        {
            scaling::StageScope phase("volume_payload_exchange","communication");
            for(int p:peers) {
                in[p].cells.resize(recv[p][0]/sizeof(Cell));
                in[p].outside.resize(recv[p][1]/sizeof(Point));
                post(in[p].cells.data(),recv[p][0],p,30002,false);
                post(in[p].outside.data(),recv[p][1],p,30003,false);
                post(out[p].cells.data(),send[p][0],p,30002,true);
                post(out[p].outside.data(),send[p][1],p,30003,true);
                for(int j=0;j<2;++j) {
                    tx+=send[p][j];rx+=recv[p][j];ns+=send[p][j]>0;nr+=recv[p][j]>0;
                }
                sent+=out[p].cells.size();received+=in[p].cells.size();external+=out[p].outside.size();
            }
            drain();
        }
        prof.add_communication("volume_payload_exchange",ns,nr,tx,rx);
        prof.set_metric("volume_send_items",sent);
        prof.set_metric("volume_receive_items",received);
        prof.set_metric("halo_outside_points",external);
        prof.set_metric("halo_payload_bytes",tx);
    }
public:
    Projection projection;
    std::vector<VEindex> ids;
    Plan(int variant,MPI_Comm c,int rank,int size,bool audit)
        :mode(variant),me(rank),ranks(size),comm(c),warmup(audit),counts(2*size) {}
    Projection *project() {return mode>=2?&projection:nullptr;}
    void start(GlobalCount nv,int ne) {
        local[0]=nv;local[1]=ne;
        {
            scaling::StageScope phase("halo_prefix","communication");
            netgen_mpi_check(comm,MPI_Iallgather(local,2,MPI_INT64_T,counts.data(),2,MPI_INT64_T,
                                                 comm,&request),"halo/start_prefix");
            prof.add_communication("halo_prefix",1,1,2*(ranks-1)*sizeof(GlobalCount),2*(ranks-1)*sizeof(GlobalCount));
        }
        if(mode!=3) prefix();
    }

    // This path needs only owner-relative point references from the vertex
    // exchange. No global prefix is read until every imported cell has a lid.
    void route(nglib::Ng_Mesh *mesh,const Adjacency& adjacent,GlobalId *gid,GlobalId *volume) {
        const int np=nglib::Ng_GetNP(mesh),ne=nglib::Ng_GetNE(mesh);
        std::vector<Packet> out(ranks),in(ranks);
        std::vector<int> peers;
        {
            scaling::StageScope phase("volume_exchange_pack","compute");
            std::vector<const std::list<int>*> links(std::size_t(np)+1);
            std::vector<unsigned char> seen(ranks);
            for(const auto &a:adjacent) {
                links[a.first]=&a.second;
                for(int p:a.second) seen[p]=1;
            }
            if(warmup) {
                std::vector<unsigned char> incoming(ranks);
                netgen_mpi_check(comm,MPI_Alltoall(seen.data(),1,MPI_UNSIGNED_CHAR,incoming.data(),1,
                                                   MPI_UNSIGNED_CHAR,comm),"halo/check_neighbors");
                if(incoming!=seen) throw std::runtime_error("asymmetric shared-point neighborhood");
            }
            for(int p=0;p<ranks;++p) if(seen[p]) peers.push_back(p);
            std::vector<std::unordered_set<int>> sent(ranks);
            std::vector<int> touched;
            std::vector<unsigned> mask(ranks);
            auto emit=[&](int slot) {
                int v[4],domain;
                if(nglib::Ng_GetTetrahedronConnectivity(mesh,slot,v,domain)!=nglib::NG_OK ||
                   !mesh_audit::valid_indices(v,4,np))
                    mesh_audit::reject(comm,"halo_cell",slot,v,4,np);
                touched.clear();
                for(int k=0;k<4;++k) if(auto list=links[v[k]]) for(int p:*list) {
                    if(!mask[p]) touched.push_back(p);
                    mask[p]|=1u<<k;
                }
                for(int p:touched) {
                    const unsigned absent=15u^mask[p];mask[p]=0;
                    if(absent&(absent-1)) continue; // at least two unshared vertices
                    out[p].cells.push_back({{gid[v[0]],gid[v[1]],gid[v[2]],gid[v[3]]},slot,domain});
                    if(absent) {
                        const int opposite=v[__builtin_ctz(absent)];
                        if(sent[p].insert(opposite).second) {
                            Point pt{gid[opposite],{}};
                            nglib::Ng_GetPoint(mesh,opposite,pt.xyz);
                            out[p].outside.push_back(pt);
                        }
                    }
                }
            };
            if(mode==1 || !projection.parents) {
                for(int i=1;i<=ne;++i) emit(i);
                prof.set_metric("halo_candidates",ne);
            } else {
                for(int i:projection.first) emit(i);
                for(int i:projection.rest) emit(i);
                prof.set_metric("halo_candidates",projection.first.size()+projection.rest.size());
            }
        }
        exchange(peers,out,in);
        {
            scaling::StageScope phase("halo_decode","compute");
            std::unordered_map<GlobalId,int> lid;
            lid.reserve(adjacent.size());
            for(const auto &a:adjacent) lid.emplace(gid[a.first],a.first);
            std::size_t total=0;
            for(int p:peers) total+=in[p].cells.size();
            require_local_mesh_capacity(ne+GlobalCount(total),comm);
            imported.reserve(total);
            for(int p:peers) {
                std::unordered_map<GlobalId,const Point*> outside;
                outside.reserve(in[p].outside.size());
                for(const auto &pt:in[p].outside) outside.emplace(pt.ref,&pt);
                for(const auto &cell:in[p].cells) {
                    Imported el{key(p,cell.slot),{},cell.domain};
                    for(int j=0;j<4;++j) {
                        const auto ref=cell.vertex[j];
                        auto it=lid.find(ref);
                        if(it==lid.end()) {
                            // One remote point may be offered by several neighbors.
                            // Preserve the first writer in ascending source order.
                            points.push_back(*outside.at(ref));
                            require_local_mesh_capacity(np+GlobalCount(points.size()),comm);
                            it=lid.emplace(ref,np+int(points.size())).first;
                        }
                        el.vertex[j]=it->second;
                    }
                    imported.push_back(el);
                }
            }
        }
        if(mode==3) prefix();
        {
            scaling::StageScope phase("halo_bind","compute");
            for(int i=1;i<=np;++i) gid[i]=bind_id(gid[i],vertices);
            for(int i=1;i<=ne;++i) volume[i]=elements[me]+i;
        }
    }

    GlobalId *install(nglib::Ng_Mesh *mesh,GlobalId *old,const GlobalId *volume) {
        scaling::StageScope phase("volume_exchange_unpack","compute");
        const int np=nglib::Ng_GetNP(mesh),ne=nglib::Ng_GetNE(mesh);
        auto *result=static_cast<GlobalId*>(std::realloc(old,(np+1+points.size())*sizeof(GlobalId)));
        if(!result) throw std::bad_alloc();
        for(auto &pt:points) {
            int i=0;
            nglib::Ng_AddPoint(mesh,pt.xyz,i);
            result[i]=bind_id(pt.ref,vertices);
        }
        ids.reserve(ne+imported.size());
        for(int i=1;i<=ne;++i) ids.push_back({volume[i],0});
        for(auto &el:imported) {
            nglib::Ng_AddVolumeElement(mesh,nglib::NG_TET,el.vertex,el.domain);
            ids.push_back({bind_id(el.ref,elements),1});
        }
        std::vector<Imported>().swap(imported);
        std::vector<Point>().swap(points);
        projection=Projection{};
        return result;
    }
};

// Warmups only. Include the original owned prefix and the actual appended
// ghost suffix, in order. This covers point IDs, coordinates, domain, cell
// orientation, ownership flags and local/global numbering, not just counts.
struct NumberedMesh : mesh_audit::NgAccess {
    mutable std::uint64_t domains=14695981039346656037ULL;
    explicit NumberedMesh(nglib::Ng_Mesh *m):mesh_audit::NgAccess{m} {}
    bool tetrahedron(int slot,int *v) const {
        int domain=0;
        if(nglib::Ng_GetTetrahedronConnectivity(mesh,slot,v,domain)!=nglib::NG_OK) return false;
        domains=mesh_audit::mix(domains,domain);
        return true;
    }
};
template<class Sequence>
void report_order(nglib::Ng_Mesh *mesh,const GlobalId *gid,const Sequence &ids) {
    auto &prof=scaling::Profiler::instance();
    NumberedMesh view(mesh);
    const auto c=mesh_audit::connectivity(view);
    if(c.invalid || c.unsupported || c.elements!=ids.size())
        throw std::runtime_error("invalid mesh after adjacency");
    auto h=mesh_audit::mix(c.index_hash,view.domains);
    for(std::size_t i=1;i<=c.points;++i) h=mesh_audit::mix(h,gid[i]);
    for(const auto &cell:ids) h=mesh_audit::mix(mesh_audit::mix(h,cell.gid),cell.Isin);
    prof.set_metric("halo_xyz_hi",c.point_hash>>32);
    prof.set_metric("halo_xyz_lo",std::uint32_t(c.point_hash));
    prof.set_metric("halo_order_hi",h>>32);
    prof.set_metric("halo_order_lo",std::uint32_t(h));
}
}
