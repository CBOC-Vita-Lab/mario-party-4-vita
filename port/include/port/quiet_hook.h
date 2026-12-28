/* SPDX-License-Identifier: GPL-3.0-or-later
 * PORT_QUIET_HOOK(fn): this particle hook writes its own particles and game state only: no vertices, textures or display lists, and it reads no skinned
 * vertices.  The engine then runs it without waiting for the renderer to finish reading the last picture (Hu3DQuietHookAdd, game/EnvelopeExec.h). */
#ifndef PORT_QUIET_HOOK_H
#define PORT_QUIET_HOOK_H
#ifdef TARGET_PC
#ifndef __vita__
extern void host_hook_check(const void *hook); /* MP5_HOOK_CHECK=1 (runtime/hook_check.c): what a hook writes */
extern void host_array_hook(const void *hook);  /* MP5_ARRAY_CHECK=1: vertices overwritten before the renderer has surely read them */
extern void host_array_settled(int all);
#define HOOK_CHECK(fn) (host_array_hook((const void *)(fn)), host_hook_check((const void *)(fn)))
#define ARRAY_SETTLED(all) host_array_settled(all)
#else
#define ARRAY_SETTLED(all) ((void)0)
#define HOOK_CHECK(fn) ((void)0)
#endif
extern void Hu3DQuietHookAdd(const void *hook) __attribute__((weak));
extern void Hu3DDrawHookAdd(const void *hook) __attribute__((weak));
extern const void *Hu3DHookArray(const void *src, unsigned int size);
/* PORT_DRAW_HOOK(fn): quiet, and it leaves alone what the renderer reads for the views before it in the same picture: it sends commands, copies the screen, writes the
 * game's own state, or gives the renderer copies of what it writes (Hu3DHookArray). */
#define PORT_DRAW_HOOK(fn) do { if (Hu3DDrawHookAdd) Hu3DDrawHookAdd((const void *)(fn)); } while (0)
#define PORT_QUIET_HOOK(fn) do { if (Hu3DQuietHookAdd) Hu3DQuietHookAdd((const void *)(fn)); } while (0)
#else
#define PORT_QUIET_HOOK(fn) ((void)0)
#define PORT_DRAW_HOOK(fn) ((void)0)
#define HOOK_CHECK(fn) ((void)0)
#endif
#endif
