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
