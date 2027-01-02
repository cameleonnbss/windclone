/* WindClone — arret, redemarrage et bouton d'alimentation. Voir power.c. */
#ifndef WINDCLONE_POWER_H
#define WINDCLONE_POWER_H

/* Lit la FADT ACPI au demarrage : PM1a event/control et registre de reset. */
void power_init(void);

/* Sync de tous les FS, arret des services, demontage puis S5. Ne revient pas
 * quand l'alimentation est coupee ; sinon halte avec un message clair. */
void power_shutdown(void);

/* Meme chemin d'arret propre puis reset ACPI/8042. Ne revient pas. */
void power_reboot(void);

/* Bouton d'alimentation ACPI : appui court = arret propre, appui long =
 * coupure nette immediate. Les deux demandes sont journalisees. */
void power_button_short(void);
void power_button_long(void);

/* Sonde le bit PWRBTN_STS ACPI depuis la boucle inactive. */
void power_poll(void);

#endif
