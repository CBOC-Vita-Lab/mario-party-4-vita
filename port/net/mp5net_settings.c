/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "mp5net_settings.h"
#include "mp5_settings.h"
#include <stdio.h>
#include <string.h>

#ifdef MP5_NETSET_SVC
void mp5svc_set_relay_only(int on);       /* mp5svc.h declares it with bool: same ABI */
void mp5svc_set_input_delay(int frames);
void mp5net_set_delay(int setting);
void mp5svc_rename(const char* name);
void mp5svc_delete_account(void);
int mp5svc_busy(void);
const char* mp5svc_error(void);
const char* mp5svc_account_name(void);
void mp5svc_account_options(int* relay_only, int* input_delay);
void mp5svc_pump(void);
int mp5svc_op(void);                      /* Mp5SvcState: 3 = the last operation failed */
#endif

int mp5net_settings_delay(void)
{
    return mp5s_input_delay_frames();
}

const char* mp5net_settings_name(char* buf, int cap, const char* fallback)
{
    const char* n = mp5s_player_name();
    if (cap <= 0) return "";
    if (!n || !*n) n = (fallback && *fallback) ? fallback : "Player";
    snprintf(buf, (size_t) cap, "%s", n);
    return buf;
}

/* Online account (the hub's Online Settings page): without the service client (host build, MP5_VITA_ONLINE off) there is never an account. */
int mp5net_settings_has_account(void)
{
#ifdef MP5_NETSET_SVC
    const char* n = mp5svc_account_name();
    return n && *n;
#else
    return 0;
#endif
}
int mp5net_settings_delete_account(void)
{
#ifdef MP5_NETSET_SVC
    if (!mp5net_settings_has_account()) return -1;
    mp5svc_delete_account();
    return 0;
#else
    return -1;
#endif
}
/* 0 = idle / done, 1 = still running; *err = sentence when the last operation failed ("" otherwise) */
int mp5net_settings_account_busy(const char** err)
{
#ifdef MP5_NETSET_SVC
    int busy;
    mp5svc_pump();   /* nobody else moves the request along while the settings page is open */
    busy = mp5svc_busy() ? 1 : 0;
    if (err) *err = !busy && mp5svc_op() == 3 ? mp5svc_error() : "";   /* (mp5svc_error() always has a sentence, after a success too) */
    return busy;
#else
    if (err) *err = "";
    return 0;
#endif
}

/* once per frame while Online Settings is open: a changed name or connection goes out at once */
void mp5net_settings_poll(void)
{
#ifdef MP5_NETSET_SVC
    if (mp5net_settings_has_account()) mp5svc_pump();
#endif
}
const char* mp5net_settings_account_name(void)
{
#ifdef MP5_NETSET_SVC
    return mp5net_settings_has_account() ? mp5svc_account_name() : "";
#else
    return "";
#endif
}

void mp5net_settings_apply(void)
{
#ifdef MP5_NETSET_SVC
    if (mp5net_settings_has_account()) {   /* (only what changed: every request counts against the day's budget) */
        int relay = -1;
        if (mp5s_player_name()[0] && strcmp(mp5s_player_name(), mp5svc_account_name())) mp5svc_rename(mp5s_player_name());
        mp5svc_account_options(&relay, NULL);
        if (relay != (mp5s_relay_only() ? 1 : 0)) mp5svc_set_relay_only(mp5s_relay_only());
    }
    mp5svc_set_input_delay(mp5s_input_delay_frames());
    mp5net_set_delay(mp5s_input_delay_frames());
#endif
}
