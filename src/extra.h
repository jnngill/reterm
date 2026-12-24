/* Terminal extras and the online manual. */
#ifndef EXTRA_H
#define EXTRA_H

/* translation tables (.XLT) */
extern unsigned char xlat_in[256], xlat_out[256];
void xlat_reset(void);
int  xlat_load(const char *name);
void xlat_editor(void);

/* keyboard maps (.KBD) */
int  kbd_load(const char *name);
const char *kbd_lookup(unsigned key);   /* NULL: the key has no mapping */
void kbd_editor(void);

/* usage log and costs */
extern int usage_on;
void log_scramble(char *s, int back);
void usage_note(const char *fmt, const char *a, const char *b);
int  cost_rate(const char *number, char *info);     /* 1 when a rate was found */
void cost_begin(unsigned long dial_ticks);      /* 0: from now on */
long cost_after(unsigned long secs);
long cost_units(void);
long cost_limit(void);          /* @MAXIMUM, 0 none */
void cost_end(const char *name);
long cost_now(void);            /* hundredths, for this call or the last */

/* ANSI music */
void music_feed(int c);         /* -1 ends a tune */
void music_tick(void);
void music_reset(void);
extern int sound_on;

/* history strings */
void hist_add(const char *s);
const char *hist_get(int i);    /* 0 is the newest; NULL past the end */
void hist_menu(void);
void hist_save(void);
void hist_load(void);

/* screen tools */
void smartnote(void);
void screen_image(void);
void string_grabber(void);
void file_tagger(void);
void tag_menu(void);
int  tag_add(const char *name);
const char *tag_name(int i);    /* NULL past the end */
void cd_player(void);
void fast_menu(void);
extern unsigned fast_menu_key;

/* online manual */
void help_show(const char *topic);
void help_index(void);
int  manual_compile(const char *out);
int  text_translate(const char *table, const char *file);

extern const char *ui_topic;    /* what F1 shows in the current dialog */

#endif
