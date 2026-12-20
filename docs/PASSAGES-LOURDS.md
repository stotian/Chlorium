# Mesures par pourcentage — 21 octobre 2026

Niveau teste : **133260800, ORBIT AUTO DECO**. Collisions normales, aucun
noclip, aucun input ajoute. Les passes completes recentes atteignent 100 %
sans mort. La mort historique a 89,98 % ne permet donc pas d'affirmer sa cause.

Les premiers releves ont signale 52 %, 83–89 %, puis les passes completes ont
revele des blocages encore plus longs a 96–100 %. Les valeurs varient beaucoup
entre passes ; une variation seule ne prouve pas un gain du mod.

Une passe de diagnostic complete, avant correction du cache, donne ces temps
CPU moyens parmi les images mesurees de chaque plage :

| Plage | Images | Boucle du jeu | Mise a jour | Mouvement | Rotation | Transformation | Effets de zone |
|---|---:|---:|---:|---:|---:|---:|---:|
| 50–54 % | 201 | 26,83 ms | 21,31 ms | 4,77 ms | 4,27 ms | 4,95 ms | 1,94 ms |
| 83–90 % | 101 | 94,33 ms | 88,70 ms | 16,86 ms | 13,24 ms | 21,40 ms | 18,47 ms |
| 96–100 % | 37 | 162,92 ms | 160,98 ms | 14,81 ms | 21,54 ms | 16,82 ms | 84,20 ms |

Ces etapes peuvent etre imbriquees et ne doivent pas etre additionnees comme
des couts independants. Le budget d'une image a 60 FPS est **16,67 ms**. Le temps
GPU est egalement trop eleve dans plusieurs passages, mais il n'explique pas
a lui seul les blocages CPU de plusieurs centaines de millisecondes.

La source retrouvée dans la copie historique du dépôt est
`audit-artifacts/deep-before-cache.jsonl.frames.csv`. En sélectionnant
`included=1` et les intervalles 50 ≤ progression < 54, 83 ≤ progression < 90,
puis 96 ≤ progression ≤ 100, les effectifs et les moyennes du tableau se
recalculent à partir de `cpu_ms`, `update_ms`, `move_ms`, `rotation_ms`,
`transform_ms` et `area_ms`. Le JSONL compagnon indique une fin de niveau
normale et zéro mort. Cette passe instrumentée est antérieure au port 2.2091.
Elle est distincte du relevé de 16 images conservé dans
[`research/R4-08/census-frames.json`](../research/R4-08/census-frames.json).

### Où les pics se produisent sur cette trace

Le CSV `deep-before-cache` a pour SHA-256
`09f59c6855d44d29e67596d94d75bfe534c9885e2838d9eb690a42f07b4dba75`.
Le journal identifie le niveau 133260800, version 7, avec collisions natives.
Sur les 37 images retenues à partir de 96 %, la médiane Area vaut 68,98 ms.
Les quatre durées Area les plus élevées correspondent aux images 7287 à
7290, entre 99,281 et 99,988 %. L'image 7290 cumule 276,04 ms dans Area
pour 437,20 ms de mise à jour.

| Progression en fin d'image | Images | Area moyen | Area maximal | Mise à jour moyenne | Part Area |
|---|---:|---:|---:|---:|---:|
| 96 à moins de 97 % | 17 | 26,24 ms | 76,41 ms | 83,48 ms | 31,4 % |
| 97 à moins de 98 % | 6 | 94,62 ms | 122,63 ms | 212,92 ms | 44,4 % |
| 98 à moins de 99 % | 8 | 120,08 ms | 175,46 ms | 175,11 ms | 68,6 % |
| 99 à 100 % inclus | 6 | 190,15 ms | 276,04 ms | 309,79 ms | 61,4 % |

La part Area est la somme de `area_ms` divisée par celle de `update_ms`
dans chaque tranche. Les six dernières images retenues concentrent 36,6 %
du temps Area de toute la fenêtre. Avec le même filtre, les quatre autres
passes historiques complètes (`cache-fixed-first-full`, `chlorium-final`,
`chlorium-adaptive-final`, `native-final`) ont aussi leur maximum Area dans
la dernière tranche. Les configurations et les effectifs diffèrent. On
utilise ce constat pour cibler la capture, sans classer les versions.
Le relevé historique limité à 96–97 % ne couvre donc pas les plus gros
pics. Voir les [contrôles et limites du diagnostic](../research/R4-08/DECISION.md).

### GD 2.2091 avec Chlorium et Geode 6.0.0

La [capture instrumentée du port](../research/R4-08/orbit-2091-diagnostic.json)
a atteint la fin normale sans mort. Sur les 12 images de la fenêtre 96–100 %,
le poste le plus coûteux est `transformAreaObjects` (47,69 % du temps Area
mesuré en exclusif). Viennent ensuite les déplacements de groupe (22,75 %)
et le traitement des transformations hors appels imbriqués (16,87 %).
À l'image 5914, 317 phases physiques proposent 3 925 membres chacune en
moyenne à `transformAreaObjects`, soit 1 244 225 visites potentielles.
L'image 5915 cumule 388 phases mais seulement 109 118 membres proposés.
Le contenu des phases compte autant que leur répétition pour identifier le pic.

Le journal marque toutes les images hors premier plan. La passe renseigne
sur les appels observés sous instrumentation. Elle est exclue des mesures
de gains, des comparaisons de frametimes et de la validation visuelle.
Les 84,20 ms de la trace historique ne constituent pas son témoin.

## Corrections de cette iteration

- Suppression d'une interception incorrecte d'une fonction vide du moteur,
  partagee par 96 exports : elle effacait continuellement le cache du mod.
- Cache des plages effectivement connues, allocation bornee et controle exact
  des octets ; 12 lectures du VBO dans le niveau sans divergence.
- Repos de 120 dessins apres quatre changements denses consecutifs. La
  couverture precedente est invalidee avant ce repos ; des octets anciens ne
  peuvent pas etre reutilises lors de la reprise.
- Suppression des hooks et dependances du rendu statique dans le chemin natif
  normal. Le profiler historique et son raccourci restent reserves aux builds
  de developpement qui le demandent explicitement.

Les transferts economises ne suffisent pas a prouver un gain FPS. Les calculs
de mouvement, rotation, transformation et zone restent la cible principale
pour les prochains correctifs CPU. **Les 60 FPS stables ne sont pas atteints.**

Les fichiers CSV/JSON de comparaison conservent les intervalles bruts,
les mesures GPU associees par image, les exclusions et les comptages par
pourcentage. Les captures, pauses, pertes de focus, morts et frontieres de
couverture sont exclues. Un pourcentage avec peu d'images ne fournit pas une
estimation robuste des percentiles.
