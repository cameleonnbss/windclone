#include <stdio.h>
#include <stdlib.h>
void wc_sh_start(int argc, char **argv);
int main(int argc, char **argv, char **envp)
{
    int envc = 0;
    while (envp != NULL && envp[envc] != NULL) envc++;
    char **buf = malloc((size_t)(argc + 1 + envc + 1) * sizeof(char *));
    if (!buf) return 125;
    for (int i = 0; i < argc; i++) buf[i] = argv[i];
    buf[argc] = NULL;
    for (int i = 0; i < envc; i++) buf[argc + 1 + i] = envp[i];
    buf[argc + 1 + envc] = NULL;
    wc_sh_start(argc, buf);
    return 0;
}
