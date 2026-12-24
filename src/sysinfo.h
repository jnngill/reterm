#ifndef SYSINFO_H
#define SYSINFO_H

void sysinfo_show(const char *online, const char *uart, unsigned sb_used, unsigned sb_cap,
                  unsigned long overruns, unsigned video_seg);

#endif
