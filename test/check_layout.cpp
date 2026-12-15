#include <windows.h>
#include <cassert>
#include "../app/check_layout.h"
using check::MarkerTrace;
static void Repeat(MarkerTrace &t,int target,int input,int w) {
    for(int i=0;i<32;++i) t.Observe(target,input,w,1344,1344);
}
int main(int argc,char **argv) {
    MarkerTrace seed;
    Repeat(seed,53,3,1584);
    Repeat(seed,61,8,1488);
    assert(!seed.Consistent());
    auto valid=seed;
    Repeat(valid,61,77,1728);
    assert(!valid.Consistent());
    Repeat(valid,53,70,1728);
    assert(valid.Consistent() && valid.sideDraws[0]==32 && valid.sideDraws[1]==32);
    auto alias=seed;
    Repeat(alias,61,11,1728); Repeat(alias,53,11,1728);
    assert(!alias.Consistent());
    auto mixed=seed;
    Repeat(mixed,61,3,1584); assert(mixed.conflict);
    auto late=valid;
    Repeat(late,61,8,1488); assert(!late.Consistent());
    Repeat(valid,8,89,1728); assert(!valid.Consistent());
    puts("PASS separate targets, reversed order, missing eye, reused input, conflicts and unknown targets");
    if (argc==3) {
        FILE *f=fopen(argv[1],"rb"); assert(f);
        MarkerTrace actual;
        bool ok=actual.Read(f,(uint32_t)strtoul(argv[2],nullptr,10));
        fclose(f);
        printf("Trace consistent=%d targets=%llu left=%d right=%d\n",ok,(unsigned long long)actual.targets.size(),
               actual.sideDraws[0],actual.sideDraws[1]);
        if (!ok) return 1;
    }
}
