/* Alt-U on Windows. */
#include "ui.h"
#include "config.h"
#include "sysinfo.h"
#include "uart.h"
#include "app.h"
#include "more.h"

void win_facts(char *os, char *cpu, char *memory, char *screen, int size);

static void item(int y, const char *label, const char *value)
{
    vstr(7, y, label, A_BOX);
    vstr(27, y, value, A_HOT);
}

void sysinfo_show(const char *online, const char *uart, unsigned sb_used, unsigned sb_cap,
                  unsigned long overruns, unsigned video_seg)
{
    char os[48], cpu[48], memory[48], screen[48], s[100];
    struct dosdate_t d;
    struct dostime_t t;
    int i, n = 0;

    (void)uart; (void)video_seg;
    win_facts(os, cpu, memory, screen, 48);
    _dos_getdate(&d);
    _dos_gettime(&t);
    open_modal();
    vframe(4, 3, 72, 18, NULL, "System information");
    vshadow(4, 3, 72, 18);
    item(5, "RETERM", RETERM_VERSION " for Windows");
    item(6, "Operating system", os);
    item(7, "Processor", cpu);
    item(8, "Memory free", memory);
    item(9, "Screen", screen);
    date_out(s, d.day, d.month, d.year);
    time_text(s + strlen(strcat(s, "  ")), t.hour, t.minute, t.second);
    item(10, "Date and time", s);
    item(12, "Online time", online);
    if (!uart_is_open())
        strcpy(s, "closed");
    else if (uart_net())
        strcpy(s, uart_net_name());
    else
        sprintf(s, "COM%d, %ld, %s", cfg_port, cfg_baud, cfg_line);
    item(13, "Line", s);
    s[0] = 0;
    for (i = 1; i < 256 && n < 6; i++)
        if (uart_probe(i)) {
            sprintf(s + strlen(s), "COM%d ", i);
            n++;
        }
    item(14, "Serial ports", n ? s : "none");
    sprintf(s, "%u of %u lines", sb_used, sb_cap);
    item(15, "Scrollback", s);
    sprintf(s, "%lu", overruns);
    item(16, "Bytes lost", s);
    vstr(7, 18, "Press a key", A_DIM);
    getkey();
    close_modal();
}
