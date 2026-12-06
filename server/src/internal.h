/* internal.h - functions shared between the core's own .c files. Not for modules. */
#ifndef INTERNAL_H
#define INTERNAL_H

#include "core.h"

/* net.c */
int  client_queue(client_t *c, const void *data, size_t n);   /* append to the output queue; 0 ok, -1 closed */

/* dispatch.c */
void dispatch_init(void);
void dispatch_frame(client_t *c, uint8_t *payload, size_t plen);   /* payload[plen] must be writable */
void dispatch_shutdown(void);

/* session.c */
void session_start_sweeper(const core_config_t *cfg);

extern const core_hooks_t *g_hooks;   /* net.c: &modules_hooks while running */

#endif /* INTERNAL_H */
