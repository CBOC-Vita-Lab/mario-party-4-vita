// GXV_COPYHOIST (1 on; docs/PERF-GPU.md): split-screen minigames copy each view's half of the frame buffer in the middle of the picture (water, glass). On a tile GPU
// every such copy ends the scene, and the next one stores and loads the depth again. Two views that touch different pixels can be drawn in any order, so the picture
//     [view 1 solid] copy 1 [view 1 water] [view 2 solid] copy 2 [view 2 water]     becomes     [view 1 solid] [view 2 solid] copy 1 copy 2 [view 1 water] [view 2 water]
// with one break in place of two, and the two copies can share a scene. Exact: the draws moved ahead of copy 1 touch none of its pixels, none of the pixels of the draws they
// pass, and neither side reads a texture the other makes. Pure list work, no GL: tests/copyhoist_test.cpp paints random pictures both ways.
#pragma once
#include "vgx_cmd.h"
#include <algorithm>
#include <vector>

namespace vgx {
namespace copyhoist {
struct Rect { int x0, y0, x1, y1; };
// An edge on a quarter of the frame buffer is a whole pixel at every render size; any other may fall inside a render pixel that both sides then touch: one more on each side.
inline Rect Of(int x, int y, int w, int h) {
    Rect r{x, y, x + w, y + h};
    if (w <= 0 || h <= 0) return Rect{0, 0, 0, 0};
    if (r.x0 % 160) --r.x0;
    if (r.x1 % 160) ++r.x1;
    if (r.y0 % 120) --r.y0;
    if (r.y1 % 120) ++r.y1;
    return r;
}
inline bool Empty(const Rect& r) { return r.x1 <= r.x0 || r.y1 <= r.y0; }
inline bool Meet(const Rect& a, const Rect& b) { return !Empty(a) && !Empty(b) && a.x0 < b.x1 && b.x0 < a.x1 && a.y0 < b.y1 && b.y0 < a.y1; }
inline Rect Join(const Rect& a, const Rect& b) {
    if (Empty(a)) return b;
    if (Empty(b)) return a;
    return Rect{std::min(a.x0, b.x0), std::min(a.y0, b.y0), std::max(a.x1, b.x1), std::max(a.y1, b.y1)};
}
// Where a draw can write: its scissor (the console cuts by nothing else)
inline Rect DrawRect(const DrawRec& d) { return Of(d.rs.scX, d.rs.scY, d.rs.scW, d.rs.scH); }
inline bool Reads(const DrawRec& d, uint32_t texId) {
    for (int m = 0; m < 8; ++m)
        if ((d.texMask >> m & 1) && d.tex[m].texId == texId) return true;
    return false;
}
// a plain colour copy that ends the scene
inline bool Plain(const CopyTexCmd& c) {
    return !c.skip && !c.depth && !c.fromPass && !c.passMore && !c.fill && !c.srcTex && !c.dstTexW && !c.cpuRead && !c.fetchDraw && c.texId && c.dstW && c.dstH && c.src.w > 0 && c.src.h > 0;
}

// Moves copies (with the draws each one needs) up to the copy before it where that changes no pixel. Returns how many.
inline int Run(CmdBuf& buf) {
    if (buf.copyTex.size() < 2) return 0;
    static thread_local std::vector<Cmd> ahead, behind;
    std::vector<Cmd>& cmds = buf.cmds;
    constexpr size_t kNo = ~static_cast<size_t>(0);
    size_t j = kNo;                                   // the copy before
    int moved = 0;
    for (size_t k = 0; k < cmds.size(); ++k) {
        const Cmd& ck = cmds[k];
        if (ck.type == CMD_COPY_DISP || ck.type == CMD_SET_TARGET || ck.type == CMD_PASS_BEGIN) { j = kNo; continue; }
        if (ck.type != CMD_COPY_TEX) continue;
        const CopyTexCmd& c = buf.copyTex[ck.arg];
        if (c.skip && !(c.clear.enable && !c.clearElided)) continue;
        if (!Plain(c)) { j = kNo; continue; }
        if (j == kNo) { j = k; continue; }
        const size_t first = j;
        const Rect src = Of(c.src.x, c.src.y, c.src.w, c.src.h);
        const CopyTexCmd& p = buf.copyTex[cmds[first].arg];
        const Rect psrc = Of(p.src.x, p.src.y, p.src.w, p.src.h);
        bool ok = !Meet(src, psrc) && p.texId != c.texId && k - first > 1;
        ahead.clear(); behind.clear();
        Rect passed{0, 0, 0, 0};                      // the pixels of the draws that stay behind: what moves must touch none
        for (size_t i = first + 1; ok && i < k; ++i) {
            const Cmd& m = cmds[i];
            switch (m.type) {
            case CMD_DRAW: {
                const DrawRec& d = buf.draws[m.arg];
                const Rect r = DrawRect(d);
                if (Reads(d, c.texId)) ok = false;    // (the copy's picture of the frame before)
                else if (Meet(r, src)) {
                    if (d.prim != PRIM_TRIANGLES || d.stOp || d.occ || Meet(r, psrc) || Meet(r, passed) || Reads(d, p.texId)) ok = false;
                    else ahead.push_back(m);
                } else { behind.push_back(m); passed = Join(passed, r); }
                break;
            }
            case CMD_TEX_UPLOAD: {                    // it goes ahead, before every draw that stays: none of those may want what the texture held before
                const uint32_t id = buf.uploads[m.arg].texId;
                if (id == p.texId || id == c.texId) ok = false;
                for (const Cmd& b : behind) ok = ok && !(b.type == CMD_DRAW ? Reads(buf.draws[b.arg], id) : b.type == CMD_TEX_FREE && b.arg == id);
                ahead.push_back(m);
                break;
            }
            case CMD_BUF_UPLOAD: {
                const uint32_t id = buf.bufUploads[m.arg].bufId;
                for (const Cmd& b : behind) ok = ok && !(b.type == CMD_DRAW ? buf.draws[b.arg].vbuf == id : b.type == CMD_BUF_FREE && b.arg == id);
                ahead.push_back(m);
                break;
            }
            case CMD_SHADER: case CMD_PROGRAM: case CMD_VARIANT: ahead.push_back(m); break;
            case CMD_TEX_FREE: case CMD_BUF_FREE: behind.push_back(m); break;      // (later than before: always allowed)
            default: ok = false; break;               // a copy that only clears, a pass
            }
        }
        if (!ok) { j = k; continue; }
        // ... ahead, copy p, copy c, behind ...
        const Cmd cp = cmds[first], cc = cmds[k];
        size_t w = first;
        for (const Cmd& m : ahead) cmds[w++] = m;
        cmds[w++] = cp;
        const size_t at = w;
        cmds[w++] = cc;
        for (const Cmd& m : behind) cmds[w++] = m;
        // the moved copy's clear now runs before the draws that stay: they touch other pixels, as its source is clear of them
        j = at;
        ++moved;
    }
    return moved;
}
} // namespace copyhoist
} // namespace vgx
