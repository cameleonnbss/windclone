/* WindClone startup for Win32 GUI programs linked against WIN32.DLL (MIT). */
extern int main(void);
extern void ExitProcess(unsigned int code);
/* Absolute pointer in .data: forces a DIR64 base relocation entry. */
const char *snakeqr_tag = "snakeqr-0.1.768";
void __main(void) {}
void mainCRTStartup(void)
{
    int rc = main();
    ExitProcess((unsigned int)rc);
}
