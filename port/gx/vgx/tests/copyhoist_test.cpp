// vgx_copyhoist.h: random split-screen command lists painted before and after give the same picture, depth and textures.  run_copyhoist_test.sh
#include "vgx_copyhoist.h"
#include <cstdio>
#include <cstdlib>
#include <map>
using namespace vgx;
struct Img { int w = 64, h = 48; std::vector<uint32_t> c, z; Img() : c(64 * 48, 1), z(64 * 48, 1000) {} };
static uint32_t H(uint32_t a, uint32_t b) { a ^= b + 0x9E3779B9u + (a << 6) + (a >> 2); return a * 2654435761u; }
struct Out { Img fb; std::map<uint32_t, uint32_t> tex, vb; uint32_t shown = 0; bool operator==(const Out& o) const { return fb.c == o.fb.c && fb.z == o.fb.z && tex == o.tex && shown == o.shown; } };
static Out Paint(const CmdBuf& b) {
    Out o; for (uint32_t i = 1; i < 12; ++i) o.tex[i] = i * 77;
    for (const Cmd& m : b.cmds) {
        if (m.type == CMD_DRAW) {
            const DrawRec& d = b.draws[m.arg]; uint32_t t = 5;
            for (int k = 0; k < 8; ++k) if (d.texMask >> k & 1) t = H(t, o.tex[d.tex[k].texId]);
            if (d.vbuf) t = H(t, o.vb[d.vbuf]);
            for (int y = std::max(0, d.rs.scY / 10); y < std::min(48, (d.rs.scY + d.rs.scH + 9) / 10); ++y)
                for (int x = std::max(0, d.rs.scX / 10); x < std::min(64, (d.rs.scX + d.rs.scW + 9) / 10); ++x) {
                    const int i = y * 64 + x; const uint32_t z = H(d.vsId, static_cast<uint32_t>(i)) % 1000;
                    if (d.rs.depthTest && z > o.fb.z[i]) continue;
                    if (d.rs.depthWrite) o.fb.z[i] = z;
                    o.fb.c[i] = d.rs.blend ? H(o.fb.c[i], t + d.vsId) : H(t, d.vsId);
                }
        } else if (m.type == CMD_COPY_TEX) {
            const CopyTexCmd& c = b.copyTex[m.arg]; uint32_t t = 9;
            for (int y = c.src.y / 10; y < (c.src.y + c.src.h) / 10; ++y) for (int x = c.src.x / 10; x < (c.src.x + c.src.w) / 10; ++x) t = H(t, o.fb.c[y * 64 + x]);
            if (!c.skip) o.tex[c.texId] = t;
            if (c.clear.enable) for (int y = c.src.y / 10; y < (c.src.y + c.src.h) / 10; ++y) for (int x = c.src.x / 10; x < (c.src.x + c.src.w) / 10; ++x) { o.fb.c[y * 64 + x] = 3; o.fb.z[y * 64 + x] = 1000; }
        } else if (m.type == CMD_TEX_UPLOAD) o.tex[b.uploads[m.arg].texId] = b.uploads[m.arg].width + 100000u;
        else if (m.type == CMD_TEX_FREE) o.tex[m.arg] = 0xDEAD;
        else if (m.type == CMD_BUF_UPLOAD) o.vb[b.bufUploads[m.arg].bufId] = static_cast<uint32_t>(b.bufUploads[m.arg].idx.size());
        else if (m.type == CMD_BUF_FREE) o.vb[m.arg] = 0xBEEF;
        else if (m.type == CMD_COPY_DISP) for (uint32_t v : o.fb.c) o.shown = H(o.shown, v);
    }
    return o;
}
static int R(int n) { return std::rand() % n; }
int main() {
    long hoisted = 0, lists = 0, bad = 0;
    for (int seed = 0; seed < 60000; ++seed) {
        std::srand(static_cast<unsigned>(seed)); CmdBuf b; const int views = 2 + R(3); const bool quad = views > 2; uint32_t vs = 1;
        auto view = [&](int v) { return quad ? EfbRect{static_cast<int16_t>(v % 2 * 320), static_cast<int16_t>(v / 2 * 240), 320, 240} : EfbRect{static_cast<int16_t>(v * 320), 0, 320, 480}; };
        auto draw = [&](EfbRect r, int own) {
            DrawRec d; d.vsId = static_cast<uint16_t>(vs++); d.rs.scX = r.x; d.rs.scY = r.y; d.rs.scW = r.w; d.rs.scH = r.h;
            if (R(12) == 0) { d.rs.scX = static_cast<int16_t>(R(500)); d.rs.scW = static_cast<int16_t>(20 + R(120)); }
            d.rs.depthTest = R(2); d.rs.depthWrite = R(2); d.rs.blend = R(2); d.idxCount = 3;
            if (R(3) == 0) { d.texMask = 1; d.tex[0].texId = R(8) ? 5 + R(6) : 1 + (own >= 0 ? own : R(4)); }
            if (R(6) == 0) d.vbuf = 1 + R(3);
            b.draws.push_back(d); b.cmds.push_back({CMD_DRAW, static_cast<uint32_t>(b.draws.size() - 1)});
        };
        for (int v = 0; v < views; ++v) {
            for (int n = R(4); n > 0; --n) draw(view(v), -1 - R(2) * 0 + (R(20) ? 5 : 0));
            if (R(5) == 0) { TexUpload u; u.texId = 5 + R(6); u.width = static_cast<uint16_t>(R(999)); if (R(2)) b.cmds.push_back({CMD_TEX_FREE, u.texId}); b.uploads.push_back(u); b.cmds.push_back({CMD_TEX_UPLOAD, static_cast<uint32_t>(b.uploads.size() - 1)}); }
            if (R(6) == 0) { BufUpload u; u.bufId = 1 + R(3); u.idx.resize(R(50)); b.bufUploads.push_back(u); b.cmds.push_back({CMD_BUF_UPLOAD, static_cast<uint32_t>(b.bufUploads.size() - 1)}); }
            if (R(8)) { CopyTexCmd c; c.texId = 1 + v; c.src = view(v); c.dstW = c.dstH = 64; c.clear.enable = R(5) == 0; c.skip = R(12) == 0; b.copyTex.push_back(c); b.cmds.push_back({CMD_COPY_TEX, static_cast<uint32_t>(b.copyTex.size() - 1)}); }
            for (int n = R(4); n > 0; --n) draw(view(v), v);
            if (R(15) == 0) draw(EfbRect{0, 0, 640, 480}, -1);
        }
        b.cmds.push_back({CMD_COPY_DISP, 0});
        const Out before = Paint(b); hoisted += copyhoist::Run(b); ++lists;
        if (!(Paint(b) == before)) { if (++bad < 5) std::printf("seed %d differs\n", seed); }
    }
    std::printf("%ld lists, %ld copies moved, %ld wrong\n", lists, hoisted, bad);
    return bad || hoisted < 1000;
}
