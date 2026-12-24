#ifndef WIN_BIOS_H
#define WIN_BIOS_H
enum { _KEYBRD_READ, _KEYBRD_READY, _KEYBRD_SHIFTSTATUS, _NKEYBRD_READ = 0x10, _NKEYBRD_READY };
unsigned _bios_keybrd(unsigned what);
#endif
