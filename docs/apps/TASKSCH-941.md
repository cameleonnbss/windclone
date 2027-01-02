# Planificateur de tâches (0.1.941, issue #466)

Base : main 0.1.934 (`75756e1e`). Version montée à **0.1.941**.

## Ce qui change

- Nouvelle application `src/kernel/ui/apps/tasksch.c` / `tasksch.h`, fenêtre
  `WIN_TASKSCH` (`WIN_FIXED` 34), lancée par `tasksch` ou `planificateur`
  (Exécuter, shell, menu Démarrer), entrée « Planificateur de tâches ».
- **Création** : touche `N`, puis programme, heure et répétition.
  - Heure : `HH:MM` (prochaine occurrence sur l'horloge de démarrage) ou
    nombre de secondes (délai, par exemple `3` = dans 3 s).
  - Répétition : `R` cycle entre `once` (une fois), `10s` (toutes les 10 s)
    et `daily` (24 h).
  - Validation champ par champ avec Entrée, Échap annule.
- **Exécution réelle** : à l'échéance, `desktop_launch_program()` appelle le
  lanceur du bureau (`shell: launched 'calc' from the start menu`, fenêtre
  Calculatrice ouverte), puis le planificateur reprend le focus.
- **Journal des exécutions** : compteur `runs` par tâche, lignes
  `tasksch: run id=... program=... repeat=...` et
  `tasksch: exec id=... program=... result=... runs=...`, et journal affiché
  dans la fenêtre.
- **Désactivation / réactivation** (`T`) et **suppression** (`S`), sélection
  `J`/`K` ou clic, `Q`/Échap ferme.
- Conservation des tâches dans `/tasksched.ini` (`state_save` / `state_load`).

## Fichiers

- `src/kernel/ui/apps/tasksch.c`, `src/kernel/include/tasksch.h` (nouveaux)
- `src/kernel/ui/desktop/desktop.c`, `src/kernel/include/desktop.h`,
  `startmenu.c`, `i18n.c`
- `src/kernel/include/version.h` (0.1.941)
- `tools/qemu/w11_tasksch.py`, `docs/apps/TASKSCH-941.md`

## Preuve QEMU réelle

```
export PATH=/tmp/tc/bin:$PATH \
  QEMU_MODULE_DIR=/tmp/tc/root/usr/lib/x86_64-linux-gnu/qemu \
  LD_LIBRARY_PATH=/tmp/tc/root/usr/lib/x86_64-linux-gnu:/tmp/tc/root/usr/lib
python3 tools/qemu/w11_tasksch.py windclone-0.1.941.iso /tmp/wc-tasksch.png
```

ISO 0.1.941 (`make -j4`, 184 606 720 octets), disque neuf, Run > `tasksch` :
`N`, `calc`, Entrée, `3`, Entrée, `R`, Entrée (tâche `calc`, +3 s, toutes les
10 s), puis `T`, `T`, `S`, `Q`. Journal réel (code 0) :

```
tasksch: opened tasks=0
tasksch: create form program
tasksch: form repeat 10s
tasksch: created id=1 program=calc time=3 repeat=10s enabled=1
tasksch: run id=1 program=calc repeat=10s
tasksch: exec id=1 program=calc result=0 runs=1
shell: launched 'calc' from the start menu
tasksch: run id=1 program=calc repeat=10s
tasksch: exec id=1 program=calc result=0 runs=2
tasksch: disabled id=1
tasksch: enabled id=1
tasksch: removed id=1
tasksch: closed
ok: tasksch -> tache calc +3s rep 10s creee, 2 executions reelles (runs=2, calculatrice lancee), desactivee (0 execution), reactivee, supprimee
```

Le scénario contrôle la création, deux exécutions réelles espacées par la
répétition de 10 s avec `runs=1` puis `runs=2`, le lancement de la
Calculatrice, zéro exécution pendant la désactivation (2,5 s d'attente),
la réactivation et la suppression (aucune exécution pendant 2 s après
suppression).

## Limites

- Les tâches programmées sur une heure `HH:MM` suivent l'horloge de
  démarrage (secondes écoulées depuis le boot), pas l'heure murale RTC.
- Huit tâches maximum ; programmes limités aux noms simples du lanceur
  (`calc`, `note`, `paint`, `media`, `settings`, etc.).
