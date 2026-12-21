# R4-08 — Area par lots et barrières causales

**Verdict : RETRAVAILLER, aucune promotion.**

Le prototype ne remplace aucune fonction du jeu. Le noyau évalue quatre
distances indépendantes pour un même effet avec les divisions et arrondis
natifs. L'oracle exécute en mémoire privée la routine exacte de GD 2.2081
(corps et constante vérifiés), sans charger ni lancer le jeu. Aucun octet
de l'exécutable propriétaire n'est inclus dans les sources du dépôt.

Le domaine rapide est explicite : exceptions SSE masquées, longueur non nulle,
zone entre -1 inclus et 1 exclu, distances finies. Les autres entrées restent
natives. Aucun réciproque approché, FMA, arrondi de coordonnées ou cache
persistant de résultats. Les snapshots sont disjoints et de même taille.

Le second prototype compile des vagues contiguës de commandes indépendantes.
Une écriture suivie d'une lecture dépendante coupe la vague. Les callbacks,
alias ou effets non modélisés restent des barrières scalaires. L'ordre des
écritures est conservé ; génération périmée et changement de cardinalité sont
refusés avant exécution. Le producteur doit garantir l'invalidation sur
changement des commandes, recettes, groupes, objets et checkpoints.

Les tests du planificateur utilisent des champs explicites et des écritures
pures. **Ils ne prouvent pas que les callbacks de GD satisfont ce contrat.**
Le mode rapide ne doit pas être relié à des GameObject avant cette preuve.
La parallélisation ou le report de callbacks natifs n'est pas autorisé par
un simple drapeau du prototype.

## Preuves et limites

Commande : `research/R4-08/run-cpu.cmd`. Les deux mutations privées
`--mutant` et `--hazard-mutant` doivent échouer avec le code 1.
Les temps bruts du noyau sont dans `timings.csv` ; ce sont des microsecondes
CPU sur snapshots, pas des FPS. Le rassemblement des données natives,
les callbacks, la préparation GPU et les commits de GD restent hors mesure.
Les traps SSE réellement déclenchés et les checkpoints natifs ne sont pas testés.

La normalisation seule ne peut pas résoudre un goulot dominé par les matrices
et les visites répétées d'objets. Les premiers relevés de quatre phases, puis
quatre phases visibles, échantillonnaient le début léger de 96–97 %.
Ils sont conservés comme diagnostics limités, sans les présenter comme les pics.
Le relevé par image ajoute les nombres de phases physiques, la somme des dt,
les visites et temps inclusifs par type. Les scopes imbriqués ne s'additionnent
pas ; les durées sont perturbées par l'instrumentation.

**Prochaine décision discriminante :** utiliser ces comptes pour choisir entre
factorisation des poses/groupes et évaluation vectorisée de séquences Area.
Un plafonnement des pas physiques modifierait le jeu : il ne constitue pas
une optimisation équivalente et n'est pas implémenté.

## Reprise sur GD 2.2091

Sur la trace historique, de l'image 12113 à 12114, les huit phases restent
constantes. Les membres proposés à `transformAreaObjects` passent de 1 360 à
27 267 et le temps Area inclusif de 1,55 à 17,09 ms. Ensuite, les membres
proposés par phase se stabilisent à 3 871 et le nombre de phases passe de 11
à 51. À l'image 12122, le hook `transformAreaObjects` cumule 58,19 ms
inclusives pour 91,54 ms dans Area. La trace contient une mort et ne permet
aucune comparaison appariée de frametimes.

L'index spatial reste en attente. Le hook reçoit des tableaux déjà formés.
Leurs tailles et les appels à `getAreaObjectValue` ne mesurent ni les
candidats écartés en amont ni les écritures effectives. La prochaine mesure
doit attribuer le temps exclusif du parcours de candidats dans son producteur
natif, puis compter séparément candidats testés, membres acceptés et objets
effectivement transformés. Prototyper un index seulement si la sélection
domine. Comparer alors la liste ordonnée des objets et les effets aux
frontières de zone, avec doublons, objets mobiles et resets de checkpoint.

Le relevé passif est disponible avec `CHLORIUM_AREA_WORK_CENSUS=ON`,
`CHLORIUM_RUNTIME_AUDIT=ON`, `CHLORIUM_ORBIT_BENCHMARK=ON`,
`CHLORIUM_MEASUREMENT_ONLY=ON` et `CHLORIUM_EXPERIMENTAL_NATIVE_QUADS=OFF`.
Le schéma 2 distingue les durées inclusives et exclusives, les membres
proposés et les appels à `getAreaObjectValue`. La somme des temps exclusifs
du parent et des cinq catégories doit retrouver le temps Area inclusif,
à l'arrondi près. Le census n'écrit qu'à la clôture du harnais. Refuser une
capture tronquée (`capacity_exceeded`) et vérifier `window_ended`, la mort,
le focus et la continuité avec le journal du harnais. L'instrumentation
ajoute du travail. Utiliser un build sans cette option pour le comparatif
de frametimes.

Vérification locale sous Geode 6.0.0 et MSVC 14.44. Le harnais avec census
a compilé et lié sa DLL. Un test autonome du comptage imbriqué a vérifié
la restauration des scopes et la conservation du temps entre les durées
inclusives et exclusives. La capture R4-08 archivée et ses empreintes
décrivent le schéma historique 1.

La première passe instrumentée sur GD 2.2091, sans le mod de production,
s'est interrompue à 60,65 % (dernière image enregistrée 3097). Le dossier
de sauvegarde isolé a été confirmé par GD et Geode. La mémoire engagée
du système a atteint 99,39 % de la limite pendant la passe (événement
Windows 2004). Ce constat ne suffit pas à attribuer la cause de l'arrêt.
Il manque la clôture du journal et toute la fenêtre 96–100 %. Cette passe
ne fournit ni mesure Area en fin de niveau ni référence de performance.

### Contrôles sur le port

Avec la version standard `local.chlorium v0.3.0-alpha.6`, le test
`area_division_checks --correctness-only` a comparé 1 619 360 résultats
et états flottants sur la copie du binaire GD 2.2091. Toutes les comparaisons
ont réussi. Ce test isole le calcul des quotients. Il ne valide ni le rendu
ni l'ordre des effets dans un niveau.

Le relevé avec le mod de production exige le profil canonique V10 actif.
Le harnais vérifie la présence de la DLL, l'identité de GD, la configuration
flottante et la forme complète de la routine Area. Le profil de contrôle
exige la routine native. Un repli reste possible dans le mod normal, mais il
invalide la comparaison du profil optimisé.

### Lecture d'une capture isolée

Conserver ensemble `orbit.jsonl`, `orbit.jsonl.frames.csv` et
`orbit.jsonl.area-work.jsonl`. Pour un niveau joué depuis le début avec le
vrai identifiant, le lanceur utilise `CHLORIUM_RESEARCH_SOURCE_LEVEL_ID=1`,
`CHLORIUM_KEEP_CAMERA_SHAKE=1` et `CHLORIUM_EXPECTED_SAVE_DIR` pointant
vers la sauvegarde séparée. Le contrôle des deux chemins a lieu avant la
demande du niveau. L'exécutable et les fichiers de Geode doivent déjà être
isolés. Ne pas utiliser le dossier Steam comme destination de test.

```text
python -B research/R4-08/analyze_census.py <dossier>/orbit.jsonl
python -B -m unittest discover -s research/R4-08 -p test_analyze_census.py
```

Le premier programme quitte avec le code 1 si la capture est invalide.
Il associe `audit_frame` à `frame` dans le CSV. Le compteur du directeur
Cocos peut différer. Le seuil est lu en début de phase et en fin d'image
dans le CSV. La première image qui franchit 96 % peut donc n'avoir aucun
échantillon. Le rapport indique explicitement ce cas, les progressions
observées et le nombre d'images associées. La fenêtre doit atteindre la
tranche 99–100 % et le niveau doit se terminer normalement, sans mort.
Le contrôle de premier plan porte sur cette fenêtre et son image précédente.
Il ne certifie pas la continuité d'une passe de performance complète.

Lire `total.stages.*.exclusive_share` et `total.root_residual_share` pour
la répartition du temps. Le résidu du parent comprend le travail non
instrumenté. Les visites incluent les passages répétés sur un même objet,
y compris les réinitialisations. Le comptage ne distingue pas un test
de zone d'une écriture de transformation et ne justifie pas à lui seul un
index spatial.

Le champ `peak_area_frame` regroupe toutes les entrées d'une même image du
harnais avant de choisir le maximum Area. `percent_bins` utilise le pourcentage
de fin d'image du CSV, 100 % inclus dans la dernière tranche. Le pourcentage
du premier appel Area reste disponible dans la trace source. Cette distinction
est importante lorsqu'une image lente traverse une limite de tranche.

Sur la copie isolée de GD 2.2091 avec Geode 6.0.0, une passe a quitté la
création de scène sans journal de fin. La suivante a chargé le mod standard,
confirmé le profil canonique actif, les 310 994 objets, les détails complets
et les secousses actives. La réduction de la fenêtre a mis le jeu en pause
à 2,36 %. Arrêt demandé au harnais avant expiration du budget de la passe.
Le lecteur refuse les deux journaux. Aucun temps à 96–100 % n'en est déduit.

Avant le démarrage effectif, la seconde trace contient deux événements
`test_quality` identiques et une remise à zéro du temps écoulé au retour
de la fenêtre. Le harnais attend désormais que la scène courante contienne
le PlayLayer avant d'ajouter la surimpression. Un remplacement pendant la
mesure invalide la passe. La DLL corrigée a été compilée et empaquetée.

### Orbit 96–100 % avec Chlorium sur GD 2.2091

La passe suivante a produit un seul événement de qualité, une fin normale
à 100 %, aucune mort et zéro image avec le profil canonique inactif. La
réduction de fenêtre au démarrage n'a pas été reproduite volontairement.
Le niveau 133260800 v7 contient 310 994 objets. Détails et secousses sont
actifs, les collisions restent natives. Geode 6.0.0 a chargé Node IDs 1.24.1,
Chlorium v0.3.0-alpha.6 et le module de diagnostic distinct. L'[extrait de
la trace](orbit-2091-diagnostic.json) conserve les douze échantillons, les
identifiants d'image et les empreintes des trois journaux d'origine.

**Limite de validité.** Le CSV indique `foreground=0` sur les 5 770 images.
Les 12 images de la fenêtre ont un contexte et un dessin, aucune pause et
aucune mort. La cause du signal de focus reste indéterminée. Le lecteur
strict refuse la trace. Utiliser uniquement pour en examiner le contenu
`python -B research/R4-08/analyze_census.py --diagnostic-only-unfocused <dossier>/orbit.jsonl`.
Ce mode conserve les contrôles de complétude, de contexte, de collisions,
de progression et de conservation des temps. Il indique le focus manquant
et renvoie `performance_eligible=false`. Aucun A/B ni contrôle de pixels
ne découle de ce relevé.

| Portée | Appels | Membres proposés | Appels de valeur | Temps exclusif cumulé | Part |
|---|---:|---:|---:|---:|---:|
| `transformAreaObjects` | 105 427 | 5 024 659 | 0 | 1 903,32 ms | 47,69 % |
| Déplacement | 211 506 | 1 177 362 | 716 908 | 907,94 ms | 22,75 % |
| Groupe de transformation | 286 774 | 2 493 830 | 1 222 961 | 673,28 ms | 16,87 % |
| Rotation | 2 600 | 1 300 | 1 230 | 23,64 ms | 0,59 % |
| Teinte | 0 | 0 | 0 | 0 ms | 0 % |
| Reste de `processAreaActions` | 1 695 phases | — | 0 | 482,79 ms | 12,10 % |

La somme des temps exclusifs retrouve 3 990,97 ms instrumentées. Ne pas
additionner le temps inclusif du groupe de transformation (2 576,60 ms)
à celui de `transformAreaObjects`, déjà compris dedans. Le second inclut
843 réinitialisations pour 39 358 membres. Les durées incluent le coût des
interceptions. Le nombre de phases dépend lui-même du temps de l'image.

Entre les images 5906 et 5914, le volume proposé à `transformAreaObjects`
passe de 3 871 à 3 925 membres par phase en moyenne, tandis que le nombre
de phases passe de 36 à 317. Les appels à `getAreaObjectValue` augmentent
de 169 à environ 2 195 par phase. À l'image 5914, le pic cumule 1 244 225
membres proposés et 695 912 évaluations de valeur. Ces dernières ont lieu
dans les groupes de déplacement et de transformation. La totalité des
appels de valeur comptés dans la fenêtre est attribuée à des groupes.

Priorité à une mesure moins intrusive de ces deux coûts et au producteur
des listes. Les tailles de tableaux ne prouvent ni un balayage spatial
global ni une proportion élevée de rejets. Garder les phases, l'ordre des
effets et les callbacks natifs. Aucune modification du parcours de zone
n'est intégrée à la version standard.

### Diagnostic à coût réduit, sources uniquement

Avec `CHLORIUM_AREA_WORK_CENSUS=ON`, l'option supplémentaire
`CHLORIUM_AREA_SCOPE_TIMING_ONLY=ON` retire entièrement l'interception
de `getAreaObjectValue`. La trace précédente en comptait 1 941 099 appels.
Les cinq portées, le nombre de phases, les membres proposés et les appels
natifs restent identiques dans le code. L'option est désactivée par défaut.

Le JSON indique `value_calls_recorded=false` et les compteurs correspondants
valent `null`, y compris dans le résumé du pic. Les anciens journaux sans
cet indicateur conservent leurs compteurs. Le lecteur refuse de mélanger les
deux modes dans une capture. Les contrôles de focus et de complétude restent
actifs. Cette variante n'a été ni compilée ni exécutée. Elle permet d'isoler
le coût de l'observation des valeurs, mais les autres interceptions continuent
d'influencer les durées et le nombre de phases.
