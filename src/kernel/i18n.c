#include <stdint.h>
#include <stddef.h>
#include "i18n.h"
#include "string.h"

int i18n_lang = 0;

void i18n_set_lang(int lang)
{
    i18n_lang = (lang == 1) ? 1 : 0;
}

int i18n_get_lang(void)
{
    return i18n_lang;
}

/* Minimal string table: key -> {fr, en} */
typedef struct { const char *key; const char *fr; const char *en; } entry_t;

static const entry_t table[] = {
    { "desktop", "Bureau", "Desktop" },
    { "start_menu", "Menu Démarrer", "Start" },
    { "explorer", "Explorateur", "Explorer" },
    { "settings", "Paramètres", "Settings" },
    { "taskmgr", "Gestionnaire des tâches", "Task Manager" },
    { "eventlog", "Observateur d'événements", "Event Viewer" },
    { "copy", "Copier", "Copy" },
    { "paste", "Coller", "Paste" },
    { "cut", "Couper", "Cut" },
    { "rename", "Renommer", "Rename" },
    { "delete", "Supprimer", "Delete" },
    { "close", "Fermer", "Close" },
    { "new_folder", "Nouveau dossier", "New folder" },
    { "save", "Enregistrer", "Save" },
    { "cancel", "Annuler", "Cancel" },
    { "ok", "OK", "OK" },
    { "yes", "Oui", "Yes" },
    { "no", "Non", "No" },
    { "search", "Rechercher", "Search" },
    { "file", "Fichier", "File" },
    { "edit", "Édition", "Edit" },
    { "view", "Affichage", "View" },
    { "help", "Aide", "Help" },
    { "about", "À propos", "About" },
    { "system", "Système", "System" },
    { "personalization", "Personnalisation", "Personalization" },
    { "accounts", "Comptes", "Accounts" },
    { "network", "Réseau", "Network" },
    { "updates", "Mises à jour", "Updates" },
    { "language", "Langue", "Language" },
    { "volume", "Volume", "Volume" },
    { "resolution", "Résolution", "Resolution" },
    { "name", "Nom", "Name" },
    { "password", "Mot de passe", "Password" },
    { "desktop_icon", "Icône du bureau", "Desktop icon" },
    { "recycle_bin", "Corbeille", "Recycle Bin" },
    { "documents", "Documents", "Documents" },
    { "pictures", "Images", "Pictures" },
    { "music", "Musique", "Music" },
    { "videos", "Vidéos", "Videos" },
    { "downloads", "Téléchargements", "Downloads" },
    { NULL, NULL, NULL }
};

const char *tr(const char *key)
{
    if (!key) return "";
    for (int i = 0; table[i].key; i++) {
        if (strcmp(table[i].key, key) == 0) {
            return (i18n_lang == 1) ? table[i].en : table[i].fr;
        }
    }
    return key;
}
