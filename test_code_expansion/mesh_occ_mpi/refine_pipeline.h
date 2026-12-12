#pragma once
// Include after the project's namespace-wrapped nglib.h. No MPI, point-array
// operations, profiler calls or allocator callbacks on the writer thread.
#include "node_resources.h"
#include "scaling_profiler.h"
#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <exception>
#include <mutex>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

namespace mesh_refine {
// Mode 1 is the serial bulk control, 2 waits for no peer (serial fallback
// unless all local kernels already finished), 3 permits a free home CPU while
// peers are still generating. Mode 4 is the fixed-core engineering control.
class ChildWriter {
    static constexpr int block=2048, stride=11;
    using Clock=std::chrono::steady_clock;
    nglib::Ng_Mesh *mesh;
    mesh_node::NodeResources *resources;
    int parents, cpu=-1, sent=0, fill=0, first=0, count=0;
    const int (*reference)[4];
    bool verify, early=false, closing=false, pending=false;
    std::vector<int> input,output;
    std::mutex mutex;
    std::condition_variable changed;
    std::thread worker;
    std::exception_ptr error;
    double wait_seconds=0, write_seconds=0;
    int completed=0, batches=0;
    void write(int offset,int size,const int *data) {
        const auto begin=Clock::now();
        if(nglib::Ng_WriteRefinedTets(mesh,parents,offset,size,data)!=nglib::NG_OK)
            throw std::runtime_error("refinement block outside the reserved range");
        if(verify) for(int i=0;i<size;++i) {
            const int *rec=data+stride*i;
            for(int j=0;j<8;++j) {
                int slot=j?parents+7*(offset+i)+j:offset+i+1;
                int ids[4]={},domain=0;
                if(nglib::Ng_GetTetrahedronConnectivity(mesh,slot,ids,domain)!=nglib::NG_OK ||
                   domain!=rec[10]) throw std::runtime_error("refinement child domain or type mismatch");
                for(int k=0;k<4;++k) if(ids[k]!=rec[reference[j][k]])
                    throw std::runtime_error("refinement child order mismatch at "+std::to_string(slot));
            }
        }
        completed+=size;++batches;
        write_seconds+=std::chrono::duration<double>(Clock::now()-begin).count();
    }
    void run() noexcept {
        try {
            cpu_set_t mask,actual;CPU_ZERO(&mask);CPU_ZERO(&actual);CPU_SET(cpu,&mask);
            if(sched_setaffinity(0,sizeof(mask),&mask) ||
               sched_getaffinity(0,sizeof(actual),&actual) || !CPU_EQUAL(&mask,&actual))
                throw std::runtime_error("refinement writer affinity mismatch");
            std::unique_lock<std::mutex> lock(mutex);
            for(;;) {
                changed.wait(lock,[&]{return pending || closing;});
                if(!pending) return;
                lock.unlock();
                write(first,count,output.data());
                lock.lock();pending=false;changed.notify_all();
            }
        } catch(...) {
            std::lock_guard<std::mutex> lock(mutex);
            error=std::current_exception();changed.notify_all();
        }
    }
    void flush() {
        if(!fill) return;
        if(cpu<0) write(sent,fill,input.data());
        else {
            const auto begin=Clock::now();
            std::unique_lock<std::mutex> lock(mutex);
            changed.wait(lock,[&]{return !pending || error;});
            if(error) std::rethrow_exception(error);
            wait_seconds+=std::chrono::duration<double>(Clock::now()-begin).count();
            input.swap(output);first=sent;count=fill;pending=true;
            changed.notify_all();
        }
        sent+=fill;fill=0;
    }
    void stop() {
        if(worker.joinable()) {
            {std::lock_guard<std::mutex> lock(mutex);closing=true;}
            changed.notify_all();worker.join();
        }
        if(cpu>=0) {resources->return_refine_writer(cpu);cpu=-1;}
    }
public:
    ChildWriter(nglib::Ng_Mesh *m,int n,bool audit,int mode,mesh_node::NodeResources *node,
                const int (*table)[4])
        :mesh(m),resources(node),parents(n),reference(table),verify(audit),
         input(block*stride),output(block*stride) {
        if(mode<1 || mode>4 || !node || nglib::Ng_PrepareRefinedTets(m,n)!=nglib::NG_OK)
            throw std::runtime_error("cannot reserve ordered child slots");
        if(mode!=1 && n>=2*block) cpu=node->try_refine_writer(mode==3,early);
        if(cpu>=0) {
            try {worker=std::thread(&ChildWriter::run,this);}
            catch(...) {stop();throw;}
        }
    }
    ~ChildWriter() {stop();}
    void append(const int *vertices,int domain) {
        int *rec=input.data()+stride*fill;
        std::copy_n(vertices,10,rec);rec[10]=domain;
        if(++fill==block) flush();
    }
    void finish() {
        flush();
        const bool parallel=cpu>=0;
        const auto begin=Clock::now();
        stop();
        if(parallel) wait_seconds+=std::chrono::duration<double>(Clock::now()-begin).count();
        if(error) std::rethrow_exception(error);
        if(sent!=parents || completed!=parents) throw std::runtime_error("incomplete refinement block");
        auto &p=scaling::Profiler::instance();
        p.add_metric("pipeline_blocks",batches);
        p.add_metric("pipeline_parents",completed);
        p.add_metric("pipeline_parallel_parents",parallel?completed:0);
        p.add_metric("pipeline_parallel_passes",parallel?1:0);
        p.add_metric("pipeline_overlap_passes",early?1:0);
        p.add_metric("pipeline_verified_children",verify?8.0*completed:0);
        p.add_metric("pipeline_write_seconds",write_seconds);
        p.add_metric("pipeline_wait_seconds",wait_seconds);
    }
};
}
