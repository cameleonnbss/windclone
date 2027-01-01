/* WindClone — points de restauration du magasin persistant.
 *
 * Un point de restauration est un instantane des fichiers du magasin
 * persistant (reglages, comptes, historique) et de la version installee.
 * La console de recuperation permet de le creer (C), de le consulter (L) et
 * de le restaurer (P).
 * SPDX-License-Identifier: MIT */
#ifndef WINDCLONE_RESTORE_H
#define WINDCLONE_RESTORE_H

/* Cree un point de restauration a partir de l'etat courant du magasin.
 * Retourne le nombre de fichiers captures, ou -1 si le point depasse la
 * taille maximale ou ne peut pas etre enregistre. */
int restore_point_create(void);

/* Lit l'entete du point de restauration : version installee (copiee avec
 * NUL dans ver), nombre de fichiers, taille en octets. Retourne 0 si un
 * point existe, -1 sinon. */
int restore_point_info(char *ver, int vcap, int *files_out, int *bytes_out);

/* Restaure le point de restauration : les fichiers captures sont remis dans
 * le magasin, ceux qui ont ete ajoutes depuis (hors /restore) sont supprimes
 * et la version installee redevient celle du point. Retourne le nombre de
 * fichiers restaures, ou -1 si aucun point valide n'existe. */
int restore_point_restore(void);

#endif
