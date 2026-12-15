#pragma once
#include "json.h"
#include <cstdint>
#include <cstdio>
#include <map>
#include <string>

namespace check {
// Diagnostic only. Calibrate separate full-view targets from this scene's
// unequal markers. Never export the aliases to the live scaler or a profile.
struct MarkerTrace {
    struct Target {
        int side=-1, markers=0, draws=0;
        uint64_t markerInput=0, steadyInput=0;
    };
    std::map<uint64_t,Target> targets;
    int sideDraws[2]{}, width=0, height=0;
    bool conflict=false, steady=false;
    void Observe(uint64_t target,uint64_t input,int size,int w,int h) {
        if (conflict) return;
        if (!width) { width=w; height=h; }
        if (!target || !input || width!=w || height!=h || w<=0 || h<=0 ||
            (size!=1488 && size!=1584 && size!=1728)) { conflict=true; return; }
        auto &t=targets[target];
        if (targets.size()>16) { conflict=true; return; }
        if (size!=1728) {
            const int side=size==1488?0:1;
            if (steady || (t.side>=0 && t.side!=side) || (t.markerInput && t.markerInput!=input)) conflict=true;
            t.side=side; t.markerInput=input; ++t.markers;
        } else {
            steady=true;
            // Both inputs are now 1728 square. An unseen target has no marker
            // history, even if it appears in the expected position in a rotation.
            if (t.side<0 || t.markers<8 || (t.steadyInput && t.steadyInput!=input)) { conflict=true; return; }
            t.steadyInput=input; ++t.draws; ++sideDraws[t.side];
        }
        for (auto &[id,old]:targets) {
            if ((id!=target && (old.markerInput==input || old.steadyInput==input)) ||
                (steady && old.markerInput==input)) conflict=true;
        }
    }
    bool Consistent() const {
        if (conflict || !steady || !sideDraws[0] || !sideDraws[1]) return false;
        int n[2]{};
        for (auto &[id,t]:targets) {
            if (t.side<0 || t.draws<8) return false;
            ++n[t.side];
        }
        return n[0]==n[1];
    }
    bool Read(FILE *f,uint32_t begin) {
        char buf[1600];
        while (fgets(buf,sizeof(buf),f)) {
            std::string line(buf);
            if (line.empty() || line.back()!='\n') return false;
            if (line.find("\"type\":\"layout\"")==std::string::npos) continue;
            app::JVal row;
            if (!app::Parse(line,row)) return false;
            auto get=[&](const char *name)->int64_t {
                auto p=row.Find(name);
                if (!p || p->kind!=app::JVal::Num || p->raw.empty() || p->raw.size()>12) { conflict=true; return -1; }
                char *end=nullptr;
                auto v=strtoll(p->raw.c_str(),&end,10);
                if (*end) conflict=true;
                return v;
            };
            if (uint32_t(get("tick"))-begin>13000u) return false;
            const auto size=get("w");
            if ((size!=1488 && size!=1584 && size!=1728) || size!=get("h")) continue;
            const auto w=get("rtW"),h=get("rtH");
            // Ignore the shared intermediate pass and any crops or split views.
            if (w!=get("vw") || h!=get("vh") || get("x") || get("y") || get("scissor") ||
                get("views")!=1 || get("rtLayers")!=1 || get("layers")!=1 || get("kind")!=0 ||
                get("rtFormat")!=29 || get("format")!=29 || get("slot")!=0) continue;
            auto target=get("target"),input=get("input");
            if (target<=0 || input<=0 || w<=0 || w>16384 || h<=0 || h>16384) return false;
            Observe(target,input,(int)size,(int)w,(int)h);
        }
        return !ferror(f) && Consistent();
    }
};

// Read only data appended during this launch. Rotation, truncation or a missing
// marker phase leave the result unavailable. Never scan an earlier session.
struct CheckTraceWindow {
    std::wstring path;
    int64_t offset=-1;
    uint32_t begin=0;
    void Start(const std::wstring &file,uint32_t tick) {
        path=file; begin=tick;
        WIN32_FILE_ATTRIBUTE_DATA st{};
        if (GetFileAttributesExW(file.c_str(),GetFileExInfoStandard,&st)) {
            if (!st.nFileSizeHigh && st.nFileSizeLow<=16*1024*1024) offset=st.nFileSizeLow;
        } else if (GetLastError()==ERROR_FILE_NOT_FOUND) offset=0;
    }
    bool Analyze(MarkerTrace &trace) const {
        if (offset<0) return false;
        auto f=_wfopen(path.c_str(),L"rb");
        if (!f) return false;
        bool ok=!_fseeki64(f,offset,SEEK_SET) && trace.Read(f,begin);
        fclose(f);
        return ok;
    }
};
} // namespace check
