/* mp4_host32 internal interface between the host harness and the runtime. */
#ifndef MP5_HOST_H
#define MP5_HOST_H
#include <stddef.h>
#ifdef __cplusplus
extern "C" {
#endif

void host_log(const char *fmt, ...);
void host_set_save_dir(const char *d);
int host_verbose(void);
void host_request_quit(void);
int host_quit_requested(void);
void host_gx_notify_write(const void *p, size_t n);
void host_gx_notify_free(const void *p, size_t n);   /* heap block freed (game thread, stream order) */
unsigned host_mem1_size(void);
void *host_mem1_base(void);
const char *host_disc_path(void);
void host_set_disc_path(const char *p);
/* bytes of the disc's main executable (sys/main.dol) at a file offset; 0 = ok.  A disc image front end sets host_dol_reader. */
extern int (*host_dol_reader)(unsigned off, void *dst, unsigned n);
int host_disc_read_dol(unsigned off, void *dst, unsigned n);
long long host_frame(void);
int host_clock_is_virtual(void);
void host_gx_init(void);
#ifdef __cplusplus
}
#endif
#endif
