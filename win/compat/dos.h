/* What RETERM uses of <dos.h>, on top of Windows. */
#ifndef WIN_DOS_H
#define WIN_DOS_H

#define _A_NORMAL 0x00
#define _A_RDONLY 0x01
#define _A_HIDDEN 0x02
#define _A_SYSTEM 0x04
#define _A_VOLID  0x08
#define _A_SUBDIR 0x10
#define _A_ARCH   0x20
#define _HARDERR_FAIL 3

#pragma pack(push, 1)
struct find_t {
    char reserved[21];
    char attrib;
    unsigned short wr_time, wr_date;
    unsigned long size;
    char name[13];
};
#pragma pack(pop)
struct dosdate_t { unsigned char day, month; unsigned short year; unsigned char dayofweek; };
struct dostime_t { unsigned char hour, minute, second, hsecond; };
#undef diskfree_t
#define diskfree_t win_diskfree_t   /* the C library has another one */
struct diskfree_t { unsigned total_clusters, avail_clusters, sectors_per_cluster, bytes_per_sector; };

unsigned _dos_findfirst(const char *pattern, unsigned attr, struct find_t *f);
unsigned _dos_findnext(struct find_t *f);
void     _dos_getdate(struct dosdate_t *d);
void     _dos_gettime(struct dostime_t *t);
unsigned _dos_setdate(struct dosdate_t *d);
unsigned _dos_settime(struct dostime_t *t);
unsigned _dos_getdiskfree(unsigned drive, struct diskfree_t *d);
void     _dos_getdrive(unsigned *drive);
void     _dos_setdrive(unsigned drive, unsigned *total);
unsigned _dos_getfileattr(const char *path, unsigned *attr);
unsigned _dos_setfileattr(const char *path, unsigned attr);
unsigned _dos_getftime(int h, unsigned *date, unsigned *time);
unsigned _dos_setftime(int h, unsigned date, unsigned time);
unsigned _dos_allocmem(unsigned paras, unsigned *seg);
unsigned _dos_open(const char *path, unsigned mode, int *h);
unsigned _dos_creat(const char *path, unsigned attr, int *h);
unsigned _dos_close(int h);
unsigned _dos_read(int h, void *buf, unsigned n, unsigned *got);
unsigned _dos_write(int h, const void *buf, unsigned n, unsigned *put);
#include "i86.h"
#endif
