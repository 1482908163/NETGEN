#!/usr/bin/env bash
set -Eeuo pipefail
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

# Compatibility: direct calls enter the same unified configuration first.
if [[ "${MESH_EXPERIMENT_DRIVER_READY:-0}" != 1 ]]; then
    exec "${SCRIPT_DIR}/run_experiments.sh" "$@"
fi

REPOSITORY_ROOT="$(cd "${SCRIPT_DIR}/.." && pwd)"
# Optional label supplied by the user; experiment scripts do not invoke Git.
export MESH_SOURCE_REVISION="${MESH_SOURCE_REVISION:-manual}"
export RUN_ROOT="${RUN_ROOT:-${REPOSITORY_ROOT}/strong_scaling_results/mesh_algorithms_$(date +%Y%m%d-%H%M%S)}"
export START_EPOCH="${START_EPOCH:-$(( $(date +%s)+START_DELAY_SECONDS ))}"
if [[ "${ENGINEERING_BASELINE_REQUIRED:-0}" == 1 && -z "${ENGINEERING_BATCH_ROOT:-}" ]]; then
    export ENGINEERING_BATCH_ROOT="${RUN_ROOT}"
    python3 - "${RUN_ROOT}" <<'ENGINEERING_PLAN'
import json, os, pathlib, sys
root=pathlib.Path(sys.argv[1]);root.mkdir(parents=True,exist_ok=True)
schedulers=os.environ['KERNEL_SCHEDULERS'].split()
arms=[dict(scheduler=s,algorithm=a) for s in schedulers
      for a in (('baseline',) if s in ('node_engineered_refine','node_engineered_refine_hash','node_engineered_pipeline','node_engineered_halo') or (s=='node_engineered' and (os.environ.get('HALO_EXPERIMENT')=='1' or os.environ.get('REFINE_PIPELINE_EXPERIMENT')=='1' or os.environ.get('REFINEMENT_ABLATION')=='1' or os.environ.get('ORDERED_MAPPING_EXPERIMENT')=='1')) else ('baseline','sparse') if s=='node_engineered' else ('baseline',) if s=='node_original' else os.environ['ALGORITHMS'].replace(',',' ').split())]
counts=list(map(int,os.environ['PROCESS_COUNTS'].replace(',',' ').split()))
levels=list(map(int,os.environ.get('RULE_SEARCH_LEVELS',os.environ['LEVELS']).replace(',',' ').split()))
repeats=int(os.environ['REPEATS']);seeds=os.environ['PARTITION_SEEDS'].split()
total=len(arms)*len(counts)*len(levels)*len(seeds)*(1+repeats)
plan=dict(schema='engineering_baseline_v1',baseline='node_engineered/baseline',
          baseline_contract='fixed_recovery_v1',arms=arms,process_counts=counts,levels=levels,
          refines=int(os.environ['REFINES']),threads=int(os.environ['CPUS_PER_TASK']),
          ranks_per_node=int(os.environ['RANKS_PER_NODE']),seeds=list(map(int,seeds)),
          warmups=1,repeats=repeats,total_runs=total,start_epoch=int(os.environ['START_EPOCH']))
if os.environ.get('EXCLUDE_NODES'):
    plan['excluded_nodes']=os.environ['EXCLUDE_NODES']
if os.environ.get('REFINEMENT_ABLATION')=='1':
    plan.update(refinement_ablation=True,matched_baseline='node_engineered_refine/baseline',
                matched_baseline_contract='fixed_recovery_refine_v1')
if os.environ.get('REFINEMENT_INDEX_ABLATION')=='1':
    plan.update(refinement_index_ablation=True,matched_baseline='node_engineered_refine_hash/baseline',
                matched_baseline_contract='fixed_recovery_refine_hash_v1')
if os.environ.get('ORDERED_MAPPING_EXPERIMENT')=='1':
    plan.update(ordered_mapping_study='rule_tail_v2',
                source_revision=os.environ.get('MESH_SOURCE_REVISION','manual'),
                research_reference='node_rules_recovery_refine_hash/sparse',
                frozen_source='5e4dd6115f5b825cffc5b52742d1b074e6aa58ad')
if os.environ.get('HALO_EXPERIMENT')=='1':
    plan.update(halo_study='ordered_adjacency_v1',
                source_revision=os.environ.get('MESH_SOURCE_REVISION','manual'),
                research_reference='node_refine_overlap/sparse',
                matched_baseline='node_engineered_halo/baseline',
                full_audits=['node_engineered','node_refine_overlap'])
if os.environ.get('REFINE_PIPELINE_EXPERIMENT')=='1':
    plan.update(refine_pipeline_study='ordered_children_v1',
                source_revision=os.environ.get('MESH_SOURCE_REVISION','manual'),
                research_reference='node_rules_recovery_refine_hash/sparse',
                matched_baseline='node_engineered_pipeline/baseline')
path=root/'engineering_baseline_plan.json'
if path.exists():
    old=json.loads(path.read_text())
    if {k:v for k,v in old.items() if k!='start_epoch'}!={k:v for k,v in plan.items() if k!='start_epoch'}:
        raise SystemExit('同一目录已有不同工程对照计划，请使用新结果目录。')
path.write_text(json.dumps(plan,ensure_ascii=False,indent=2)+'\n')
print(f'工程基准对照：{len(arms)}条路线，{len(counts)*len(levels)}个独立作业，计划{total}次真实网格运行；预热与正式分开。')
ENGINEERING_PLAN
fi
# 一次提交全部计划；每个作业独立预热验证，不建立作业间串行依赖。
if [[ "${RULE_SEARCH_ALL:-0}" == 1 ]]; then
    export RULE_SEARCH_BATCH_ROOT="${RUN_ROOT}"
    python3 "${SCRIPT_DIR}/rule_search_batch.py" "${RUN_ROOT}" --initialize
    failures=0
    for group in precheck main; do
        if [[ "$group" == precheck ]]; then
            levels="$RULE_SEARCH_CHECK_LEVEL";nodes="$RULE_SEARCH_CHECK_NODES";repeats="$RULE_SEARCH_CHECK_REPEATS"
        else
            levels="$RULE_SEARCH_MAIN_LEVELS";nodes="$RULE_SEARCH_MAIN_NODES";repeats="$RULE_SEARCH_MAIN_REPEATS"
        fi
        counts=""
        for node_count in ${nodes//,/ }; do counts+="$((node_count*4)) "; done
        if ! RULE_SEARCH_ALL=0 EXPERIMENT_PRESET=rule_search RULE_SEARCH_SWEEP=1 \
            RULE_SEARCH_LEVELS="$levels" PROCESS_COUNTS="$counts" REPEATS="$repeats" \
            RULE_SEARCH_BATCH_GROUP="$group" RUN_ROOT="${RULE_SEARCH_BATCH_ROOT}/${group}" \
            bash "${SCRIPT_DIR}/run_experiments.sh" "$@"; then
            failures=$((failures+1))
        fi
    done
    python3 "${SCRIPT_DIR}/rule_search_batch.py" "${RULE_SEARCH_BATCH_ROOT}" || \
        printf '整批汇总暂未更新；已提交作业继续独立运行。\n' >&2
    printf '本轮全部实验已处理；统一查看：%s/RESULT_SUMMARY.txt\n' "${RULE_SEARCH_BATCH_ROOT}"
    ((failures==0)) || exit 1
    exit 0
fi
# Rule-search runs retain the same independent submission and shared start time.
# They do not reuse the older three-route borrowing analyzer.
if [[ "${RULE_SEARCH_SWEEP:-0}" == 1 ]]; then
    failures=0
    for level in ${RULE_SEARCH_LEVELS//,/ }; do
        [[ "$level" =~ ^[0-9]+$ ]] || { echo "非法面细化级数" >&2; exit 2; }
        if ! RULE_SEARCH_SWEEP=0 LEVELS="$level" RUN_ROOT="${RUN_ROOT}/levels${level}" \
            bash "${SCRIPT_DIR}/submit_experiments.sh" "$@"; then
            failures=$((failures+1))
        fi
    done
    printf '规则搜索结果：%s/levels*/p*/RESULT_SUMMARY.txt\n' "${RUN_ROOT}"
    ((failures==0)) || exit 1
    exit 0
fi
# 不同工作量作为独立作业同时提交，共享最早启动时刻，结果按细化级数分开。
if [[ "${WORKLOAD_SWEEP:-0}" == 1 ]]; then
    export WORKLOAD_ROOT="${RUN_ROOT}"
    python3 "${SCRIPT_DIR}/analyze_node_scaling.py" "${WORKLOAD_ROOT}" --init-workload
    failures=0
    for level in ${WORKLOAD_LEVELS//,/ }; do
        if ! WORKLOAD_SWEEP=0 LEVELS="${level}" RUN_ROOT="${WORKLOAD_ROOT}/levels${level}" \
            bash "${SCRIPT_DIR}/submit_experiments.sh" "$@"; then
            failures=$((failures+1))
            mkdir -p "${WORKLOAD_ROOT}/levels${level}"
            printf '提交失败\n' > "${WORKLOAD_ROOT}/levels${level}/submission_failed.txt"
        fi
    done
    python3 "${SCRIPT_DIR}/analyze_node_scaling.py" "${WORKLOAD_ROOT}" --workload-summary
    printf '整批结果: %s\n' "${WORKLOAD_ROOT}"
    ((failures==0)) || exit 1
    exit 0
fi
export MESH_EXPERIMENT_WORKER=1
[[ "${RANKS_PER_NODE}" =~ ^[1-9][0-9]*$ && "${START_EPOCH}" =~ ^[0-9]+$ ]] || exit 2
read -r -a counts <<< "${PROCESS_COUNTS//,/ }"
read -r -a batch_extra <<< "${SBATCH_EXTRA_ARGS:-}"
[[ -z "${EXCLUDE_NODES:-}" ]] || batch_extra+=(--exclude "${EXCLUDE_NODES}")
# 所有协作对照采用相同物理核布局，避免把超线程当额外计算核。
[[ "${EXPERIMENT_PRESET}" != cooperate ]] || batch_extra+=(--hint=nomultithread)
# Unbound rank affinity must not let two independent jobs select the same pool.
[[ "${NODE_SCALING:-0}" != 1 ]] || batch_extra+=(--exclusive)
((${#counts[@]}>0)) || exit 2
for p in "${counts[@]}"; do [[ "${p}" =~ ^[1-9][0-9]*$ ]] || exit 2; done
mkdir -p "${RUN_ROOT}"
if [[ "${BALANCE_METHOD}" == task_queue ]]; then
    for p in "${counts[@]}"; do
        (( p>=2 && TASK_COUNT>=p-1 )) || { echo "任务数须不少于进程数减一，且至少两进程。" >&2;exit 2; }
    done
fi
if [[ "${EXPERIMENT_STAGE}" == evaluation && "${BALANCE_METHOD}" != task_queue ]]; then
    [[ -n "${CALIBRATION_ROOT}" && -d "${CALIBRATION_ROOT}" ]] || {
        echo "Set CALIBRATION_ROOT in run_experiments.sh to the completed v3 multi-seed calibration directory." >&2
        exit 2
    }
    if [[ "${BALANCE_METHOD}" == node_mapping ]]; then
        [[ "${PARTITION_SEEDS}" == 41 && "${PARTITION_VARIANT}" == cell_order_v1 ]] || {
            echo "本轮映射评价使用留出分区 41。" >&2;exit 2;
        }
        python3 "${SCRIPT_DIR}/resource_model.py" --train "${CALIBRATION_ROOT}" --output "${RUN_ROOT}/models" \
            --target-ranks "${counts[@]}" --levels "${LEVELS}" --refines "${REFINES}" --rpn "${RANKS_PER_NODE}"
    else
        python3 "${SCRIPT_DIR}/fit_cost_model.py" --calibration-root "${CALIBRATION_ROOT}" \
            --target-ranks "${counts[@]}" --levels "${LEVELS}" --refines "${REFINES}" --output "${RUN_ROOT}/models" --require-v3 --require-sampling
    fi
fi
if [[ "${NODE_SCALING:-0}" == 1 ]]; then
    python3 "${SCRIPT_DIR}/analyze_node_scaling.py" "${RUN_ROOT}" --init
fi
printf '%s\n' "${counts[@]}" > "${RUN_ROOT}/requested_process_counts.txt"
failures=0
for p in "${counts[@]}"; do
    nodes=$(( (p+RANKS_PER_NODE-1)/RANKS_PER_NODE ))
    mkdir -p "${RUN_ROOT}/p${p}"
    export PROCESS_COUNT="${p}"
    job_name="mesh_p${p}"
    [[ -z "${WORKLOAD_ROOT:-}" && "${RULE_SEARCH_EXPERIMENT:-0}" != 1 ]] || job_name="mesh_l${LEVELS}_p${p}"
    command=("${SBATCH_COMMAND}" --parsable -p "${PARTITION}" -N "${nodes}" -n "${p}"
             --cpus-per-task "${CPUS_PER_TASK}" --ntasks-per-node "${RANKS_PER_NODE}" --export=ALL --job-name "${job_name}"
             --output "${RUN_ROOT}/p${p}/job-%j.log" "${batch_extra[@]}" "${SCRIPT_DIR}/run_experiments.sh")
    if [[ "${DRY_RUN}" == 1 ]]; then
        printf '%q ' "${command[@]}"; printf '\n'
    else
        if jobid=$("${command[@]}"); then
            printf '%s\t%s\n' "${p}" "${jobid}" >> "${RUN_ROOT}/submitted_jobs.tsv"
        else
            if [[ "${NODE_SCALING:-0}" == 1 ]]; then
                python3 "${SCRIPT_DIR}/analyze_node_scaling.py" "${RUN_ROOT}" --mark-ranks "$p" --exit-code 125 || true
            fi
            if [[ -n "${RULE_SEARCH_BATCH_ROOT:-}" ]]; then
                python3 "${SCRIPT_DIR}/rule_search_batch.py" "${RULE_SEARCH_BATCH_ROOT}" \
                    --mark "${RULE_SEARCH_BATCH_GROUP}/levels${LEVELS}/p${p}" --exit-code 125 || \
                    printf '提交失败状态未完成汇总：p%s；继续提交其他规模。\n' "$p" >&2
            fi
            failures=$((failures+1));printf '%s\n' "${p}" >> "${RUN_ROOT}/failed_submissions.txt"
        fi
    fi
done
printf 'Results: %s\n' "${RUN_ROOT}"
((failures==0)) || exit 1



