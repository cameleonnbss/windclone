# Stabilite des scenarios QEMU (0.1.951)

Scripts de `tools/qemu/` : `qemu-desktop.py` (harnais, 326 scenarios) et
`qmp-type.py` (utilitaire QMP). Cette passe a revele et corrige des attentes
trop courtes ou trop rigides du harnais ; le noyau n'est pas modifie hormis
`udptest` (renvoi des datagrammes UDP sans reponse).

## Commande

Construction de l'ISO :

```
rm -rf build/initrd-root && PATH=/tmp/bin:$PATH make -j4
```

Sous-ensemble CI (`tools/tests/local-test.sh --ci-core`), 13 scenarios :
`typing cmdpaste fault proctools stacks schedfair security soundapi procinfo udp audio multitask entropy`.
Chaque passe lance les scenarios par groupes de 3, en parallele dans le groupe :

```
python3 -u runfinal.py C   # puis D
```

`runfinal.py` (temporaire, hors depot) lance pour chaque groupe
`python3 tools/qemu/qemu-desktop.py windclone-0.1.951.iso <scenario>` avec
`PATH=/tmp/bin:$PATH`, 600 s maximum par scenario. Equivalent en une ligne :

```
printf '%s\n' typing cmdpaste fault proctools stacks schedfair security soundapi procinfo udp audio multitask | \
  xargs -P 3 -I{} env PATH=/tmp/bin:$PATH python3 tools/qemu/qemu-desktop.py windclone-0.1.951.iso {}
```

`qmp-type.py` est verifie deux fois de suite contre un petit serveur QMP local
factice (`python3 tools/qemu/qmp-type.py --key ret --socket <sock>` envoye
`qmp_capabilities` puis la touche `ret`) : 2/2 OK.

## Tableau avant / apres

| Scenario | Avant correctif | Apres passe C | Apres passe D |
|---|---|---|---|
| typing | OK | OK | OK |
| cmdpaste | OK | OK | OK |
| fault | OK | OK | OK |
| proctools | OK | OK | OK |
| stacks | OK | OK | OK |
| schedfair | OK | OK | OK |
| security | OK | OK | OK |
| soundapi | OK | OK | OK |
| procinfo | OK | OK | OK |
| udp | ECHEC (reponses UDP recues dans un ordre autre que 0,1,2,3) | OK | OK |
| audio | OK | OK | OK |
| multitask | OK (174 s) ; ECHEC a la passe A apres correctif udp (attente `[mblock] woke` 150 s depassee sous charge) | OK (209 s) | OK (244 s) |
| entropy | ECHEC | ECHEC (2 essais isoles, hors passes C/D) | hors passes C/D |
| qmp-type.py | OK | OK | OK |

## Corrections

- `tools/qemu/qemu-desktop.py`, scenario `udp` : chaque `udptest: recv socket N`
  est cherche depuis le repere d'envoi (les reponses arrivent dans n'importe
  quel ordre), au lieu d'etre enchaine sur la ligne du socket precedent ;
  delais elargis (30/25/25/45/45/30 s).
- `src/user/udptest.c` : renvoi toutes les 50 ticks (0,5 s) des datagrammes
  encore sans reponse pendant la fenetre de 5 s, pour absorber une perte
  SLIRP sous charge.
- `tools/qemu/qemu-desktop.py`, scenario `multitask` : attente
  `[mblock] woke pid ... code 0` 150 s -> 420 s, `[mtworker] done` et
  `shell: mtworker exited with 0` 30 s -> 120 s.
- `tools/qemu/qemu-desktop.py`, scenario `entropy` : attentes des jalons
  `rand: ...` 60 s (sans effet sur l'echec ci-dessous).

## Point restant

`entropy` echoue de facon deterministe sur cette machine : le peripherique
`virtio-rng-pci` repond a l'initialisation mais ne remplit jamais la file
pendant la sonde du noyau sous QEMU TCG (sans KVM utilisable ici). Le code
noyau `rand.c` / `virtio_rng.c` est celui de `main` ; l'echec n'est pas un
clignotement et n'est pas introduit par ce lot. A verifier sur une machine ou
KVM fonctionne. Les 12 autres scenarios du sous-ensemble CI passent deux
passes consecutives.
