/* WindClone console startup for UCRT programs linked against WIN32.DLL (MIT). */
typedef int (*wc_main_fn)(int, char **);
extern int main(int argc, char **argv);
extern int *__p___argc(void);
extern char ***__p___argv(void);
extern void ExitProcess(unsigned int code);
void __main(void) {}
void mainCRTStartup(void)
{
    int argc = 0;
    char **argv = 0;
    int *ac = __p___argc();
    char ***av = __p___argv();
    if (ac != 0) argc = *ac;
    if (av != 0) argv = *av;
    int rc = main(argc, argv);
    ExitProcess((unsigned int)rc);
}
