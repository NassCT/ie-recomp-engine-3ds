# Moteur IE Recomp 3DS : Inazuma Eleven 3

> [!NOTE]
> Traduction du [README anglais](../../README.md), qui fait foi.

Un portage natif pour PC d'**Inazuma Eleven 3** (Nintendo 3DS, Europe : *Les Ogres attaquent !* / *Team Ogre
Attacks!*, *Bomb Blast* et *Lightning Bolt*) par **recompilation statique**.
- Le code ARM du jeu est traduit en C à l'avance, puis compilé pour le PC. Cela vaut pour le programme principal comme pour les modules CRO.
- Les services système de la 3DS, son GPU (PICA200) et son processeur de son (DSP) sont réécrits autour.
- Il n'y a ni émulateur ni firmware 3DS.

Ce dépôt est le moteur 3DS du projet IE Recomp. **Le launcher est [IE Recomp](https://github.com/NassCT/ie-recomp)**.
Les jeux DS (Inazuma Eleven 1 et 2) ont leur propre moteur.

> [!IMPORTANT]
> **Le jeu n'est pas inclus.** Ce dépôt ne contient ni données ni code du jeu. Il faut le dump décrypté d'une
> cartouche que vous possédez : le jeu est extrait, recompilé et compilé sur votre PC. Projet de fans à but non
> lucratif, sans lien avec LEVEL-5 ni Nintendo.

> [!NOTE]
> **Début du travail (0.1.0, pas encore publiée).** La cartouche *Team Ogre Attacks!* (anglais, français, allemand)
> passe le logo Level-5, l'écran titre, « Nouvelle partie » et la saisie du nom. Elle arrive jusqu'à la première
> scène dans la rue. Le son marche : la musique de l'écran titre a été vérifiée sur un enregistrement, en la
> comparant aux fichiers du jeu. La suite :
> - les autres versions ;
> - le lien avec le launcher.

## Dumps acceptés

| Jeu | Code produit | Title ID | Avancement |
|---|---|---|---|
| Inazuma Eleven 3 : Team Ogre Attacks! (Europe, En/Fr/De) | `CTR-P-AXGP` | `00040000000F7F00` | première scène |
| Inazuma Eleven 3 : Bomb Blast (Europe, En/Fr/De) | `CTR-P-AXBP` | `00040000000F7B00` | pas testé |
| Inazuma Eleven 3 : Lightning Bolt (Europe, En/Fr/De) | `CTR-P-AXSP` | `00040000000F7D00` | pas testé |

Les cartouches anglais, espagnol et italien (`AXGZ`, `AXBZ`, `AXSZ`) viendront ensuite.

Pour faire le dump :
1. Avec GodMode9, choisir *Dump cart (trimmed)*.
2. Si besoin, décrypter le fichier avec *Decrypt file*.
3. Le mettre dans `dump/`.

## Compiler

Les commandes sont dans le [README anglais](../../README.md#building). Les détails sont dans
[`docs/development/DEVELOPMENT.md`](../development/DEVELOPMENT.md). Le plan d'intégration au launcher est dans
[`docs/development/LAUNCHER.md`](../development/LAUNCHER.md).

## Remerciements

- [Clockwork](https://github.com/watchmakerers/clockwork) (MIT) : le recompilateur, l'extracteur et le runtime
  de départ.
- [Zakuro](https://github.com/fearkov/zakuro) (MIT) : le chargeur de modules CRO et `ldr:ro`.
- [ctrnative](https://github.com/zeranemesis/ctrnative) (MIT) : la référence pour les modules d'Inazuma Eleven 3.
- Merci à matheus2x, dont le travail sur Inazuma Eleven 3 a lancé le projet IE Recomp.

## Mentions légales

Code sous [licence MIT](../../LICENSE). *Inazuma Eleven* et ses personnages appartiennent à LEVEL-5 Inc. Il faut
une copie légitime du jeu. Le jeu recompilé contient le code du jeu : il est réservé à un usage personnel et ne
doit pas être partagé.

Discord : [IE Recomp](https://discord.gg/wWQhqh8KJU).
