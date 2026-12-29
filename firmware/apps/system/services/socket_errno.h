#pragma once

#include <errno.h>

// The Pico FreeRTOS lwIP target sets LWIP_PROVIDE_ERRNO. Its sockets
// write the global symbol, while newlib's errno macro reads __errno().
#ifdef LWIP_PROVIDE_ERRNO
extern int pico_lwip_errno __asm__("errno");
#else
#define pico_lwip_errno errno
#endif
