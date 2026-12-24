/* The smaller Terminate screens. */
#ifndef MISC_H
#define MISC_H

enum { MISC_RESET = 1, MISC_ANSWER, MISC_HOST, MISC_LOCK, MISC_BLANK, MISC_CHAR, MISC_SREG,
       MISC_FAX, MISC_DOWNLOADS, MISC_SIMULATE, MISC_COUNTRIES, MISC_ZONES, MISC_PRIVACY, MISC_BIRTH, MISC_FOSSIL,
       MISC_25, MISC_30, MISC_43 };

int  misc_menu(void);           /* one of the above, 0 for none */
int  char_picker(void);         /* the character, or -1 */
void s_registers(void);
void keyboard_lock(void);
void blank_screen(void);
void runtime_info(const unsigned char *last, int n, const char *online);

/* the packet an IEMSI host sends about itself */
void isi_begin(void);
int  isi_feed(int c);
void iemsi_window(void);

#endif
