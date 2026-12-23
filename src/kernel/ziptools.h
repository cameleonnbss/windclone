/* WindClone — création et extraction d'archives ZIP depuis le noyau.
 * Format ZIP classique (en-têtes locaux, répertoire central, EOCD), méthode 8
 * avec blocs DEFLATE stockés. La décompression passe par inflate_decode(). */
#ifndef WINDCLONE_ZIPTOOLS_H
#define WINDCLONE_ZIPTOOLS_H

/* Crée zip_path à partir de src_path (fichier seul ou dossier récursif).
 * Retourne 0 si OK, une valeur négative sinon. */
int ziptools_compress(const char *src_path, const char *zip_path);

/* Extrait zip_path dans dest_dir.
 * conflict_policy : 0 remplacer, 1 conserver l'existant, 2 annuler.
 * Si annulé sur conflit, *out_cancelled (si non NULL) vaut 1.
 * Retourne 0 si OK, une valeur négative sinon. */
int ziptools_extract(const char *zip_path, const char *dest_dir,
                     int conflict_policy, int *out_cancelled);

/* Cherche le premier fichier de l'archive qui existe déjà sous dest_dir.
 * Retourne 1 et copie son chemin dans out si un conflit existe, 0 sinon. */
int ziptools_conflict(const char *zip_path, const char *dest_dir,
                      char *out, int outcap);

#endif
