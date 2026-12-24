/* The Alt-F file manager. */
#ifndef FM_H
#define FM_H

#define FM_MAX_PICKS 16
#define FM_PATH_LEN  80

void fm_run(void);

/* Lets the user choose files to upload; Return accepts. Returns the count. */
int  fm_pick(char picks[][FM_PATH_LEN]);

#endif
