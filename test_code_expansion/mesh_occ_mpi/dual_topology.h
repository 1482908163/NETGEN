#pragma once
// 原程序点号从一开始，体槽从零开始。
#include <array>
#include <cstdint>
#include <vector>
#include <map>
#include <tuple>
#include <string>
#include <cstdlib>
#include <algorithm>
#include <limits>
#include <stdexcept>
#include <utility>
namespace mesh_dual {
using u64=std::uint64_t;
using Id=std::uint32_t;
using Edge=std::array<Id,2>;
using Face=std::array<Id,3>;
using Tet=std::array<Id,4>;
using Ten=std::array<Id,10>;
constexpr int edge[6][2]={{0,1},{0,2},{0,3},{1,2},{1,3},{2,3}};
constexpr int tc[8][4]={{0,4,5,6},{4,1,7,8},{5,7,2,9},{6,8,9,3},
                         {4,5,6,8},{4,5,8,7},{5,6,8,9},{5,7,9,8}};
constexpr int fc[4][3]={{0,3,5},{1,4,3},{2,5,4},{3,4,5}};
inline u64 key(Id x,Id y) {
    if(!x||!y||x==y) throw std::invalid_argument("invalid edge");
    return (u64(std::min(x,y))<<32)|std::max(x,y);
}
template<class T> inline T sorted(T a) {std::sort(a.begin(),a.end());return a;}
inline Tet child(const Ten &a,unsigned j) {
    return {a[tc[j][0]],a[tc[j][1]],a[tc[j][2]],a[tc[j][3]]};
}
inline Face face(const Tet &t,int omit) {
    Face f{};int l=0;for(int k=0;k<4;++k)if(k!=omit) f[l++]=t[k];
    return f;
}
}
namespace mesh_dual {
struct Win {u64 p=0;unsigned bit=0;bool set=false;};
inline bool less(Win a,Win b){
    return std::make_tuple(a.bit>=6,a.p,a.bit)<std::make_tuple(b.bit>=6,b.p,b.bit);
}
inline u64 label(const Ten &a,int b){
    if(b==24)return key(a[5],a[8]);
    int j=b/6,e=b%6;return key(a[tc[j][edge[e][0]]],a[tc[j][edge[e][1]]]);
}
// 子单元的任意一条边 → 本祖单元的 25 个候选位置之一。
struct LocalTable {
    unsigned index[8][6]{};
    LocalTable(){
        Ten x{1,2,3,4,5,6,7,8,9,10};
        std::map<u64,unsigned> m;
        for(unsigned b=0;b<25;++b)m[label(x,b)]=b;
        if(m.size()!=25)throw std::logic_error("bad template");
        for(int j=0;j<8;++j)for(int e=0;e<6;++e)
            index[j][e]=m.at(key(x[tc[j][edge[e][0]]],x[tc[j][edge[e][1]]]));
    }
};
inline unsigned count(unsigned b){return __builtin_popcount(b);}
// 双层核心。输入为祖四面体 4 个原点和 6 个中点。上一轮体内中点号连续。
// 常驻数据按祖单元和上轮的内部边分配。构建临时表仅用于寻找同一祖面另一侧。
// 验证调用由调用者负责排除已在表面编号的键。
struct Compact {
    static constexpr Id none=~Id(0);
    const std::vector<Ten>&g;
    std::vector<std::array<Id,4>> peer;
    std::vector<std::array<Id,2>> half;
    std::vector<Id> masks;
    std::vector<std::array<u64,2>> base;
    Id first;
    u64 nnew=0;
    static constexpr int edge_no(int u,int v) {
        for(int e=0;e<6;++e)if((edge[e][0]==u&&edge[e][1]==v)||(edge[e][0]==v&&edge[e][1]==u))return e;
        return -1;
    }
    static int pos(const Ten&a,Id v) {
        for(int i=0;i<4;++i)if(a[i]==v)return i;
        throw std::logic_error("face mismatch");
    }
    static Id pack(Win w) {return Id((w.p<<5)|w.bit);}
    static Win unpack(Id code){return {code>>5,code&31u,true};}
    Win other(Id i,unsigned b)const{
        const int j=b/6,k=edge[b%6][0],l=edge[b%6][1];
        const Id p=peer[i][6-j-k-l];
        if(p==none) return {i,b,true};
        int anchor=pos(g[p],g[i][j]);
        int e=edge_no(pos(g[p],g[i][k]),pos(g[p],g[i][l]));
        if(e<0)throw std::logic_error("edge mismatch");
        return {p,unsigned(6*anchor+e),true};
    }
    static bool ishalf(unsigned b) {
        return b/6==unsigned(edge[b%6][0])||b/6==unsigned(edge[b%6][1]);
    }
    Id cell(Id i,unsigned b)const{
        auto &a=g[i];int k=edge[b%6][0],l=edge[b%6][1];
        Id mid=a[4+b%6];if(mid<first)throw std::logic_error("unexpected non-surface edge");
        return 2*(mid-first)+Id(a[b/6]>a[b/6==unsigned(k)?l:k]);
    }
    template<class Sections> Compact(Sections sections,const std::vector<Ten>& macro,u64 next,Id first_inside,Id num_inside)
      :g(macro),peer(g.size(),{none,none,none,none}),first(first_inside) {
        if(g.size()>(u64(1)<<27)||num_inside>=Id(1)<<31)throw std::overflow_error("need larger address");
        {
            // 平铺的祖面记录排序。已知相邻关系时可复用，省去这一步。
            struct Row {Face f;Id token;};
            static_assert(sizeof(Row)==16);
            std::vector<Row> table(4*g.size());
            for(Id i=0;i<g.size();++i)for(Id f=0;f<4;++f) {
                const auto &a=g[i];Id token=4*i+f;
                table[token]={sorted(face({a[0],a[1],a[2],a[3]},f)),token};
            }
            std::sort(table.begin(),table.end(),[](const Row&a,const Row&b){return a.f<b.f;});
            for(std::size_t k=1;k<table.size();++k)if(table[k-1].f==table[k].f){
                Id a=table[k-1].token,b=table[k].token;
                if(peer[a/4][a%4]!=none)throw std::logic_error("nonmanifold face");
                peer[a/4][a%4]=b/4;peer[b/4][b%4]=a/4;
            }
        }
        masks.resize(g.size());base.resize(g.size());half.resize(num_inside,{none,none});
        // 两个任务只读祖网格，分别写半边表和面标记，合并前必须完成。
        sections([&]{
            for(Id i=0;i<g.size();++i) for(unsigned b=0;b<24;++b){
                if(!ishalf(b)||surface(i,b))continue;
                auto idx=cell(i,b);
                Id &token=half.at(idx/2)[idx%2];
                Win w{i,b,true};
                if(token==none||less(w,unpack(token)))token=pack(w);
            }
        },[&]{
            for(Id i=0;i<g.size();++i){
                Id m=1u<<24;
                for(unsigned b=0;b<24;++b)
                    if(!ishalf(b)&&!surface(i,b)&&!less(other(i,b),Win{i,b,true}))
                        m|=1u<<b;
                masks[i]=m;
            }
        });
        for(const auto &c:half)for(Id u:c)if(u!=none)masks[u>>5]|=1u<<(u&31u);
        u64 cur=next;
        for(Id i=0;i<g.size();++i){base[i][0]=cur;cur+=count(masks[i]&63u);}
        for(Id i=0;i<g.size();++i){base[i][1]=cur;cur+=count(masks[i]>>6);}
        nnew=cur-next;
    }
    // 前提为表面含有全部且仅含单侧祖面，体内新增点号连续且没有旧边别名。
    bool surface(Id i,unsigned b)const {
        if(b==24)return false;
        if(ishalf(b))return g[i][4+b%6]<first;
        return peer[i][6-b/6-edge[b%6][0]-edge[b%6][1]]==none;
    }
    // 非首访时，半边直接从上轮中点找，面内边只需跳一次。
    u64 id(Id i,unsigned b)const {
        Win w{i,b,true};
        if(!(masks[i]&(1u<<b))) {
            if(b==24)throw std::logic_error("known diagonal");
            if(ishalf(b)){
                auto idx=cell(i,b);Id token=half.at(idx/2)[idx%2];
                if(token==none)throw std::logic_error("no half owner");
                w=unpack(token);
            }else w=other(i,b);
        }
        auto mask=masks.at(w.p);unsigned group=w.bit>=6;
        if(!(mask&(1u<<w.bit)))throw std::logic_error("invalid owner");
        return base[w.p][group]+count((mask&((1u<<w.bit)-1))>>(group*6));
    }
    u64 array_bytes()const{
        return g.size()*sizeof(Ten)+peer.size()*sizeof(peer[0])+half.size()*sizeof(half[0])
              +masks.size()*sizeof(masks[0])+base.size()*sizeof(base[0]);
    }
};
}

namespace mesh_dual {
struct State {
    std::vector<Ten> g;
    Id old_np=0, first=0, inside=0;
    bool final=false, check=false;
    void start(int parents,int before_surface,int after_surface){
        old_np=before_surface;
        first=Id(after_surface)+1;
        g.resize(parents);
    }
};
inline int mode(){
    const char *v=std::getenv("NETGEN_DUAL_REFINE");
    if(!v||!*v||std::string(v)=="0")return 0;
    if(std::string(v)=="1")return 1;
    if(std::string(v)=="check")return 2;
    throw std::runtime_error("NETGEN_DUAL_REFINE must be 0, 1 or check");
}
}
