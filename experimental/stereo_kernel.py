"""Emit an original CUDA PTX block matcher for the direct and IPluginV3 paths.
Uses the installed driver's JIT. Python unrolls the 5x5 SAD, no host image data.
Layout is planar [eye,y,x] float input, interleaved [eye,y,x,2] float output.
"""
import re, struct

def pixels(sample):
    lines=[]
    for j in range(5):
        for i in range(5):
            k=j*5+i
            source='%q' if sample else '%a'
            if sample:
                lines += [f'ld.global.f32 %r{k}, [{source}+{4*i}];']
            else:
                lines += [f'ld.global.f32 %v, [{source}+{4*i}];',
                          f'sub.f32 %v, %v, %r{k};',
                          'abs.f32 %v, %v;',
                          'min.f32 %v, %v, 0.4;',
                          'add.f32 %sad, %sad, %v;']
        lines += [f'add.s64 {source}, {source}, %pitch;']
    return '\n    '.join(lines)

def kernel():
    ptx=r"""
.version 6.4
.target sm_70
.address_size 64
.visible .entry stereo_bm(
    .param .u64 level1, .param .u64 level2, .param .u64 result,
    .param .u32 w1, .param .u32 h1, .param .u32 w2, .param .u32 h2)
{
    .reg .pred %p<6>;
    .reg .s32 %x,%y,%eye,%other,%w,%h,%at,%j,%sgn,%ox,%d,%winner,%candidate,%stage,%n,%limit,%u,%row,%idx;
    .reg .b64 %img,%dst,%a,%q,%base,%pitch,%offset;
    .reg .f32 %r<25>,%sad,%v,%best,%second,%confidence,%left,%center,%right,%delta,%num,%den,%disp,%temp;
    mov.u32 %x, %ctaid.x;
    mov.u32 %y, %ctaid.y;
    mov.u32 %eye, %ctaid.z;
    mov.u32 %u, %tid.x;
    mad.lo.s32 %x, %x, 16, %u;
    mov.u32 %u, %tid.y;
    mad.lo.s32 %y, %y, 8, %u;
    ld.param.u32 %w, [w2];
    ld.param.u32 %h, [h2];
    setp.ge.s32 %p0, %x, %w;
    setp.ge.s32 %p1, %y, %h;
    or.pred %p0, %p0, %p1;
    @%p0 ret;
    sub.s32 %other, 1, %eye;
    sub.s32 %sgn, %eye, %other;
    mad.lo.s32 %u, %eye, %h, %y;
    mad.lo.s32 %u, %u, %w, %x;
    mul.wide.s32 %offset, %u, 8;
    ld.param.u64 %dst, [result];
    add.s64 %dst, %dst, %offset;
    min.s32 %at, %x, %y;
    setp.lt.s32 %p0, %at, 2;
    @%p0 bra INVALID;
    sub.s32 %at, %w, %x;
    sub.s32 %j, %h, %y;
    min.s32 %at, %at, %j;
    setp.le.s32 %p0, %at, 2;
    @%p0 bra INVALID;
    ld.param.u64 %img, [level2];
    mov.s32 %stage, 0;
    mov.s32 %limit, 9;
    mov.s32 %d, 0;
    mov.s32 %winner, 0;
    mov.f32 %best, 99.0;
    mov.f32 %second, 99.0;
SETUP:
    mov.s32 %candidate, 0;
    mul.wide.s32 %pitch, %w, 4;
    sub.s32 %row, %y, 2;
    mad.lo.s32 %at, %eye, %h, %row;
    sub.s32 %u, %x, 2;
    mad.lo.s32 %idx, %at, %w, %u;
    mul.wide.s32 %offset, %idx, 4;
    add.s64 %q, %img, %offset;
    mad.lo.s32 %at, %other, %h, %row;
    mul.lo.s32 %at, %at, %w;
    mul.wide.s32 %offset, %at, 4;
    add.s64 %base, %img, %offset;
    // Register the current support once per level.
    PRELOAD
CANDIDATE:
    mad.lo.s32 %ox, %d, %sgn, %x;
    mov.f32 %sad, 99.0;
    setp.lt.s32 %p0, %ox, 2;
    @%p0 bra EVALUATE;
    sub.s32 %u, %w, %ox;
    setp.le.s32 %p0, %u, 2;
    @%p0 bra EVALUATE;
    sub.s32 %u, %ox, 2;
    mul.wide.s32 %offset, %u, 4;
    add.s64 %a, %base, %offset;
    mov.f32 %sad, 0.0;
    SCORE
    mul.f32 %sad, %sad, 0.04;
EVALUATE:
    setp.ne.s32 %p0, %stage, 0;
    @%p0 bra REFINE;
    setp.lt.f32 %p1, %sad, %best;
    min.f32 %temp, %second, %sad;
    selp.f32 %second, %best, %temp, %p1;
    selp.s32 %winner, %d, %winner, %p1;
    min.f32 %best, %best, %sad;
    bra NEXT;
REFINE:
    setp.eq.s32 %p1, %candidate, 0;
    setp.eq.s32 %p2, %candidate, 1;
    setp.eq.s32 %p3, %candidate, 2;
    @%p1 mov.f32 %left, %sad;
    @%p2 mov.f32 %center, %sad;
    @%p3 mov.f32 %right, %sad;
NEXT:
    add.s32 %candidate, %candidate, 1;
    add.s32 %d, %d, 1;
    setp.lt.s32 %p0, %candidate, %limit;
    @%p0 bra CANDIDATE;
    setp.ne.s32 %p1, %stage, 0;
    @%p1 bra FINAL;
    setp.eq.s32 %p0, %winner, 0;
    @%p0 bra INVALID;
    setp.gt.f32 %p0, %second, 1.0;
    @%p0 bra INVALID;
    sub.f32 %num, %second, %best;
    max.f32 %den, %second, 0.015;
    div.rn.f32 %v, %num, %den;
    div.rn.f32 %temp, %best, 0.11;
    sub.sat.f32 %temp, 1.0, %temp;
    mul.sat.f32 %confidence, %v, %temp;
    setp.lt.f32 %p0, %confidence, 0.15;
    @%p0 bra INVALID;
    mad.lo.s32 %x, %x, 2, 1;
    mad.lo.s32 %y, %y, 2, 1;
    ld.param.u32 %w, [w1];
    ld.param.u32 %h, [h1];
    ld.param.u64 %img, [level1];
    mov.s32 %stage, 1;
    mov.s32 %limit, 3;
    mul.lo.s32 %winner, %winner, 2;
    sub.s32 %d, %winner, 1;
    bra SETUP;
FINAL:
    sub.f32 %num, %left, %right;
    mul.f32 %num, %num, 0.5;
    add.f32 %den, %left, %right;
    fma.rn.f32 %den, %center, -2.0, %den;
    max.f32 %den, %den, 0.000001;
    div.rn.f32 %delta, %num, %den;
    max.f32 %delta, %delta, -0.5;
    min.f32 %delta, %delta, 0.5;
    min.f32 %v, %left, %right;
    setp.lt.f32 %p0, %left, %right;
    selp.f32 %temp, -1.0, 1.0, %p0;
    setp.gt.f32 %p1, %center, %v;
    @%p1 mov.f32 %delta, %temp;
    setp.lt.f32 %p2, %center, 0.0002;
    @%p2 mov.f32 %delta, 0.0;
    cvt.rn.f32.s32 %disp, %winner;
    add.f32 %disp, %disp, %delta;
    mul.f32 %disp, %disp, 2.0;
    min.f32 %v, %v, %center;
    div.rn.f32 %temp, %v, 0.13;
    sub.sat.f32 %temp, 1.0, %temp;
    mul.f32 %confidence, %confidence, %temp;
    st.global.v2.f32 [%dst], {%disp, %confidence};
    ret;
INVALID:
    mov.f32 %disp, 0.0;
    st.global.v2.f32 [%dst], {%disp, %disp};
    ret;
}
"""
    ptx=ptx.replace("PRELOAD",pixels(True)).replace("SCORE",pixels(False))
    # PTX immediates use the exact hexadecimal IEEE-754 single representation.
    def imm(match):
        return '0f'+struct.pack('>f',float(match[0])).hex().upper()
    return re.sub(r'(?<=, )-?[0-9]+\.[0-9]+(?=;|,)',imm,ptx)
if __name__=='__main__':
    print(kernel())
