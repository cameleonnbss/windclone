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
    /* Desktop / taskbar */
    { "desktop", "Bureau", "Desktop" },
    { "start_menu", "Menu Démarrer", "Start" },
    { "search", "Rechercher", "Search" },
    { "enter", "Entrée", "Enter" },
    { "pinned", "Épinglé", "Pinned" },
    { "recommended", "Recommandé", "Recommended" },
    { "all_apps", "Toutes les applications", "All apps" },
    { "show_desktop", "Afficher le bureau", "Show desktop" },
    { "open", "Ouvrir", "Open" },
    { "unpin", "Désépingler du menu Démarrer", "Unpin from Start" },
    { "pin", "Épingler au menu Démarrer", "Pin to Start" },
    { "open_location", "Ouvrir l'emplacement du fichier", "Open file location" },
    { "applications", "Applications", "Apps" },
    /* Explorer */
    { "explorer", "Explorateur", "Explorer" },
    { "quick_access", "Accès rapide", "Quick access" },
    { "documents", "Documents", "Documents" },
    { "downloads", "Téléchargements", "Downloads" },
    { "pictures", "Images", "Pictures" },
    { "programs", "Programmes", "Programs" },
    { "config", "Configuration", "Settings" },
    { "recycle_bin", "Corbeille", "Recycle Bin" },
    { "drives", "Lecteurs", "Drives" },
    { "favorites", "Favoris", "Favorites" },
    { "none", "(aucun)", "(none)" },
    { "ready", "Prêt", "Ready" },
    { "not_found", "Chemin introuvable", "Path not found" },
    { "new_folder", "Nouveau dossier", "New folder" },
    { "copy", "Copier", "Copy" },
    { "paste", "Coller", "Paste" },
    { "cut", "Couper", "Cut" },
    { "rename", "Renommer", "Rename" },
    { "delete", "Supprimer", "Delete" },
    { "network", "Réseau", "Network" },
    { "network_url", "Réseau : entrez une URL dans la barre d'adresse", "Network: enter a URL in the address bar" },
    /* Settings */
    { "settings", "Paramètres", "Settings" },
    { "system", "Système", "System" },
    { "personalization", "Personnalisation", "Personalization" },
    { "accounts", "Comptes", "Accounts" },
    { "applications", "Applications", "Apps" },
    { "updates", "Mises à jour", "Updates" },
    { "time_volume", "Heure et volume", "Time and volume" },
    { "system_time", "Heure système", "System time" },
    { "volume", "Volume", "Volume" },
    { "language", "Langue", "Language" },
    { "restart_needed", "Redémarrage nécessaire pour appliquer.", "Restart required to apply." },
    { "about_pc", "À propos de votre PC", "About your PC" },
    { "processor", "Processeur", "Processor" },
    { "memory", "Mémoire vive installée", "Installed memory" },
    { "edition", "Édition", "Edition" },
    { "kernel", "Noyau", "Kernel" },
    { "graphics", "Accélération graphique", "Graphics acceleration" },
    { "wallpaper", "Fond d'écran", "Wallpaper" },
    { "accent", "Couleur d'accentuation", "Accent color" },
    { "animations", "Animations", "Animations" },
    { "theme", "Thème", "Theme" },
    { "size", "Taille", "Size" },
    { "account_name", "Nom du compte", "Account name" },
    { "password", "Mot de passe", "Password" },
    { "save", "Enregistrer", "Save" },
    { "cancel", "Annuler", "Cancel" },
    { "ok", "OK", "OK" },
    { "yes", "Oui", "Yes" },
    { "no", "Non", "No" },
    { "file", "Fichier", "File" },
    { "edit", "Édition", "Edit" },
    { "view", "Affichage", "View" },
    { "help", "Aide", "Help" },
    { "about", "À propos", "About" },
    { "close", "Fermer", "Close" },
    { "resolution", "Résolution", "Resolution" },
    { "display", "Affichage", "Display" },
    { "bootloader_fixed", "Fixée par le chargeur de démarrage (1024x768).", "Fixed by the bootloader (1024x768)." },
    /* Taskmgr */
    { "taskmgr", "Gestionnaire des tâches", "Task Manager" },
    { "end_task", "Terminer la tâche", "End task" },
    { "process", "Processus", "Process" },
    { "cpu", "CPU", "CPU" },
    { "memory_col", "Mémoire", "Memory" },
    /* Common */
    { "remove_favorites", "Retiré des favoris", "Removed from favorites" },
    { "too_many_favorites", "Trop de favoris", "Too many favorites" },
    { "added_favorites", "Ajouté aux favoris", "Added to favorites" },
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
