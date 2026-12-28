/* The page text encoder must not let a byte from a name become a window code (docs/NETSEC.md H1, second layer). */
#include <stdio.h>
int mp5_msg_encode(const char* s, unsigned char* out, int outmax);
int main(void) { int c, bad = 0; for (c = 1; c < 256; c++) { char s[2]; unsigned char o[8]; s[0] = (char) c; s[1] = 0; if (c >= 32 && c < 127) continue; mp5_msg_encode(s, o, 8); if (o[0] < 32 || o[0] == 255) bad++; }
    printf("%s H1   the page encoder passes no control code (%d pass)\n", bad ? "FAIL" : "PASS", bad); return bad != 0; }
