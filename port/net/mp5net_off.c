/* Offline stand-ins for the game side of the netplay (mp5net_game / det / digest / save.c): linked while -DMP5_NET_GAME=OFF (port/CMakeLists.txt),
 * i.e. until those four files are ported to Mario Party 4's game state.  A session cannot start: the launch call refuses. */
#include <dolphin.h>
#include <stdio.h>
#include "mp5net_game.h"
#include "mp5net_digest.h"

extern u32 mp5net_replay_pad(PADStatus *st, u32 mask);   /* runtime/net_replay.c */

u32 mp5net_game_pad(PADStatus *st, u32 mask) { return mp5net_replay_pad(st, mask); }
void mp5net_game_ovl_start(s16 dllno) { (void)dllno; }
int mp5net_game_launch(int kind) { (void)kind; return -1; }
int mp5net_game_turn_boundary(void) { return 0; }
int mp5net_game_active(void) { return 0; }
u32 mp5net_game_step_end(u32 frame, int always) { (void)frame; (void)always; return 0; }
int mp5net_game_save_pending(void) { return 0; }
int mp5net_game_rejoin_continue(void) { return 0; }
void mp5net_game_rejoin_loaded(void) {}
const Mp5netCallbacks *mp5net_game_callbacks(void) { static const Mp5netCallbacks none; return &none; }
const char *mp5net_game_end_text(void) { return ""; }
void mp5net_game_set_stall_present(void (*present)(const struct Mp5StallModel *m)) { (void)present; }
void mp5net_game_set_stall_pad_source(unsigned (*pad_bits)(void)) { (void)pad_bits; }
int mp5net_game_toast(struct Mp5StallModel *out) { (void)out; return 0; }

void mp5net_det_frame(long long frame) { (void)frame; }
int mp5net_det_active(void) { return 0; }

int mp5net_digest_init(void) { return 0; }
uint32_t mp5net_digest_frame(uint32_t frame) { (void)frame; return 0; }
uint32_t mp5net_digest_heavy(uint32_t frame) { (void)frame; return 0; }
const Mp5DigestFrame *mp5net_digest_last(void) { static const Mp5DigestFrame none; return &none; }
const Mp5DigestFrame *mp5net_digest_ring_get(uint32_t frame) { (void)frame; return NULL; }
const char *mp5net_digest_field_name(int idx) { (void)idx; return ""; }
int mp5net_digest_first_diff(const Mp5DigestFrame *a, const Mp5DigestFrame *b) { (void)a; (void)b; return -1; }
void mp5net_digest_report(FILE *out) { (void)out; }
void mp5net_digest_objman_set(void *objman) { (void)objman; }
void mp5net_digest_shutdown(void) {}
uint32_t mp5net_digest_hash(const void *p, uint32_t n, uint32_t seed)
{
    const unsigned char *b = p;
    while (n--) seed = (seed ^ *b++) * 16777619u;
    return seed;
}
int mp5net_save_active(void) { return 0; }
void mp5net_game_modesel_idle(void) {}
int mp5net_game_host_start(int kind, int with_board, unsigned seed, u64 epoch) { (void)kind; (void)with_board; (void)seed; (void)epoch; return -1; }
int mp5net_game_continue_info(char *text, int cap) { (void)text; (void)cap; return 0; }
void mp5net_game_party_records(int board) { (void)board; }
uint32_t mp5net_game_disc_id(void) { return 0; }
int mp5net_game_modesel_ready(void) { return 0; }
