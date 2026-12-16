/*         ______   ___    ___
 *        /\  _  \ /\_ \  /\_ \
 *        \ \ \L\ \\//\ \ \//\ \      __     __   _ __   ___ 
 *         \ \  __ \ \ \ \  \ \ \   /'__`\ /'_ `\/\`'__\/ __`\
 *          \ \ \/\ \ \_\ \_ \_\ \_/\  __//\ \L\ \ \ \//\ \L\ \
 *           \ \_\ \_\/\____\/\____\ \____\ \____ \ \_\\ \____/
 *            \/_/\/_/\/____/\/____/\/____/\/___L\ \/_/ \/___/
 *                                           /\____/
 *                                           \_/__/
 *
 *      PlayStation Vita specific header defines.
 *
 *      Layout follows alandcfg.h (the AGS Android port, itself derived from
 *      the Allegro PSP port), because the Vita toolchain is likewise an
 *      ARM ELF newlib target with no desktop Allegro driver support.
 *
 *      See readme.txt for copyright information.
 */


#ifndef ALVITACFG_H
#define ALVITACFG_H

#ifndef SCAN_DEPEND
   #include <fcntl.h>
   #include <unistd.h>
#endif

#include <stdio.h>

#define ALLEGRO_HAVE_DIRENT_H   1
/* newlib on VitaSDK does not ship <inttypes.h>; Allegro falls back to
 * guessing the integer types when this is left undefined. */
#define ALLEGRO_HAVE_STDINT_H   1
#define ALLEGRO_HAVE_SYS_TIME_H 1
#define ALLEGRO_HAVE_SYS_STAT_H 1

/* Describe this platform */
#define ALLEGRO_PLATFORM_STR  "PlayStation Vita"
#define ALLEGRO_USE_CONSTRUCTOR

#define ALLEGRO_LITTLE_ENDIAN

/* Provide implementations of missing definitions */
#ifndef O_BINARY
   #define O_BINARY     0
#endif
#define dup(X)	(fcntl(X, F_DUPFD, 0))

/* Exclude ASM: the bundled Allegro asm paths are x86 only. */
#ifndef ALLEGRO_NO_ASM
   #define ALLEGRO_NO_ASM
#endif

#ifndef ALLEGRO_HAVE_STRICMP
#define ALLEGRO_NO_STRICMP
#endif

/* Vita is ARM: make sure no x86-alignment assumptions are taken. */
#define ALLEGRO_NO_CPUID
#define ALLEGRO_NO_VHLINE_ASM

#endif
