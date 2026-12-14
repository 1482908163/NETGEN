// 运行工程中的原细化与双层细化，使用小型内存容器替代外部几何库。
#include "../3DNgmesher.cpp"
using Point=std::array<double,3>;
using Element=std::array<int,5>;
struct Result {
    std::vector<Point> p;
    std::vector<Element> t;
    std::vector<std::array<int,4>> f;
};
static Result mesh;
static int used;
namespace scaling {
Profiler &Profiler::instance(){static Profiler p; return p;}
void Profiler::set_metric(const std::string&,double){}
void Profiler::add_metric(const std::string &key,double v){
    if(key=="dual_used")used+=int(v);
}
}
namespace nglib {
int Ng_GetNP(Ng_Mesh*){return mesh.p.size();}
int Ng_GetNE(Ng_Mesh*){return mesh.t.size();}
int Ng_GetNSE(Ng_Mesh*){return mesh.f.size();}
void Ng_GetPoint(Ng_Mesh*,int i,double *x){
    const auto &p=mesh.p.at(i-1);std::copy(p.begin(),p.end(),x);
}
void Ng_AddPoint(Ng_Mesh*,double *x,int &i){mesh.p.push_back({x[0],x[1],x[2]});i=mesh.p.size();}
void ClearSurfaceElements(Ng_Mesh*){mesh.f.clear();}
void Ng_AddSurfaceElementwithIndex(Ng_Mesh*,Ng_Surface_Element_Type,int *x,int d){
    mesh.f.push_back({x[0],x[1],x[2],d});
}
Ng_Result Ng_GetTetrahedronConnectivity(Ng_Mesh*,int i,int *v,int &domain){
    auto &a=mesh.t.at(i-1);std::copy_n(a.begin(),4,v);domain=a[4];return NG_OK;
}
void My_Ng_SetVolumeElement(Ng_Mesh*,int i,int *v,int d){mesh.t.at(i-1)={v[0],v[1],v[2],v[3],d};}
void Ng_AddVolumeElement(Ng_Mesh*,Ng_Volume_Element_Type,int *v,int d){
    mesh.t.push_back({v[0],v[1],v[2],v[3],d});
}
Ng_Result Ng_PrepareRefinedTets(Ng_Mesh*,int){std::abort();}
Ng_Result Ng_WriteRefinedTets(Ng_Mesh*,int,int,int,const int*){std::abort();}
}
Result run(int levels,int mode,bool hash){
    mesh.p={{0.,0.,0.},{1.,0.,0.},{0.,1.,0.},{0.,0.,1.},{0.,0.,-1.}};
    mesh.t={{1,2,3,4,7},{1,3,2,5,8}};
    mesh.f={{2,3,4,1},{4,1,2,2},{1,4,3,3},{2,5,3,4},{1,2,5,5},{1,5,3,6}};
    used=0;
    std::list<xdFace> faces;
    std::map<Barycentric,int,CompBarycentric> bary;
    std::map<IntPair,int,IntPairCompare> edges;
    for(auto &f:mesh.f){
        xdFace x{};
        x.geoboundary=f[3];
        for(int j=0;j<3;++j){
            x.lsvrtx[j]=f[j];
            x.barycv[j]=InitBarycv(f[j],1<<levels);
            bary[x.barycv[j]]=f[j];
        }
        faces.push_back(x);
    }
    mesh_dual::State s;
    s.check=mode==2;
    mesh_refine::EdgeIndex index;
    for(int r=1;r<=levels;++r){
        s.final=r==levels;
        Refineforvol(nullptr,0,faces,bary,edges,hash?1:0,hash?&index:nullptr,0,nullptr,nullptr,
            mode && levels>=2 && r>=levels-1 ? &s:nullptr);
    }
    if(used!=int(mode&&levels>=2))throw std::runtime_error("unexpected fallback");
    return mesh;
}
int main(int argc,char **argv){
    MPI_Init(&argc,&argv);
    for(int L=1;L<=5;++L){
        auto a=run(L,0,false);
        for(int mode:{1,2})for(bool hash:{false,true}){
            auto b=run(L,mode,hash);
            if(a.p!=b.p||a.t!=b.t||a.f!=b.f)throw std::runtime_error("mesh order changed");
        }
    }
    std::cout<<"20 ordered refinement comparisons passed\n";
    MPI_Finalize();
}
