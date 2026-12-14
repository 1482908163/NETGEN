#include <iostream>
#include <climits>
#include <cmath>
#include "mpi.h"
#include "TopTools_IndexedMapOfShape.hxx"
#include "TopoDS.hxx"
#include "TopoDS_Face.hxx"
#include "TopoDS_Shape.hxx"
#include "GProp_GProps.hxx"
#include "BRepGProp.hxx"
#include "3DNgmesher.h"
#include "refine_edge_index.h"
#include "dual_topology.h"
#include "scaling_profiler.h"
#include "mpi_debug.h"
#include "mesh_mpi_types.h"
#include "research_mesh.h"
#include "task_mesh.h"
#include "node_resources.h"
#include "distributed_search.h"
#include "volume_audit.h"
#include <memory>
#include <sys/stat.h>
#include <sys/types.h>
#include <cstdlib>
#include <sstream>

using namespace std;

namespace nglib {
#include <nglib.h>
}
#include "ng_mesh_audit.h"
#include "halo_projection.h"
#include "createElmerOutput.h"

//打印帮助信息
void print_help() {
    cerr << "参数输入帮助" << endl <<
         "-o : 输出文件目录 默认为./output" << endl <<
         "-i : 输入文件目录 默认为/work/home/moussa/wholewall3.stp" << endl <<
         "-l --levels : 细化等级 默认为0" << endl <<
         "-r --refine : 细化次数 默认为0" << endl <<
         "-maxh : 网格最大值 默认为1000.0" << endl <<
         "-minh : 网格最小值 默认为10.0" << endl <<
         "-v : 保存细化文件" << endl <<
         "-adj : 通信" << endl <<
         "--algorithm <baseline|balance|sparse|combined> : 原算法/均衡/稀疏/组合" << endl <<
         "--kernel-threads / --kernel-scheduler : 内核线程数 / static/cavity/repair/frontier/node_original/node_native/node_scoped/node_fixed/node_lend/node_guarded/node_model/node_tail/node_budget/node_priority/node_reserved/node_elastic/node_stage/node_reclaim/node_selective/node_once/node_phaseaware/node_rules_fixed/node_rules_elastic内核策略" << endl <<
         "--communication-only : 仅通信对照，不创建任务、不计算均衡模型" << endl <<
         "工程基准及固定核对照：node_engineered / node_recovery_fixed / node_rules_recovery_fixed" << endl <<
         "生成内部修复策略：node_rules_recovery / node_rules_recovery_online / node_rules_recovery_front / node_rules_recovery_topology / node_rules_recovery_shared" << endl <<
         "联合搜索策略：node_search_local / node_search_idle / node_search_remote / node_search_online / node_search_full / node_search_elastic" << endl <<
         "--balance-sweeps <整数> : 分区修正轮数，默认4" << endl <<
         "--cut-growth <比例> : 允许新增切分面比例，默认0.05" << endl <<
         "--cost-weights <a,b,c,d> : 四阶段代价权重，默认1,1,1,1" << endl <<
         "--phase-model <文件> : 冻结的分阶段耗时模型，由统一脚本提供" << endl <<
         "--resource-model / --rank-capacities : 几何与当前节点能力模型，由统一入口提供" << endl <<
         "--min-gain-seconds / --min-gain-fraction : 预计最大耗时下降门槛" << endl <<
         "--closure-growth <比例> : 最终依赖闭包增长预算，默认0" << endl <<
         "--partition-seed <整数> : METIS 分区种子，-1保留库默认" << endl <<
         "--partition-variant <metis_seed|cell_order_v1> : 库种子/可复现粗单元重排" << endl <<
         "--rank-shift <整数> : 逻辑分区到物理进程的循环映射，由统一脚本提供" << endl <<
         "--mesh-tasks / --task-cut-growth : 固定封闭子域任务数 / 跨节点面增长预算" << endl <<
         "--partition-reference <文件> : 核对预检粗单元归属，由统一脚本提供" << endl <<
         "--preflight-parts / --preflight-seeds / --preflight-dir : 仅分区预检，由统一脚本提供" << endl <<
         "--search-seconds <秒> : v3 候选搜索时间预算，默认0.35" << endl <<
         "--verify-faces : 与全收集核对；独立正确性检查或自然质量预热" << endl <<
         "--profile-natural : 采集自然运行时间，关闭诊断用前置屏障" << endl <<
         "--profile : 开启强扩展指标采集" << endl <<
         "--validate-volume : 仅预热轮全量体网格质量与拓扑检查" << endl <<
         "--profile-core-only : 跳过普通网格结果写出和质量评价，仅测试核心算法" << endl <<
         "--profile-dir <目录> : 分析结果根目录，默认 <输出目录>/strong_scaling_results" << endl <<
         "--profile-experiment <名称> : 实验名称" << endl <<
         "--profile-repeat <编号> : 重复实验编号" << endl <<
         "-h --help : 参数输入帮助" << endl;
}

int main(int argc, char **argv) {

    using namespace nglib;

    int id; //进程号
    int p = 1;  //进程总数
    int mpi_thread_support=0;
    MPI_Init_thread(&argc,&argv,MPI_THREAD_FUNNELED,&mpi_thread_support);
    if(mpi_thread_support<MPI_THREAD_FUNNELED) MPI_Abort(MPI_COMM_WORLD,87);
    MPI_Comm_rank(MPI_COMM_WORLD, &id); //获取进程号
    MPI_Comm_size(MPI_COMM_WORLD, &p);  //获取进程总数

    // if(id == 0) cout << "MPI:" << p << endl;


    Ng_Init();

    Ng_Mesh *occ_mesh;

//Parameters
    string OUTPUT_PATH = "./output/";
    string INPUT_PATH = "/work/home/moussa/wholewall3.stp";
    bool save_vol = false;
    bool isComputeAdj = false;
    int numlevels = 0;
    int numrefine = 0;
    double maxh = 1000.0,minh = 10.0;
    bool profile_enabled = false;
    bool profile_split = true;
    bool profile_core_only = false;
    bool validate_volume = false;
    string profile_dir;
    string profile_experiment = "strong_scaling";
    int profile_repeat = 1;
//

    if(argc <= 1) {
        print_help();
        MPI_Finalize();
        return 1;
    }

    for(int i = 1; i < argc; i++) {
        if(!strcmp(argv[i],"-o")) {
            if(argv[i+1] != NULL) OUTPUT_PATH = argv[i+1];
            else {
                print_help();
                MPI_Finalize();
                return 1;
            }
        }
        else if(!strcmp(argv[i],"-i")) {
            if(argv[i+1] != NULL) INPUT_PATH = argv[i+1];
            else {
                print_help();
                MPI_Finalize();
                return 1;
            }
        }
        else if(!strcmp(argv[i],"-l") || !strcmp(argv[i],"--levels")) {
            if(argv[i+1] != NULL) numlevels = atoi(argv[i+1]);
            else {
                print_help();
                MPI_Finalize();
                return 1;
            }
        }
        else if(!strcmp(argv[i],"-r") || !strcmp(argv[i],"--refine")) {
            if(argv[i+1] != NULL) {
                numrefine = atoi(argv[i+1]);
            }
            else {
                print_help();
                MPI_Finalize();
                return 1;
            }
        }
        else if(!strcmp(argv[i],"--maxh")) {
            if(argv[i+1] != NULL) maxh = atof(argv[i+1]);
            else {
                print_help();
                MPI_Finalize();
                return 1;
            }
        }
        else if(!strcmp(argv[i],"--minh")) {
            if(argv[i+1] != NULL) minh = atof(argv[i+1]);
            else {
                print_help();
                MPI_Finalize();
                return 1;
            }
        }
        else if(!strcmp(argv[i],"-h") || !strcmp(argv[i],"--help")) {
            print_help();
            MPI_Finalize();
            return 1;
        }
        else if(!strcmp(argv[i],"-v")) {
            save_vol = true;
        }
        else if(!strcmp(argv[i],"-adj")) {
            isComputeAdj = true;

        }
        else if(!strcmp(argv[i],"--profile")) {
            profile_enabled = true;
        }
        else if(!strcmp(argv[i],"--profile-natural")) {
            profile_enabled = true; profile_split = false;
        }
        else if(!strcmp(argv[i],"--communication-only")) {
            mesh_research::options().communication_only = true;
        }
        else if(!strcmp(argv[i],"--validate-volume")) {
            validate_volume = true;
        }
        else if(!strcmp(argv[i],"--verify-faces")) {
            mesh_research::options().verify_faces = true;
        }
        else if(!strcmp(argv[i],"--kernel-threads") || !strcmp(argv[i],"--kernel-scheduler") ||
                !strcmp(argv[i],"--algorithm") || !strcmp(argv[i],"--balance-sweeps") ||
                !strcmp(argv[i],"--cut-growth") || !strcmp(argv[i],"--cost-weights") ||
                !strcmp(argv[i],"--resource-model") || !strcmp(argv[i],"--rank-capacities") ||
                !strcmp(argv[i],"--phase-model") || !strcmp(argv[i],"--min-gain-seconds") ||
                !strcmp(argv[i],"--min-gain-fraction") || !strcmp(argv[i],"--closure-growth") ||
                !strcmp(argv[i],"--partition-seed") || !strcmp(argv[i],"--search-seconds") ||
                !strcmp(argv[i],"--partition-variant") || !strcmp(argv[i],"--rank-shift") ||
                !strcmp(argv[i],"--partition-reference") || !strcmp(argv[i],"--preflight-parts") ||
                !strcmp(argv[i],"--preflight-seeds") || !strcmp(argv[i],"--preflight-dir") ||
                !strcmp(argv[i],"--mesh-tasks") || !strcmp(argv[i],"--task-cut-growth")) {
            const std::string option=argv[i];
            if(i+1>=argc) { if(id==0) print_help(); MPI_Abort(MPI_COMM_WORLD,2); }
            const std::string value=argv[++i];
            try {
                auto &research=mesh_research::options();
                std::size_t consumed=0;
                if(option=="--kernel-threads") {
                    research.kernel_threads=std::stoi(value,&consumed);
                    if(consumed!=value.size() || research.kernel_threads<0)
                        throw std::runtime_error("invalid kernel thread count");
                }
                else if(option=="--kernel-scheduler") research.kernel_scheduler=value;
                else if(option=="--algorithm") research.algorithm=value;
                else if(option=="--mesh-tasks") {
                    research.mesh_tasks=std::stoi(value,&consumed);
                    if(consumed!=value.size() || research.mesh_tasks<0)throw std::runtime_error("invalid task count");
                }
                else if(option=="--task-cut-growth") {
                    research.task_cut_growth=std::stod(value,&consumed);
                    if(consumed!=value.size() || !std::isfinite(research.task_cut_growth) || research.task_cut_growth<0 || research.task_cut_growth>1)
                        throw std::runtime_error("task cut growth must be in [0,1]");
                }
                else if(option=="--phase-model") research.model_path=value;
                else if(option=="--resource-model") research.resource_path=value;
                else if(option=="--rank-capacities") research.capacity_path=value;
                else if(option=="--partition-variant") research.partition_variant=value;
                else if(option=="--partition-reference") research.reference_path=value;
                else if(option=="--preflight-dir") research.preflight_dir=value;
                else if(option=="--rank-shift" || option=="--preflight-parts") {
                    const int n=std::stoi(value,&consumed);
                    if(consumed!=value.size() || n<0) throw std::runtime_error("invalid placement/preflight count");
                    if(option=="--rank-shift") research.rank_shift=n;
                    else research.preflight_parts=n;
                }
                else if(option=="--preflight-seeds") {
                    std::string list=value;std::replace(list.begin(),list.end(),',',' ');
                    std::istringstream in(list);std::string field;std::set<int> seen;
                    while(in>>field) {
                        const int seed=std::stoi(field,&consumed);
                        if(consumed!=field.size() || seed< -1 || !seen.insert(seed).second)
                            throw std::runtime_error("invalid preflight seeds");
                        research.preflight_seeds.push_back(seed);
                    }
                }
                else if(option=="--partition-seed") {
                    research.partition_seed=std::stoi(value,&consumed);
                    if(consumed!=value.size() || research.partition_seed< -1)
                        throw std::runtime_error("invalid partition seed");
                }
                else if(option=="--min-gain-seconds" || option=="--min-gain-fraction" || option=="--closure-growth" || option=="--search-seconds") {
                    const double v=std::stod(value,&consumed);
                    if(consumed!=value.size() || !std::isfinite(v) || v<0)
                        throw std::runtime_error("invalid selection budget");
                    if(option=="--min-gain-seconds") research.cost.min_gain_seconds=v;
                    else if(option=="--min-gain-fraction") research.cost.min_gain_fraction=v;
                    else if(option=="--search-seconds") research.cost.search_seconds=v;
                    else research.cost.closure_growth=v;
                }
                else if(option=="--balance-sweeps") {
                    research.cost.sweeps=std::stoi(value,&consumed);
                    if(consumed!=value.size()) throw std::runtime_error("invalid sweeps");
                } else if(option=="--cut-growth") {
                    research.cost.cut_growth=std::stod(value,&consumed);
                    if(consumed!=value.size()) throw std::runtime_error("invalid cut growth");
                } else {
                    std::istringstream in(value);std::string field;
                    for(int k=0;k<4;++k) {
                        if(!std::getline(in,field,','))throw std::runtime_error("need four cost weights");
                        research.cost.weights[k]=std::stod(field,&consumed);
                        if(consumed!=field.size())throw std::runtime_error("invalid cost weight");
                    }
                    if(std::getline(in,field,','))throw std::runtime_error("too many cost weights");
                }
            } catch(const std::exception &e) {
                if(id==0) std::cerr<<e.what()<<std::endl;
                MPI_Abort(MPI_COMM_WORLD,2);
            }
        }
        else if(!strcmp(argv[i],"--profile-core-only")) {
            profile_enabled = true;
            profile_core_only = true;
        }
        else if(!strcmp(argv[i],"--profile-dir")) {
            profile_enabled = true;
            if(i + 1 < argc) profile_dir = argv[++i];
            else {
                print_help();
                MPI_Finalize();
                return 1;
            }
        }
        else if(!strcmp(argv[i],"--profile-experiment")) {
            profile_enabled = true;
            if(i + 1 < argc) profile_experiment = argv[++i];
            else {
                print_help();
                MPI_Finalize();
                return 1;
            }
        }
        else if(!strcmp(argv[i],"--profile-repeat")) {
            profile_enabled = true;
            if(i + 1 < argc) profile_repeat = atoi(argv[++i]);
            else {
                print_help();
                MPI_Finalize();
                return 1;
            }
        }
    }

    auto &research = mesh_research::options();
    const std::string requested_scheduler=research.kernel_scheduler;
    const char *rule_profile=std::getenv("RULE_SEARCH_EXPERIMENT");
    int rule_search_mode=rule_profile && std::string(rule_profile)=="1"?0:-1;
    const bool adaptive_search=requested_scheduler=="node_search_local" || requested_scheduler=="node_search_idle" || requested_scheduler=="node_search_remote" ||
                               requested_scheduler=="node_search_online" || requested_scheduler=="node_search_full" || requested_scheduler=="node_search_elastic";
    const bool remote_search=requested_scheduler=="node_search_idle" || requested_scheduler=="node_search_remote" || requested_scheduler=="node_search_full";
    const bool smoothing_stream=requested_scheduler=="node_rules_recovery_dag_stream";
    const bool smoothing_compact=requested_scheduler=="node_rules_recovery_dag_compact" || smoothing_stream;
    const bool smoothing_dag=requested_scheduler=="node_rules_recovery_dag" || smoothing_compact;
    const int smoothing_mode=smoothing_stream?(profile_repeat<=0?6:5):smoothing_compact?(profile_repeat<=0?4:3):smoothing_dag?(profile_repeat<=0?2:1):0;
    const int mapping_mode=requested_scheduler=="node_mapping_tasks"?1:
        requested_scheduler=="node_mapping_joint"?2:requested_scheduler=="node_mapping_capacity"?3:0;
    const int halo_mode=requested_scheduler=="node_halo_scan"?1:requested_scheduler=="node_halo_project"?2:
        (requested_scheduler=="node_halo_stream" || requested_scheduler=="node_engineered_halo")?3:0;
    const bool halo_study=halo_mode || (std::getenv("HALO_EXPERIMENT") && std::string(std::getenv("HALO_EXPERIMENT"))=="1");
    const bool match_output=validate_volume && halo_study && (halo_mode || requested_scheduler=="node_engineered_pipeline");
    const int refine_pipeline=requested_scheduler=="node_engineered_halo"?4:halo_mode?3:
        requested_scheduler=="node_refine_serial"?1:
        requested_scheduler=="node_refine_tail"?2:requested_scheduler=="node_refine_overlap"?3:
        requested_scheduler=="node_engineered_pipeline"?4:requested_scheduler=="node_refine_flat"?5:0;
    const bool hash_engineered=requested_scheduler=="node_engineered_refine_hash" || refine_pipeline==4;
    const bool hash_quiet=requested_scheduler=="node_rules_recovery_refine_hash" || mapping_mode ||
        (refine_pipeline>0 && refine_pipeline!=4);
    const bool refine_hash=hash_engineered || hash_quiet;
    const bool refine_engineered=requested_scheduler=="node_engineered_refine" || hash_engineered;
    const bool refine_quiet=requested_scheduler=="node_rules_recovery_refine" || hash_quiet;
    const int refine_cache_mode=(refine_engineered || refine_quiet)?(profile_repeat<=0?2:1):0;
    const bool environment_band=requested_scheduler=="node_rules_recovery_band";
    const bool open_boundary=requested_scheduler=="node_rules_recovery_open";
    const bool surface_reuse=requested_scheduler=="node_rules_recovery_surface";
    const bool quiet_rules=requested_scheduler=="node_rules_recovery_quiet" || smoothing_dag || surface_reuse || open_boundary || environment_band || refine_quiet;
    const bool shared_rules=requested_scheduler=="node_rules_recovery_shared";
    const bool recovery_topology=requested_scheduler=="node_rules_recovery_topology" || shared_rules || quiet_rules;
    const int recovery_topology_mode=environment_band?(profile_repeat<=0?8:7):open_boundary?(profile_repeat<=0?6:5):surface_reuse?(profile_repeat<=0?4:3):recovery_topology?(profile_repeat<=0?2:1):0;
    const bool front_group=requested_scheduler=="node_rules_recovery_front" || recovery_topology;
    // Both engineering routes use native fixed-core repair/recovery teams.
    // Only the explicit refine route adds the shared volume-edge cache.
    const bool engineered=requested_scheduler=="node_engineered" || refine_engineered;
    const bool recovery_fixed=requested_scheduler=="node_recovery_fixed";
    const bool rules_recovery_fixed=requested_scheduler=="node_rules_recovery_fixed";
    const bool generation_recovery=engineered || recovery_fixed || rules_recovery_fixed || requested_scheduler=="node_rules_recovery" || requested_scheduler=="node_rules_recovery_online" || front_group;
    const int front_group_mode=front_group?(profile_repeat<=0?2:1):0;
    const bool online_borrow=requested_scheduler=="node_search_online" || requested_scheduler=="node_search_full" || requested_scheduler=="node_rules_recovery_online";
    if(adaptive_search) {
        research.kernel_scheduler=online_borrow?"node_online":requested_scheduler=="node_search_elastic"?"node_elastic":"node_fixed";
        rule_search_mode=profile_repeat<=0?4:3;
    }
    if(engineered || recovery_fixed) {
        research.kernel_scheduler=engineered?"node_native":"node_fixed";
        rule_search_mode=0;
    } else if(requested_scheduler=="node_rules_fixed" || requested_scheduler=="node_rules_elastic" || generation_recovery) {
        research.kernel_scheduler=online_borrow?"node_online":(requested_scheduler=="node_rules_fixed" || rules_recovery_fixed)?"node_fixed":"node_elastic";
        // Verify every eligible rule call during quality warmup only. Formal
        // timing executes the same task path without the sequential replay.
        rule_search_mode=profile_repeat<=0?2:1;
    }
    const bool node_cooperative=research.kernel_scheduler=="node_original" || research.kernel_scheduler=="node_native" || research.kernel_scheduler=="node_scoped" ||
        research.kernel_scheduler=="node_fixed" || research.kernel_scheduler=="node_lend" ||
        research.kernel_scheduler=="node_guarded" || research.kernel_scheduler=="node_model" || research.kernel_scheduler=="node_tail" ||
        research.kernel_scheduler=="node_budget" || research.kernel_scheduler=="node_priority" ||
        research.kernel_scheduler=="node_reserved" || research.kernel_scheduler=="node_elastic" ||
        research.kernel_scheduler=="node_stage" || research.kernel_scheduler=="node_reclaim" ||
        research.kernel_scheduler=="node_selective" || research.kernel_scheduler=="node_once" ||
        research.kernel_scheduler=="node_phaseaware" || research.kernel_scheduler=="node_online";
    if((!node_cooperative && research.kernel_scheduler!="static" && research.kernel_scheduler!="cavity" && research.kernel_scheduler!="repair" && research.kernel_scheduler!="frontier") ||
       (research.kernel_threads==0 && research.kernel_scheduler!="static") ||
       (research.kernel_threads>0 && (!research.communication_only || research.mesh_tasks>0))) {
        if(id==0)std::cerr<<"内核实验要求通信基线路径、明确线程数以及 static/cavity 调度。"<<std::endl;
        MPI_Abort(MPI_COMM_WORLD,2);
    }
    if(research.communication_only && (research.balance() || research.mesh_tasks>0 ||
       !research.model_path.empty() || !research.resource_path.empty() || !research.capacity_path.empty() ||
       !research.reference_path.empty() || research.preflight_parts>0 || research.rank_shift!=0)) {
        if(id==0)std::cerr<<"通信基线仅允许 baseline/sparse，不使用任务、模型、预检或进程重映射。"<<std::endl;
        MPI_Abort(MPI_COMM_WORLD,2);
    }
    if(research.mesh_tasks>0 && (p<2 || research.mesh_tasks<p-1 || research.rank_shift!=0 ||
       !research.model_path.empty() || !research.resource_path.empty() || !research.capacity_path.empty() ||
       !research.reference_path.empty() || research.preflight_parts>0)) {
        if(id==0)std::cerr<<"任务调度需至少两进程、足够任务，不使用离线模型和历史分区预检。"<<std::endl;
        MPI_Abort(MPI_COMM_WORLD,2);
    }
    research.cost.levels=numlevels;research.cost.refines=numrefine;
    // Only rank zero evaluates partitions. Load the immutable small model once,
    // before coarse meshing; do not issue thousands of shared-filesystem reads.
    if(id==0 && !research.model_path.empty()) {
        try {
            research.cost.model.read(research.model_path);
            if(research.cost.model.levels!=numlevels || research.cost.model.refines!=numrefine ||
               research.cost.model.held_out_ranks!=p) throw std::runtime_error("phase model configuration mismatch");
        }
        catch(const std::exception &e) {std::cerr<<e.what()<<std::endl;MPI_Abort(MPI_COMM_WORLD,2);}
    }
    if(!research.resource_path.empty()) {
        std::vector<char> hosts;
        if(id==0)hosts.resize(static_cast<std::size_t>(p)*MPI_MAX_PROCESSOR_NAME);
        char host[MPI_MAX_PROCESSOR_NAME]={};int length=0;
        MPI_Get_processor_name(host,&length);
        MPI_Gather(host,MPI_MAX_PROCESSOR_NAME,MPI_CHAR,hosts.data(),MPI_MAX_PROCESSOR_NAME,MPI_CHAR,0,MPI_COMM_WORLD);
        if(id==0)try {
            research.resource.read(research.resource_path);
            if(!research.model_path.empty() || research.resource.ranks!=p ||
               research.resource.levels!=numlevels || research.resource.refines!=numrefine ||
               research.rank_shift%research.resource.rpn)
                throw std::runtime_error("resource model configuration mismatch");
            if(!research.capacity_path.empty()) {
                std::vector<std::string> names;
                for(int i=0;i<p;++i)names.emplace_back(hosts.data()+static_cast<std::size_t>(i)*MPI_MAX_PROCESSOR_NAME);
                research.resource.read_capacities(research.capacity_path,names);
            } else if(research.balance())throw std::runtime_error("node mapping requires current allocation capacities");
        } catch(const std::exception &e) {std::cerr<<e.what()<<std::endl;MPI_Abort(MPI_COMM_WORLD,2);}
    } else if(!research.capacity_path.empty())MPI_Abort(MPI_COMM_WORLD,2);
    if ((research.algorithm!="baseline" && research.algorithm!="balance" &&
         research.algorithm!="sparse" && research.algorithm!="combined") ||
        (research.verify_faces && (!research.sparse() || (profile_enabled && !validate_volume))) ||
        (validate_volume && (!profile_enabled || !profile_core_only || profile_split || profile_repeat!=0 || !research.communication_only || !isComputeAdj || (research.sparse() && !research.verify_faces))) ||
        (research.partition_variant!="metis_seed" && research.partition_variant!="cell_order_v1") ||
        research.rank_shift>=p ||
        (research.preflight_parts>0 && (research.preflight_dir.empty() || research.preflight_seeds.empty())) ||
        numlevels<0 || numrefine<0 || numlevels+numrefine>13 ||
        research.cost.sweeps<0 || !std::isfinite(research.cost.cut_growth) ||
        research.cost.cut_growth<0) {
        if(id==0) std::cerr<<"Invalid algorithm/configuration; face verification requires sparse/combined and profiling OFF or a quality warmup; volume audit requires natural core-only communication warmup repeat 0 with adjacency and sparse face verification. levels+refines must be <=13 (short barycentric coordinates)."<<std::endl;
        MPI_Abort(MPI_COMM_WORLD,2);
    }
    if (profile_dir.empty()) {
        profile_dir = OUTPUT_PATH;
        if (!profile_dir.empty() && profile_dir.back() != '/') profile_dir += '/';
        profile_dir += "strong_scaling_results";
    }

    scaling::ProfileConfig profile_config;
    profile_config.enabled = profile_enabled;
    profile_config.split_collectives = profile_split;
    profile_config.core_only = profile_core_only;
    profile_config.output_root = profile_dir;
    profile_config.experiment = profile_experiment;
    profile_config.repeat = profile_repeat;
    auto &profiler = scaling::Profiler::instance();
    profiler.configure(MPI_COMM_WORLD, profile_config);
    profiler.add_metadata("global_id_bits", "64");
    profiler.add_metadata("local_index_bits", "32");

    std::ostringstream command_line;
    for (int argument = 0; argument < argc; ++argument) {
        if (argument != 0) command_line << ' ';
        command_line << argv[argument];
    }
    profiler.add_metadata("command", command_line.str());
    profiler.add_metadata("input_path", INPUT_PATH);
    profiler.add_metadata("output_path", OUTPUT_PATH);
    profiler.add_metadata("numlevels", std::to_string(numlevels));
    profiler.add_metadata("numrefine", std::to_string(numrefine));
    profiler.add_metadata("maxh", std::to_string(maxh));
    profiler.add_metadata("minh", std::to_string(minh));
    profiler.add_metadata("adjacency_enabled", isComputeAdj ? "true" : "false");
    profiler.add_metadata("save_vol", save_vol ? "true" : "false");
    profiler.add_metadata("profiler_schema_version", "research_1");
    profiler.add_metadata("feature_schema", research.communication_only?"mesh_comm_v1":(research.mesh_tasks>0?"mesh_tasks_v1":"mesh_phase_v3"));
    if(research.kernel_threads>0) {
        profiler.add_metadata("kernel_diagnostics","repair_v2");
        profiler.add_metadata("front_profile","front_profile_v1");
    }
    if(node_cooperative) profiler.add_metadata("node_resources","node_coop_v2");
    if(node_cooperative) profiler.add_metadata("node_timeline","node_timeline_v1");
    if(node_cooperative && research.kernel_scheduler!="node_native" && research.kernel_scheduler!="node_original") profiler.add_metadata("node_stage_metrics","node_stage_metrics_v1");
    if(research.kernel_scheduler=="node_stage" || research.kernel_scheduler=="node_reclaim" ||
        research.kernel_scheduler=="node_selective" || research.kernel_scheduler=="node_once")
        profiler.add_metadata("node_checkpoints","node_stage_v1");
    if(research.kernel_scheduler=="node_selective" || research.kernel_scheduler=="node_once")
        profiler.add_metadata("node_stage_scope",research.kernel_scheduler=="node_once"?"finalopt_once_v1":"finalopt_only_v1");
    if(research.kernel_scheduler=="node_reserved" || research.kernel_scheduler=="node_elastic")
        profiler.add_metadata("node_checkpoints","node_atomic_v1");
    if(research.kernel_scheduler=="node_phaseaware") {
        profiler.add_metadata("node_checkpoints","node_phaseaware_v1");
        profiler.add_metadata("node_work_policy","critical_path_phase6");
        profiler.add_metadata("node_phase_scope","final_optimization_v1");
    }
    if(research.kernel_scheduler=="node_tail") profiler.add_metadata("node_checkpoints","node_tail_v1");
    if(research.kernel_scheduler=="node_budget" || research.kernel_scheduler=="node_priority") {
        profiler.add_metadata("node_checkpoints","node_work_v1");
        profiler.add_metadata("node_work_policy",research.kernel_scheduler=="node_priority"?"remaining_priority":"arrival_gate");
    }
    if(research.kernel_threads>0) profiler.add_metadata("kernel_lifecycle","team_lifecycle_v1");
    profiler.add_metadata("kernel_threads",std::to_string(research.kernel_threads));
    profiler.add_metadata("kernel_scheduler",research.kernel_threads>0?requested_scheduler:"legacy");
    profiler.add_metadata("ordered_mapping_mode",std::to_string(mapping_mode));
    profiler.add_metadata("ordered_mapping_policy",mapping_mode==3?"capacity_control_v1":mapping_mode==2?"window_joint_v2":mapping_mode==1?"selective_validation_v2":"off");
    profiler.add_metadata("mapping_schedule_schema","rule_tail_v2");
    profiler.add_metadata("engineering_baseline_contract",hash_engineered?"fixed_recovery_refine_hash_v1":refine_engineered?"fixed_recovery_refine_v1":engineered?"fixed_recovery_v1":"off");
    if(research.mesh_tasks==0) {
        profiler.add_metadata("volume_refine_profile","bounded_edge_cache_v1");
        profiler.add_metadata("volume_refine_cache_mode",std::to_string(refine_cache_mode));
        profiler.add_metadata("volume_refine_index_profile",refine_pipeline?"flat_index_v1":"persistent_hash_v1");
        if(refine_pipeline) {
            profiler.add_metadata("refine_pipeline_profile",refine_pipeline==5?"flat_only_v1":"ordered_children_v1");
            profiler.add_metadata("refine_pipeline_mode",std::to_string(refine_pipeline));
        }
        profiler.add_metadata("volume_refine_index_mode",std::to_string(refine_hash?refine_cache_mode:0));
    }
    if(research.kernel_threads>0 && rule_search_mode>=0) {
        profiler.add_metadata("rule_search_profile","rule_search_v1");
        profiler.add_metadata("post_work_profile","rank_counts_v1");
        profiler.add_metadata("rule_search_mode",std::to_string(rule_search_mode));
        profiler.add_metadata("rule_search_resource",mapping_mode>=2?"phase0_completed_donors_v1":"phase0_base_only");
    }
    if(research.kernel_threads>0) {
        profiler.add_metadata("search_revision","generation_tail_v5");
        profiler.add_metadata("generation_profile","generation_v1");
        profiler.add_metadata("generation_recovery",generation_recovery?"ordered_team_v1":"off");
        profiler.add_metadata("recovery_smoothing_profile","color_dependency_v1");
        profiler.add_metadata("recovery_smoothing_mode",std::to_string(smoothing_mode));
        profiler.add_metadata("recovery_smoothing_graph_profile",smoothing_stream?"edge_stream_v3":smoothing_compact?"unique_incident_v2":smoothing_dag?"tet_chain_v1":"off");
        profiler.add_metadata("quiet_rule_profile","no_buffer_v1");
        profiler.add_metadata("quiet_rule_parallelism",quiet_rules?"on":"off");
        profiler.add_metadata("shared_rule_profile","call_snapshot_v1");
        profiler.add_metadata("shared_rule_preparation",shared_rules?"on":"off");
        profiler.add_metadata("rank_phase_profile","all_ranks_v1");
        profiler.add_metadata("recovery_topology_profile","ordered_topology_reuse_v1");
        profiler.add_metadata("recovery_topology_mode",std::to_string(recovery_topology_mode));
        profiler.add_metadata("recovery_topology_detail_profile","preparation_costs_v2");
        profiler.add_metadata("recovery_surface_reuse",surface_reuse?"post_swap_v1":"off");
        profiler.add_metadata("recovery_open_boundary",open_boundary?"deferred_v1":"off");
        profiler.add_metadata("recovery_environment",environment_band?"two_layer_v1":"off");
        profiler.add_metadata("front_group_profile","bounded_group_v1");
        profiler.add_metadata("front_group_mode",std::to_string(front_group_mode));
    }
    if(adaptive_search) profiler.add_metadata("search_policy","ordered_subtree_demand_v3");
    if(remote_search) profiler.add_metadata("search_remote","completed_anchor_demand_v3");
    if(online_borrow) {
        profiler.add_metadata("node_checkpoints","node_work_v1");
        profiler.add_metadata("node_work_policy","operation_exploration_v3");
    }
    profiler.add_metadata("mesh_tasks",std::to_string(research.mesh_tasks));
    profiler.add_metadata("active_workers",std::to_string(research.mesh_tasks>0?p-1:p));
    profiler.add_metadata("partition_seed",std::to_string(research.partition_seed));
    profiler.add_metadata("partition_variant",research.partition_variant);
    profiler.add_metadata("rank_shift",std::to_string(research.rank_shift));
    profiler.add_metadata("sampling_protocol",research.communication_only?"communication_baseline_v1":(research.reference_path.empty()?"legacy":"partition_sampling_v1"));
    profiler.add_metadata("algorithm",research.algorithm);
    profiler.add_metadata("timing_mode",profile_split?"split":"natural");
    profiler.add_metadata("timing_boundary","post_coarse_barrier_to_adjacency_complete");
    profiler.add_metadata("core_only",profile_core_only?"true":"false");
    if(halo_study) profiler.add_metadata("halo_algorithm",halo_mode==3?"late_prefix":halo_mode==2?"project":
        halo_mode==1?"scan":"legacy");
    if(validate_volume) {
        profiler.add_metadata("mesh_quality",match_output?"halo_match_v1":"volume_audit_v1");
        profiler.add_metadata("mesh_integrity",halo_study?"ordered_adjacency_v1":"stage_fingerprint_v1");
        profiler.add_metadata("quality_face_reference",research.verify_faces?"allgather":"baseline");
    }
    profiler.add_metadata("partition_contract",research.mesh_tasks>0?"fixed closed tasks; rank zero dispatcher":"one partition per MPI rank");
    profiler.add_metadata("cost_model",research.communication_only?"none":research.mesh_tasks>0?"none_task_queue":(!research.resource_path.empty()?"phase_seconds_resource":
        (research.model_path.empty()?"geometric_proxy":"phase_seconds")));
    profiler.add_metadata("balance_method",research.communication_only?"none":research.mesh_tasks>0?"task_queue":(research.resource_path.empty()?"boundary":"node_mapping"));
    for(const char *key:{"MESH_INPUT_SHA256","MESH_BINARY_SHA256","MESH_SOURCE_REVISION","MESH_MODEL_SHA256","EXPERIMENT_STAGE",
                        "MESH_PARTITION_SIGNATURE","MESH_PREFLIGHT_SHA256","RANKS_PER_NODE","MESH_CAPACITY_SHA256","MESH_KERNEL_SHA256","CPUS_PER_TASK"}) {
        const char *v=std::getenv(key);profiler.add_metadata(key,v?v:"unset");
    }
    profiler.add_metadata("cut_growth",std::to_string(research.cost.cut_growth));
    profiler.add_metadata("balance_sweeps",std::to_string(research.cost.sweeps));
    std::ostringstream weights;
    for(int k=0;k<4;++k)weights<<(k?",":"")<<research.cost.weights[k];
    profiler.add_metadata("cost_weights",weights.str());
    profiler.add_metadata(
        "collective_timing",
        profile_split?"pre_barrier_wait_then_execution":"natural_collective_includes_arrival_skew");
    profiler.add_metadata("natural_sync_trace","natural_sync_v1");
    profiler.add_metadata(
        "communication_fraction_definition",
        "off_rank_logical_payload; no transport_headers_or_collective_algorithm_bytes");
    const char *omp_threads = std::getenv("OMP_NUM_THREADS");
    profiler.add_metadata("omp_num_threads", omp_threads ? omp_threads : "unset");

    string savepvname = OUTPUT_PATH + "test_occ/test_occ.vol";

    if(id == 0) {

        cerr << "========参数========" << endl <<
             "使用核数 : " << p << endl <<
             "输出文件目录 : " << OUTPUT_PATH << endl <<
             "输入文件目录 : " << INPUT_PATH << endl <<
             "细化等级 : " << numlevels << endl <<
             "细化次数 : " << numrefine << endl <<
             "网格最大值:" << maxh << endl <<
             "网格最小值:" << minh << endl;
        if (profile_enabled) {
            cerr << "强扩展分析 : 开启" << endl <<
                    "分析结果目录 : " << profile_dir << endl <<
                    "实验名称 : " << profile_experiment << endl <<
                    "重复编号 : " << profile_repeat << endl <<
                    "仅核心算法 : " << (profile_core_only ? "是" : "否") << endl <<
                    "算法 : " << mesh_research::options().algorithm << endl <<
                    "前置同步诊断 : " << (profile_split ? "开启" : "关闭") << endl;
        }


        // Core-only runs write profiles through the profiler, not mesh artifacts.
        if (!profiler.core_only()) {
        mkdir(OUTPUT_PATH.c_str(), 0777);

        string meshQuality_path = OUTPUT_PATH + string("meshQuality/");
        // int meshQuality_ret = mkdir(meshQuality_path.c_str(), 0777);
        mkdir(meshQuality_path.c_str(), 0777);

        string refinedSurfmesh_path = OUTPUT_PATH + string("refinedSurfmesh/");
        // int refinedSurfmesh_ret = mkdir(refinedSurfmesh_path.c_str(), 0777);
        mkdir(refinedSurfmesh_path.c_str(), 0777);

        string test_occ_path = OUTPUT_PATH + string("test_occ/");
        // int test_occ_ret = mkdir(test_occ_path.c_str(), 0777);
        mkdir(test_occ_path.c_str(), 0777);

        string testout_path = OUTPUT_PATH + string("testout/");
        // int testout_ret = mkdir(testout_path.c_str(), 0777);
        mkdir(testout_path.c_str(), 0777);

        string volfined_path = OUTPUT_PATH + string("volfined/");
        // int volfined_ret = mkdir(volfined_path.c_str(), 0777);
        mkdir(volfined_path.c_str(), 0777);

        string volwithadj_path = OUTPUT_PATH + string("volwithadj/");
        // int volwithadj_ret = mkdir(volwithadj_path.c_str(), 0777);
        mkdir(volwithadj_path.c_str(), 0777);
        }
    }

    // Define pointer to OCC Geometry
    Ng_OCC_Geometry *occ_geom;

    // Ng_Mesh *occ_mesh;

    Ng_Meshing_Parameters mp;

    TopTools_IndexedMapOfShape FMap;

    // Ng_OCC_TopTools_IndexedMapOfShape *occ_fmap = (Ng_OCC_TopTools_IndexedMapOfShape*)&FMap;

    // Result of Netgen Operations
    Ng_Result ng_res;

    // Initialise the Netgen Core library
    // Ng_Init();

    // Read in the OCC File
    MPI_Barrier(MPI_COMM_WORLD);
    double startTime = MPI_Wtime();

    string STEP_PATH = INPUT_PATH;
    {
        scaling::StageScope profile_stage("geometry_load", "io");
        occ_geom = Ng_OCC_Load_STEP(STEP_PATH.c_str());
    }
    if (!occ_geom)
    {
        cout << "Error reading in STEP File: " << STEP_PATH << endl;
        MPI_Finalize();
        return 1;
    }
    if(id == 0)
        cout << "Successfully loaded STEP File: " << STEP_PATH << endl;


    occ_mesh = Ng_NewMesh();

    mp.uselocalh = 1;
    mp.elementsperedge = 2.0;
    mp.elementspercurve = 2.0;
    mp.maxh = maxh;
    mp.minh = minh;
    mp.grading = 0.3;
    mp.closeedgeenable = 0;
    mp.closeedgefact = 1.0;
    mp.optsurfmeshenable = 0;


    if(id == 0) {
        cout << "Setting Local Mesh size....." << endl;
        cout << "OCC Mesh Pointer before call = " << occ_mesh << endl;
    }
    {
        scaling::StageScope profile_stage("coarse_local_size", "setup");
        Ng_OCC_SetLocalMeshSize(occ_geom, occ_mesh, &mp);
    }
    if(id == 0) {
        cout << "Local Mesh size successfully set....." << endl;
        cout << "OCC Mesh Pointer after call = " << occ_mesh << endl;
        cout << "Creating Edge Mesh....." << endl;
    }

    {
        scaling::StageScope profile_stage("coarse_edge_mesh", "setup");
        ng_res = Ng_OCC_GenerateEdgeMesh(occ_geom, occ_mesh, &mp);
    }
    if (ng_res != NG_OK)
    {
        Ng_DeleteMesh(occ_mesh);
        cout << "Error creating Edge Mesh.... Aborting!!" << endl;
        MPI_Finalize();
        return 1;
    }
    else
    {
        if(id == 0) {
            cout << "Edge Mesh successfully created....." << endl;
            cout << "Number of points = " << Ng_GetNP(occ_mesh) << endl;
        }
    }

    id == 0 ? cout << "Creating Surface Mesh....." << endl: cout << "";

    {
        scaling::StageScope profile_stage("coarse_surface_mesh", "setup");
        ng_res = Ng_OCC_GenerateSurfaceMesh(occ_geom, occ_mesh, &mp);
    }
    if (ng_res != NG_OK)
    {
        Ng_DeleteMesh(occ_mesh);    //删除体网格
        cout << "Error creating Surface Mesh..... Aborting!!" << endl;
        MPI_Finalize();
        return 1;
    }
    else
    {
        if(id == 0) {
            cout << "Surface Mesh successfully created....." << endl;
            cout << "Number of points = " << Ng_GetNP(occ_mesh) << endl;
            cout << "Number of surface elements = " << Ng_GetNSE(occ_mesh) << endl;
        }
    }

    if(id == 0)
        cout << "Creating Volume Mesh....." << endl;

    {
        scaling::StageScope profile_stage("coarse_volume_mesh", "setup");
        ng_res = Ng_GenerateVolumeMesh(occ_mesh, &mp);
    }

    if(id == 0) {

        cout << "Volume Mesh successfully created....." << endl;
        cout << "Number of points = " << Ng_GetNP(occ_mesh) << endl;
        cout << "Number of volume elements = " << Ng_GetNE(occ_mesh) << endl;
    }


    // if(id == 0) cout << "Saving Mesh as VOL file....." << endl;
    int faceNum = nglib::Ng_GetNFD((nglib::Ng_Mesh*)occ_mesh);
    int x[4];
    for (int i = 1; i < faceNum; i++) {
        nglib::My_Ng_GetFaceDescriptor((nglib::Ng_Mesh*)occ_mesh, i, x);
        //std::cout <<"+++++++++++++++" << x[0] << "=" << x[1] << "=" << x[2] << "=" << x[3] << std::endl;

    }

    profiler.set_metric("coarse_points", Ng_GetNP(occ_mesh));
    profiler.set_metric("coarse_surface_elements", Ng_GetNSE(occ_mesh));
    profiler.set_metric("coarse_volume_elements", Ng_GetNE(occ_mesh));

    if(id == 0 && !profiler.core_only()) {
        scaling::StageScope profile_stage("coarse_mesh_save", "io");
        netgen_mpi_checkpoint(MPI_COMM_WORLD, "Ng_SaveMesh.coarse.begin");
        Ng_SaveMesh(occ_mesh, savepvname.c_str());
        netgen_mpi_checkpoint(MPI_COMM_WORLD, "Ng_SaveMesh.coarse.end");
    }


    // 参考归属在已有粗网格结束屏障之前读取；正式划分仍在核心区间重新执行。
    if(id==0 && !research.reference_path.empty()) {
        try {research.reference_labels=mesh_research::read_partition_reference(research.reference_path,
                p,nglib::Ng_GetNE(occ_mesh),research.partition_seed,research.partition_variant);}
        catch(const std::exception &e) {std::cerr<<e.what()<<std::endl;MPI_Abort(MPI_COMM_WORLD,2);}
    }
    if(id == 0) cout << "Generate Coarse Mesh Done..." << endl;
    MPI_Barrier(MPI_COMM_WORLD);

    if(research.preflight_parts>0) {
        RunPartitionPreflight(occ_mesh);
        MPI_Finalize();
        return 0;
    }


    // double Coarse_endTime = clock();
    double Coarse_endTime = MPI_Wtime();
    profiler.begin_core();
    std::unique_ptr<mesh_search::DistributedSearch> search_service;
    nglib::Ng_RuleSearchTransport search_callbacks{};
    std::unique_ptr<mesh_node::NodeResources> node_resources;
    if(node_cooperative) {
        scaling::StageScope setup("node_resource_setup","compute");
        node_resources.reset(new mesh_node::NodeResources(MPI_COMM_WORLD,research.kernel_threads,
            research.kernel_scheduler=="node_lend"?1:research.kernel_scheduler=="node_model"?2:
            research.kernel_scheduler=="node_guarded"?3:research.kernel_scheduler=="node_tail"?4:
            research.kernel_scheduler=="node_budget"?5:research.kernel_scheduler=="node_priority"?6:
            research.kernel_scheduler=="node_reserved"?7:research.kernel_scheduler=="node_elastic"?8:
            research.kernel_scheduler=="node_stage"?9:research.kernel_scheduler=="node_reclaim"?10:
            research.kernel_scheduler=="node_selective"?11:research.kernel_scheduler=="node_once"?12:
            research.kernel_scheduler=="node_phaseaware"?13:research.kernel_scheduler=="node_online"?14:0));
    }
    if(remote_search) {
        scaling::StageScope setup("search_remote_setup","compute");
        // Reuse the validated node grouping, including MPI-X hostname fallback.
        try {
            search_service.reset(new mesh_search::DistributedSearch(MPI_COMM_WORLD,node_resources->physical_node_id()));
            search_callbacks={search_service.get(),mesh_search::DistributedSearch::OfferCallback,
                              mesh_search::DistributedSearch::StartCallback,mesh_search::DistributedSearch::FinishCallback};
            if(requested_scheduler!="node_search_idle" && nglib::Ng_SetRuleSearchTransportSized(&search_callbacks,mesh_search::DistributedSearch::ReadyCallback,mesh_search::DistributedSearch::OfferSizedCallback)!=nglib::NG_OK)
                MPI_Abort(MPI_COMM_WORLD,3);
        } catch(const std::exception &e) {std::cerr<<e.what()<<std::endl;MPI_Abort(MPI_COMM_WORLD,3);}
    }
    double Coarse_Time = (double)(Coarse_endTime - startTime);



    if (p >= 1) {

        double time[5] = {0,0,0,0,0};
        double time_part1_detail[6] = {0,0,0,0,0,0};
        //Set the number of partitions
        int numParts = p;
        // 最终输出仍按物理进程组织；任务模式的逻辑子域数另记 task_count。
        profiler.set_metric("partition_count", static_cast<double>(numParts));
        FILE *fp;
        FILE *fp_time;
        //set the level of refinement
        // int optvolmeshenable = 0;
        // int optsteps_3d = 0;
        // double gradingp = 0.3;
        // char paramname[20];

        //maxbarycoord is the n secondary of 2
        int maxbarycoord = 1 << (numlevels + numrefine+1);
        //int maxbarycoord = 1 << (numlevels + numrefine);
        map< int, xdMeshFaceInfo > facemap;
        map< int, int > g2lvrtxmap;
        map< Barycentric, int, CompBarycentric > baryc2locvrtxmap;
        map< int, list<int>> adjbarycs;
        list<xdFace> newfaces;
        list<VEindex> VEindexs;
        list<VEindex>::iterator VEi;
        std::map< IntPair, int, IntPairCompare > edgemap;

        std::string str_id = std::to_string(id);

        nglib::Ng_Mesh * submesh = nglib::Ng_NewMesh();
        {
            scaling::StageScope profile_stage("submesh_initialization", "setup");
            NewSubmesh(occ_mesh, submesh);
        }

        idx_t *edest = nullptr;
        int i;
        double volumeMesh_start=0,volumeMesh_end=0;
        if(research.mesh_tasks>0) {
            volumeMesh_end=GenerateScheduledTasks(occ_mesh,submesh,research.mesh_tasks,numlevels,maxbarycoord,
                                   facemap,g2lvrtxmap,baryc2locvrtxmap,newfaces);
        } else {
        {
            scaling::StageScope profile_stage("metis_partition", "compute");
            edest = PartitionResearchMesh(occ_mesh, numParts);
        }

        //MPI_Barrier(MPI_COMM_WORLD);
        double currtime0 = MPI_Wtime();
        time[0] = double(currtime0 - Coarse_endTime);//NewSubmesh + PartitionMesh 等细化前准备/分区

        //遍历本进程负责的体单元，抽取四个面并记录面朝向/所属分区/域信息；然后 MPI_Allgatherv 全量汇总并合并成全局 facemap，区分内部面和分区交界面
        {
            scaling::StageScope phase("face_pipeline_total", "algorithm");
            ExtractPartitionSurfaceMesh(occ_mesh, edest, facemap, time_part1_detail);
        }
        profiler.mark_elapsed("face_complete_elapsed");
        //MPI_Barrier(MPI_COMM_WORLD);
        double currtime1 = MPI_Wtime();
        time[1] = double(currtime1 - currtime0);


        {
            scaling::StageScope profile_stage("part_face_create", "compute");
            PartFaceCreate(occ_mesh, id, facemap, maxbarycoord, submesh, g2lvrtxmap, baryc2locvrtxmap, newfaces);
        }
        // savepvname = OUTPUT_PATH + "PartFaceCreate/PartFaceCreate" + str_id + ".vol";
        // if(save_vol) {
        // 	Ng_SaveMesh(submesh, savepvname.c_str());
        // }

        //MPI_Barrier(MPI_COMM_WORLD);
        double currtime2 = MPI_Wtime();
        time[2] = double(currtime2 - currtime1);

        {
            scaling::StageScope profile_stage("surface_refine", "compute");
            Refine(submesh, numlevels, id, newfaces, baryc2locvrtxmap, edgemap);
        }
        //MPI_Barrier(MPI_COMM_WORLD);
        double currtime3 = MPI_Wtime();
        time[3] = double(currtime3 - currtime2);


        savepvname = OUTPUT_PATH + "refinedSurfmesh/refinedSurfmesh" + str_id + ".vol";
        if(save_vol && !profiler.core_only()) {
            scaling::StageScope profile_stage("refined_surface_save", "io");
            netgen_mpi_checkpoint(MPI_COMM_WORLD, "Ng_SaveMesh.refinedSurfmesh.begin");
            Ng_SaveMesh(submesh, savepvname.c_str());
            netgen_mpi_checkpoint(MPI_COMM_WORLD, "Ng_SaveMesh.refinedSurfmesh.end");
        }




        //The face mesh grid is refined in parallel to each partition.


        nglib::Ng_Meshing_Parameters nmp;
        //nmp.maxh = 1e6;
        nmp.fineness = 1;

        volumeMesh_start = MPI_Wtime();
        {
            scaling::StageScope profile_stage("local_volume_mesh", "compute");
            profiler.set_metric("volume_kernel_input_points", nglib::Ng_GetNP(submesh));
            profiler.set_metric("volume_kernel_input_surface_elements", nglib::Ng_GetNSE(submesh));
            double kernel_seconds[3]={},kernel_details[12]={},front_details[20]={},rule_details[24]={};
            if(nglib::Ng_SetVolumeOrderedMapping(mapping_mode)!=nglib::NG_OK) MPI_Abort(MPI_COMM_WORLD,2);
            nglib::Ng_SetVolumeMappingResources(mapping_mode>=2?mesh_node::NodeResources::mapping_capacity_callback:nullptr,
                mapping_mode>=2?mesh_node::NodeResources::mapping_reserve_callback:nullptr);
            if(nglib::Ng_SetVolumeRuleSearchMode(rule_search_mode)!=nglib::NG_OK)
                MPI_Abort(MPI_COMM_WORLD,2);
            if(nglib::Ng_SetVolumeGenerationRecovery(generation_recovery?1:0)!=nglib::NG_OK) MPI_Abort(MPI_COMM_WORLD,2);
            if(nglib::Ng_SetVolumeFrontGroupMode(front_group_mode)!=nglib::NG_OK) MPI_Abort(MPI_COMM_WORLD,2);
            if(nglib::Ng_SetVolumeQuietRuleParallelism(quiet_rules?1:0)!=nglib::NG_OK) MPI_Abort(MPI_COMM_WORLD,2);
            if(nglib::Ng_SetVolumeSharedRulePreparation(shared_rules?1:0)!=nglib::NG_OK) MPI_Abort(MPI_COMM_WORLD,2);
            if(nglib::Ng_SetVolumeRecoveryTopologyMode(recovery_topology_mode)!=nglib::NG_OK) MPI_Abort(MPI_COMM_WORLD,2);
            if(nglib::Ng_SetVolumeRecoverySmoothingMode(smoothing_mode)!=nglib::NG_OK) MPI_Abort(MPI_COMM_WORLD,2);
            double team_before[3]={},team_after[3]={};
            if(research.kernel_threads>0) nglib::Ng_GetVolumeTaskManagerStats(team_before);
            nglib::Ng_VolumeResources callbacks{node_resources.get(),mesh_node::NodeResources::acquire_callback,mesh_node::NodeResources::release_callback};
            if(node_resources) node_resources->prepare(nglib::Ng_GetNP(submesh));
            const auto local_status=node_resources && research.kernel_scheduler!="node_native" && research.kernel_scheduler!="node_original"
                ? (research.kernel_scheduler=="node_stage" || research.kernel_scheduler=="node_reclaim" ||
                   research.kernel_scheduler=="node_selective" || research.kernel_scheduler=="node_once"
                    ? nglib::Ng_GenerateVolumeMeshCooperativeStages(submesh,&nmp,research.kernel_threads,&callbacks,
                        mesh_node::NodeResources::poll_callback,research.kernel_scheduler=="node_reclaim",kernel_seconds,kernel_details)
                    : research.kernel_scheduler=="node_online"
                    ? nglib::Ng_GenerateVolumeMeshCooperativeOperations(submesh,&nmp,research.kernel_threads,&callbacks,
                        mesh_node::NodeResources::poll_operations_callback,kernel_seconds,kernel_details)
                    : research.kernel_scheduler=="node_budget" || research.kernel_scheduler=="node_priority" ||
                      research.kernel_scheduler=="node_phaseaware"
                    ? nglib::Ng_GenerateVolumeMeshCooperativeWorkAware(submesh,&nmp,research.kernel_threads,&callbacks,
                        mesh_node::NodeResources::poll_work_callback,kernel_seconds,kernel_details)
                    : (research.kernel_scheduler=="node_tail" || research.kernel_scheduler=="node_reserved" || research.kernel_scheduler=="node_elastic")
                    ? nglib::Ng_GenerateVolumeMeshCooperativeResponsive(submesh,&nmp,research.kernel_threads,&callbacks,
                        mesh_node::NodeResources::poll_callback,kernel_seconds,kernel_details)
                    : research.kernel_scheduler=="node_scoped"
                    ? nglib::Ng_GenerateVolumeMeshCooperative(submesh,&nmp,research.kernel_threads,&callbacks,kernel_seconds,kernel_details)
                    : nglib::Ng_GenerateVolumeMeshCooperativeGrouped(submesh,&nmp,research.kernel_threads,&callbacks,kernel_seconds,kernel_details))
                : research.kernel_threads>0
                ? nglib::Ng_GenerateVolumeMeshRepair(submesh,&nmp,research.kernel_threads,
                    research.kernel_scheduler=="frontier"?3:(research.kernel_scheduler=="repair" || research.kernel_scheduler=="node_native")?2:research.kernel_scheduler=="cavity"?1:0,kernel_seconds,kernel_details)
                : nglib::Ng_GenerateVolumeMesh(submesh, &nmp);
            if(node_resources) {node_resources->finish();node_resources->report(profiler,research.kernel_scheduler!="node_native" && research.kernel_scheduler!="node_original");}
            if(research.kernel_threads>0) {
                double smoothing[15]={};nglib::Ng_GetVolumeRecoverySmoothingStats(smoothing);
                const char *smoothing_names[]={"calls","dag_calls","fallback_calls","tasks","edges","colors",
                    "build_seconds","execute_seconds","wait_seconds","verified","mismatches","reference_seconds",
                    "completed","early_tasks","dispatches"};
                for(int k=0;k<15;++k) profiler.set_metric(std::string("kernel_smoothing_")+smoothing_names[k],smoothing[k]);
                double graph[3]={};nglib::Ng_GetVolumeRecoverySmoothingGraphStats(graph);
                const char *graph_names[]={"raw_edges","deduplicated_edges","graph_verified"};
                for(int k=0;k<3;++k) profiler.set_metric(std::string("kernel_smoothing_")+graph_names[k],graph[k]);
                double generation[19]={};nglib::Ng_GetVolumeGenerationStats(generation);
                const char *generation_names[]={"prepare_seconds","divide_seconds","domain_checks_seconds",
                    "domain_setup_seconds","front_setup_seconds","recovery_seconds","recovery_topology_seconds",
                    "recovery_smooth_seconds","recovery_combine_seconds","recovery_swap_seconds",
                    "recovery_swap2_seconds","recovery_remove_seconds","domain_finalize_seconds",
                    "merge_seconds","quality_seconds","recovery_sweeps","recovery_team_sweeps","domains","front_passes"};
                for(int k=0;k<19;++k) profiler.set_metric(std::string("kernel_gen_")+generation_names[k],generation[k]);
                nglib::Ng_GetVolumeFrontStats(front_details);
                double mapping[20]={};nglib::Ng_GetVolumeOrderedMappingStats(mapping);
                const char *mapping_names[]={"calls","tasks","snapshot_seconds","parallel_validation_seconds",
                    "ordered_wait_seconds","capacity_rejections","peak_payload_bytes","state_work_seconds",
                    "inline_validation_seconds","verified","max_state_chain_seconds","mismatches",
                    "plan_decisions","resource_changes","predicted_gain_seconds","cold_decisions",
                    "queue_seconds","restart_seconds","peak_threads","peak_batch"};
                for(int k=0;k<20;++k) profiler.set_metric(std::string("ordered_mapping_")+mapping_names[k],mapping[k]);
                double schedule_stats[10]={};
                nglib::Ng_GetVolumeMappingScheduleStats(schedule_stats);
                const char *schedule_names[]={"eligible_calls","sampled_calls","reordered_calls","no_capacity","cost_rejections",
                    "reservation_misses","geometry_copies","assisted_tasks","dispatch_gap_seconds","split_probes"};
                for(int k=0;k<10;++k)
                    profiler.set_metric(std::string("ordered_mapping_")+schedule_names[k],schedule_stats[k]);
                double quiet[8]={};nglib::Ng_GetVolumeQuietRuleStats(quiet);
                const char *quiet_names[]={"high_calls","high_seconds","eligible_calls","parallel_calls",
                    "parallel_seconds","verified","mismatches","serial_calls"};
                for(int k=0;k<8;++k) profiler.set_metric(std::string("kernel_quiet_")+quiet_names[k],quiet[k]);
                double shared[6]={};nglib::Ng_GetVolumeSharedRuleStats(shared);
                const char *shared_names[]={"calls","build_seconds","consumers","avoided_builds","verified","mismatches"};
                for(int k=0;k<6;++k) profiler.set_metric(std::string("kernel_shared_")+shared_names[k],shared[k]);
                double topology[5]={};nglib::Ng_GetVolumeRecoveryTopologyStats(topology);
                const char *topology_names[]={"calls","optimized","verified","mismatches","skipped_rebuilds"};
                for(int k=0;k<5;++k) profiler.set_metric(std::string("kernel_topology_")+topology_names[k],topology[k]);
                double topology_detail[7]={};nglib::Ng_GetVolumeRecoveryTopologyDetailStats(topology_detail);
                const char *topology_detail_names[]={"post_swap_reuses","snapshot_seconds","find_open_seconds",
                    "free_environment_seconds","surface_rebuild_seconds","restore_seconds","post_swap_verified"};
                for(int k=0;k<7;++k) profiler.set_metric(std::string("kernel_topology_")+topology_detail_names[k],topology_detail[k]);
                double open_boundary_stats[2]={};nglib::Ng_GetVolumeRecoveryOpenBoundaryStats(open_boundary_stats);
                profiler.set_metric("kernel_topology_boundary_skipped",open_boundary_stats[0]);
                profiler.set_metric("kernel_topology_boundary_verified",open_boundary_stats[1]);
                double environment_stats[2]={};nglib::Ng_GetVolumeRecoveryEnvironmentStats(environment_stats);
                profiler.set_metric("kernel_topology_band_calls",environment_stats[0]);
                profiler.set_metric("kernel_topology_band_verified",environment_stats[1]);
                double groups[9]={};nglib::Ng_GetVolumeFrontGroupStats(groups);
                const char *group_names[]={"build_seconds","inner_seconds","inside_seconds","calls",
                    "rejected","verified","inside_calls","inside_verified","mismatches"};
                for(int k=0;k<9;++k) profiler.set_metric(std::string("kernel_group_")+group_names[k],groups[k]);
                if(rule_search_mode>=0) {
                    nglib::Ng_GetVolumeRuleSearchStats(rule_details);
                    const char *rule_names[]={"calls","parallel_calls","verified_calls","serial_calls",
                        "rules","eligible_rules","face_trials","point_trials","mappings","wall_seconds",
                        "copy_seconds","dispatch_seconds","worker_seconds","worker_max_sum_seconds",
                        "verify_seconds","max_call_seconds","debug_fallbacks","mismatches",
                        "calls_le32us","calls_le128us","calls_le512us","calls_le2ms","calls_le8ms","calls_gt8ms"};
                    for(int k=0;k<24;++k) profiler.set_metric(std::string("kernel_rules_")+rule_names[k],rule_details[k]);
                }
                if(adaptive_search) {
                    double values[8]={};nglib::Ng_GetVolumeSearchPolicyStats(values);
                    const char *names[]={"decisions","serial","parallel","remote_calls","remote_rules",
                                         "predicted_gain_seconds","remote_wait_seconds","reserved"};
                    for(int k=0;k<8;++k) profiler.set_metric(std::string("search_policy_")+names[k],values[k]);
                    profiler.set_metric("search_policy_sampled_calls",values[7]);
                    double subtree[6]={};nglib::Ng_GetVolumeSearchSubtreeStats(subtree);
                    const char *subtree_names[]={"calls","tasks","setup_seconds","wall_seconds","replay_face_trials","replay_point_trials"};
                    for(int k=0;k<6;++k) profiler.set_metric(std::string("search_subtree_")+subtree_names[k],subtree[k]);
                }
                nglib::Ng_GetVolumeTaskManagerStats(team_after);
                const char *team_names[]={"kernel_team_starts","kernel_team_start_seconds","kernel_team_stop_seconds"};
                for(int k=0;k<3;++k) profiler.set_metric(team_names[k],team_after[k]-team_before[k]);
                const char * names[]={"delaunay_seconds","front_seconds","domain_repair_seconds",
                    "repair_mark_seconds","repair_split_seconds","repair_swap_seconds","repair_swap2_seconds",
                    "repair_rounds","repair_candidates_total","repair_candidates_active","repair_fallbacks","final_illegal"};
                for(int k=0;k<12;++k) profiler.set_metric(std::string("kernel_")+names[k],kernel_details[k]);
                profiler.set_metric("kernel_generation_seconds",kernel_seconds[0]);
                profiler.set_metric("kernel_repair_seconds",kernel_seconds[1]);
                profiler.set_metric("kernel_optimization_seconds",kernel_seconds[2]);
                const char * front_names[]={
                    "select_seconds","getlocals_seconds","transform_seconds","applyrules_seconds",
                    "validate_seconds","candidate_seconds","commit_seconds","retry_seconds",
                    "iterations","rotations","candidate_found","successful_iterations","failed_iterations",
                    "local_points_sum","local_faces_sum","local_points_max","local_faces_max",
                    "qualclass_sum","qualclass_max","class_skips"};
                for(int k=0;k<20;++k)
                    profiler.set_metric(std::string("kernel_front_")+front_names[k],front_details[k]);
            }
            if(local_status!=nglib::NG_OK) {
                std::cerr<<"局部体网格生成失败，进程 "<<id<<std::endl;
                MPI_Abort(MPI_COMM_WORLD,3);
            }
        }
        volumeMesh_end = MPI_Wtime();
        // 在生成、修复和优化结束后记录；不混入下方 Refineforvol 的单元放大。
        profiler.set_metric("volume_kernel_points", nglib::Ng_GetNP(submesh));
        profiler.set_metric("volume_kernel_surface_elements", nglib::Ng_GetNSE(submesh));
        profiler.set_metric("volume_kernel_elements", nglib::Ng_GetNE(submesh));
        profiler.mark_elapsed("local_volume_complete_elapsed");
        //MPI_Barrier(MPI_COMM_WORLD);
        if(id == 0) printf("meshing done \n");
        double currtime4 = MPI_Wtime();
        time[4] = double(currtime4 - currtime3);
        }

        std::unique_ptr<mesh_halo::Plan> halo;
        if(halo_mode && isComputeAdj) halo=std::make_unique<mesh_halo::Plan>(halo_mode,MPI_COMM_WORLD,id,p,validate_volume);
        mesh_audit::Connectivity validated_connectivity;
        if(validate_volume && !halo_study)
            validated_connectivity=mesh_audit::checkpoint({submesh},MPI_COMM_WORLD,"kernel_complete");
        {
            scaling::StageScope profile_stage("volume_refine", "compute");
            mesh_refine::EdgeIndex edge_index;
            mesh_dual::State dual;
            int dual_mode=0;
            try { dual_mode=mesh_dual::mode(); }
            catch(const std::exception &e){std::cerr<<e.what()<<std::endl;MPI_Abort(MPI_COMM_WORLD,6);}
            const char *target=std::getenv("NETGEN_DUAL_SCHEDULER");
            if(target && *target && requested_scheduler!=target)dual_mode=0;
            dual.check=dual_mode==2 || refine_cache_mode==2;
            profiler.add_metadata("dual_refine_mode",std::to_string(dual_mode));
            for(const char *name: {"dual_used","dual_fallback","dual_parallel","dual_points","dual_plan_bytes"})
                profiler.set_metric(name,0);
            if(refine_pipeline) for(const char *key : {"pipeline_blocks","pipeline_parents","pipeline_parallel_parents","pipeline_parallel_passes",
                    "pipeline_overlap_passes","pipeline_verified_children","pipeline_prepare_seconds","pipeline_write_seconds","pipeline_wait_seconds"})
                profiler.set_metric(key,0);
            for (const char *metric : {"refine_calls", "refine_parent_elements", "refine_surface_edge_queries",
                    "refine_index_migration_seconds",
                    "refine_surface_seconds", "refine_volume_seconds", "refine_cache_queries",
                    "refine_cache_hits", "refine_cache_misses", "refine_cache_map_hits",
                    "refine_cache_inserts", "refine_cache_verified", "refine_cache_mismatches",
                    "refine_cache_capacity", "refine_cache_bytes"}) profiler.set_metric(metric, 0);
            for (i = 0; i < numrefine; i++) {
                try {
                    dual.final=i==numrefine-1;
                    Refineforvol(submesh, id, newfaces, baryc2locvrtxmap, edgemap,
                                 refine_cache_mode, refine_hash?&edge_index:nullptr,refine_pipeline,node_resources.get(),
                                 halo && i==numrefine-1?halo->project():nullptr,
                                 dual_mode && numrefine>=2 && i>=numrefine-2?&dual:nullptr);
                } catch(const std::exception &error) {
                    std::cerr<<"体细化失败，进程 "<<id<<"："<<error.what()<<std::endl;
                    MPI_Abort(MPI_COMM_WORLD,6);
                }
                if(validate_volume && !halo_study)
                    validated_connectivity=mesh_audit::checkpoint({submesh},MPI_COMM_WORLD,
                        ("refine_"+std::to_string(i+1)).c_str());
            }
            profiler.set_metric("refine_index_migrations",edge_index.migrations);
            profiler.set_metric("refine_index_seed_entries",edge_index.seed_entries);
            profiler.set_metric("refine_index_queries",edge_index.queries);
            profiler.set_metric("refine_index_hits",edge_index.hits);
            profiler.set_metric("refine_index_misses",edge_index.misses);
            profiler.set_metric("refine_index_inserts",edge_index.inserts);
            profiler.set_metric("refine_index_verified",edge_index.verified);
            profiler.set_metric("refine_index_mismatches",edge_index.mismatches);
            profiler.set_metric("refine_index_rehashes",edge_index.rehashes);
            profiler.set_metric("refine_index_entries",edge_index.size());
            profiler.set_metric("refine_index_buckets",edge_index.buckets());
            // Dictionary destruction remains inside the full refinement timer.
        }

        std::string savepvname = OUTPUT_PATH + "volfined/volfined" + str_id + ".vol";

        if(save_vol && !profiler.core_only()) {
            scaling::StageScope profile_stage("refined_volume_save", "io");
            netgen_mpi_checkpoint(MPI_COMM_WORLD, "Ng_SaveMesh.volfined.begin");
            nglib::Ng_SaveMesh(submesh, savepvname.c_str());
            netgen_mpi_checkpoint(MPI_COMM_WORLD, "Ng_SaveMesh.volfined.end");
        }

        const int local_points_before_adjacency = nglib::Ng_GetNP(submesh);
        const int local_surface_elements_before_adjacency = nglib::Ng_GetNSE(submesh);
        const int local_volume_elements_before_adjacency = nglib::Ng_GetNE(submesh);
        profiler.set_metric("local_points_before_adjacency", local_points_before_adjacency);
        profiler.set_metric("local_surface_elements_before_adjacency", local_surface_elements_before_adjacency);
        profiler.set_metric("local_volume_elements_before_adjacency", local_volume_elements_before_adjacency);
        if(validate_volume && !match_output) {
            scaling::StageScope quality_stage("volume_audit", "validation");
            const auto quality=mesh_audit::inspect(mesh_audit::NgAccess{submesh});
            quality.report(profiler);
            mesh_audit::report_evidence({submesh},MPI_COMM_WORLD,quality);
            if(!halo_study) mesh_audit::checkpoint({submesh},MPI_COMM_WORLD,"audit_complete",&validated_connectivity);
            // VerifyFaceClosure has already returned successfully in PartFaceCreate.
            profiler.set_metric("quality_face_reference_passed",research.verify_faces?1:0);
        }


        if(search_service) {
            scaling::StageScope service("search_remote_drain","communication");
            try {
                node_resources->pin_service_anchor();
                search_service->ServeUntilComplete([](const char *data,int bytes) {
                    char *out=nullptr;int count=0;
                    if(nglib::Ng_ExecuteRuleSearchPacket(data,bytes,&out,&count)!=nglib::NG_OK)
                        throw std::runtime_error("远程规则搜索执行失败");
                    std::string result(out,count);nglib::Ng_FreeRuleSearchPacket(out);return result;
                });
                search_service->Report(profiler);nglib::Ng_SetRuleSearchTransport(nullptr);
            } catch(const std::exception &e) {std::cerr<<e.what()<<std::endl;MPI_Abort(MPI_COMM_WORLD,3);}
        }
        if (isComputeAdj) {
            map<Barycvrtx, list<int>, CompBarycvrtx> barycvrtx2adjprocsmap;
            {
                scaling::StageScope profile_stage("adjacency_build", "compute");
                computeadj(id,facemap,g2lvrtxmap, barycvrtx2adjprocsmap);
            }

            GlobalId *VEgid;
            int numNEs = nglib::Ng_GetNE(submesh);
            require_local_mesh_capacity(numNEs, MPI_COMM_WORLD);
            MYCALLOC(VEgid, GlobalId *, (static_cast<std::size_t>(numNEs) + 1), sizeof(GlobalId));

            if (netgen_mpi_trace_enabled()) {
                printf("start com_barycoords, id: %d\n", id);
                fflush(stdout);
            }
            // cout << id << "start com_barycoords" << endl;

            GlobalId *newid=nullptr;
            try {
                newid = com_barycoords(submesh,MPI_COMM_WORLD,barycvrtx2adjprocsmap,
                                       baryc2locvrtxmap,adjbarycs,numParts,VEgid,id,halo.get());
            } catch(const std::exception &e) {
                std::cerr<<"邻接交换失败，进程 "<<id<<" "<<e.what()<<std::endl;
                MPI_Abort(MPI_COMM_WORLD,86);
            }
            if(validate_volume && !halo_study)
                mesh_audit::checkpoint({submesh},MPI_COMM_WORLD,"vertex_numbering_complete",&validated_connectivity);


            // int pointdebug = nglib::Ng_GetNP((nglib::Ng_Mesh *)submesh);
            // char *debugpath = new char[512];
            // sprintf(debugpath,"pointdebugpath%d.txt",id);
            // std::string pointdebugpath = OUTPUT_PATH + debugpath;
            // ofstream outpointdebugpath1(pointdebugpath.c_str());
            // for(int i=1;i<=pointdebug;i++){
            //     outpointdebugpath1 << newid[i] << endl;
            // }
            // outpointdebugpath1.close();


            //newid 本地点id--》全局点id
            //VEgid 本地体网格id --》全局体网格id
            //adjbarycs 共享点再哪些处理器上

            // try{
            //     createElmerOutput(submesh,VEgid,newid,adjbarycs,numParts,id,OUTPUT_PATH);
            // }catch(...){
            //     printf("createElmerOutput error id is %d\n", id);
            // }
#if 1
            if (!profiler.core_only()) {
                scaling::StageScope profile_stage("partition_result_io", "io");
                nglib::Ng_Mesh* mesh = (nglib::Ng_Mesh *)submesh;
                char * boundaryfile1 = new char[512];
                char * elementfile1 = new char[512];
                char * headerfile1 = new char[512];
                char * nodefile1 = new char[512];
                char * sharedfile1 = new char[512];
                char * path1 = new char[512];

            sprintf(path1,"partitioning.%d",numParts);
            sprintf(boundaryfile1, "partitioning.%d/part.%d.boundary", numParts, id+1);
            sprintf(elementfile1, "partitioning.%d/part.%d.elements", numParts, id+1);
            sprintf(headerfile1, "partitioning.%d/part.%d.header", numParts, id+1);
            sprintf(nodefile1, "partitioning.%d/part.%d.nodes", numParts, id+1);
            sprintf(sharedfile1, "partitioning.%d/part.%d.shared", numParts, id+1);

            string path = OUTPUT_PATH + string(path1);
            string boundaryfile = OUTPUT_PATH + string(boundaryfile1);
            string elementfile = OUTPUT_PATH + string(elementfile1);
            string headerfile = OUTPUT_PATH + string(headerfile1);
            string nodefile = OUTPUT_PATH + string(nodefile1);
            string sharedfile = OUTPUT_PATH + string(sharedfile1);

            mkdir(path.c_str(),0777);

            int ne = nglib::Ng_GetNE(mesh); //体网格的数量
            int nse = nglib::Ng_GetNSE(mesh); //面网格的数量
            int np = nglib::Ng_GetNP(mesh); //点的数量

            //输出elements文件
            ofstream outelements(elementfile.c_str());
            int tet[4];
            for(int i=0;i < ne;i++){
                nglib::Ng_GetVolumeElement (mesh, i+1, tet);
                write_partition_element(outelements, VEgid[i+1], tet, newid);
            }
            outelements.close();

            //输出nodes文件
            ofstream outnodes(nodefile.c_str());
            double point[3];
            for(int i=0; i<np;i++){
                nglib::Ng_GetPoint (mesh, i+1, point);
                write_partition_node(outnodes, newid[i+1], point);
            }
            outnodes.close();

            //输出shared文件
            ofstream outshareds(sharedfile.c_str());
            for(auto it = adjbarycs.begin();it != adjbarycs.end();it++){
                int locid = it->first;
                std::list<int> proceid = it->second;
                int sizeid = proceid.size() + 1;
                std::string sharednode;
                sharednode += std::to_string(sizeid);
                sharednode += " ";
                sharednode += std::to_string(id+1); //elmerID = 核心ID + 1
                sharednode += " ";
                int m = 0;
                for(auto itt = proceid.begin(); itt != proceid.end() ; itt++){
                    sharednode += std::to_string(((*itt)+1));     //elmerID = 核心ID + 1
                    if( m != (sizeid-1) ){
                        sharednode += " ";
                    }
                    m++;
                }
                write_partition_shared(outshareds, newid[locid], sharednode);
            }
            outshareds.close();


            //输出boundary文件
            ofstream outboundarys(boundaryfile.c_str());
            //求边界面网格所在的体网格
            Index3 i3;
            int l;
            bool (*fn_pt)(Index3,Index3) = fncomp;
            std::multimap<Index3,GlobalId, bool(*)(Index3, Index3)> face2vol(fn_pt);
            std::multimap<Index3,GlobalId, bool(*)(Index3, Index3)>::iterator myit;
            for(int i=1; i<=ne;i++){
                nglib::Ng_GetVolumeElement (mesh, i, tet);
                for (int j = 1; j <= 4; j++){
                    l = 0;
                    for (int k = 1; k <= 4; k++)
                    {
                        if (k != j)
                        {
                            i3.x[l] = newid[tet[k-1]];
                            l++;
                        }
                    }
                    i3.Sort();
                    face2vol.insert(pair<Index3,GlobalId>(i3,VEgid[i]));
                }
            }

            int *surfpointss = new int[3];
            int surfidx;
            int geoid;
            int number = 0;
            //int nfd = ((Mesh*)mesh)->GetNFD();
            for(int j=0; j< nse; j++){
                nglib::Ng_GetSurfaceElement(mesh, j + 1, surfpointss, surfidx);
                // if((Mesh*)mesh->GetFaceDesriptor(mesh->SurfaceElement(j).GetIndex()).BCProperty()==nfd){
                //     continue;
                // }
                geoid = nglib::GetBoundaryID(mesh,j+1) +1;
                if(nglib::ispatbound(mesh,j)){
                    continue;
                }
                i3.x[0] = newid[surfpointss[0]];
                i3.x[1] = newid[surfpointss[1]];
                i3.x[2] = newid[surfpointss[2]];
                i3.Sort();
                myit = face2vol.find(i3);
                if(myit!= face2vol.end()){
                    number++;
                    write_partition_boundary(outboundarys, number, geoid, myit->second, surfpointss, newid);
                }
            }
            outboundarys.close();

            //输出header文件
            ofstream outheader(headerfile.c_str());
            outheader << np << " " << ne << " " << number << endl;
            outheader << 2 << endl;
            outheader << "504 " << ne << endl;
            outheader << "303 " << number << endl;
            if(adjbarycs.size() != 0)
            {
                outheader << adjbarycs.size() << " 0" << endl;
            }
            outheader.close();

            }
#endif

            if (netgen_mpi_trace_enabled()) {
                printf("start com_baryVolumeElements, id: %d\n", id);
                fflush(stdout);
            }
            netgen_mpi_checkpoint(MPI_COMM_WORLD, "com_baryVolumeElements.begin");
            if(halo) {
                newid=halo->install(submesh,newid,VEgid);
            } else newid = com_baryVolumeElements(
                submesh, MPI_COMM_WORLD, barycvrtx2adjprocsmap,
                baryc2locvrtxmap, adjbarycs, newid, VEgid,
                VEindexs, numParts, id);
            netgen_mpi_checkpoint(MPI_COMM_WORLD, "com_baryVolumeElements.end");
            if (netgen_mpi_trace_enabled()) {
                printf("createElmerOutput, id: %d\n", id);
                fflush(stdout);
            }

            profiler.set_total_elapsed(MPI_Wtime()-Coarse_endTime);
            const int local_points_after_adjacency = nglib::Ng_GetNP(submesh);
            const int local_surface_elements_after_adjacency = nglib::Ng_GetNSE(submesh);
            const int local_volume_elements_after_adjacency = nglib::Ng_GetNE(submesh);
            profiler.set_metric("local_points_after_adjacency", local_points_after_adjacency);
            profiler.set_metric("local_surface_elements_after_adjacency", local_surface_elements_after_adjacency);
            profiler.set_metric("local_volume_elements_after_adjacency", local_volume_elements_after_adjacency);
            profiler.set_metric(
                "ghost_points_added",
                local_points_after_adjacency >= local_points_before_adjacency
                    ? local_points_after_adjacency - local_points_before_adjacency
                    : 0);
            profiler.set_metric(
                "ghost_volume_elements_added",
                local_volume_elements_after_adjacency >= local_volume_elements_before_adjacency
                    ? local_volume_elements_after_adjacency - local_volume_elements_before_adjacency
                    : 0);


            savepvname = OUTPUT_PATH + "volwithadj/volwithadj" + str_id + ".vol";
            if(save_vol && !profiler.core_only()) {
                scaling::StageScope profile_stage("final_mesh_save", "io");
                netgen_mpi_checkpoint(MPI_COMM_WORLD, "Ng_SaveMesh.volwithadj.begin");
                nglib::Ng_SaveMesh(submesh, savepvname.c_str());
                netgen_mpi_checkpoint(MPI_COMM_WORLD, "Ng_SaveMesh.volwithadj.end");

                // string openfoampath = OUTPUT_PATH + "openfoam/part" + str_id;
                // mkdir(openfoampath.c_str(), 0777);
                // const std::filesystem::path  &outfile = openfoampath;
                // nglib::My_WriteOpenFOAMFormat(submesh,outfile);
            }

            if(validate_volume && halo_study) {
                if(halo) mesh_halo::report_order(submesh,newid,halo->ids);
                else mesh_halo::report_order(submesh,newid,VEindexs);
            }
            free(newid);
            free(VEgid);


        }

        if (!isComputeAdj) {
            profiler.set_total_elapsed(MPI_Wtime()-Coarse_endTime);
            profiler.set_metric("local_points_after_adjacency", nglib::Ng_GetNP(submesh));
            profiler.set_metric("local_surface_elements_after_adjacency", nglib::Ng_GetNSE(submesh));
            profiler.set_metric("local_volume_elements_after_adjacency", nglib::Ng_GetNE(submesh));
            profiler.set_metric("ghost_points_added", 0.0);
            profiler.set_metric("ghost_volume_elements_added", 0.0);
        }

        std::free(edest);
        double endTime = MPI_Wtime();
        double Fine_Time = (double)(endTime - Coarse_endTime);
        double runtime = (double)(endTime - startTime);
        savepvname = OUTPUT_PATH + "testout/testout_mesh.txt";
        if (!profiler.core_only()) {
            if (id == 0) {
                scaling::StageScope profile_stage("testout_io", "io");
                string savepvname_time = OUTPUT_PATH + "testout/testout_time" + str_id + ".txt";
                fp_time = fopen(savepvname_time.c_str(), "w");
                if (fp_time == NULL) {
                    fprintf(stderr, "[IO_ERROR] rank=0 cannot open %s\n", savepvname_time.c_str());
                    fflush(stderr);
                    MPI_Abort(MPI_COMM_WORLD, MPI_ERR_OTHER);
                    abort();
                }
                fprintf(fp_time, "Coarse_Time for id:%d is %.2f s\r\n", id, Coarse_Time);
                fprintf(fp_time, "Fine_Time for id:%d is %.2f s\r\n", id, Fine_Time);
                fprintf(fp_time, "runtime for id:%d is %.2f s\r\n", id, runtime);
                for (int i = 0; i < 5; ++i)
                    fprintf(fp_time, "part %d time : %.2f \n", i, time[i]);
                for (int i = 0; i < 6; ++i)
                    fprintf(fp_time, "part 1 detail %d time : %.2f \n", i, time_part1_detail[i]);
                fclose(fp_time);
            }

            const long long local_volume_elements = nglib::Ng_GetNE(submesh);
            const double local_volume_mesh_time = volumeMesh_end - volumeMesh_start;
            long long total_volume_elements = 0;
            double sum_volume_mesh_time = 0.0;
            double max_volume_mesh_time = 0.0;

            netgen_mpi_checkpoint(MPI_COMM_WORLD, "testout.reduce.begin");
            {
                scaling::StageScope profile_stage("final_count_exchange", "communication");
                netgen_mpi_check(
                    MPI_COMM_WORLD,
                    MPI_Reduce(&local_volume_elements, &total_volume_elements, 1,
                               MPI_LONG_LONG, MPI_SUM, 0, MPI_COMM_WORLD),
                    "testout/MPI_Reduce(volume_elements)");
                netgen_mpi_check(
                    MPI_COMM_WORLD,
                    MPI_Reduce(&local_volume_mesh_time, &sum_volume_mesh_time, 1,
                               MPI_DOUBLE, MPI_SUM, 0, MPI_COMM_WORLD),
                    "testout/MPI_Reduce(volume_mesh_time_sum)");
                netgen_mpi_check(
                    MPI_COMM_WORLD,
                    MPI_Reduce(&local_volume_mesh_time, &max_volume_mesh_time, 1,
                               MPI_DOUBLE, MPI_MAX, 0, MPI_COMM_WORLD),
                    "testout/MPI_Reduce(volume_mesh_time_max)");
            }
            netgen_mpi_checkpoint(MPI_COMM_WORLD, "testout.reduce.end");

            const std::uint64_t reduce_bytes = sizeof(long long) + 2 * sizeof(double);
            profiler.add_communication(
                "final_count_exchange",
                id == 0 ? 0 : 3,
                id == 0 ? static_cast<std::uint64_t>(3) * (p - 1) : 0,
                id == 0 ? 0 : reduce_bytes,
                id == 0 ? static_cast<std::uint64_t>(p - 1) * reduce_bytes : 0);

            if (id == 0) {
                scaling::StageScope profile_stage("testout_io", "io");
                fp = fopen(savepvname.c_str(), "w");
                if (fp == NULL) {
                    fprintf(stderr, "[IO_ERROR] rank=0 cannot open %s\n", savepvname.c_str());
                    fflush(stderr);
                    MPI_Abort(MPI_COMM_WORLD, MPI_ERR_OTHER);
                    abort();
                }
                fprintf(fp, "the Sum of Volelements is %lld\r\n", total_volume_elements);
                fprintf(fp, "volume mesh generate time mean is %.6f s\r\n",
                        sum_volume_mesh_time / static_cast<double>(p));
                fprintf(fp, "volume mesh generate time max is %.6f s\r\n",
                        max_volume_mesh_time);
                fclose(fp);
            }
        }
        if (!profiler.core_only()) {
            netgen_mpi_checkpoint(MPI_COMM_WORLD, "meshQualityEvaluation.begin");
            meshQualityEvaluation(submesh, id, OUTPUT_PATH);
            netgen_mpi_checkpoint(MPI_COMM_WORLD, "meshQualityEvaluation.end");
        }


    }

    if(id == 0) cout << "successful!!!" << endl;
    netgen_exit_checkpoint(id,"profile.begin");
    profiler.finalize();
    netgen_exit_checkpoint(id,"profile.end");
    if(node_resources) node_resources->close();
    netgen_exit_checkpoint(id,"resources.closed");
    netgen_mpi_checkpoint(MPI_COMM_WORLD, "MPI_Finalize.begin");
    netgen_exit_checkpoint(id,"finalize.begin");
    MPI_Finalize();
    netgen_exit_checkpoint(id,"finalize.end");

    return 0;
}




