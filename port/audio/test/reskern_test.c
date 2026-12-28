/* The resampler's two-loop way (hw_pc_reskern.h, resampleAdpcmApart in hw_pc.c) against the sample-by-sample loop: outputs, decoder and voice state, bit for bit.
 * Random ADPCM voices: plain, looped (also with the loop point inside a frame), streams, virtual samples going over to their ring, ends inside a segment, all three
 * source modes, pitches from 0 to 9 times.  Built by run_kernels.sh. */
#include "hw_pc.c"
#include <stdio.h>
#include <time.h>

/* (what else hw_pc.c names of MusyX is not reached: run_kernels.sh lets the linker leave it open) */
u32 salPCMixRate(void) { return 32000; }
u32 salPCChannels(void) { return 2; }

static uint32_t rs = 88172645u;
static uint32_t rnd(void) { rs ^= rs << 13; rs ^= rs >> 17; rs ^= rs << 5; return rs; }

static double now_us(void) { struct timespec t; clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &t); return t.tv_sec * 1e6 + t.tv_nsec / 1e3; }
static u8 bench_data[8 * 1024];
/* best of many: one voice, 160 samples (5 ms), 16 kHz sound */
static void bench(void) {
  static DSPADPCMplusInfo info;
  for (size_t i = 0; i < sizeof bench_data; ++i) bench_data[i] = i % 8 ? (u8)rnd() : (u8)((rnd() % 8) << 4 | 5);
  for (int i = 0; i < 8; ++i) { info.coefTab[i][0] = 1500; info.coefTab[i][1] = -700; }
  for (int way = 0; way < 2; ++way) {
    static DSPvoice v; static s32 out[SAL_SAMPLES_PER_FRAME];
    double best = 1e9;
    memset(&v, 0, sizeof v); memset(voiceResampler, 0, sizeof voiceResampler);
    v.smp_info.addr = bench_data; v.smp_info.length = v.smp_info.loopLength = 14 * 1024; v.smp_info.extraData = &info; v.smp_info.compType = SAMPLE_TYPE_ADPCM;
    while (v.srcTypeSelect == SAL_SRC_NONE || v.srcTypeSelect == SAL_SRC_LINEAR) ++v.srcTypeSelect;
    salPCInitReader(&voiceResampler[0].reader, &v.smp_info); voiceResampler[0].adpcmSafe32 = 1;
    resampleApart = way;
    for (int n = 0; n < 3000; ++n) {
      const double t = now_us();
      for (int k = 0; k < 40; ++k) for (int s = 0; s < 5; ++s) resampleVoice(&v, 0, out, 32, 32768);
      if (now_us() - t < best) best = now_us() - t;
    }
    printf("  PC, one voice for 5 ms, %s: %.2f us\n", way ? "decode then filter" : "sample by sample", best / 40);
  }
}

int main(int argc, char **argv) {
  static u8 data[2][8 * 64], ring[8 * 16];
  static DSPvoice v[2];
  static DSPADPCMplusInfo info;
  long bad = 0, segs = 0, apart = 0;
  initResampleTables();
  if (argc > 1) { bench(); return 0; }
  for (int t = 0; t < 60000; ++t) {
    static s32 out[2][SAL_SAMPLES_PER_FRAME];
    const int kind = rnd() % 4;
    const u32 samples = 20 + rnd() % (14 * 64 - 20);
    memset(v, 0, sizeof v); memset(&info, 0, sizeof info);
    for (size_t i = 0; i < sizeof data[0]; ++i) data[0][i] = (u8)rnd();
    for (size_t i = 0; i < sizeof ring; ++i) ring[i] = (u8)rnd();
    for (int i = 0; i < 64; ++i) data[0][i * 8] = (u8)((rnd() % 8) << 4 | rnd() % 12);
    for (int i = 0; i < 16; ++i) ring[i * 8] = (u8)((rnd() % 8) << 4 | rnd() % 12);
    for (int i = 0; i < 8; ++i) { info.coefTab[i][0] = (s16)(rnd() % 8192 - 4096); info.coefTab[i][1] = (s16)(rnd() % 4096 - 2048); }
    info.loopPS = (u8)(rnd() % 8 << 4 | rnd() % 12); info.loopY0 = (s16)rnd(); info.loopY1 = (s16)rnd(); info.initialPS = data[0][0];
    v[0].smp_info.addr = data[0]; v[0].smp_info.length = samples; v[0].smp_info.extraData = &info;
    v[0].smp_info.compType = kind == 0 ? SAMPLE_TYPE_ADPCM : kind == 1 ? SAMPLE_TYPE_ADPCM_PLUS : kind == 2 ? SAMPLE_TYPE_ADPCM_STREAM : SAMPLE_TYPE_ADPCM_VIRTUAL;
    if (kind >= 2 || rnd() % 2) { v[0].smp_info.loop = kind == 3 ? 0 : rnd() % (samples - 1); v[0].smp_info.loopLength = 1 + rnd() % (samples - v[0].smp_info.loop); }
    v[0].srcTypeSelect = rnd() % 4 == 0 ? SAL_SRC_NONE : rnd() % 4 == 0 ? SAL_SRC_LINEAR : 0;
    if (v[0].srcTypeSelect == 0) while (v[0].srcTypeSelect == SAL_SRC_NONE || v[0].srcTypeSelect == SAL_SRC_LINEAR) ++v[0].srcTypeSelect;
    v[0].streamLoopPS = (u8)(rnd() % 8 << 4 | rnd() % 12);
    v[0].vSampleInfo.loopBufferAddr = ring; v[0].vSampleInfo.loopBufferLength = 14 * 16;
    v[1] = v[0];
    memset(voiceResampler, 0, sizeof voiceResampler);
    if (!salPCInitReader(&voiceResampler[0].reader, &v[0].smp_info)) continue;
    voiceResampler[0].adpcmBlockOffset = voiceResampler[0].reader.position / 14 * 8;
    voiceResampler[0].adpcmWithin = 0;
    voiceResampler[0].adpcmSafe32 = 1;
    voiceResampler[0].reader.position = voiceResampler[0].reader.position / 14 * 14;
    voiceResampler[1] = voiceResampler[0];
    for (int s = 0; s < 40; ++s, ++segs) {
      const int n = rnd() % 8 ? 32 : 1 + rnd() % 160;
      const u32 pitch = rnd() % 16 == 0 ? rnd() % (9 << 16) : rnd() % 3 ? 30000 + rnd() % 60000 : rnd() % 65536;
      resampleApart = 0; resampleVoice(&v[0], 0, out[0], n, pitch);
      if (voiceResampler[1].phase + (u64)pitch * n < ((u64)MUSY_RES_NEED << 16)) ++apart;
      resampleApart = 1; resampleVoice(&v[1], 1, out[1], n, pitch);
      {
        VoiceResamplerState a = voiceResampler[0], b = voiceResampler[1];
        int d = memcmp(out[0], out[1], n * sizeof(s32)) != 0;
        for (u32 k = 0; k < 4; ++k) d |= a.history[(a.historyIndex + k) & 3] != b.history[(b.historyIndex + k) & 3];
        d |= a.phase != b.phase || a.tail != b.tail || a.adpcmWithin != b.adpcmWithin || a.adpcmBlockOffset != b.adpcmBlockOffset || a.reader.position != b.reader.position ||
             a.reader.yn1 != b.reader.yn1 || a.reader.yn2 != b.reader.yn2 || a.reader.predictorScale != b.reader.predictorScale ||
             a.reader.useInitialPS != b.reader.useInitialPS || a.reader.ended != b.reader.ended;
        d |= memcmp(&v[0].playInfo, &v[1].playInfo, sizeof v[0].playInfo) != 0 || memcmp(&v[0].smp_info, &v[1].smp_info, sizeof v[0].smp_info) != 0 ||
             v[0].vSampleInfo.inLoopBuffer != v[1].vSampleInfo.inLoopBuffer;
        if (d) { if (bad++ < 5) printf("differs: voice %d segment %d kind %d n %d pitch %u\n", t, s, kind, n, pitch); break; }
      }
    }
  }
  printf("reskern_test: %ld segments (%ld the new way), %ld voices differ  %s\n", segs, apart, bad, bad ? "FAIL" : "ok");
  return bad != 0;
}
