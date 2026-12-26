/* webstub.h -- forced into every file of the WebAssembly build (-include webstub.h, -DD72_WEB). Our own code.
   The browser has no sockets and no signals: the TCP ports of the native build (PC port, KISS port, live port)
   are never opened there, so these stand-ins only have to compile and fail cleanly. */
#ifndef D72_WEBSTUB_H
#define D72_WEBSTUB_H
#include <sys/socket.h>
#include <netinet/in.h>
#include <fcntl.h>
#define _WASI_EMULATED_SIGNAL 1   /* only the types are used; signal() is in the native main */
#ifndef SO_REUSEADDR
#define SO_REUSEADDR 2
#endif
#ifndef MSG_NOSIGNAL
#define MSG_NOSIGNAL 0x4000
#endif
static inline int d72_nosock (void) { return -1; }
#define socket(a, b, c) d72_nosock ()
#define setsockopt(a, b, c, d, e) d72_nosock ()
#define bind(a, b, c) d72_nosock ()
#define listen(a, b) d72_nosock ()
/* lcd_png is never called in the browser; its PNG checksum only has to link */
static inline unsigned long crc32 (unsigned long c, const unsigned char *p, unsigned n) { (void) p; (void) n; return c; }
#endif
