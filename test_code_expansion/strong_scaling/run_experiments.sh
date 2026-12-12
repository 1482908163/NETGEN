#!/usr/bin/env bash
set -Eeuo pipefail
# Slurm/yhbatch executes a spool copy such as /tmp/slurmd/job*/slurm_script.
# The submitter exports the original directory so worker jobs can find the
# companion environment and analysis scripts beside the repository source.
invoked_script_dir="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
# A checkout entry owns its companion scripts. Only a scheduler spool copy
# needs the original directory exported by the submitter; an inherited path
# from another checkout must not redirect an explicit repository invocation.
if [[ -r "${invoked_script_dir}/cluster_env.sh" && -r "${invoked_script_dir}/submit_experiments.sh" ]]; then
    SCRIPT_DIR="${invoked_script_dir}"
else
    SCRIPT_DIR="${STRONG_SCALING_DIR:?调度器副本缺少原脚本目录 STRONG_SCALING_DIR}"
fi
SCRIPT_DIR="$(cd "${SCRIPT_DIR}" && pwd)"
export STRONG_SCALING_DIR="${SCRIPT_DIR}"

# ============================================================================
# 统一实验配置区：通常只需修改 EXPERIMENT_PRESET，然后直接运行本脚本。
#   halo_projection: 细化时推导邻接、邻居直接交换和延迟绑定全局编号，7组、126次
#   refine_pipeline: 生成后批量体细化和节点内写入重叠，64/128/256 节点，七路线、84 次
#   ordered_mapping: 按规则耗时调度、选择性验证和借核；64/128/256节点、五路线、60次
#   refine_edge_index_recheck: 仅补64节点完整索引对照，20次；本次默认排除cn8672
#   refine_edge_index: 完整散列边索引，缓存对照及同等工程基准，64/128/256节点，共60次
#   refine_edge_cache: 细化边缓存，工程与高容错各自开关对照，64/128/256节点，共48次
#   recovery_band: 精确两层邻域分类，工程基准＋高容错对照，64/128/256节点，共48次
#   recovery_open: 省去恢复准备的无效边界边构建，工程基准＋高容错对照，共48次
#   recovery_surface: 换边后表面分类复用，工程基准＋高容错对照，64/128/256节点，共48次
#   recovery_dag_stream: 连续边去重，工程基准＋高容错＋旧依赖图，64/128/256节点，共60次
#   recovery_dag_compact: 紧凑依赖图，工程基准＋高容错＋旧依赖图，64/128/256节点，共60次
#   recovery_dag: 恢复平滑依赖队列，工程基准＋高容错对照，64/128/256节点，共48次
#   engineering_baseline: 工程基准与历代主线，同批64/128/256节点，面4/体2
#   rotation_chain_dynamic: 独立准备/规则链同次派发消融，1节点4核，只运行预编译程序
#   rotation_chain_memory: 仅补旧旋转链地址检查，不重跑性能
#   quiet_rules_scaling: 无输出规则扩展验证，面4/体2，仅128/256节点；64节点已完成
#   quiet_rules: 可选64节点预检，保留用于复现
#   shared_rules: 可选共享预处理预检，面4/体2，仅64节点；本地未证明性能收益
#   topology_recovery: 恢复拓扑去重，面4/体2，64/128/256节点，前沿优化版为对照
#   front_recovery: 本轮前沿组优化，面4/体2，64/128/256节点，两策略
#   recovery_scaling: 恢复并行扩展验证，面4/体2，64/128/256节点，三策略
#   search_joint_all: 上轮生成修复与借核，六策略、三个独立作业共同延时
#   rule_search_all: 规则并行五策略：64节点预检＋L2/L4的64/256节点对照
#   rule_search: 规则搜索并行预检；固定核/借核及各自规则任务版，预热逐调用验证
#   borrow_large: 面细化2/3/4、体细化2，64/128/256/512节点，原程序与借核对照
#   borrow_workload: 固定2048进程，比较生成前表面细化2/3/4级
#   borrow_scaling: 64～2048进程，同布局固定核/弹性借核/阶段受限借核
#   cooperate  : 1/4/16/32/64 节点，每节点4进程/16核，完成贡献消融与扩展验证
#   kernel     : 1/4/16 节点、每节点1进程/16核，比较修复策略与同步等待
#   pilot      : 1/2/4 节点，小规模正确性与流程预检
#   production : 64/128/256/512 节点，复现正式大规模实验配置
# 环境变量仍可覆盖这些默认值，主要供作业脚本内部传递及断点续跑使用。
# ============================================================================
# 借核跨规模验证：只修改这里即可选择规模、种子和重复次数。
requested_preset="${EXPERIMENT_PRESET:-engineering_baseline}"
EXPERIMENT_PRESET="${requested_preset}"
if [[ "${EXPERIMENT_PRESET}" == halo_projection ]]; then
    export ENGINEERING_BASELINE_REQUIRED=1 HALO_EXPERIMENT=1
    export EXPERIMENT_STAGE=kernel ALGORITHMS=sparse REPEATS="${REPEATS:-5}"
    export PROCESS_COUNTS="${PROCESS_COUNTS:-256 512 1024}" EXCLUDE_NODES="${EXCLUDE_NODES-cn3800}"
    export RUN_ROOT="${RUN_ROOT:-$(cd "${SCRIPT_DIR}/.." && pwd)/strong_scaling_results/halo_projection_$(date +%Y%m%d-%H%M%S)}"
    # Both full reference warmups precede the five matching warmups.
    export KERNEL_SCHEDULERS="node_engineered node_refine_overlap node_engineered_pipeline node_halo_scan node_halo_project node_halo_stream node_engineered_halo"
    EXPERIMENT_PRESET=recovery_scaling
fi
if [[ "${EXPERIMENT_PRESET}" == refine_pipeline ]]; then
    export ENGINEERING_BASELINE_REQUIRED=1 REFINE_PIPELINE_EXPERIMENT=1
    export EXPERIMENT_STAGE=kernel ALGORITHMS=sparse
    export PROCESS_COUNTS="${PROCESS_COUNTS:-256 512 1024}"
    export RUN_ROOT="${RUN_ROOT:-$(cd "${SCRIPT_DIR}/.." && pwd)/strong_scaling_results/refine_pipeline_$(date +%Y%m%d-%H%M%S)}"
    # Isolate the repeated rank-79 failures for this experiment only.
    export EXCLUDE_NODES="${EXCLUDE_NODES-cn3800}"
    export KERNEL_SCHEDULERS="${KERNEL_SCHEDULERS:-node_engineered node_rules_recovery_refine_hash node_engineered_pipeline node_refine_flat node_refine_serial node_refine_tail node_refine_overlap}"
    for required in node_engineered node_rules_recovery_refine_hash node_engineered_pipeline node_refine_flat node_refine_serial node_refine_tail node_refine_overlap; do
        [[ " ${KERNEL_SCHEDULERS} " == *" ${required} "* ]] || { echo "批量体细化缺少路线 ${required}" >&2; exit 2; }
    done
    EXPERIMENT_PRESET=recovery_scaling
fi
if [[ "${EXPERIMENT_PRESET}" == ordered_mapping ]]; then
    printf '映射研究入口：%s；配置版本 ordered_mapping_v2（重规则优先、选择性拆分和窗口借核）。\n' "${invoked_script_dir}/$(basename "${BASH_SOURCE[0]}")"
    export ENGINEERING_BASELINE_REQUIRED=1 ORDERED_MAPPING_EXPERIMENT=1
    export EXPERIMENT_STAGE=kernel
    export PROCESS_COUNTS="${PROCESS_COUNTS:-256 512 1024}"
    export RUN_ROOT="${RUN_ROOT:-$(cd "${SCRIPT_DIR}/.." && pwd)/strong_scaling_results/ordered_mapping_$(date +%Y%m%d-%H%M%S)}"
    export KERNEL_SCHEDULERS="${KERNEL_SCHEDULERS:-node_engineered node_rules_recovery_refine_hash node_mapping_capacity node_mapping_tasks node_mapping_joint}"
    for required in node_engineered node_rules_recovery_refine_hash node_mapping_capacity node_mapping_tasks node_mapping_joint; do
        [[ " ${KERNEL_SCHEDULERS} " == *" ${required} "* ]] || { echo "映射研究预检缺少路线：${required}" >&2; exit 2; }
    done
    export ALGORITHMS=sparse
    EXPERIMENT_PRESET=recovery_scaling
fi
if [[ "${EXPERIMENT_PRESET}" == refine_edge_index_recheck ]]; then
    export PROCESS_COUNTS="${PROCESS_COUNTS:-256}"
    # 五条旧/新路线均在此主机的同一进程终止；仅本次补测隔离该主机。
    # 明确设置 EXCLUDE_NODES 可覆盖；空值表示不排除。不是硬件故障定论。
    export EXCLUDE_NODES="${EXCLUDE_NODES-cn8672}"
    EXPERIMENT_PRESET=refine_edge_index
fi
if [[ "${EXPERIMENT_PRESET}" == refine_edge_index ]]; then
    export ENGINEERING_BASELINE_REQUIRED=1 REFINEMENT_ABLATION=1 REFINEMENT_INDEX_ABLATION=1
    export PROCESS_COUNTS="${PROCESS_COUNTS:-256 512 1024}"
    export KERNEL_SCHEDULERS="${KERNEL_SCHEDULERS:-node_engineered node_engineered_refine node_engineered_refine_hash node_rules_recovery_refine node_rules_recovery_refine_hash}"
    for required in node_engineered node_engineered_refine node_engineered_refine_hash node_rules_recovery_refine node_rules_recovery_refine_hash; do
        [[ " ${KERNEL_SCHEDULERS} " == *" ${required} "* ]] || { echo "完整边索引对照缺少必需路线：${required}" >&2; exit 2; }
    done
    export ALGORITHMS=sparse
    EXPERIMENT_PRESET=recovery_scaling
fi
if [[ "${EXPERIMENT_PRESET}" == refine_edge_cache ]]; then
    export ENGINEERING_BASELINE_REQUIRED=1 REFINEMENT_ABLATION=1
    export PROCESS_COUNTS="${PROCESS_COUNTS:-256 512 1024}"
    export KERNEL_SCHEDULERS="${KERNEL_SCHEDULERS:-node_engineered node_engineered_refine node_rules_recovery_quiet node_rules_recovery_refine}"
    for required in node_engineered node_engineered_refine node_rules_recovery_quiet node_rules_recovery_refine; do
        [[ " ${KERNEL_SCHEDULERS} " == *" ${required} "* ]] || { echo "细化对照缺少必需路线：${required}" >&2; exit 2; }
    done
    export ALGORITHMS=sparse
    EXPERIMENT_PRESET=recovery_scaling
fi
if [[ "${EXPERIMENT_PRESET}" == recovery_band ]]; then
    export ENGINEERING_BASELINE_REQUIRED=1
    export PROCESS_COUNTS="${PROCESS_COUNTS:-256 512 1024}"
    export KERNEL_SCHEDULERS="${KERNEL_SCHEDULERS:-node_engineered node_rules_recovery_quiet node_rules_recovery_band}"
    [[ " ${KERNEL_SCHEDULERS} " == *" node_engineered "* ]] || { echo "两层邻域对照必须包含工程基准。" >&2; exit 2; }
    EXPERIMENT_PRESET=recovery_scaling
fi
if [[ "${EXPERIMENT_PRESET}" == recovery_open ]]; then
    export ENGINEERING_BASELINE_REQUIRED=1
    export PROCESS_COUNTS="${PROCESS_COUNTS:-256 512 1024}"
    export KERNEL_SCHEDULERS="${KERNEL_SCHEDULERS:-node_engineered node_rules_recovery_quiet node_rules_recovery_open}"
    [[ " ${KERNEL_SCHEDULERS} " == *" node_engineered "* ]] || { echo "开面边界对照必须包含工程基准。" >&2; exit 2; }
    EXPERIMENT_PRESET=recovery_scaling
fi
if [[ "${EXPERIMENT_PRESET}" == recovery_surface ]]; then
    export ENGINEERING_BASELINE_REQUIRED=1
    export PROCESS_COUNTS="${PROCESS_COUNTS:-256 512 1024}"
    export KERNEL_SCHEDULERS="${KERNEL_SCHEDULERS:-node_engineered node_rules_recovery_quiet node_rules_recovery_surface}"
    [[ " ${KERNEL_SCHEDULERS} " == *" node_engineered "* ]] || { echo "表面复用对照必须包含工程基准。" >&2; exit 2; }
    EXPERIMENT_PRESET=recovery_scaling
fi
if [[ "${EXPERIMENT_PRESET}" == recovery_dag_stream ]]; then
    export ENGINEERING_BASELINE_REQUIRED=1
    export PROCESS_COUNTS="${PROCESS_COUNTS:-256 512 1024}"
    export KERNEL_SCHEDULERS="${KERNEL_SCHEDULERS:-node_engineered node_rules_recovery_quiet node_rules_recovery_dag node_rules_recovery_dag_stream}"
    [[ " ${KERNEL_SCHEDULERS} " == *" node_engineered "* ]] || { echo "连续边去重对照必须包含工程基准。" >&2; exit 2; }
    EXPERIMENT_PRESET=recovery_scaling
fi
if [[ "${EXPERIMENT_PRESET}" == recovery_dag_compact ]]; then
    export ENGINEERING_BASELINE_REQUIRED=1
    export PROCESS_COUNTS="${PROCESS_COUNTS:-256 512 1024}"
    export KERNEL_SCHEDULERS="${KERNEL_SCHEDULERS:-node_engineered node_rules_recovery_quiet node_rules_recovery_dag node_rules_recovery_dag_compact}"
    [[ " ${KERNEL_SCHEDULERS} " == *" node_engineered "* ]] || { echo "紧凑依赖图对照必须包含工程基准。" >&2; exit 2; }
    EXPERIMENT_PRESET=recovery_scaling
fi
if [[ "${EXPERIMENT_PRESET}" == recovery_dag ]]; then
    export PROCESS_COUNTS="${PROCESS_COUNTS:-256 512 1024}"
    export KERNEL_SCHEDULERS="${KERNEL_SCHEDULERS:-node_engineered node_rules_recovery_quiet node_rules_recovery_dag}"
    EXPERIMENT_PRESET=recovery_scaling
fi
if [[ "${EXPERIMENT_PRESET}" == engineering_baseline ]]; then
    export ENGINEERING_BASELINE_REQUIRED=1
    export PROCESS_COUNTS="${PROCESS_COUNTS:-256 512 1024}"
    export KERNEL_SCHEDULERS="${KERNEL_SCHEDULERS:-node_original node_engineered node_fixed node_elastic node_rules_fixed node_rules_elastic node_recovery_fixed node_rules_recovery_fixed node_rules_recovery node_rules_recovery_online node_rules_recovery_front node_rules_recovery_topology node_rules_recovery_quiet node_rules_recovery_shared node_search_elastic node_search_online node_search_full}"
    [[ " ${KERNEL_SCHEDULERS} " == *" node_engineered "* ]] || { echo "工程对照必须包含 node_engineered；不能静默换用较弱基准。" >&2; exit 2; }
    EXPERIMENT_PRESET=recovery_scaling
fi
if [[ "${EXPERIMENT_PRESET}" == rotation_chain_dynamic || "${EXPERIMENT_PRESET}" == rotation_chain_memory ]]; then
    export ROTATION_SUITE_ROOT="$(cd "${SCRIPT_DIR}/../.." && pwd)"
    rotation_args=()
    if [[ "${EXPERIMENT_PRESET}" == rotation_chain_memory ]]; then
        rotation_args+=(--memory-only --build-dir "${ROTATION_BUILD_DIR:-${ROTATION_SUITE_ROOT}/build/rotation_chain_costs_v2}")
    else
        rotation_args+=(--build-dir "${ROTATION_BUILD_DIR:-${ROTATION_SUITE_ROOT}/build/rotation_chain_pipeline_v5}")
    fi
    exec bash "${ROTATION_SUITE_ROOT}/test_code_expansion/tests/run_rotation_chain_suite.sh" --submit "${rotation_args[@]}" "$@"
fi
# Next validation only; the kernel option remains off unless this strategy is selected.
if [[ "${EXPERIMENT_PRESET}" == quiet_rules_scaling ]]; then
    export PROCESS_COUNTS="${PROCESS_COUNTS:-512 1024}"
    export KERNEL_SCHEDULERS="${KERNEL_SCHEDULERS:-node_rules_recovery_topology node_rules_recovery_quiet}"
    EXPERIMENT_PRESET=recovery_scaling
fi
if [[ "${EXPERIMENT_PRESET}" == quiet_rules ]]; then
    export PROCESS_COUNTS="${PROCESS_COUNTS:-256}"
    export KERNEL_SCHEDULERS="${KERNEL_SCHEDULERS:-node_rules_recovery_topology node_rules_recovery_quiet}"
    EXPERIMENT_PRESET=recovery_scaling
fi
if [[ "${EXPERIMENT_PRESET}" == shared_rules ]]; then
    export PROCESS_COUNTS="${PROCESS_COUNTS:-256}"
    export KERNEL_SCHEDULERS="${KERNEL_SCHEDULERS:-node_rules_recovery_topology node_rules_recovery_shared}"
    EXPERIMENT_PRESET=recovery_scaling
fi
if [[ "${EXPERIMENT_PRESET}" == topology_recovery ]]; then
    export KERNEL_SCHEDULERS="${KERNEL_SCHEDULERS:-node_rules_recovery_front node_rules_recovery_topology}"
    EXPERIMENT_PRESET=recovery_scaling
fi
if [[ "${EXPERIMENT_PRESET}" == front_recovery ]]; then
    export KERNEL_SCHEDULERS="${KERNEL_SCHEDULERS:-node_rules_recovery node_rules_recovery_front}"
    EXPERIMENT_PRESET=recovery_scaling
fi
if [[ "${EXPERIMENT_PRESET}" == recovery_scaling ]]; then
    export RULE_SEARCH_ALL=0 RULE_SEARCH_SWEEP=1
    export RULE_SEARCH_LEVELS="${RULE_SEARCH_LEVELS:-4}"
    export PROCESS_COUNTS="${PROCESS_COUNTS:-256 512 1024}"
    export KERNEL_SCHEDULERS="${KERNEL_SCHEDULERS:-node_rules_elastic node_rules_recovery node_rules_recovery_online}"
    # New comparisons always retain the engineering reference. The opt-out is
    # solely for exact reproduction of archived experiment matrices.
    if [[ "${HISTORICAL_CONTROLS_ONLY:-0}" != 1 ]]; then
        export ENGINEERING_BASELINE_REQUIRED=1
        if [[ " ${KERNEL_SCHEDULERS} " != *" node_engineered "* ]]; then
            export KERNEL_SCHEDULERS="node_engineered ${KERNEL_SCHEDULERS}"
        fi
    fi
    export REPEATS="${REPEATS:-3}" REFINES="${REFINES:-2}"
    EXPERIMENT_PRESET=rule_search
fi
if [[ "${EXPERIMENT_PRESET}" == search_joint_all ]]; then
    export SEARCH_JOINT_EXPERIMENT=1
    export KERNEL_SCHEDULERS="node_original node_fixed node_elastic node_rules_fixed node_rules_elastic node_search_local node_search_idle node_search_remote node_search_online node_search_full node_search_elastic node_rules_recovery node_rules_recovery_online"
    export SEARCH_FOCUSED="${SEARCH_FOCUSED:-1}"
    if [[ "${SEARCH_FOCUSED}" == 1 ]]; then
        export KERNEL_SCHEDULERS="node_rules_elastic node_search_elastic node_search_online node_search_full node_rules_recovery node_rules_recovery_online"
        export RULE_SEARCH_MAIN_NODES="${RULE_SEARCH_MAIN_NODES:-64}"
        export RULE_SEARCH_MAIN_REPEATS="${RULE_SEARCH_MAIN_REPEATS:-3}"
    fi
    EXPERIMENT_PRESET=rule_search_all
fi
# 本轮总实验配置：直接执行本脚本即可；节点数会自动换算为进程数。
if [[ "${EXPERIMENT_PRESET}" == rule_search_all ]]; then
    export RULE_SEARCH_ALL=1
    export RULE_SEARCH_CHECK_LEVEL="${RULE_SEARCH_CHECK_LEVEL:-2}"
    export RULE_SEARCH_CHECK_NODES="${RULE_SEARCH_CHECK_NODES:-64}"
    export RULE_SEARCH_CHECK_REPEATS="${RULE_SEARCH_CHECK_REPEATS:-1}"
    export RULE_SEARCH_MAIN_LEVELS="${RULE_SEARCH_MAIN_LEVELS:-2 4}"
    export RULE_SEARCH_MAIN_NODES="${RULE_SEARCH_MAIN_NODES:-64 256}"
    export RULE_SEARCH_MAIN_REPEATS="${RULE_SEARCH_MAIN_REPEATS:-5}"
    EXPERIMENT_PRESET=rule_search
fi
if [[ "${EXPERIMENT_PRESET}" == rule_search ]]; then
    export RULE_SEARCH_EXPERIMENT=1
    export RULE_SEARCH_SWEEP="${RULE_SEARCH_SWEEP:-1}"
    export RULE_SEARCH_LEVELS="${RULE_SEARCH_LEVELS:-2 4}"
    export PROCESS_COUNTS="${PROCESS_COUNTS:-256 1024}"
    export KERNEL_SCHEDULERS="${KERNEL_SCHEDULERS:-node_original node_fixed node_elastic node_rules_fixed node_rules_elastic}"
    export KERNEL_THREAD_COUNTS=4 RANKS_PER_NODE=4 CPUS_PER_TASK=4
    export PARTITION_SEEDS="${PARTITION_SEEDS:--1}" TIMING_MODES=natural
    export REPEATS="${REPEATS:-5}" WARMUPS=1 REFINES="${REFINES:-2}"
    export QUALITY_WARMUP=1 COMMUNICATION_ABLATION=0 OVERALL_COMPARISON=1
    export NODE_SCALING=0 COMPACT_RESULTS=1
    export SBATCH_EXTRA_ARGS="${SBATCH_EXTRA_ARGS:---exclusive}"
    EXPERIMENT_PRESET=cooperate
fi
if [[ "${EXPERIMENT_PRESET}" == borrow_large ]]; then
    export WORKLOAD_SWEEP=1 OVERALL_COMPARISON=1
    export WORKLOAD_LEVELS="${WORKLOAD_LEVELS:-2 3 4}"
    export NODE_COUNTS="${NODE_COUNTS:-64 128 256 512}"
    export RANKS_PER_NODE=4 CPUS_PER_TASK=4
    if [[ -z "${PROCESS_COUNTS:-}" ]]; then
        PROCESS_COUNTS=""
        for nodes in ${NODE_COUNTS//,/ }; do
            [[ "$nodes" =~ ^[1-9][0-9]*$ ]] || { echo "节点数须为正整数" >&2; exit 2; }
            PROCESS_COUNTS+="$((nodes*4)) "
        done
        export PROCESS_COUNTS
    fi
    export REFINES="${REFINES:-2}"
    export KERNEL_SCHEDULERS="node_original node_fixed node_elastic"
    export PARTITION_SEEDS="${PARTITION_SEEDS:--1}"
    export TIMING_MODES="${TIMING_MODES:-natural}"
    export COMPACT_RESULTS="${COMPACT_RESULTS:-1}"
    EXPERIMENT_PRESET=borrow_scaling
fi
if [[ "${EXPERIMENT_PRESET}" == borrow_workload ]]; then
    export WORKLOAD_SWEEP=1
    export WORKLOAD_LEVELS="${WORKLOAD_LEVELS:-2 3 4}"
    export PROCESS_COUNTS="${PROCESS_COUNTS:-2048}"
    export REFINES="${REFINES:-1}"
    EXPERIMENT_PRESET=borrow_scaling
fi
if [[ "${EXPERIMENT_PRESET}" == borrow_scaling ]]; then
    export NODE_SCALING=1
    export PROCESS_COUNTS="${PROCESS_COUNTS:-64 128 256 512 1024 2048}"
    export KERNEL_SCHEDULERS="${KERNEL_SCHEDULERS:-node_fixed node_elastic node_phaseaware}"
    export KERNEL_THREAD_COUNTS="${KERNEL_THREAD_COUNTS:-4}"
    export PARTITION_SEEDS="${PARTITION_SEEDS:--1 17 41}"
    export TIMING_MODES="${TIMING_MODES:-natural split}"
    export REPEATS="${REPEATS:-5}" WARMUPS="${WARMUPS:-1}"
    export QUALITY_WARMUP=1 COMMUNICATION_ABLATION=0
    EXPERIMENT_PRESET=cooperate
fi
NODE_SCALING="${NODE_SCALING:-0}"
export NODE_SCALING
# 默认保持一进程一分区和稀疏通信，比较节点内资源分配。
# boundary / node_mapping / task_queue 仅供显式复现历史失败方案。
default_stage=communication
[[ "${EXPERIMENT_PRESET}" != kernel && "${EXPERIMENT_PRESET}" != cooperate ]] || default_stage=kernel
EXPERIMENT_STAGE="${EXPERIMENT_STAGE:-${default_stage}}"
# 内核原型：同一进程数/分区，固定预留核数，比较内部调度和线程数。
default_kernel_counts="4 16";default_kernel_schedulers="static repair"
[[ "${EXPERIMENT_PRESET}" != cooperate ]] || { default_kernel_counts=4;default_kernel_schedulers="node_fixed node_elastic"; }
KERNEL_THREAD_COUNTS="${KERNEL_THREAD_COUNTS:-${default_kernel_counts}}"
# 已验证基线：sparse + repair；static 留作消融，frontier 仅显式复现失败方案。
KERNEL_SCHEDULERS="${KERNEL_SCHEDULERS:-${default_kernel_schedulers}}"
KERNEL_THREADS="${KERNEL_THREADS:-0}"
KERNEL_SCHEDULER="${KERNEL_SCHEDULER:-static}"
default_cpus=1;default_rpn=16
[[ "${EXPERIMENT_PRESET}" != kernel ]] || { default_cpus=16;default_rpn=1; }
[[ "${EXPERIMENT_PRESET}" != cooperate ]] || { default_cpus=4;default_rpn=4; }
CPUS_PER_TASK="${CPUS_PER_TASK:-${default_cpus}}"
export CPUS_PER_TASK KERNEL_THREADS KERNEL_SCHEDULER KERNEL_THREAD_COUNTS KERNEL_SCHEDULERS
BALANCE_METHOD="${BALANCE_METHOD:-none}"
CALIBRATION_ROOT="${CALIBRATION_ROOT:-${SCRIPT_DIR}/../strong_scaling_results/mesh_algorithms_20260908-135236}"
MIN_GAIN_SECONDS="${MIN_GAIN_SECONDS:-0.35}"
MIN_GAIN_FRACTION="${MIN_GAIN_FRACTION:-0.05}"
CLOSURE_GROWTH="${CLOSURE_GROWTH:-0}"
SEARCH_SECONDS="${SEARCH_SECONDS:-0.35}"
case "${EXPERIMENT_STAGE}" in
    communication|kernel)
        default_algorithms="baseline sparse"
        default_timings="natural split"
        default_seeds="-1"
        default_repeats=5
        ;;
    calibration)
        default_algorithms="sparse"
        default_timings="natural"
        default_seeds="-1 17 41"
        default_repeats=3
        ;;
    evaluation|legacy)
        default_algorithms="baseline balance sparse combined"
        default_timings="natural split"
        default_seeds="-1"
        [[ "${EXPERIMENT_STAGE}" == evaluation && "${BALANCE_METHOD}" != boundary ]] && default_seeds="41"
        default_repeats=5
        ;;
    *) echo "EXPERIMENT_STAGE must be kernel, communication, calibration, evaluation or legacy" >&2; exit 2 ;;
esac
case "${EXPERIMENT_PRESET}" in
    kernel|cooperate)
        default_tasks=0
        default_process_counts="1 4 16"
        [[ "${EXPERIMENT_PRESET}" != cooperate ]] || default_process_counts="128 256"
        [[ "${EXPERIMENT_PRESET}" != cooperate ]] || default_repeats=5
        default_levels=1
        [[ "${EXPERIMENT_PRESET}" != cooperate ]] || default_levels=2
        default_refines=1
        default_verify_faces=0
        default_algorithms="sparse"
        default_timings="natural"
        ;;
    pilot)
        default_tasks=128
        default_process_counts="16 32 64"
        default_levels=1
        default_refines=1
        default_verify_faces=1
        ;;
    production)
        default_tasks=16384
        default_process_counts="1024 2048 4096 8192"
        default_levels=3
        default_refines=3
        default_verify_faces=0
        ;;
    *)
        printf '未知实验预设：请求=%q，展开后=%q；执行脚本=%s；配套目录=%s。\n' \
            "${requested_preset}" "${EXPERIMENT_PRESET}" "${BASH_SOURCE[0]}" "${SCRIPT_DIR}" >&2
        printf '请同步同一分支的 strong_scaling（强缩放）目录；ordered_mapping（映射预检）应展开为 cooperate（节点协作）。\n' >&2
        exit 2
        ;;
esac

TASK_COUNT="${TASK_COUNT:-${default_tasks}}"  # 仅历史 task_queue 使用；通信基线忽略。
TASK_CUT_GROWTH="${TASK_CUT_GROWTH:-0.10}"  # 跨节点粗面切分相对固定分配最多增加 10%。
PROCESS_COUNTS="${PROCESS_COUNTS:-${default_process_counts}}"
ALGORITHMS="${ALGORITHMS:-${default_algorithms}}"
TIMING_MODES="${TIMING_MODES:-${default_timings}}"
# -1 保留原输入顺序；17/41 用于固定粗单元重排，并检查实际归属确实不同。
PARTITION_SEEDS="${PARTITION_SEEDS:-${default_seeds}}"
default_variant=cell_order_v1
[[ "${EXPERIMENT_STAGE}" == legacy || "${EXPERIMENT_STAGE}" == communication || "${EXPERIMENT_STAGE}" == kernel ]] && default_variant=metis_seed
PARTITION_VARIANT="${PARTITION_VARIANT:-${default_variant}}"
PLACEMENT_ROTATION="${PLACEMENT_ROTATION:-1}"
RANKS_PER_NODE="${RANKS_PER_NODE:-${default_rpn}}"
REPEATS="${REPEATS:-${default_repeats}}"
WARMUPS="${WARMUPS:-1}"
LEVELS="${LEVELS:-${default_levels}}"
REFINES="${REFINES:-${default_refines}}"
MAXH="${MAXH:-1000}"
MINH="${MINH:-0}"
VERIFY_FACES="${VERIFY_FACES:-${default_verify_faces}}"
# 全量质量审计只占用自然计时的 repeat_0，不混入正式测量。
default_final_validation=0
[[ "${EXPERIMENT_PRESET}" != cooperate ]] || default_final_validation=1
QUALITY_WARMUP="${QUALITY_WARMUP:-${default_final_validation}}"
COMMUNICATION_ABLATION="${COMMUNICATION_ABLATION:-${default_final_validation}}"
export QUALITY_WARMUP COMMUNICATION_ABLATION
[[ "${QUALITY_WARMUP}" =~ ^[01]$ && "${COMMUNICATION_ABLATION}" =~ ^[01]$ ]] || exit 2
if [[ "${QUALITY_WARMUP}" == 1 ]]; then
    [[ "${WARMUPS}" =~ ^[1-9][0-9]*$ && " ${TIMING_MODES//,/ } " == *" natural "* &&
       ( "${EXPERIMENT_STAGE}" == kernel || "${EXPERIMENT_STAGE}" == communication ) ]] || {
        echo "QUALITY_WARMUP=1 要求至少一次预热、natural 计时及 kernel/communication 阶段。" >&2;exit 2;
    }
fi
CLEANUP_RESULTS="${CLEANUP_RESULTS:-1}"
RESUME="${RESUME:-1}"
BALANCE_SWEEPS="${BALANCE_SWEEPS:-4}"
CUT_GROWTH="${CUT_GROWTH:-0.05}"
COST_WEIGHTS="${COST_WEIGHTS:-1,1,1,1}"
TIMEOUT_SECONDS="${TIMEOUT_SECONDS:-7200}"
LAUNCH_START_RETRIES="${LAUNCH_START_RETRIES:-2}"
LAUNCH_RETRY_DELAY_SECONDS="${LAUNCH_RETRY_DELAY_SECONDS:-5}"
[[ "${LAUNCH_START_RETRIES}" =~ ^[012]$ && "${LAUNCH_RETRY_DELAY_SECONDS}" =~ ^([0-9]|[12][0-9]|30)$ ]] || {
    echo '启动重试次数只能为 0/1/2，间隔只能为 0～30 秒。' >&2; exit 2;
}
export LAUNCH_START_RETRIES LAUNCH_RETRY_DELAY_SECONDS
START_DELAY_SECONDS="${START_DELAY_SECONDS:-120}"
PARTITION="${PARTITION:-mt_module}"
SBATCH_COMMAND="${SBATCH_COMMAND:-yhbatch}"
SBATCH_EXTRA_ARGS="${SBATCH_EXTRA_ARGS:-}"
default_launcher=yhrun
[[ "${EXPERIMENT_PRESET}" != cooperate ]] || default_launcher="${SCRIPT_DIR}/node_affinity_yhrun.sh"
MPI_LAUNCHER="${MPI_LAUNCHER:-${default_launcher}}"
MPI_EXTRA_ARGS="${MPI_EXTRA_ARGS:---mpi=pmix}"
DRY_RUN="${DRY_RUN:-0}"
INPUT_PATH="${INPUT_PATH:-/vol8/home/hnu_tzn/cjz/NETGEN/test_code_expansion/inputData/wholewall3solid.STEP}"

export EXPERIMENT_PRESET PROCESS_COUNTS ALGORITHMS TIMING_MODES RANKS_PER_NODE
export REPEATS WARMUPS LEVELS REFINES MAXH MINH VERIFY_FACES CLEANUP_RESULTS RESUME
export BALANCE_SWEEPS CUT_GROWTH COST_WEIGHTS TIMEOUT_SECONDS START_DELAY_SECONDS
export PARTITION SBATCH_COMMAND SBATCH_EXTRA_ARGS MPI_LAUNCHER MPI_EXTRA_ARGS DRY_RUN INPUT_PATH
export EXPERIMENT_STAGE CALIBRATION_ROOT MIN_GAIN_SECONDS MIN_GAIN_FRACTION CLOSURE_GROWTH
export PARTITION_SEEDS SEARCH_SECONDS
[[ "${CPUS_PER_TASK}" =~ ^[1-9][0-9]*$ && "${KERNEL_THREADS}" =~ ^[0-9]+$ ]] || exit 2
(( KERNEL_THREADS<=CPUS_PER_TASK )) || { echo "内核线程数超过每进程预留核数。" >&2;exit 2; }
if [[ "${EXPERIMENT_STAGE}" == kernel ]]; then
    for threads in ${KERNEL_THREAD_COUNTS}; do
        [[ "$threads" =~ ^[1-9][0-9]*$ ]] && ((threads<=CPUS_PER_TASK)) || { echo "KERNEL_THREAD_COUNTS 必须为不超过 CPUS_PER_TASK 的正整数。" >&2;exit 2; }
    done
    for scheduler in ${KERNEL_SCHEDULERS}; do
        [[ "$scheduler" == node_engineered_halo || "$scheduler" == node_halo_scan || "$scheduler" == node_halo_project || "$scheduler" == node_halo_stream || "$scheduler" == node_refine_flat || "$scheduler" == node_refine_serial || "$scheduler" == node_refine_tail || "$scheduler" == node_refine_overlap || "$scheduler" == node_engineered_pipeline || "$scheduler" == node_mapping_tasks || "$scheduler" == node_mapping_joint || "$scheduler" == node_mapping_capacity || "$scheduler" == node_engineered_refine_hash || "$scheduler" == node_rules_recovery_refine_hash || "$scheduler" == node_engineered_refine || "$scheduler" == node_rules_recovery_refine || "$scheduler" == node_rules_recovery_band || "$scheduler" == node_rules_recovery_open || "$scheduler" == node_rules_recovery_surface || "$scheduler" == node_rules_recovery_dag_stream || "$scheduler" == node_rules_recovery_dag_compact || "$scheduler" == node_rules_recovery_dag || "$scheduler" == node_engineered || "$scheduler" == node_recovery_fixed || "$scheduler" == node_rules_recovery_fixed || "$scheduler" == node_rules_recovery_quiet || "$scheduler" == node_rules_recovery_shared || "$scheduler" == node_rules_recovery_topology || "$scheduler" == node_rules_recovery_front || "$scheduler" == node_rules_recovery || "$scheduler" == node_rules_recovery_online || "$scheduler" == node_search_elastic || "$scheduler" == node_search_local || "$scheduler" == node_search_idle || "$scheduler" == node_search_remote || "$scheduler" == node_search_online || "$scheduler" == node_search_full || "$scheduler" == static || "$scheduler" == cavity || "$scheduler" == repair || "$scheduler" == frontier || "$scheduler" == node_rules_fixed || "$scheduler" == node_rules_elastic || "$scheduler" == node_original || "$scheduler" == node_native || "$scheduler" == node_scoped || "$scheduler" == node_guarded || "$scheduler" == node_fixed || "$scheduler" == node_lend || "$scheduler" == node_model || "$scheduler" == node_tail || "$scheduler" == node_budget || "$scheduler" == node_priority || "$scheduler" == node_reserved || "$scheduler" == node_elastic || "$scheduler" == node_stage || "$scheduler" == node_reclaim || "$scheduler" == node_selective || "$scheduler" == node_once || "$scheduler" == node_phaseaware ]] || { echo "未知内核策略：${scheduler}" >&2;exit 2; }
    done
    if [[ " ${KERNEL_SCHEDULERS} " == *" node_"* ]]; then
        [[ "${KERNEL_THREAD_COUNTS}" == "${CPUS_PER_TASK}" ]] && ((CPUS_PER_TASK>=2 && RANKS_PER_NODE>=2)) || {
            echo "节点协作要求单一初始线程数等于每进程预留核数，且每节点至少2进程、每进程至少2核。" >&2;exit 2;
        }
        for count in ${PROCESS_COUNTS}; do
            ((count>=RANKS_PER_NODE && count%RANKS_PER_NODE==0)) || { echo "协作实验进程数须填满节点。" >&2;exit 2; }
        done
    fi
    [[ -n "${KERNEL_THREAD_COUNTS}" && -n "${KERNEL_SCHEDULERS}" ]] || exit 2
fi
if [[ "${EXPERIMENT_STAGE}" == communication || "${EXPERIMENT_STAGE}" == kernel ]]; then
    [[ "${BALANCE_METHOD}" == none ]] || { echo "通信基线要求 BALANCE_METHOD=none。" >&2;exit 2; }
    for algorithm in ${ALGORITHMS//,/ }; do
        [[ "$algorithm" == baseline || "$algorithm" == sparse ]] || {
            echo "通信基线仅允许 baseline sparse；历史均衡需显式选择 evaluation 和对应方法。" >&2;exit 2;
        }
    done
    PLACEMENT_ROTATION=0
elif [[ "${BALANCE_METHOD}" == none ]]; then
    echo "历史实验需在统一配置区显式指定 BALANCE_METHOD。" >&2;exit 2
fi
if [[ "${BALANCE_METHOD}" == task_queue ]]; then
    [[ "${EXPERIMENT_STAGE}" == evaluation && "${TASK_COUNT}" =~ ^[1-9][0-9]*$ ]] || {
        echo "任务调度使用 evaluation，TASK_COUNT 为正整数。" >&2;exit 2;
    }
    PLACEMENT_ROTATION=0
fi
export PARTITION_VARIANT PLACEMENT_ROTATION BALANCE_METHOD TASK_COUNT TASK_CUT_GROWTH

# Reject an older build before reserving nodes. Repeat on batch entry so
# a replaced build between submission and execution is checked as well.
if [[ "${ORDERED_MAPPING_EXPERIMENT:-0}" == 1 && "${EXPERIMENT_STAGE}" == kernel ]]; then
    experiment_root="$(cd "${SCRIPT_DIR}/.." && pwd)"
    export BINARY="${BINARY:-${experiment_root}/build/mesh_occ_mpi/mesh_occ_mpi}"
    export NETGEN_INSTALL_LIB="${NETGEN_INSTALL_LIB:-${experiment_root}/../install/lib}"
    mapping_lib="${NETGEN_INSTALL_LIB}/libnglib.so"
    for mapping_route in node_mapping_capacity node_mapping_tasks node_mapping_joint window_joint_v2 selective_validation_v2; do
        if [[ ! -x "${BINARY}" ]] || ! LC_ALL=C grep -aFq -- "${mapping_route}" "${BINARY}"; then
            printf '[映射预检] 可执行文件缺失或不包含策略 %s：%s\n' "${mapping_route}" "${BINARY}" >&2
            printf '请先同步映射研究分支的完整源码，再用原 build_project.sh 编译，或检查 BINARY 是否指向旧文件。\n' >&2
            exit 2
        fi
    done
    if [[ ! -r "${mapping_lib}" ]] || ! LC_ALL=C grep -aFq -- Ng_GetVolumeMappingScheduleStats "${mapping_lib}"; then
        printf '[映射预检] 内核库缺失或缺少第二版调度统计接口：%s\n' "${mapping_lib}" >&2
        printf '请用原 build_project.sh 安装研究分支内核，或检查 NETGEN_INSTALL_LIB 是否指向旧目录。\n' >&2
        exit 2
    fi
    printf '映射预检产物：可执行文件=%s；内核库=%s\n' "${BINARY}" "${mapping_lib}"
fi

if [[ "${HALO_EXPERIMENT:-0}" == 1 && "${EXPERIMENT_STAGE}" == kernel ]]; then
    export BINARY="${BINARY:-${SCRIPT_DIR}/../build/mesh_occ_mpi/mesh_occ_mpi}"
    if [[ ! -x "$BINARY" ]] || ! LC_ALL=C grep -aFq -- ordered_adjacency_v1 "$BINARY"; then
        echo "请先用 build_project.sh 编译本轮邻接算法。" >&2
        exit 2
    fi
fi

if [[ "${REFINE_PIPELINE_EXPERIMENT:-0}" == 1 && "${EXPERIMENT_STAGE}" == kernel ]]; then
    experiment_root="$(cd "${SCRIPT_DIR}/.." && pwd)"
    export BINARY="${BINARY:-${experiment_root}/build/mesh_occ_mpi/mesh_occ_mpi}"
    export NETGEN_INSTALL_LIB="${NETGEN_INSTALL_LIB:-${experiment_root}/../install/lib}"
    if [[ ! -x "${BINARY}" ]] || ! LC_ALL=C grep -aFq -- node_refine_flat "${BINARY}" ||
       ! LC_ALL=C grep -aFq -- ordered_children_v1 "${BINARY}" ||
       ! LC_ALL=C grep -aFq -- Ng_WriteRefinedTets "${NETGEN_INSTALL_LIB}/libnglib.so"; then
        echo "体细化程序或内核库未更新，请先用 build_project.sh 重新编译。" >&2
        exit 2
    fi
fi

# 登录节点：转入提交驱动；计算作业：继续执行下方 worker（工作进程）逻辑。
if [[ "${MESH_EXPERIMENT_WORKER:-0}" != 1 ]]; then
    export MESH_EXPERIMENT_DRIVER_READY=1
    exec "${SCRIPT_DIR}/submit_experiments.sh" "$@"
fi

if [[ "${EXPERIMENT_STAGE}" == kernel ]]; then
    kernel_root="${RUN_ROOT:?}";kernel_failures=0
    if [[ "${NODE_SCALING}" == 1 ]]; then
        # Always publish completion/failure, including launch failures.
        scaling_finish() {
            local rc=$?
            trap - EXIT
            python3 "${SCRIPT_DIR}/analyze_node_scaling.py" "${kernel_root}" \
                --mark-ranks "${PROCESS_COUNT}" --exit-code "$rc" || rc=1
            if [[ -n "${WORKLOAD_ROOT:-}" ]]; then
                python3 "${SCRIPT_DIR}/analyze_node_scaling.py" "${WORKLOAD_ROOT}" --workload-summary || rc=1
            fi
            exit "$rc"
        }
        trap scaling_finish EXIT
    fi
    if [[ -n "${RULE_SEARCH_BATCH_ROOT:-}" ]]; then
        rule_batch_finish() {
            local rc=$?
            trap - EXIT
            python3 "${SCRIPT_DIR}/rule_search_batch.py" "${RULE_SEARCH_BATCH_ROOT}" \
                --mark "${RULE_SEARCH_BATCH_GROUP}/levels${LEVELS}/p${PROCESS_COUNT}" --exit-code "$rc" || \
                printf '整批状态或汇总更新失败；保留实验退出码 %s，请检查逐规模结果并重建汇总。\n' "$rc" >&2
            exit "$rc"
        }
        trap rule_batch_finish EXIT
        python3 "${SCRIPT_DIR}/rule_search_batch.py" "${RULE_SEARCH_BATCH_ROOT}" \
            --mark "${RULE_SEARCH_BATCH_GROUP}/levels${LEVELS}/p${PROCESS_COUNT}" --running || \
            printf '整批状态或汇总更新失败；继续本规模实验，详情见本作业日志。\n' >&2
    fi
    mkdir -p "${kernel_root}/p${PROCESS_COUNT:?}"
    read -r -a schedulers <<< "${KERNEL_SCHEDULERS}"
    declare -A invalid_warmup=()
    # Interleave strategy runs by repetition; rotate which strategy runs first.
    # Each child retains the full plan/signature, but runs only this repetition.
    for ((kr=1-WARMUPS;kr<=REPEATS;++kr)); do
      for threads in ${KERNEL_THREAD_COUNTS}; do
        for ((ks=0;ks<${#schedulers[@]};++ks)); do
          scheduler="${schedulers[$(((ks+kr+WARMUPS-1)%${#schedulers[@]}))]}"
          variant_key="${scheduler}_t${threads}"
          if ((kr>0)) && [[ "${invalid_warmup[$variant_key]:-0}" == 1 ]]; then
              continue
          fi
          variant="${kernel_root}/kernel_${scheduler}_t${threads}"
          variant_algorithms="${ALGORITHMS}"
          if [[ "$scheduler" == node_engineered_halo || "$scheduler" == node_engineered_pipeline || "$scheduler" == node_engineered_refine_hash || "$scheduler" == node_engineered_refine || ( ( "${HALO_EXPERIMENT:-0}" == 1 || "${REFINE_PIPELINE_EXPERIMENT:-0}" == 1 || "${REFINEMENT_ABLATION:-0}" == 1 || "${ORDERED_MAPPING_EXPERIMENT:-0}" == 1 ) && "$scheduler" == node_engineered ) ]]; then
              variant_algorithms="baseline"
          elif [[ "$scheduler" == node_engineered ]]; then
              # Same fixed-core kernel in both arms isolates communication cost.
              variant_algorithms="baseline sparse"
          elif [[ "${OVERALL_COMPARISON:-0}" == 1 && "$scheduler" == node_original ]]; then
              variant_algorithms="baseline"
          elif [[ "${COMMUNICATION_ABLATION}" == 1 && "$scheduler" == node_original &&
                " ${ALGORITHMS//,/ } " != *" baseline "* ]]; then
              variant_algorithms="baseline ${ALGORITHMS}"
          fi
          if ! EXPERIMENT_STAGE=communication KERNEL_REPEAT="$kr" KERNEL_THREADS="$threads" KERNEL_SCHEDULER="$scheduler" \
               ALGORITHMS="$variant_algorithms" RUN_ROOT="$variant" bash "${SCRIPT_DIR}/run_experiments.sh"; then
              kernel_failures=$((kernel_failures+1))
              if ((kr<=0)) && [[ "${RULE_SEARCH_EXPERIMENT:-0}" == 1 ]]; then
                  invalid_warmup[$variant_key]=1
                  printf '预热验证失败：%s；跳过该策略的正式计时，保留诊断并继续其他策略。\n' "$variant_key" >&2
              fi
          fi
        done
      done
    done
    python3 "${SCRIPT_DIR}/analyze_results.py" "$kernel_root" --kernel-overview --kernel-ranks "$PROCESS_COUNT"
    ((kernel_failures==0)) || exit 1
    exit 0
fi

[[ -r "${SCRIPT_DIR}/cluster_env.sh" && -r "${SCRIPT_DIR}/analyze_results.py" ]] || {
    echo "Cannot locate strong_scaling source directory: ${SCRIPT_DIR}" >&2
    exit 2
}
source "${SCRIPT_DIR}/cluster_env.sh"
PROCESS_COUNT="${PROCESS_COUNT:?worker requires PROCESS_COUNT}"
RUN_ROOT="${RUN_ROOT:?worker requires RUN_ROOT}"
BINARY="${BINARY:-${REPOSITORY_ROOT}/build/mesh_occ_mpi/mesh_occ_mpi}"
cleanup_args=()
case "${CLEANUP_RESULTS}" in
    0) cleanup_args+=(--keep-artifacts) ;;
    1) ;;
    *) echo "CLEANUP_RESULTS must be 0 or 1" >&2; exit 2 ;;
esac
command -v flock >/dev/null || { echo "Missing flock (run directory locking)" >&2; exit 2; }
read -r -a algorithms <<< "${ALGORITHMS//,/ }"
read -r -a timings <<< "${TIMING_MODES//,/ }"
read -r -a seeds <<< "${PARTITION_SEEDS//,/ }"
declare -A seen_seeds=()
for seed in "${seeds[@]}"; do
    [[ "${seed}" =~ ^(-1|0|[1-9][0-9]*)$ && ${#seed} -le 10 ]] && (( seed<=2147483647 )) || {
        echo "Invalid partition seed: ${seed}" >&2; exit 2;
    }
    [[ -z "${seen_seeds[${seed}]:-}" ]] || { echo "Duplicate partition seed" >&2; exit 2; }
    seen_seeds[${seed}]=1
done
(( ${#seeds[@]} > 0 )) || { echo "Missing partition seeds" >&2; exit 2; }
[[ "${PARTITION_VARIANT}" == cell_order_v1 || "${PARTITION_VARIANT}" == metis_seed ]] || exit 2
[[ "${PLACEMENT_ROTATION}" == 0 || "${PLACEMENT_ROTATION}" == 1 ]] || exit 2
if [[ "${EXPERIMENT_STAGE}" == calibration ]]; then
    (( ${#seeds[@]} >= 3 && REPEATS >= 3 )) && [[ "${PLACEMENT_ROTATION}" == 1 ]] || {
        echo "第三次校准需要至少3组分区、3次正式重复及节点轮换；修改统一配置区。" >&2; exit 2;
    }
fi
resource_evaluation=0
if [[ "${EXPERIMENT_STAGE}" == evaluation && "${BALANCE_METHOD}" == node_mapping ]]; then
    resource_evaluation=1
    [[ "${PARTITION_SEEDS}" == 41 && "${PARTITION_VARIANT}" == cell_order_v1 ]] || {
        echo "节点映射本轮固定使用留出分区 41；-1/17 已用于训练。" >&2;exit 2;
    }
fi
[[ "${BALANCE_METHOD}" == none || "${BALANCE_METHOD}" == node_mapping || "${BALANCE_METHOD}" == boundary || "${BALANCE_METHOD}" == task_queue ]] || exit 2
read -r -a mpi_extra <<< "${MPI_EXTRA_ARGS}"
for a in "${algorithms[@]}"; do
    case "$a" in baseline|balance|sparse|combined) ;; *) echo "Unknown algorithm: $a" >&2; exit 2;; esac
done
for mode in "${timings[@]}"; do
    case "$mode" in natural|split) ;; *) echo "Unknown timing mode: $mode" >&2; exit 2;; esac
done
[[ "${PROCESS_COUNT}" =~ ^[1-9][0-9]*$ && "${REPEATS}" =~ ^[1-9][0-9]*$ &&
   "${WARMUPS}" =~ ^[0-9]+$ && "${RANKS_PER_NODE}" =~ ^[1-9][0-9]*$ &&
   "${TIMEOUT_SECONDS}" =~ ^[1-9][0-9]*$ ]] || { echo "Invalid run counts" >&2; exit 2; }
[[ -x "${BINARY}" && -f "${INPUT_PATH}" ]] || { echo "Missing executable or input: ${BINARY}, ${INPUT_PATH}" >&2; exit 2; }
(( ${#algorithms[@]} > 0 && ${#timings[@]} > 0 )) || exit 2

if ((KERNEL_THREADS>0)); then
    [[ -r "${NETGEN_INSTALL_LIB}/libnglib.so" ]] || { echo "缺少本次内核库，请先运行 build_project.sh。" >&2;exit 2; }
    MESH_KERNEL_SHA256="$(sha256sum "${NETGEN_INSTALL_LIB}/libnglib.so" | cut -d ' ' -f1)"
    export MESH_KERNEL_SHA256
fi
export MESH_INPUT_SHA256="$(sha256sum "${INPUT_PATH}" | cut -d ' ' -f1)"
export MESH_BINARY_SHA256="$(sha256sum "${BINARY}" | cut -d ' ' -f1)"
# Optional label supplied by the user; experiment scripts do not invoke Git.
export MESH_SOURCE_REVISION="${MESH_SOURCE_REVISION:-manual}"
export MESH_MODEL_SHA256="none"
model_args=()
export MESH_CAPACITY_SHA256="none"
resource_check=()
if ((resource_evaluation)); then
    model="${RUN_ROOT}/models/p${PROCESS_COUNT}.mapping"
    resource_check=(--model "${model}" --target-ranks "${PROCESS_COUNT}" --levels "${LEVELS}"
                    --refines "${REFINES}" --rpn "${RANKS_PER_NODE}")
    python3 "${SCRIPT_DIR}/resource_model.py" "${resource_check[@]}"
    export MESH_MODEL_SHA256="$(sha256sum "${model}" | cut -d ' ' -f1)"
    model_args=(--resource-model "${model}" --min-gain-seconds "${MIN_GAIN_SECONDS}"
                --min-gain-fraction "${MIN_GAIN_FRACTION}")
elif [[ "${EXPERIMENT_STAGE}" == evaluation && "${BALANCE_METHOD}" != task_queue ]]; then
    model="${RUN_ROOT}/models/p${PROCESS_COUNT}.model"
    python3 "${SCRIPT_DIR}/fit_cost_model.py" --verify "${model}" --levels "${LEVELS}" --refines "${REFINES}" \
        --target-ranks "${PROCESS_COUNT}" --input-sha "${MESH_INPUT_SHA256}" --binary-sha "${MESH_BINARY_SHA256}" \
        --maxh "${MAXH}" --minh "${MINH}" --threads "${OMP_NUM_THREADS}" --require-sampling --variant "${PARTITION_VARIANT}"
    export MESH_MODEL_SHA256="$(sha256sum "${model}" | cut -d ' ' -f1)"
    model_args=(--phase-model "${model}" --min-gain-seconds "${MIN_GAIN_SECONDS}"
                --min-gain-fraction "${MIN_GAIN_FRACTION}" --closure-growth "${CLOSURE_GROWTH}"
                --search-seconds "${SEARCH_SECONDS}")
fi
# Every submitted job has the SAME earliest launch time; no serial dependencies.
while (( $(date +%s) < ${START_EPOCH:-0} )); do
    remaining=$(( START_EPOCH - $(date +%s) ))
    (( remaining > 30 )) && remaining=30
    (( remaining > 0 )) && sleep "${remaining}"
done
pdir="${RUN_ROOT}/p${PROCESS_COUNT}"
mkdir -p "${pdir}"
status_file="${pdir}/run_status.tsv"
[[ -f "${status_file}" ]] || printf 'algorithm\ttiming\trepeat\texit_code\tdirectory\tpartition_seed\n' > "${status_file}"
failure_file="${pdir}/failures.log"
launch=("${MPI_LAUNCHER}" "${mpi_extra[@]}" -n "${PROCESS_COUNT}")
case "$(basename "${MPI_LAUNCHER}")" in yhrun|srun)
    launch+=(-N "$(( (PROCESS_COUNT+RANKS_PER_NODE-1)/RANKS_PER_NODE ))")
    if ((KERNEL_THREADS>0)); then
        binding=cores
        [[ "${EXPERIMENT_PRESET}" != cooperate && "${KERNEL_SCHEDULER}" != node_* ]] || binding=threads
        launch+=(--cpus-per-task "${CPUS_PER_TASK}" --cpu-bind "${binding}")
    fi
    [[ "${EXPERIMENT_STAGE}" == legacy ]] || launch+=(--ntasks-per-node "${RANKS_PER_NODE}" --distribution block)
    ;;
esac
common=(-i "${INPUT_PATH}" -l "${LEVELS}" -r "${REFINES}" --maxh "${MAXH}" --minh "${MINH}" -adj
        --partition-variant "${PARTITION_VARIANT}")
if [[ "${EXPERIMENT_STAGE}" == communication ]]; then
    common+=(--communication-only)
else
    common+=(--balance-sweeps "${BALANCE_SWEEPS}" --cut-growth "${CUT_GROWTH}" --cost-weights "${COST_WEIGHTS}"
             "${model_args[@]}")
fi
if ((KERNEL_THREADS>0)); then
    common+=(--kernel-threads "${KERNEL_THREADS}" --kernel-scheduler "${KERNEL_SCHEDULER}")
fi
if [[ "${BALANCE_METHOD}" == task_queue ]]; then
    (( PROCESS_COUNT>=2 && TASK_COUNT>=PROCESS_COUNT-1 )) || { echo "TASK_COUNT 必须不少于进程数减一。" >&2;exit 2; }
    common+=(--mesh-tasks "${TASK_COUNT}" --task-cut-growth "${TASK_CUT_GROWTH}")
fi
config_text="$(printf '%s\n' "${PROCESS_COUNT}" "${ALGORITHMS}" "${TIMING_MODES}" "${REPEATS}" "${WARMUPS}" "${common[@]}" "PARTITION_SEEDS=${PARTITION_SEEDS}" "PLACEMENT_ROTATION=${PLACEMENT_ROTATION}" "RANKS_PER_NODE=${RANKS_PER_NODE}" "SOURCE_REVISION=${MESH_SOURCE_REVISION}" "OMP_NUM_THREADS=${OMP_NUM_THREADS}" "CPUS_PER_TASK=${CPUS_PER_TASK}" "MESH_KERNEL_SHA256=${MESH_KERNEL_SHA256:-none}" "KERNEL_ORDER=interleaved_v2" "QUALITY_WARMUP=${QUALITY_WARMUP}" "COMMUNICATION_ABLATION=${COMMUNICATION_ABLATION}" "EXPERIMENT_STAGE=${EXPERIMENT_STAGE}" "MODEL_SHA256=${MESH_MODEL_SHA256}"; sha256sum "${BINARY}" "${INPUT_PATH}")"
if [[ -f "${pdir}/configuration.txt" && "$(cat "${pdir}/configuration.txt")" != "${config_text}" ]]; then
    echo "Existing results use another configuration; choose a new RUN_ROOT." >&2
    exit 2
fi
printf '%s\n' "${config_text}" > "${pdir}/configuration.txt"

# Execute dependency/exception probes once in each candidate quality warmup.
# The program is already built by build_project.sh; compute jobs never compile.
if [[ ( "${KERNEL_SCHEDULER}" == node_rules_recovery_dag || "${KERNEL_SCHEDULER}" == node_rules_recovery_dag_compact || "${KERNEL_SCHEDULER}" == node_rules_recovery_dag_stream ) && "${KERNEL_REPEAT:-0}" == 0 ]]; then
    dag_probe="${REPOSITORY_ROOT}/build/recovery_dag_probe"
    [[ -x "${dag_probe}" ]] || { echo "缺少恢复依赖检查程序，请先运行原 build_project.sh。" >&2; exit 2; }
    probe_launch=("${MPI_LAUNCHER}" "${mpi_extra[@]}" -n 1)
    case "$(basename "${MPI_LAUNCHER}")" in yhrun|srun)
        probe_launch+=(-N 1 --cpus-per-task 4 --cpu-bind cores);;
    esac
    sha256sum "${dag_probe}" > "${pdir}/smoothing_dependency_probe.sha256"
    if ! timeout --kill-after=5s 30s "${probe_launch[@]}" "${dag_probe}" > "${pdir}/smoothing_dependency_probe.txt" 2>&1; then
        echo "恢复依赖调度检查失败或超时；保留日志并跳过此候选。" >&2; exit 2
    fi
    grep -Fxq "RECOVERY_DAG_PROBE_PASS 20" "${pdir}/smoothing_dependency_probe.txt" || {
        echo "恢复依赖检查版本不符，请用原 build_project.sh 重新编译。" >&2; exit 2;
    }
fi

# 每个并行作业先用一个进程检查其正式分区规模，不生成细网格。
# 只保留三份粗单元归属与一个摘要；失败立即停止本规模的昂贵采样。
preflight="${pdir}/partition_preflight"
preflight_seeds=("${seeds[@]}")
((resource_evaluation==0)) || preflight_seeds+=(-1)
preflight_failed() {
    printf '分区预检未通过，未启动细网格采样。请查看 partition_preflight/run.log。\n' > "${pdir}/RESULT_SUMMARY.txt"
    cat "${pdir}/RESULT_SUMMARY.txt" >&2
    exit 2
}
if [[ "${EXPERIMENT_STAGE}" != legacy && "${EXPERIMENT_STAGE}" != communication && "${BALANCE_METHOD}" != task_queue ]]; then
    mkdir -p "${preflight}"
    preflight_check=(--levels "${LEVELS}" --refines "${REFINES}" --target-ranks "${PROCESS_COUNT}"
        --input-sha "${MESH_INPUT_SHA256}" --binary-sha "${MESH_BINARY_SHA256}"
        --maxh "${MAXH}" --minh "${MINH}" --threads "${OMP_NUM_THREADS}"
        --seeds "${preflight_seeds[@]}" --variant "${PARTITION_VARIANT}")
    if [[ -f "${preflight}/manifest.json" ]]; then
        python3 "${SCRIPT_DIR}/fit_cost_model.py" --verify-preflight "${preflight}" "${preflight_check[@]}" \
            >> "${preflight}/run.log" 2>&1 || preflight_failed
    else
        probe=("${MPI_LAUNCHER}" "${mpi_extra[@]}" -n 1)
        case "$(basename "${MPI_LAUNCHER}")" in yhrun|srun) probe+=(-N 1 --ntasks-per-node 1);; esac
        if ! timeout "${TIMEOUT_SECONDS}" "${probe[@]}" "${BINARY}" \
            -i "${INPUT_PATH}" -l "${LEVELS}" -r "${REFINES}" --maxh "${MAXH}" --minh "${MINH}" \
            --algorithm sparse --partition-variant "${PARTITION_VARIANT}" --profile-core-only \
            --preflight-parts "${PROCESS_COUNT}" --preflight-seeds "${preflight_seeds[*]}" \
            --preflight-dir "${preflight}" -o "${preflight}/mesh/" > "${preflight}/run.log" 2>&1; then
            preflight_failed
        fi
        python3 "${SCRIPT_DIR}/fit_cost_model.py" --seal-preflight "${preflight}" \
            "${preflight_check[@]}" --binary "${BINARY}" >> "${preflight}/run.log" 2>&1 || preflight_failed
    fi
    export MESH_PREFLIGHT_SHA256="$(sha256sum "${preflight}/manifest.json" | cut -d ' ' -f1)"
fi
# 一次当前节点参考预热，冻结能力后运行全部四组；不新增校准作业。
if ((resource_evaluation)); then
    capacity="${pdir}/node_capacities.txt"
    python3 "${SCRIPT_DIR}/resource_model.py" "${resource_check[@]}" --preflight "${preflight}"
    if [[ ! -f "${capacity}" ]]; then
        if [[ -n "$(find "${pdir}" -path '*/repeat_*/SUCCESS' -print -quit)" ]]; then
            echo "已有正式结果但节点能力文件缺失，不能重估后混用；请使用新结果目录。" >&2;exit 2
        fi
        warm="${pdir}/capacity_warmup"
        mkdir -p "${warm}"
        export MESH_PARTITION_SIGNATURE="$(python3 - "${preflight}/manifest.json" <<'REFERENCE'
import json,sys
print(json.load(open(sys.argv[1]))['partitions']['-1']['signature'])
REFERENCE
        )"
        started=$(date +%s)
        if ! timeout "${TIMEOUT_SECONDS}" "${launch[@]}" "${BINARY}" "${common[@]}" \
            --algorithm sparse --partition-seed -1 --rank-shift 0 \
            --partition-reference "${preflight}/seed_-1.labels" --profile-core-only --profile-natural \
            --profile-dir "${warm}" --profile-experiment capacity_warmup --profile-repeat 0 \
            -o "${warm}/mesh/" > "${warm}/run.log" 2>&1; then
            echo "节点能力预热失败；查看 capacity_warmup/run.log。" > "${pdir}/RESULT_SUMMARY.txt"
            exit 2
        fi
        python3 "${SCRIPT_DIR}/analyze_results.py" "${warm}" --finish-run "${cleanup_args[@]}"
        profile="${warm}/rank_profiles.jsonl.gz"
        [[ -f "${profile}" ]] || profile="${warm}/rank_profiles.jsonl"
        python3 "${SCRIPT_DIR}/resource_model.py" "${resource_check[@]}" --preflight "${preflight}" \
            --profile "${profile}" --output "${capacity}" --elapsed "$(( $(date +%s)-started ))"
    fi
    python3 "${SCRIPT_DIR}/resource_model.py" "${resource_check[@]}" --preflight "${preflight}" \
        --verify-capacity "${capacity}"
    export MESH_CAPACITY_SHA256="$(sha256sum "${capacity}" | cut -d ' ' -f1)"
    common+=(--rank-capacities "${capacity}")
fi
# 可选独立面参考检查；默认全量审计已将参考检查合并到自然预热轮。
if [[ "${VERIFY_FACES}" == 1 ]]; then
  for seed in "${seeds[@]}"; do
    verify_algorithms="sparse combined"
    [[ "${EXPERIMENT_STAGE}" != communication ]] || verify_algorithms="sparse"
    for a in ${verify_algorithms}; do
        checkdir="${pdir}/verify_${a}_seed${seed}"
        mkdir -p "${checkdir}"
        timeout "${TIMEOUT_SECONDS}" "${launch[@]}" "${BINARY}" "${common[@]}" \
            --algorithm "${a}" --partition-seed "${seed}" --verify-faces -v -o "${checkdir}/" > "${checkdir}/run.log" 2>&1 || exit $?
    done
  done
fi
python3 - "${pdir}/plan.json" "${PROCESS_COUNT}" "${REPEATS}" "${ALGORITHMS}" "${TIMING_MODES}" "${PARTITION_SEEDS}" "${QUALITY_WARMUP}" <<'PLAN'
import json,pathlib,sys
path,n,repeats,algorithms,timings,seeds,quality=sys.argv[1:]
pathlib.Path(path).write_text(json.dumps(dict(ranks=int(n), repeats=int(repeats),
    algorithms=algorithms.replace(',', ' ').split(), timings=timings.replace(',', ' ').split(),
    partition_seeds=list(map(int,seeds.replace(',', ' ').split())), quality_warmup=quality=="1")))
PLAN
failures=0
# Negative/zero repeats are warmups. Rotate mode order to avoid always giving
# one algorithm the first file-cache/allocator state. No cache eviction code.
for ((rep=1-WARMUPS;rep<=REPEATS;++rep)); do
  [[ -z "${KERNEL_REPEAT:-}" || "${KERNEL_REPEAT}" == "$rep" ]] || continue
  rank_shift=0
  if [[ "${PLACEMENT_ROTATION}" == 1 && "${EXPERIMENT_STAGE}" != legacy ]] && (( rep>0 )); then
    stride=$(( (PROCESS_COUNT/RANKS_PER_NODE/3)*RANKS_PER_NODE ))
    (( stride>=RANKS_PER_NODE )) || stride="${RANKS_PER_NODE}"
    rank_shift=$(( ((rep-1)%3)*stride%PROCESS_COUNT ))
  fi
  for ((s=0;s<${#seeds[@]};++s)); do
    seed="${seeds[$(( (s+rep+WARMUPS-1)%${#seeds[@]} ))]}"
    reference_args=()
    if [[ "${EXPERIMENT_STAGE}" != legacy && "${EXPERIMENT_STAGE}" != communication && "${BALANCE_METHOD}" != task_queue ]]; then
        reference_args=(--partition-reference "${preflight}/seed_${seed}.labels")
        export MESH_PARTITION_SIGNATURE="$(python3 - "${preflight}/manifest.json" "${seed}" <<'SIGNATURE'
import json,sys
print(json.load(open(sys.argv[1]))['partitions'][sys.argv[2]]['signature'])
SIGNATURE
        )"
    fi
    for mode in "${timings[@]}"; do
        for ((j=0;j<${#algorithms[@]};++j)); do
            a="${algorithms[$(( (j+rep+WARMUPS-1)%${#algorithms[@]} ))]}"
            out="${pdir}/${a}_${mode}/repeat_${rep}"
            [[ "${seed}" == -1 ]] || out="${pdir}/${a}_seed${seed}_${mode}/repeat_${rep}"
            mkdir -p "${out}"
            exec 9>>"${out}/.run.lock"
            if ! flock -n 9; then
                echo "Run directory is busy: ${out}" >&2
                failures=$((failures+1));exec 9>&-;continue
            fi
            if [[ "${RESUME}" == 1 && -f "${out}/SUCCESS" &&
                  ( -f "${out}/rank_profiles.jsonl" || -f "${out}/rank_profiles.jsonl.gz" || -f "${out}/analysis_metrics.json" ) ]]; then
                exec 9>&-;continue
            fi
            rm -f "${out}/SUCCESS" "${out}/rank_profiles.jsonl" "${out}/rank_profiles.jsonl.gz" "${out}/run.log.gz" "${out}/quality_summary.json" "${out}/analysis_metrics.json" "${out}/failure_summary.txt" "${out}/failure_diagnostics.json" "${out}/execution_context.json"
            touch "${out}/RUNNING"
            args=("${common[@]}" --algorithm "${a}" --partition-seed "${seed}" --rank-shift "${rank_shift}"
                  "${reference_args[@]}" --profile-core-only --profile-dir "${out}"
                  --profile-experiment "${a}" --profile-repeat "${rep}" -o "${out}/mesh/")
            [[ "${mode}" == natural ]] && args+=(--profile-natural)
            if [[ "${QUALITY_WARMUP}" == 1 && "$rep" == 0 && "$mode" == natural ]]; then
                args+=(--validate-volume)
                [[ "$a" != sparse ]] || args+=(--verify-faces)
            fi
            launch_attempt=0
            while :; do
                rc=0
                launch_started_epoch="$(date +%s)"
                launch_started_seconds=$SECONDS
                timeout --kill-after=30s "${TIMEOUT_SECONDS}" "${launch[@]}" "${BINARY}" "${args[@]}" > "${out}/run.log" 2>&1 || rc=$?
                launch_elapsed_seconds=$((SECONDS-launch_started_seconds))
                python3 "${SCRIPT_DIR}/collect_failure_diagnostics.py" "${out}" \
                    --record-execution --exit-code "$rc" --launcher "${MPI_LAUNCHER}" \
                    --started-epoch "$launch_started_epoch" --elapsed-seconds "$launch_elapsed_seconds" \
                    --timeout-seconds "${TIMEOUT_SECONDS}" || \
                    printf '运行上下文保存失败；保留启动器退出码 %s：%s\n' "$rc" "$out" >&2
                ((rc!=0)) || break
                if ! python3 "${SCRIPT_DIR}/collect_failure_diagnostics.py" "${out}" \
                    --check-launch-retry --exit-code "$rc" --launcher "${MPI_LAUNCHER}" \
                    --job-id "${SLURM_JOB_ID:-}"; then
                    break
                fi
                # 每次明确的启动失败均独立保留，成功轮清理也不删除这些记录。
                mkdir -p "${out}/launch_attempts"
                attempt_dir="$(mktemp -d "${out}/launch_attempts/attempt-XXXXXX")"
                cp "${out}/run.log" "${attempt_dir}/diagnostic.txt"
                if [[ -f "${out}/execution_context.json" ]]; then
                    cp "${out}/execution_context.json" "${attempt_dir}/execution_context.json"
                fi
                printf 'job_id=%s\nattempt=%s\nexit_code=%s\nrepeat=%s\nretry_limit=%s\n' \
                    "${SLURM_JOB_ID}" "$((launch_attempt+1))" "$rc" "$rep" "${LAUNCH_START_RETRIES}" \
                    > "${attempt_dir}/metadata.txt"
                ((launch_attempt<LAUNCH_START_RETRIES)) || break
                launch_attempt=$((launch_attempt+1))
                echo "资源确认超时，程序尚未启动；保持本轮参数重试 ${launch_attempt}/${LAUNCH_START_RETRIES}：${out}" >&2
                sleep "$((LAUNCH_RETRY_DELAY_SECONDS*launch_attempt))"
            done
            rm -f "${out}/RUNNING"
            exec 9>&-
            if ((rc==0)); then
                finalize_error=""
                if ! finalize_error="$(python3 "${SCRIPT_DIR}/analyze_results.py" "${out}" --finish-run "${cleanup_args[@]}" 2>&1)"; then
                    rc=1
                    printf '%s/%s seed %s repeat %s: %s\n' "${a}" "${mode}" "${seed}" "${rep}" "${finalize_error}" >> "${failure_file}"
                fi
            fi
            if ((rc!=0)); then
                failures=$((failures+1))
                # 导出细粒度质量错误与匹配当前二进制的调用位置；不改变原失败退出码。
                python3 "${SCRIPT_DIR}/collect_failure_diagnostics.py" "${out}" --exit-code "$rc" --scheduler-accounting || {
                    printf '退出码：%s\n故障诊断导出失败；原始 run.log 保留。\n' "$rc" > "${out}/failure_summary.txt"
                }
            fi
            printf '%s\t%s\t%s\t%s\t%s\t%s\n' "${a}" "${mode}" "${rep}" "${rc}" "${out}" "${seed}" >> "${status_file}"
        done
    done
  done
done
if [[ -n "${KERNEL_REPEAT:-}" && "${KERNEL_REPEAT}" != "${REPEATS}" ]]; then
    ((failures==0));exit $?
fi
[[ "${EXPERIMENT_STAGE}" == calibration ]] && cleanup_args+=(--require-calibration)
python3 "${SCRIPT_DIR}/analyze_results.py" "${pdir}" "${cleanup_args[@]}" || exit $?
((failures==0)) || exit 1




