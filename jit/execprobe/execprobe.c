/* JIT step 0 as a plain exe: the same probe xul.dll runs inside the Retrofox app
 * (about:jitprobe), here in a native process started over CMD Injector (telnet or rfx run), to
 * compare the two. Build: .\scripts\build-smoke.ps1 -Source jit\execprobe\execprobe.c
 * Run on the phone: rfx run execprobe.exe */
#include "execprobe.h"

static void
PrintLine(const char* aLine)
{
  printf("%s\n", aLine);
  fflush(stdout);
}

int
main(void)
{
  char out[4096];
  int mask = RfxExecProbe(out, sizeof(out), PrintLine);
  return mask ? 0 : 1;
}
