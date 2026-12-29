# TABKEY

Complétion des noms de fichiers avec la touche **TAB** à l'invite de MS-DOS, **en plus de DOSKEY**.

```
C:\>DIR AUTO        ← TAB
C:\>DIR AUTOEXEC.BAT
```

TABKEY est un petit programme résident (moins de 3 Ko, chargeable en mémoire supérieure). DOSKEY garde son historique, ses macros et ses touches d'édition.

## Prérequis

- MS-DOS 6.22 (testé avec la version française)
- DOSKEY, chargé **avant** TABKEY

TABKEY ne fonctionne pas à l'invite de DOSBox, qui n'utilise pas le DOSKEY de Microsoft.

## Installation

1. Copier `TABKEY.COM` dans `C:\DOS`.
2. Modifier `CONFIG.SYS` et `AUTOEXEC.BAT` comme ci-dessous.
3. Redémarrer.

### CONFIG.SYS

```
DEVICE=C:\DOS\HIMEM.SYS
DEVICE=C:\DOS\EMM386.EXE RAM
DOS=HIGH,UMB
SHELL=C:\COMMAND.COM C:\ /E:1024 /P
```

Ces lignes existent souvent déjà en partie : il faut les compléter, pas les ajouter en double.

| Ligne | Rôle | Nécessaire ? |
|---|---|---|
| `HIMEM.SYS`, `EMM386.EXE RAM`, `DOS=HIGH,UMB` | Ouvrent la mémoire supérieure, où `LH` place DOSKEY et TABKEY | Non : sans elles, les deux se chargent en mémoire conventionnelle |
| `SHELL=... /E:1024 /P` | Réserve 1024 octets aux variables d'environnement, au lieu de 256 | Non, mais utile si DOS affiche « Espace d'environnement insuffisant » au démarrage |

Dans la ligne `SHELL`, ne pas oublier `/P` : sans lui, `AUTOEXEC.BAT` n'est pas exécuté.

### AUTOEXEC.BAT

```
PATH C:\DOS
LH DOSKEY /INSERT
LH TABKEY
```

- L'ordre compte : `TABKEY` vient **après** `DOSKEY`.
- `/INSERT` met DOSKEY en mode insertion. C'est conseillé : en mode refrappe, compléter un nom au milieu d'une ligne écrase la suite.
- Si `PATH` est déjà défini, il suffit qu'il contienne `C:\DOS`.

## Utilisation

| Touche | Effet |
|---|---|
| TAB | Complète le nom, puis propose le suivant par ordre alphabétique |
| Maj+TAB | Revient au nom précédent |

- Les chemins sont acceptés : `EDIT C:\DOS\HI` + TAB donne `EDIT C:\DOS\HIMEM.SYS`.
- Après `CD`, `MD` et `RD` (ou `CHDIR`, `MKDIR`, `RMDIR`), seuls les répertoires sont proposés, y compris sans espace : `CD\DO` + TAB.
- S'il n'y a rien à compléter, TABKEY émet un bip.
- Dans les programmes (EDIT, par exemple), TAB garde son rôle habituel.

| Commande | Effet |
|---|---|
| `TABKEY` | Installe TABKEY |
| `TABKEY /U` | Le retire de la mémoire, si aucun programme résident chargé après lui n'utilise les mêmes interruptions |
| `TABKEY /?` | Affiche l'aide |

Après un `DOSKEY /REINSTALL`, relancer `TABKEY` pour qu'il retrouve le nouveau DOSKEY.

## Compilation

Avec Microsoft C 6.0 et MASM 6.0, dans le répertoire des sources :

```
NMAKE
```

ou `NMK`, qui laisse plus de mémoire au compilateur. `CL`, `ML` et `LINK` doivent être dans le `PATH`.

| Fichier | Contenu |
|---|---|
| `COMPLETE.C` | Recherche du nom à proposer |
| `TABKEY.ASM` | Partie résidente : interruptions, pile, appels DOS |
| `INSTALL.ASM` | Installation et désinstallation, non gardées en mémoire |

## Principe

DOSKEY lit le clavier par l'INT 21h, fonctions `0Bh` (une touche est-elle prête ?) et `08h` (lire la touche). TABKEY intercepte ces deux fonctions, uniquement quand `DS` contient le segment de DOSKEY.

Quand la touche lue est TAB, il consulte la ligne en cours dans la mémoire de DOSKEY, cherche le fichier, puis rend à DOSKEY les touches qui complètent le nom, comme si elles venaient du clavier.

Les adresses de cette ligne ne sont pas fixées d'avance : à l'installation, TABKEY les lit dans le code de DOSKEY. S'il ne le reconnaît pas, il refuse de s'installer.
