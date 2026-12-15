#pragma once
#include "gpu.hpp"
#include <numeric>
namespace lab {
// Paired GPU timestamps. No readback of eye surfaces. The asynchronous ring is
// drained only after the benchmark, never by a compositor or vendor dispatch.
struct Measures {
    static constexpr int fields=36, stages=10;
    static constexpr int processing=stages+1,gameSubmit=processing+1,frameSubmit=gameSubmit+1;
    struct Slot {
        ComPtr<ID3D11Query> disjoint, marks[stages+1], done;
        ComPtr<ID3D11Buffer> staging;
        bool pending=false;
        unsigned shiftAge=0;
    };
    Slot ring[12];
    Slot *record=nullptr;
    unsigned head=0,tail=0;
    Buffer counters;
    uint64_t sums[fields]{};
    uint64_t byAge[10][2]{};
    unsigned ageSamples[10]{};
    unsigned missed90=0,missed72=0,disjoint=0,lost=0;
    std::vector<double> samples[frameSubmit+1];
    unsigned count()const {return (unsigned)samples[stages].size();}
    void create(Gpu &g) {
        counters=g.raw(4*fields);
        for (auto &s:ring) {
            D3D11_QUERY_DESC q{D3D11_QUERY_TIMESTAMP_DISJOINT,0};
            check(g.d->CreateQuery(&q,&s.disjoint),"Disjoint");
            q.Query=D3D11_QUERY_TIMESTAMP;
            for (auto &t:s.marks) check(g.d->CreateQuery(&q,&t),"Timestamp");
            q.Query=D3D11_QUERY_EVENT;
            check(g.d->CreateQuery(&q,&s.done),"Sample event");
            D3D11_BUFFER_DESC b{}; b.Usage=D3D11_USAGE_STAGING; b.CPUAccessFlags=D3D11_CPU_ACCESS_READ; b.ByteWidth=4*fields;
            check(g.d->CreateBuffer(&b,nullptr,&s.staging),"Aggregate counters");
        }
    }
    void poll(Gpu &g,Gate &gate,double limit) {
        const UINT noflush=D3D11_ASYNC_GETDATA_DONOTFLUSH;
        // Consume results in submission order, even when the ring wraps.
        // Otherwise three budget violations need not be consecutive frames.
        while(head!=tail) {
            auto &s=ring[head%std::size(ring)];
            BOOL ready=FALSE;
            HRESULT hr=g.ctx->GetData(s.done.Get(),&ready,sizeof(ready),noflush);
            check(hr,"Poll GPU");
            if(hr!=S_OK || !ready) break;
            D3D11_QUERY_DATA_TIMESTAMP_DISJOINT q{};
            hr=g.ctx->GetData(s.disjoint.Get(),&q,sizeof(q),noflush);
            check(hr,"Poll disjoint");
            if(hr==S_FALSE) break;
            bool valid=!q.Disjoint && q.Frequency;
            uint64_t ts[stages+1]{};
            for(int i=0;i<=stages;++i) {
                hr=g.ctx->GetData(s.marks[i].Get(),&ts[i],8,noflush);
                check(hr,"Poll timestamp");
                valid=valid && hr==S_OK && (!i || ts[i]>=ts[i-1]);
            }
            D3D11_MAPPED_SUBRESOURCE map{};
            hr=g.ctx->Map(s.staging.Get(),0,D3D11_MAP_READ,D3D11_MAP_FLAG_DO_NOT_WAIT,&map);
            if(hr==DXGI_ERROR_WAS_STILL_DRAWING) break;
            check(hr,"Read aggregate counters");
            auto data=(const unsigned*)map.pData;
            if(valid) for(int i=0;i<fields;++i) sums[i]+=data[i];
            if(valid && data[26]) {
                const auto k=std::min(s.shiftAge,9u);
                ++ageSamples[k]; byAge[k][0]+=data[26]; byAge[k][1]+=data[27];
            }
            g.ctx->Unmap(s.staging.Get(),0);
            s.pending=false;
            ++head;
            if(!valid) { ++disjoint; continue; }
            for(int i=0;i<stages;++i) samples[i].push_back((ts[i+1]-ts[i])*1000./q.Frequency);
            const double total=(ts[stages]-ts[0])*1000./q.Frequency;
            samples[stages].push_back(total);
            samples[processing].push_back((ts[stages]-ts[1])*1000./q.Frequency);
            if (total>1000./90) ++missed90;
            if (total>1000./72) ++missed72;
            if(limit>0) gate.budget(total,limit);
        }
    }
    void begin(Gpu &g) {
        if(tail-head==std::size(ring)) {++lost; return;}
        record=&ring[tail%std::size(ring)];
        unsigned zero[4]{};
        g.ctx->ClearUnorderedAccessViewUint(counters.uav.Get(),zero);
        g.ctx->Begin(record->disjoint.Get());
        mark(g,0);
    }
    void mark(Gpu &g,int index) {
        if(!record) return;
        g.ctx->End(record->marks[index].Get());
        if (index==stages) g.ctx->End(record->disjoint.Get());
    }
    void end(Gpu &g) {
        if (!record) return;
        g.ctx->CopyResource(record->staging.Get(),counters.b.Get());
        g.ctx->End(record->done.Get());
        record->pending=true;
        ++tail;
        record=nullptr;
    }
    void drain(Gpu &g, Gate &gate,double limit) {
        g.ctx->Flush();
        auto until=GetTickCount64()+15000;
        while (std::any_of(std::begin(ring),std::end(ring),[](auto &s){return s.pending;})) {
            poll(g,gate,limit);
            if (GetTickCount64()>until) throw std::runtime_error("GPU completion timeout");
            Sleep(1);
        }
    }
    double percentile(int k,unsigned percent) const {
        auto v=samples[k];
        if(v.empty()) return -1;
        size_t i=(v.size()*percent+99)/100-1;
        std::nth_element(v.begin(),v.begin()+i,v.end());
        return v[i];
    }
    double ratio(int a,int b,double scale=1) const {
        return sums[b]?double(sums[a])/sums[b]*scale:-1;
    }
    double afterShift(unsigned frame) const {
        auto &v=byAge[frame];
        return v[0]?-10*log10(std::max(1e-10,double(v[1])/4000./v[0])):-1;
    }
    double psnr(int a,int b,double quantizer)const {
        return sums[b]?-10*log10(std::max(1e-10,ratio(a,b,1./quantizer))):-1;
    }
};
} // namespace lab
