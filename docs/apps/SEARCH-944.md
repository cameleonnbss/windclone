# Recherche Windows unifiée — 0.1.944

Un seul champ (pastille de la barre des tâches) cherche dans :

- **toutes les applications du registre Démarrer** : /bin (hors outils Unix et
  applications désinstallées) et applications noyau, avec leur libellé traduit
  (`startmenu_registry_count/name/label`) ;
- **toutes les pages Paramètres** via la même logique que la recherche interne des
  Paramètres (libellé, clé et mots-clés ; `settings_search_query`) ;
- **les fichiers et dossiers du VFS**, parcourus récursivement avec leur chemin complet.

Classement : score exact (0), préfixe (1), début de mot (2), sous-chaîne (3), puis
application avant page Paramètres avant fichier, puis ordre alphabétique. Les 12
premiers résultats sont affichés ; `Entrée` ou un clic ouvre directement le résultat
sélectionné :

- application : `launch_program` (l'appli s'ouvre réellement) ;
- page Paramètres : fenêtre Paramètres ouverte sur la page réelle ;
- fichier : ouverture par association (`desktop_open_file`) ; dossier : Explorateur.

Journal : `search: q=<requête> results=N top=<nom> kind=app|settings|file`, puis une
ligne `search: hit <i> app|settings|file <nom> | <type> ...` par résultat et
`search: open app|settings|file ...` à l'ouverture.

## Preuve QEMU

Commande :

```
python3 -u tools/qemu/w11_search.py windclone-0.1.944.iso /tmp/wc-search.png
```

Sortie :

```
    ok: search -> 'note' classe appli avant fichier, 'calc' ouvre Calculatrice, 'affichage' ouvre Parametres>Affichage, 'aube' ouvre Images/aube.png
```

Extraits du journal série :

```
search: q=note results=5 top=Notepad kind=app
search: hit 0 app Notepad | Application prog=note
search: hit 1 file notes.md | Fichier path=docs/notes.md
search: hit 2 file notes.txt | Fichier path=Bureau/notes.txt
search: hit 3 app Sticky Notes | Application prog=sticky
search: hit 4 file TinyNotebook.exe | Fichier path=apps/TinyNotebook.exe

search: q=calc results=2 top=Calculator kind=app
search: open app calc Calculator
shell: launched 'calc' from the start menu
calc: ready

search: q=affichage results=1 top=Display kind=settings
search: open settings Display page=6
settings: page display

search: q=aube results=1 top=aube.png kind=file
search: open file Images/aube.png aube.png
wm: assoc image viewer Images/aube.png
photo: opened Images 5 images
photo: show Images/aube.png 320x240 PNG 34550 bytes zoom 100% rot 0
```
