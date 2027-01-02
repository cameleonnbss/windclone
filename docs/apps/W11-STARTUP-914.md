# Applications de démarrage (0.1.914)

Lot applis Windows 11 sur main 0.1.913 (`21ad1232`), version relevée à
0.1.914. Il manquait la page Paramètres > Applications > Applications de
démarrage.

## Comportement livré

- La page **Applications** (Paramètres) porte le bouton **Applications de
  démarrage** en haut à droite ; un clic ouvre la sous-page (page 21), avec le
  bouton **Retour** vers la liste des applications et l'entrée **Applications**
  du rail qui reste sélectionnée.
- La liste vient de `/startup.ini` par l'API réelle de `startup.c`
  (`startup_count`, `startup_name`, `startup_is_enabled`,
  `startup_set_enabled`) : jusqu'à 16 entrées, nom de la commande, état
  `On`/`Off` et interrupteur dessiné à la manière Windows 11.
- Un clic sur une ligne bascule l'interrupteur, écrit `/startup.ini` et
  journalise :
  - `startup: disabled <cmd>` ou `startup: enabled <cmd>` (écriture réelle),
  - `settings: startup toggle <cmd> off enabled=N/M` ou `on enabled=N/M`.
- À l'ouverture de la page, l'état réel est journalisé :
  `settings: startup state entries=N enabled=M` puis
  `settings: startup app <cmd> enabled=0|1` pour chaque entrée.
- Le lancement au démarrage suit réellement l'interrupteur : au boot suivant,
  `startup_run_pending()` écrit `startup: skipped <cmd>` pour une entrée
  désactivée et `startup: run <cmd>` pour une entrée active.
- Recherche Paramètres : « applications de démarrage », « startup », « apps »
  ou « démarrage » trouve la page et l'ouvre.
- Libellés français et anglais (`applications_demarrage`,
  `applications_lancees_a_l_ouverture_de_session`,
  `aucune_application_de_demarrage`, `activee`, `desactivee`).

## Preuve QEMU

```
python3 tools/qemu/w11901.py windclone.iso
```

Le scénario `tools/qemu/w11901.py` (ISO 0.1.914, disque neuf) :

1. Ajoute `calc` puis `settings` dans le Gestionnaire des tâches, onglet
   Démarrage (`startup: added calc`, `startup: added settings`).
2. Ouvre Paramètres > Applications, clique sur **Applications de démarrage**
   et vérifie `settings: page applications_demarrage`,
   `settings: startup state entries=2 enabled=2`,
   `settings: startup app calc enabled=1`, `settings: startup app settings
   enabled=1`.
3. Clique la ligne `calc` : `startup: disabled calc`,
   `settings: startup toggle calc off enabled=1/2`.
4. Redémarre : le deuxième démarrage journalise `startup: 2 entries 1 enabled`,
   `startup: skipped calc`, `startup: run settings` ; le journal ne contient ni
   `startup: run calc` ni `wm: program window opened 'calc'`. La page relit
   l'état persisté (`settings: startup state entries=2 enabled=1`,
   `settings: startup app calc enabled=0`).
5. Réactive `calc` (`startup: enabled calc`,
   `settings: startup toggle calc on enabled=2/2`) puis redémarre : le
   troisième démarrage journalise `startup: 2 entries 2 enabled`,
   `startup: run calc`, `wm: program window opened 'calc' pid 2`,
   `startup: run settings`.

Fin attendue : `ok: w11901 -> Parametres > Applications de demarrage : liste
reelle, bascule persistante, calc ignoree puis relancee au redemarrage`.

Captures réelles QEMU 1024x768 prises par le scénario (`mon.shot`) aux trois
étapes : page Applications de démarrage, `calc` désactivée, puis après
redémarrage.

## Limites

La page liste et bascule les entrées existantes de `/startup.ini` ; elle
n'ajoute pas de nouvelle commande (cela reste dans le Gestionnaire des tâches,
onglet Démarrage). Les 16 entrées de `startup.c` tiennent sur une seule page.
