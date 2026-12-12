#pragma once
#include "parallelMeshData.h"
#include "refine_edge_cache.h"
#include <unordered_map>
#include <stdexcept>
#include <limits>
#include <vector>

namespace mesh_refine {
// Complete persistent dictionary, not an eviction cache. Never iterate it to
// construct mesh entities: original traversal determines every output index.
class EdgeIndex {
    using Ordered = std::map<IntPair,int,IntPairCompare>;
    struct Hash {
        std::size_t operator()(std::uint64_t key) const noexcept {
            key ^= key >> 30; key *= UINT64_C(0xbf58476d1ce4e5b9);
            key ^= key >> 27; key *= UINT64_C(0x94d049bb133111eb);
            key ^= key >> 31;
            return static_cast<std::size_t>(key);
        }
    };
    std::unordered_map<std::uint64_t,int,Hash> entries_;
    // Opt-in complete dictionary. Keep keys and values separate so a failed
    // probe never fetches the midpoint. An edge has two positive endpoints.
    std::vector<std::uint64_t> keys_;
    std::vector<int> ids_;
    std::size_t used_=0;
    bool flat_=false;
    std::size_t slot(std::uint64_t k) const {
        const auto mask=keys_.size()-1;
        auto j=Hash{}(k)&mask;
        while(keys_[j] && keys_[j]!=k) j=(j+1)&mask;
        return j;
    }
    void reserve_flat(std::size_t need) {
        std::size_t cap=keys_.empty()?16:keys_.size();
        while(need>cap-cap/4) {
            if(cap>keys_.max_size()/2) fail("refine index capacity overflow");
            cap*=2;
        }
        if(cap==keys_.size()) return;
        std::vector<std::uint64_t> keys(cap);
        std::vector<int> ids(cap);
        keys_.swap(keys);ids_.swap(ids);
        for(std::size_t i=0;i<keys.size();++i) if(keys[i]) {
            auto j=slot(keys[i]);keys_[j]=keys[i];ids_[j]=ids[i];
        }
        if(!keys.empty()) ++rehashes;
    }
    void add_flat(std::uint64_t k,int value) {
        if(!k) fail("invalid empty refinement edge");
        reserve_flat(used_+1);
        const auto j=slot(k);
        if(keys_[j]) fail("duplicate refinement edge");
        keys_[j]=k;ids_[j]=value;++used_;
    }
    Ordered *reference_ = nullptr;
    bool active_ = false;
public:
    std::uint64_t migrations=0, seed_entries=0, queries=0, hits=0, misses=0;
    std::uint64_t inserts=0, verified=0, mismatches=0, rehashes=0;
    bool activate(Ordered &old, bool verify, bool flat=false, std::size_t parents=0) {
        if(active_ && flat!=flat_) fail("refinement index mode changed");
        flat_=flat;
        // A hint only. Grow without evicting entries if the mesh needs more.
        if(flat_) reserve_flat((active_?used_:old.size())+parents+parents/4);
        if(active_) return false;
        if(!flat_) { entries_.max_load_factor(0.75f); entries_.reserve(old.size()); }
        for(const auto &item : old) {
            const auto key=EdgeCache::key(item.first.x,item.first.y);
            if(flat_) add_flat(key,item.second);
            else entries_.emplace(key,item.second);
        }
        if(size()!=old.size()) fail("refine index seed mismatch");
        seed_entries=old.size();
        // During warmup the untouched ordered dictionary is an independent
        // oracle for every lookup, including misses, and receives every write.
        if(verify) reference_=&old;
        else old.clear();
        active_=true; ++migrations;
        return true;
    }
    bool find(const IntPair &edge, int &midpoint) {
        ++queries;
        const auto key=EdgeCache::key(edge.x,edge.y);
        bool found;
        if(flat_) {
            const auto j=slot(key);found=keys_[j]!=0;
            if(found) midpoint=ids_[j];
        } else {
            const auto it=entries_.find(key);found=it!=entries_.end();
            if(found) midpoint=it->second;
        }
        if(found) ++hits; else ++misses;
        if(reference_) {
            const auto ref=reference_->find(edge);
            if((ref!=reference_->end())!=found || (found && ref->second!=midpoint))
                fail("refine index lookup differs from ordered reference");
            ++verified;
        }
        return found;
    }
    void insert(const IntPair &edge, int midpoint) {
        if(flat_) add_flat(EdgeCache::key(edge.x,edge.y),midpoint);
        else {
            const auto buckets=entries_.bucket_count();
            if(!entries_.emplace(EdgeCache::key(edge.x,edge.y),midpoint).second)
                fail("refine index duplicate insertion");
            if(entries_.bucket_count()!=buckets) ++rehashes;
        }
        ++inserts;
        if(reference_ && !reference_->emplace(edge,midpoint).second)
            fail("refine reference duplicate insertion");
    }
    std::size_t size() const { return flat_?used_:entries_.size(); }
    std::size_t buckets() const { return !active_?0:(flat_?keys_.size():entries_.bucket_count()); }
private:
    [[noreturn]] void fail(const char *reason) { ++mismatches; throw std::runtime_error(reason); }
};
}
