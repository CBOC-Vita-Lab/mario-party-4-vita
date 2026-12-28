/* SPDX-License-Identifier: GPL-3.0-or-later
 * PortOptOff(what, why): one log line when an optimisation that is switched on cannot run (no memory, no thread, a table is full).  Each `what` is
 * named once.  A cache that is off without a word looks like one that works (docs/REVIEW-1223.md, R2). */
#ifndef PORT_OPT_NOTE_H
#define PORT_OPT_NOTE_H
#ifdef __cplusplus
extern "C"
#endif
void PortOptOff(const char *what, const char *why);
#endif
