/* Included before every RETERM source when it is built for Windows. It gives the
 * names that Open Watcom's DOS library has, so the sources stay the same for both. */
#ifndef DOSISH_H
#define DOSISH_H

#define RETERM_WIN 1
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stddef.h>
#include <stdint.h>
#include <malloc.h>
#include <io.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <direct.h>
#include <process.h>


/* one flat memory */
#define far
#define near
#define huge
#define __far
#define _fmalloc  malloc
#define _ffree    free
#define _fmemcpy  memcpy
#define _fmemmove memmove
#define _fmemset  memset
#define _fmemcmp  memcmp
#define _fstrcpy  strcpy
#define _fstrncpy strncpy
#define _fstrcmp  strcmp
#define _fstrchr  strchr
#define _fstrlen  strlen
#undef  _heapmin
#define _heapmin() 0
#define stackavail() 30000U

/* files: names longer than 8.3 get an alias, see files.c */
FILE *win_fopen(const char *name, const char *mode);
int   win_remove(const char *name);
int   win_rename(const char *from, const char *to);
int   win_mkdir(const char *name);
int   win_rmdir(const char *name);
int   win_chdir(const char *name);
int   win_access(const char *name, int mode);
char *win_getcwd(char *out, int size);
int   win_system(const char *command);
#define fopen(n, m)     win_fopen(n, m)
#define remove(n)       win_remove(n)
#undef  unlink
#define unlink(n)       win_remove(n)
#define rename(a, b)    win_rename(a, b)
#define mkdir(n)        win_mkdir(n)
#define rmdir(n)        win_rmdir(n)
#define chdir(n)        win_chdir(n)
#define access(n, m)    win_access(n, m)
#define getcwd(b, n)    win_getcwd(b, n)
#define system(c)       win_system(c)
#endif
