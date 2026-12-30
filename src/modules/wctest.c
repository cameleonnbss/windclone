/* WindClone — module de test du chargeur .wcm (v0.1.799).
 *
 * Compile en ELF64 relogeable -mcmodel=large, comme les autres modules.
 * init/exit ecrivent chacun une ligne sur la console serie ; l'auto-test
 * noyau (`modtest`) charge et decharge ce module 16 fois de suite et verifie
 * que les crochets sont appeles et que la memoire revient au meme niveau.
 *
 * SPDX-License-Identifier: MIT
 */
#include "module.h"
#include "serial.h"

static int wctest_init(void)
{
    serial_write("wctest: init ok\n");
    return 0;
}

static void wctest_exit(void)
{
    serial_write("wctest: exit ok\n");
}

int wctest_ping(void)
{
    return 42;
}

static const struct wcm_meta wcm_meta __attribute__((used, aligned(8),
                                                      section(".wcm_meta"))) = {
    .magic = WCM_MAGIC,
    .abi = 1,
    .version = 1,
    .name = "wctest",
    .license = "MIT",
    .init = wctest_init,
    .exit = wctest_exit,
};
