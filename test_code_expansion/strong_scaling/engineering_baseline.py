#!/usr/bin/env python3
"""同批工程基准对照；只读已完成结果，不启动网格或编译。

由 analyze_results.py 的 --kernel-overview 自动调用。
缺失、失败、身份/工作量/网格不一致均保留为无效比较，不筛选成功轮报收益。
"""
import csv
import json
import math
from pathlib import Path
from statistics import median

PIPELINE_MODES={'node_refine_serial':1,'node_refine_tail':2,'node_refine_overlap':3,'node_engineered_pipeline':4,'node_refine_flat':5,
                'node_halo_scan':3,'node_halo_project':3,'node_halo_stream':3,'node_engineered_halo':4}
def kernel_route(name):
    if name in ('node_engineered_pipeline','node_engineered_halo'): return 'node_engineered_refine_hash'
    if name in PIPELINE_MODES: return 'node_rules_recovery_refine_hash'
    return name

REFERENCE = ('node_engineered', 'baseline')
CONTRACT = 'fixed_recovery_v1'
WORK = ('scaling_kernel_work_sha256', 'scaling_work_sha256')
INCREMENTS = (
    ('邻居交换和符号编号（仍全扫）', ('node_refine_overlap','sparse'), ('node_halo_scan','sparse')),
    ('由父单元投影邻接候选', ('node_halo_scan','sparse'), ('node_halo_project','sparse')),
    ('延后等待编号前缀', ('node_halo_project','sparse'), ('node_halo_stream','sparse')),
    ('邻接算法相对原重叠版', ('node_refine_overlap','sparse'), ('node_halo_stream','sparse')),
    ('固定四核上的邻接算法', ('node_engineered_pipeline','baseline'), ('node_engineered_halo','baseline')),
    ('两端使用相同邻接算法', ('node_engineered_halo','baseline'), ('node_halo_stream','sparse')),
    ('仅替换完整边索引', ('node_rules_recovery_refine_hash','sparse'), ('node_refine_flat','sparse')),
    ('固定槽位批量写入', ('node_refine_flat','sparse'), ('node_refine_serial','sparse')),
    ('紧凑索引与批量写入', ('node_rules_recovery_refine_hash','sparse'), ('node_refine_serial','sparse')),
    ('本节点内核完成后并行写入', ('node_refine_serial','sparse'), ('node_refine_tail','sparse')),
    ('允许与其他进程生成重叠', ('node_refine_tail','sparse'), ('node_refine_overlap','sparse')),
    ('尾部并行相对完整版本', ('node_rules_recovery_refine_hash','sparse'), ('node_refine_tail','sparse')),
    ('重叠并行相对完整版本', ('node_rules_recovery_refine_hash','sparse'), ('node_refine_overlap','sparse')),
    ('相同批量细化机制对照', ('node_engineered_pipeline','baseline'), ('node_refine_overlap','sparse')),
    ('映射验证任务增量', ('node_rules_recovery_refine_hash','sparse'), ('node_mapping_tasks','sparse')),
    ('仅解除规则核数上限', ('node_rules_recovery_refine_hash','sparse'), ('node_mapping_capacity','sparse')),
    ('调用边界联合调度增量', ('node_mapping_tasks','sparse'), ('node_mapping_joint','sparse')),
    ('映射研究整体增量', ('node_rules_recovery_refine_hash','sparse'), ('node_mapping_joint','sparse')),
    ('相对仅扩容的差异', ('node_mapping_capacity','sparse'), ('node_mapping_joint','sparse')),
    ('工程并行覆盖', ('node_original', 'baseline'), REFERENCE),
    ('稀疏通信', REFERENCE, ('node_engineered', 'sparse')),
    ('固定资源接口', ('node_engineered', 'sparse'), ('node_recovery_fixed', 'sparse')),
    ('恢复基础上的规则并行', ('node_recovery_fixed', 'sparse'), ('node_rules_recovery_fixed', 'sparse')),
    ('恢复与规则并行基础上的借核', ('node_rules_recovery_fixed', 'sparse'), ('node_rules_recovery', 'sparse')),
    ('旧固定核基础上的借核', ('node_fixed', 'sparse'), ('node_elastic', 'sparse')),
    ('旧固定核基础上的规则并行', ('node_fixed', 'sparse'), ('node_rules_fixed', 'sparse')),
    ('旧借核基础上的规则并行', ('node_elastic', 'sparse'), ('node_rules_elastic', 'sparse')),
    ('旧方案补齐恢复并行', ('node_rules_elastic', 'sparse'), ('node_rules_recovery', 'sparse')),
    ('在线借核', ('node_rules_recovery', 'sparse'), ('node_rules_recovery_online', 'sparse')),
    ('前沿组工程优化', ('node_rules_recovery', 'sparse'), ('node_rules_recovery_front', 'sparse')),
    ('恢复拓扑工程优化', ('node_rules_recovery_front', 'sparse'), ('node_rules_recovery_topology', 'sparse')),
    ('高容错规则并行', ('node_rules_recovery_topology', 'sparse'), ('node_rules_recovery_quiet', 'sparse')),
    ('恢复平滑依赖调度', ('node_rules_recovery_quiet', 'sparse'), ('node_rules_recovery_dag', 'sparse')),
    ('紧凑依赖图增量', ('node_rules_recovery_dag', 'sparse'), ('node_rules_recovery_dag_compact', 'sparse')),
    ('紧凑依赖调度整体增量', ('node_rules_recovery_quiet', 'sparse'), ('node_rules_recovery_dag_compact', 'sparse')),
    ('连续边去重增量', ('node_rules_recovery_dag', 'sparse'), ('node_rules_recovery_dag_stream', 'sparse')),
    ('连续边依赖调度整体增量', ('node_rules_recovery_quiet', 'sparse'), ('node_rules_recovery_dag_stream', 'sparse')),
    ('换边后表面分类复用', ('node_rules_recovery_quiet', 'sparse'), ('node_rules_recovery_surface', 'sparse')),
    ('省去无效边界边构建', ('node_rules_recovery_quiet', 'sparse'), ('node_rules_recovery_open', 'sparse')),
    ('工程完整边索引增量', ('node_engineered_refine','baseline'), ('node_engineered_refine_hash','baseline')),
    ('高容错完整边索引增量', ('node_rules_recovery_refine','sparse'), ('node_rules_recovery_refine_hash','sparse')),
    ('工程源代码细化缓存', REFERENCE, ('node_engineered_refine','baseline')),
    ('高容错基础上的细化缓存', ('node_rules_recovery_quiet','sparse'), ('node_rules_recovery_refine','sparse')),
    ('精确两层邻域分类', ('node_rules_recovery_quiet', 'sparse'), ('node_rules_recovery_band', 'sparse')),
    ('共享规则准备', ('node_rules_recovery_topology', 'sparse'), ('node_rules_recovery_shared', 'sparse')),
    ('自适应搜索', ('node_rules_elastic', 'sparse'), ('node_search_elastic', 'sparse')),
    ('搜索基础上的在线借核', ('node_search_elastic', 'sparse'), ('node_search_online', 'sparse')),
    ('跨节点协议增量', ('node_search_online', 'sparse'), ('node_search_full', 'sparse')),
)


def require(condition, reason):
    if not condition:
        raise ValueError(reason)


def read_arm(folder, scheduler, algorithm, ranks, threads, seed, repeats):
    """覆盖一项预热和全部正式轮；成功标记与缓存必须同时存在。"""
    subdir = f'{algorithm}_natural' if seed == -1 else f'{algorithm}_seed{seed}_natural'
    records = {}
    for repeat in range(repeats + 1):
        directory = folder / subdir / f'repeat_{repeat}'
        require((directory / 'SUCCESS').is_file() and not (directory / 'RUNNING').exists(),
                f'第{repeat}轮未成功完成')
        data = json.loads((directory / 'analysis_metrics.json').read_text())
        require(data.get('schema') == 'analysis_metrics_v1', '结果格式不符')
        r = data['result']
        require(tuple(r.get(k) for k in ('comparison_scheduler', 'algorithm', 'ranks',
                'timing', 'partition_seed', 'repeat')) ==
                (scheduler, algorithm, ranks, 'natural', seed, repeat), '运行身份不符')
        identity = r.get('comparison_identity', {})
        require(identity and all(v not in ('unset', '', None) for v in identity.values()), '比较身份缺失')
        require(identity.get('core_only') == 'true' and
                identity.get('timing_boundary') == 'post_coarse_barrier_to_adjacency_complete', '核心计时边界不符')
        require(int(identity['kernel_threads']) == threads and
                int(identity['CPUS_PER_TASK']) == threads and int(identity['RANKS_PER_NODE']) == 4,
                '核数或每节点进程数不符')
        require(all(isinstance(r.get(k), str) and len(r[k]) == 64 for k in WORK), '工作量指纹缺失')
        for name in ('kernel_rules_mismatches', 'kernel_group_mismatches',
                     'kernel_topology_mismatches', 'kernel_shared_mismatches', 'kernel_quiet_mismatches', 'kernel_smoothing_mismatches', 'ordered_mapping_mismatches'):
            require(r.get(name, 0) == 0, name + '非零')
        base_scheduler=kernel_route(scheduler)
        if scheduler in PIPELINE_MODES:
            flat_only=scheduler=='node_refine_flat'
            written=0 if flat_only else r['refine_parent_elements']
            require(r.get('refine_pipeline_profile')==('flat_only_v1' if flat_only else 'ordered_children_v1') and
                    r.get('refine_pipeline_mode')==str(PIPELINE_MODES[scheduler]) and
                    r.get('pipeline_parents')==written and
                    r.get('pipeline_verified_children')==(8*written if repeat==0 else 0),
                    '批量细化身份、父单元覆盖或预热子单元核对不完整')
        if base_scheduler in ('node_rules_recovery_dag','node_rules_recovery_dag_compact','node_rules_recovery_dag_stream'):
            stream=base_scheduler=='node_rules_recovery_dag_stream'
            compact=stream or base_scheduler=='node_rules_recovery_dag_compact'
            expected=('6' if repeat==0 else '5') if stream else ('4' if repeat==0 else '3') if compact else ('2' if repeat==0 else '1')
            require(r.get('recovery_smoothing_profile')=='color_dependency_v1' and
                    r.get('recovery_smoothing_mode')==expected, '缺少恢复平滑候选身份')
            require(r.get('kernel_smoothing_dag_calls',0)>0 and r.get('kernel_smoothing_tasks',0)>0 and
                    r.get('kernel_smoothing_completed')==r['kernel_smoothing_tasks'] and
                    r.get('kernel_smoothing_verified')==(r['kernel_smoothing_dag_calls'] if repeat==0 else 0),
                    '恢复平滑覆盖或重放不完整')
            if compact:
                require(r.get('recovery_smoothing_graph_profile')==('edge_stream_v3' if stream else 'unique_incident_v2') and
                        r.get('kernel_smoothing_graph_verified')==(r['kernel_smoothing_dag_calls'] if repeat==0 else 0),
                        '紧凑依赖图身份或核验覆盖不完整')
                raw=r.get('kernel_smoothing_raw_edges');removed=r.get('kernel_smoothing_deduplicated_edges')
                require(isinstance(raw,(int,float)) and isinstance(removed,(int,float)) and
                        raw>=removed>=0 and raw-removed==r.get('kernel_smoothing_edges'), '紧凑依赖边计数不一致')
        if base_scheduler == 'node_rules_recovery_surface':
            sweeps=r.get('kernel_gen_recovery_sweeps',0)
            require(sweeps>0 and r.get('recovery_surface_reuse')=='post_swap_v1' and
                    r.get('recovery_topology_detail_profile')=='preparation_costs_v2' and
                    r.get('recovery_topology_mode')==('4' if repeat==0 else '3') and
                    r.get('kernel_topology_post_swap_reuses')==6*sweeps and
                    r.get('kernel_topology_post_swap_verified')==(6*sweeps if repeat==0 else 0) and
                    r.get('kernel_topology_skipped_rebuilds')==31*sweeps and
                    r.get('recovery_smoothing_mode')=='0', '换边后表面复用身份、覆盖或重放不完整')
        if base_scheduler == 'node_rules_recovery_open':
            sweeps=r.get('kernel_gen_recovery_sweeps',0)
            require(sweeps>0 and r.get('recovery_open_boundary')=='deferred_v1' and
                    r.get('recovery_topology_detail_profile')=='preparation_costs_v2' and
                    r.get('recovery_topology_mode')==('6' if repeat==0 else '5') and
                    r.get('kernel_topology_boundary_skipped')==11*sweeps and
                    r.get('kernel_topology_boundary_verified')==(11*sweeps if repeat==0 else 0) and
                    r.get('kernel_topology_calls')==18*sweeps and
                    r.get('kernel_topology_optimized')==18*sweeps and
                    r.get('kernel_topology_verified')==(18*sweeps if repeat==0 else 0) and
                    r.get('kernel_topology_skipped_rebuilds')==25*sweeps and
                    r.get('recovery_surface_reuse')=='off' and
                    r.get('kernel_topology_post_swap_reuses')==0 and
                    r.get('kernel_topology_post_swap_verified')==0 and
                    r.get('recovery_smoothing_mode')=='0', '开面边界省略身份、覆盖或重放不完整')
        if base_scheduler == 'node_rules_recovery_band':
            sweeps=r.get('kernel_gen_recovery_sweeps',0)
            require(sweeps>0 and r.get('recovery_environment')=='two_layer_v1' and
                    r.get('recovery_topology_detail_profile')=='preparation_costs_v2' and
                    r.get('recovery_topology_mode')==('8' if repeat==0 else '7') and
                    r.get('kernel_topology_band_calls')==11*sweeps and
                    r.get('kernel_topology_band_verified')==(11*sweeps if repeat==0 else 0) and
                    r.get('kernel_topology_calls')==18*sweeps and
                    r.get('kernel_topology_optimized')==18*sweeps and
                    r.get('kernel_topology_verified')==(18*sweeps if repeat==0 else 0) and
                    r.get('kernel_topology_skipped_rebuilds')==25*sweeps and
                    r.get('recovery_surface_reuse')=='off' and
                    r.get('recovery_open_boundary')=='off' and
                    r.get('kernel_topology_post_swap_reuses')==0 and
                    r.get('kernel_topology_post_swap_verified')==0 and
                    r.get('kernel_topology_boundary_skipped')==0 and
                    r.get('kernel_topology_boundary_verified')==0 and
                    r.get('recovery_smoothing_mode')=='0', '两层邻域分类身份、覆盖或重放不完整')
        if base_scheduler in ('node_engineered','node_engineered_refine','node_engineered_refine_hash'):
            contract='fixed_recovery_refine_hash_v1' if base_scheduler=='node_engineered_refine_hash' else 'fixed_recovery_refine_v1' if base_scheduler=='node_engineered_refine' else CONTRACT
            require(r.get('engineering_baseline_contract') == contract and
                    r.get('generation_recovery') == 'ordered_team_v1' and
                    r.get('rule_search_mode') == 0, '工程基准配置不符')
            require(r.get('coop_borrow_epochs') == 0 and r.get('coop_borrowed_core_seconds') == 0 and
                    r.get('coop_peak_threads', threads + 1) <= threads, '工程基准意外借核或超出固定核数')
            require(r.get('kernel_gen_recovery_sweeps', 0) > 0 and
                    r.get('kernel_gen_recovery_team_sweeps', 0) > 0, '本批未覆盖工程恢复线程组')
            require(str(r.get('front_group_mode')) == '0' and
                    str(r.get('recovery_topology_mode')) == '0' and
                    r.get('quiet_rule_parallelism') == 'off' and
                    r.get('shared_rule_preparation') == 'off' and
                    r.get('recovery_smoothing_mode','0') == '0', '工程基准混入其他候选')
        if base_scheduler in ('node_engineered_refine','node_rules_recovery_refine','node_engineered_refine_hash','node_rules_recovery_refine_hash','node_mapping_tasks','node_mapping_joint','node_mapping_capacity'):
            require(r.get('volume_refine_profile')=='bounded_edge_cache_v1' and
                    r.get('volume_refine_cache_mode')==('2' if repeat==0 else '1') and
                    r.get('refine_cache_capacity')==65536 and
                    r.get('refine_calls')==ranks*int(identity['numrefine']) and
                    r.get('refine_parent_elements')==r['volume_kernel_elements_sum']*((8**int(identity['numrefine'])-1)//7) and
                    r.get('refine_cache_queries')==6*r['refine_parent_elements'] and
                    r.get('refine_cache_hits',0)>0 and
                    r['refine_cache_hits']+r['refine_cache_misses']==r['refine_cache_queries'] and
                    r['refine_cache_map_hits']+r['refine_cache_inserts']==r['refine_cache_misses'] and
                    r.get('refine_cache_mismatches')==0 and
                    r.get('refine_cache_verified')==(r['refine_cache_hits'] if repeat==0 else 0),
                    '细化缓存身份、工作量或逐命中重放不完整')
        if base_scheduler in ('node_engineered_refine_hash','node_rules_recovery_refine_hash','node_mapping_tasks','node_mapping_joint','node_mapping_capacity'):
            queries=r.get('refine_index_queries',0)
            require(r.get('volume_refine_index_profile')==('flat_index_v1' if scheduler in PIPELINE_MODES else 'persistent_hash_v1') and
                    r.get('volume_refine_index_mode')==('2' if repeat==0 else '1') and
                    r.get('refine_index_migrations')==ranks and queries>0 and
                    queries==r['refine_surface_edge_queries']+r['refine_cache_misses']+r['refine_cache_verified'] and
                    r['refine_index_hits']+r['refine_index_misses']==queries and
                    r['refine_index_inserts']==r['refine_index_misses'] and
                    r['refine_index_entries']==r['refine_index_seed_entries']+r['refine_index_inserts'] and
                    r.get('refine_index_mismatches')==0 and
                    r.get('refine_index_verified')==(queries if repeat==0 else 0),
                    '完整细化索引覆盖或参考核对不完整')
        require(isinstance(r.get('core_seconds'), (int, float)) and
                math.isfinite(r['core_seconds']) and r['core_seconds'] > 0, '核心耗时无效')
        if repeat == 0:
            q = r['mesh_quality']
            require(q['structural_pass'] and not q['issues'] and q['counts']['hard_errors'] == 0 and
                    q['counts']['checked'] == q['counts']['elements'] == r['volume_elements_sum'],
                    '预热质量或同批网格匹配未通过')
            require(q['scheduler'] == scheduler and q['algorithm'] == algorithm and
                    q['threads'] == threads and q['seed'] == seed and q['ranks'] == ranks, '预热身份不符')
            require(r['kernel_rules_verified_calls'] == r['kernel_rules_parallel_calls'], '预热规则重放不完整')
        else:
            require(r['kernel_rules_verified_calls'] == 0, '正式计时含规则重放')
        records[repeat] = r
    return records


def compare(old, new, name, kind, threads, seed, arms, failures, ranks):
    key_a = (threads, seed, *old)
    key_b = (threads, seed, *new)
    row = dict(kind=kind, comparison=name, ranks=ranks, threads=threads, seed=seed,
               control='+'.join(old), candidate='+'.join(new), status='invalid', reason='',
               control_median_seconds=None, candidate_median_seconds=None,
               paired_saved_seconds=None, paired_reduction_pct=None, paired_speedup=None,
               paired_wins=None, paired_count=0)
    pairs = []
    try:
        require(key_a not in failures and key_b not in failures,
                '; '.join(failures.get(k, '') for k in (key_a, key_b) if k in failures))
        a, b = arms[key_a], arms[key_b]
        require(set(a) == set(b) and len(a) > 1, '重复数不一致或没有正式轮')
        qa, qb = a[0]['mesh_quality'], b[0]['mesh_quality']
        for field in ('surface_fingerprint_sha256', 'volume_fingerprint_sha256'):
            require(qa.get(field) and qa.get(field) == qb.get(field), '预热网格指纹不同：' + field)
        for field in ('counts', 'shape_hist', 'shape_min', 'shape_mean', 'angle_min', 'angle_max', 'abs_volume'):
            va, vb = qa[field], qb[field]
            equal = math.isclose(va, vb, rel_tol=1e-10, abs_tol=1e-12) if isinstance(va, (int, float)) else va == vb
            require(equal, '预热质量统计不同：' + field)
        for repeat in sorted(a):
            ra, rb = a[repeat], b[repeat]
            require(ra['comparison_identity'] == rb['comparison_identity'], '同轮输入、二进制或资源身份不同')
            for field in WORK:
                require(ra[field] == rb[field] == a[0][field] == b[0][field], '生成或后续工作量改变：' + field)
            if repeat:
                ta, tb = ra['core_seconds'], rb['core_seconds']
                pairs.append(dict(kind=kind, comparison=name, ranks=ranks, threads=threads, seed=seed,
                                  control=row['control'], candidate=row['candidate'], repeat=repeat,
                                  control_seconds=ta, candidate_seconds=tb, saved_seconds=ta-tb,
                                  reduction_pct=100*(1-tb/ta), speedup=ta/tb))
        row.update(status='valid', paired_count=len(pairs), paired_wins=sum(p['saved_seconds'] > 0 for p in pairs),
                   control_median_seconds=median(p['control_seconds'] for p in pairs),
                   candidate_median_seconds=median(p['candidate_seconds'] for p in pairs),
                   paired_saved_seconds=median(p['saved_seconds'] for p in pairs),
                   paired_reduction_pct=median(p['reduction_pct'] for p in pairs),
                   paired_speedup=median(p['speedup'] for p in pairs))
    except (KeyError, ValueError, TypeError) as error:
        row['reason'] = str(error)
        pairs = []
    return row, pairs


def write_csv(path, rows):
    with path.open('w', newline='') as stream:
        if rows:
            writer = csv.DictWriter(stream, fieldnames=list(rows[0]))
            writer.writeheader()
            writer.writerows(rows)


def engineering_report(root, ranks, selected):
    root = Path(root)
    arms, failures, planned = {}, {}, set()
    issues = []
    for threads, scheduler in selected:
        threads = int(threads)
        folder = root / f'kernel_{scheduler}_t{threads}' / f'p{ranks}'
        try:
            plan = json.loads((folder / 'plan.json').read_text())
            require(plan.get('quality_warmup') and 'natural' in plan['timings'] and
                    plan['ranks'] == ranks and plan['repeats'] > 0, '缺少完整自然计时/质量计划')
            for algorithm in plan['algorithms']:
                for seed in plan['partition_seeds']:
                    key = (threads, seed, scheduler, algorithm)
                    planned.add(key)
                    try:
                        arms[key] = read_arm(folder, scheduler, algorithm, ranks, threads, seed, plan['repeats'])
                    except (OSError, ValueError, KeyError, TypeError) as error:
                        failures[key] = str(error)
        except (OSError, ValueError, KeyError, TypeError) as error:
            issues.append(f'{scheduler}/t{threads}: {error}')
    rows, pairs = [], []
    for threads, seed in sorted({k[:2] for k in planned}):
        available = {k[2:] for k in planned if k[:2] == (threads, seed)}
        baseline_key = (threads, seed, *REFERENCE)
        if baseline_key not in planned:
            failures[baseline_key] = '缺少同批原通信工程基准，禁止换用历史数据'
        for candidate in sorted(available):
            if candidate == REFERENCE:
                continue
            row, detail = compare(REFERENCE, candidate, '相对工程基准', 'total', threads, seed, arms, failures, ranks)
            rows.append(row)
            pairs.extend(detail)
        refined_reference=('node_engineered_refine','baseline')
        refined_candidate=('node_rules_recovery_refine','sparse')
        if refined_candidate in available:
            if refined_reference not in available:
                failures[(threads,seed,*refined_reference)]='缺少同批统一细化工程基准'
            row, detail = compare(refined_reference, refined_candidate,
                                  '相对统一细化工程基准', 'matched_total', threads, seed, arms, failures, ranks)
            rows.append(row)
            pairs.extend(detail)
        hash_reference=('node_engineered_refine_hash','baseline')
        hash_candidate=('node_rules_recovery_refine_hash','sparse')
        mapping_study=any((s,'sparse') in available for s in
                          ('node_mapping_tasks','node_mapping_joint','node_mapping_capacity'))
        halo_study=any(s in ('node_engineered_halo','node_halo_scan','node_halo_project','node_halo_stream')
                       for s,a in available)
        pipeline_study=not halo_study and any(s in PIPELINE_MODES for s,a in available)
        if pipeline_study:
            for required in (hash_candidate,('node_engineered_pipeline','baseline'),
                             ('node_refine_flat','sparse'),('node_refine_serial','sparse'),
                             ('node_refine_tail','sparse'),
                             ('node_refine_overlap','sparse')):
                if required not in available: issues.append('批量细化缺少同批对照 '+required[0])
        if (mapping_study or pipeline_study) and hash_candidate not in available:
            failures[(threads,seed,*hash_candidate)]='研究对照缺少同批冻结完整版本'
            issues.append('研究对照缺少同批冻结完整版本')
        if hash_candidate in available and (hash_reference in available or not (mapping_study or pipeline_study)):
            if hash_reference not in available:
                failures[(threads,seed,*hash_reference)]='缺少同批完整索引工程基准'
            row, detail = compare(hash_reference, hash_candidate,
                                  '相对统一完整索引工程基准', 'matched_hash_total', threads, seed, arms, failures, ranks)
            rows.append(row)
            pairs.extend(detail)
        for name, old, new in INCREMENTS:
            if old in available and new in available:
                if arms.get((threads,seed,*new),{}).get(0,{}).get('mapping_schedule_schema')=='rule_tail_v2':
                    name={'映射验证任务增量':'重规则优先与选择性拆分增量',
                          '调用边界联合调度增量':'窗口借核增量'}.get(name,name)
                row, detail = compare(old, new, name, 'increment', threads, seed, arms, failures, ranks)
                rows.append(row)
                pairs.extend(detail)
    out = root / f'p{ranks}'
    out.mkdir(exist_ok=True)
    write_csv(out / 'engineering_baseline_comparisons.csv', rows)
    write_csv(out / 'engineering_baseline_pairs.csv', pairs)
    lines = ['统一工程基准：原通信＋原规则搜索＋固定核修复/恢复并行（fixed_recovery_v1）。',
             '正值为降时；百分比、节省秒数和加速比分别按正式轮配对后取中位数。',
             '候选保留原有开关，用于重评历史组合；旧方案未含恢复并行时，退化不等于其单个组件无效。',
             '预热核对网格及质量来源，全部轮次核对工作量后才发布收益。正式轮不重复完整几何审计。']
    if not rows:
        issues.append('没有工程基准比较，检查计划和必需对照是否缺失')
    for row in rows:
        if row['status'] != 'valid':
            issues.append(f"{row['comparison']}/{row['candidate']}/t{row['threads']}/seed{row['seed']}: {row['reason']}")
            lines.append(f"{row['comparison']} {row['candidate']}: 无效，{row['reason']}")
        else:
            lines.append(f"{row['comparison']} {row['candidate']}：{row['control_median_seconds']:.4f}→"
                         f"{row['candidate_median_seconds']:.4f}秒；配对减少{row['paired_saved_seconds']:.4f}秒，"
                         f"降幅{row['paired_reduction_pct']:.2f}%，加速比{row['paired_speedup']:.4f}，"
                         f"胜出{row['paired_wins']}/{row['paired_count']}（t{row['threads']}/seed{row['seed']}）。")
    for (threads,seed,scheduler,algorithm),records in sorted(arms.items()):
        if scheduler in PIPELINE_MODES and scheduler!='node_refine_flat':
            timed=[r for rep,r in records.items() if rep>0]
            parents=sum(r['pipeline_parents'] for r in timed)
            helped=sum(r['pipeline_parallel_parents'] for r in timed)
            overlap=sum(r['pipeline_overlap_passes'] for r in timed)
            if records[0].get('halo_algorithm'):
                source=records[0]['mesh_quality'].get('reference_scheduler','本组完整审计')
                lines.append(f"{scheduler}（t{threads}，种子{seed}）质量来源 {source}，"
                             f"候选占比 {100*median(r['halo_candidate_fraction'] for r in timed):.2f}%，"
                             f"全局体单元载荷 {median(r['halo_payload_bytes'] for r in timed)/1e6:.2f} MB，"
                             f"最后到达顶点编号至核心结束 {median(r['halo_post_arrival_seconds'] for r in timed):.3f} 秒。")
            lines.append(f"{scheduler}（t{threads}，种子{seed}）正式轮累计辅助写入 {helped}/{parents} 个父单元，"
                         f"其余进程内核仍在运行时启动 {overlap} 次。")
            if not helped and PIPELINE_MODES[scheduler]!=1:
                lines.append('本组未覆盖并行写入，不据此判断辅助线程收益。')
        if not scheduler.startswith('node_mapping_') or records[0].get('mapping_schedule_schema')!='rule_tail_v2':
            continue
        measured=[r for rep,r in records.items() if rep>0]
        def total(k):
            return sum(int(r['ordered_mapping_'+k]) for r in measured)
        lines.append(f"{scheduler}（t{threads}，种子{seed}，正式轮全进程累计）"
                     f"规则重排 {total('reordered_calls')}/{total('eligible_calls')} 次，"
                     f"拆分尝试 {total('calls')} 次，其中探测 {total('split_probes')} 次，"
                     f"发布 {total('tasks')} 个候选，其他线程执行 {total('assisted_tasks')} 个，"
                     f"复制几何 {total('geometry_copies')} 次。")
        if total('plan_decisions'):
            lines.append(f"  资源检查 {total('plan_decisions')} 次，扩容 {total('resource_changes')} 次，"
                         f"无可用核 {total('no_capacity')} 次，样本不足 {total('cold_decisions')} 次，"
                         f"收益不足 {total('cost_rejections')} 次，预留失败 {total('reservation_misses')} 次。")
    lines += ['细化缓存及完整边索引属于共享工程改进；细化实验保留同等索引工程基准。映射研究沿用固定四核工程基准报告组合总收益，以冻结完整版本报告新增算法增量，不能把组合总收益称为纯负载均衡收益。',
              '嵌套阶段不能相加；不将局部四核旋转链计时与此处真实网格核心时间混排。',
              '相邻工程优化收益单列，不自动视为算法创新；远程协议无实际任务时不能称跨节点执行收益。']
    (out / 'ENGINEERING_BASELINE_SUMMARY.txt').write_text('\n'.join(lines + issues) + '\n')
    return lines, issues

