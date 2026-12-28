/* WindClone window startup for Win32 GUI programs linked against WIN32.DLL (MIT). */
extern int WinMain(void *inst, void *prev, char *cmd, int show);
extern void ExitProcess(unsigned int code);
void WinMainCRTStartup(void)
{
    int rc = WinMain(0, 0, 0, 0);
    ExitProcess((unsigned int)rc);
}
