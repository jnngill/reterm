/* Has DOS load two copies of a program the way it does to run one (INT 21h
 * AX=4B03, no execution), then reports every 256-byte block that differs. A drive
 * can return a file intact to COPY and still damage it here, because EXEC reads
 * in different sizes. The second copy loads twice, to show if damage repeats.
 * Results go to E:\RETERM\LOADCMP.LOG, or LOADCMP.LOG if that cannot be written. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <dos.h>
#include <i86.h>

#define BLOCK_PARAS 16U
#define MAX_BLOCKS  2560U
#define MAX_SHOWN   40

static unsigned sum_a[MAX_BLOCKS], sum_b[MAX_BLOCKS], sum_c[MAX_BLOCKS];
static unsigned block_seg, blocks;

static int load(const char *path, unsigned *sums)
{
    static struct { unsigned seg, reloc; } pb;
    union REGS r;
    struct SREGS s;
    unsigned b, i, sum;

    for (b = 0; b < blocks; b++)
        for (i = 0; i < 256; i++)
            *(unsigned char far *)MK_FP(block_seg + b * BLOCK_PARAS, i) = 0xAA;
    pb.seg = block_seg;
    pb.reloc = block_seg;
    segread(&s);
    r.w.ax = 0x4B03;
    s.ds = FP_SEG(path);
    r.w.dx = FP_OFF(path);
    s.es = FP_SEG(&pb);
    r.w.bx = FP_OFF(&pb);
    intdosx(&r, &r, &s);
    if (r.x.cflag)
        return r.w.ax;
    for (b = 0; b < blocks; b++) {
        sum = 0;
        for (i = 0; i < 256; i++)
            sum = (sum << 1 | sum >> 15)
                + *(unsigned char far *)MK_FP(block_seg + b * BLOCK_PARAS, i);
        sums[b] = sum;
    }
    return 0;
}

int main(int argc, char **argv)
{
    unsigned paras = 0, b, differ = 0, unstable = 0;
    int rc, i, shown = 0;
    FILE *lg;

    if (argc != 3) {
        puts("LOADCMP good.exe suspect.exe");
        return 2;
    }
    lg = fopen("E:\\RETERM\\LOADCMP.LOG", "w");
    if (lg == NULL)
        lg = fopen("LOADCMP.LOG", "w");
    if (lg == NULL)
        lg = stdout;

    _dos_allocmem(0xFFFF, &paras);      /* fails, leaving the largest size free */
    if (_dos_allocmem(paras, &block_seg) != 0) {
        fprintf(lg, "no memory\n");
        return 2;
    }
    blocks = paras / BLOCK_PARAS;
    if (blocks > MAX_BLOCKS)
        blocks = MAX_BLOCKS;
    fprintf(lg, "%u blocks at %04X\n", blocks, block_seg);

    if ((rc = load(argv[1], sum_a)) != 0) {
        fprintf(lg, "cannot load %s: error %d\n", argv[1], rc);
        return 2;
    }
    if ((rc = load(argv[2], sum_b)) != 0) {
        fprintf(lg, "cannot load %s: error %d\n", argv[2], rc);
        return 2;
    }
    for (b = 0; b < blocks; b++)
        if (sum_a[b] != sum_b[b]) {
            differ++;
            if (shown++ < MAX_SHOWN) {
                fprintf(lg, "block at offset %05lX:", (unsigned long)b * 256);
                for (i = 0; i < 16; i++)
                    fprintf(lg, " %02X", *(unsigned char far *)MK_FP(block_seg + b * BLOCK_PARAS, i));
                fputc('\n', lg);
            }
        }
    if ((rc = load(argv[2], sum_c)) != 0) {
        fprintf(lg, "second load failed: error %d\n", rc);
        return 2;
    }
    for (b = 0; b < blocks; b++)
        if (sum_b[b] != sum_c[b])
            unstable++;
    fprintf(lg, "blocks differing %u, changed between loads %u\n", differ, unstable);
    if (lg != stdout)
        fclose(lg);
    printf("blocks differing %u, changed between loads %u\n", differ, unstable);
    return 0;
}
