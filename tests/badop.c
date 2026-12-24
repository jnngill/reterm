/* Executes an invalid opcode, to prove VECTEST catches one. */
void bad(void);
#pragma aux bad = 0x0F 0x0B;

int main(void)
{
    bad();
    return 0;
}
