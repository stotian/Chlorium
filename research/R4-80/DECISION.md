# R80 — Programmes de déplacement partagés sur GPU

Prototype pour GD 2.2091 et Geode 6.0.0, isolé du paquet standard. Les
résultats des anciennes versions ne valident pas ce code. La DLL Windows x64
a compilé et le paquet contient 38 entrées, dont les deux shaders. Aucun test
de rendu ni chronométrage en jeu n'a été exécuté pendant cette étape.

## Choix de conception

Le [graphe de scène de Qt Quick](https://doc.qt.io/qt-6/qtquick-visualcanvas-scenegraph-renderer.html)
conserve la géométrie et distingue les transformations communes. Il souligne
aussi la contrainte d'ordre des primitives transparentes. Dans GD, les groupes
peuvent se chevaucher. R80 partage donc un programme de mouvement entre objets
qui ont les mêmes appartenances, sans modifier l'ordre des quads dans l'atlas.

[Unity DOTS Instancing](https://docs.unity3d.com/6000.0/Documentation/Manual/dots-instancing-shaders.html)
sépare les données persistantes des appels de dessin. Le [pipeline de dessin
d'Unreal](https://dev.epicgames.com/documentation/unreal-engine/mesh-drawing-pipeline-in-unreal-engine)
sépare lui aussi les commandes réutilisables des données modifiées à chaque
image. R80 distingue les appartenances, les événements ordonnés et les valeurs
des déplacements. La [somme préfixe](https://developer.nvidia.com/gpugems/gpugems3/part-vi-gpu-computing/chapter-39-parallel-prefix-sum-scan-cuda)
sert à construire des listes contiguës sur CPU. Ce code ne dépend pas de CUDA.

## Contrat du compilateur

Chaque tableau de membres reçoit un numéro. Chaque appel de déplacement reçoit
un numéro chronologique et conserve ses deux deltas. Deux objets appartiennent
à la même classe si leurs listes de groupes sont exactement égales, y compris
les répétitions. Une classe fournit une seule plage d'indices au shader.

Par exemple, pour les appels A, B, A, un membre de A et B exécute les indices
`[0, 1, 2]`. Un membre présent deux fois dans A et absent de B exécute
`[0, 0, 2, 2]`. Les additions restent séquentielles pour chaque objet. Aucune
somme des deltas ni permutation des effets n'est autorisée.

Le plan précédent reste utilisable uniquement si le nombre d'objets, le nombre
de groupes, toutes les associations de slots et la suite des numéros de groupes
sont identiques. Les valeurs sont toujours celles de l'image courante. L'identité
des objets et la validité des positions résidentes sont contrôlées séparément.

Les limites par image sont 16 384 objets, 2 048 listes de membres, 65 536
appartenances, 8 192 événements, 8 192 opérations par objet, 1 048 576 indices
partagés et 4 194 304 opérations après expansion. Tout dépassement refuse
le programme entier. Ces limites de sécurité ne sont pas des mesures.

Le profil historique Orbit attribue le poste principal à `transformAreaObjects`.
Un calcul de translation ne couvre pas toute la sémantique de cette fonction.
Il n'établit ni la présence d'un balayage spatial dominant ni un gain en jeu.

## Données résidentes

`advance.comp` attribue une position à chaque invocation. Les plages et les
indices sont communs aux membres d'une classe. Le shader lit deux doubles par
événement et applique jusqu'à 64 déplacements par envoi. Une barrière sépare
les blocs. Le plan reste sur GPU entre deux images de structure identique.

Une position ne peut rester en mémoire GPU que si l'adresse, l'identifiant,
les deux coordonnées et les indicateurs, y compris le numéro de classe, sont
identiques à la prochaine entrée native. Les ruptures redemandent des données
natives et sont comptées. Le résultat disponible au premier dessin concerné
est comparé aux positions courantes des sprites à dessiner.

## Soumission avant le dessin

L'entrée de `GJBaseGameLayer::visit` sur le PlayLayer courant soumet le
programme si la scène, le contexte et les mouvements sont admissibles. Une
écriture tardive observée annule la participation de cette image. Les bindings
confirment le point d'entrée, sans garantir l'ordre de tous les callbacks.

Comme dans le [transfert asynchrone de Godot](https://docs.godotengine.org/en/stable/classes/class_renderingdevice.html#class-renderingdevice-method-buffer-get-data-async),
la préparation et la consommation sont séparées. Après la barrière de mise
à jour, le GPU copie les positions vers un tampon privé à mapping persistant
cohérent. Une [clôture OpenGL](https://raw.githubusercontent.com/KhronosGroup/OpenGL-Registry/main/extensions/ARB/ARB_buffer_storage.txt)
protège la lecture CPU et la réutilisation de la mémoire. L'appel
[`glClientWaitSync`](https://raw.githubusercontent.com/KhronosGroup/OpenGL-Refpages/main/gl4/glClientWaitSync.xml)
utilise un délai nul. Aucune attente active, relance ni réutilisation du
résultat précédent en cas de retard. Le dessin Cocos reste disponible.

Comparer `poseBusy` (travail précédent en cours), `poseLate` (résultat actuel
indisponible), `poseReady` (positions reçues) et `unsubmittedDraws` (dessin
sans soumission). Un pilote peut différer l'envoi jusqu'à la présentation.
Le coût des copies et des vérifications synchrones de l'atlas reste à mesurer.

La géométrie, les paramètres et les indices de paramètres ont chacun une copie
privée des derniers octets transmis. Le moteur compare les valeurs exactes et
ne transfère que les enregistrements modifiés, avec fusion des intervalles
proches. Au-delà de 16 plages, il remplace tout le flux. Après rétrécissement,
la partie abandonnée redevient inconnue. La vérification complète du tampon de
dessin reste nécessaire, même si les trois flux semblent inchangés.

## Intégration GD 2.2091

Si les bindings du SDK sont incomplets, définir `GEODE_BINDINGS_REPO_PATH`
sur le dépôt de bindings 2.2091 contenant son propre `CMakeLists.txt`.
Le profil se construit avec `build-local.cmd --resident-groups-2091` puis
`./package-local.ps1 -Experimental -ResidentGroups`. Les répertoires sont
`build-resident-2091` et `dist-resident-2091`. Les deux shaders font partie du
paquet. Ce profil reprend le même identifiant Geode que le paquet standard.
Il faut le réserver à une copie isolée du jeu, sans autre Chlorium.

Le hook de `moveObjects` lit les positions initiales des décorations et les
listes de membres. Il laisse le jeu effectuer tous les mouvements, les mises
à jour des sections et les collisions. Le moteur ne réutilise aucun pointeur
de sprite sauvegardé pour lire la scène. Les changements de niveau, resets,
checkpoints et appels imbriqués invalident le travail en cours.

Seuls les dessins complets d'un atlas standard modifié sont candidats. Le
moteur relit les descendants du lot courant. Une position différente de celle
de GD, par exemple après un autre effet, conserve le quad natif. Les marqueurs
de contrôle du shader sont écrits dans un tampon privé. Le contenu entier
doit être identique aux quads natifs avant copie vers le tampon Cocos. Le
moteur contrôle aussi le résultat de la copie, l'identité de l'atlas et les
octets de référence. Un refus rend la main au dessin natif. Une modification
pendant le dessin redemande une mise à jour au prochain passage.

`ChloriumReadResidentGroupsR80` expose sur le thread propriétaire les compteurs
du profil, dont les classes, les envois, les positions écartées et les atlas
soumis. Un atlas vérifié et un dessin terminé sont deux événements distincts.
Les relectures de l'atlas et le maintien de la simulation native sont des coûts
réels. Ni le nombre d'opérations représentées ni celui des octets réutilisés
ne mesure du temps économisé.

### Defeated Circles, contrôle avant construction des quads

Sur la trace du 21 décembre à 15 h 44, 2 265 contrôles sur 3 554
ont trouvé les positions indisponibles. Les 3 616 images étaient hors
premier plan. Ces compteurs décrivent un chemin de repli, sans valeur
de comparaison des FPS.

Le moteur soumet les commandes par `glFlush` après la clôture des positions.
Au premier atlas admissible, il vérifie la clôture sans attente avant
de lire les descendants ou copier les quads. Les positions divergentes
sont écartées avant la capture de géométrie. Le compteur de divergences
inclut donc aussi des objets qui auraient pu échouer à la capture.
La vérification intégrale du tampon privé et du tampon publié reste active.
Le contrôle anticipé laisse moins de temps au GPU. Comparer les retards,
les dessins effectivement soumis et les intervalles en premier plan.

### Profil avec d'autres mods et minuteur Windows

Deux options du paquet R80 sont désactivées par défaut. `verified-mods`
autorise le chemin vérifié en présence d'autres mods. R80 garde le dessin
et les indices natifs. Il exige le corps Cocos attendu, l'absence de hooks
Geode concurrents sur les trois points contrôlés (dessin, lecture de texture,
liaison), une texture standard et la vérification des octets. Ces contrôles
ne recensent pas toutes les interventions possibles de DLL externes.
Les autres expériences conservent leur condition d'isolation.

`pacing-240` applique une seule fois au démarrage les réglages GD, Cocos
et WGL et écrit `r80-pacing.txt` dans le dossier du mod. Les choix FPS
de GD peuvent persister après fermeture. Les modifications manuelles
ultérieures ne sont pas écrasées pendant la session.

Le 21 décembre 2026 à 21 h 52, sur GD 2.2091 avec Mega Hack et Click
Between Frames chargés, le menu indiquait déjà 240, les deux indicateurs
de synchronisation étaient faux et WGL renvoyait zéro. Le minuteur Cocos
valait 166 666 ticks à 10 MHz avant intervention et 41 666 après
(16,667 puis 4,167 ms). Cette lecture ne détermine ni l'auteur du réglage
initial ni le nombre d'images présentées pendant Defeated Circles.

### Parcours directs avec les mods installés, 21 décembre 2026

Les deux parcours de Defeated Circles auto v1 (127429461, 85 412 objets,
1 118 784 octets) ont fini sur une mort à 61,7582436 %, sans entrée,
avec la même liste de 35 modules, dont le module de mesure. Le minuteur
échantillonné restait à 41 666 ticks et WGL à zéro. Le retour au menu a
été observé dans les deux cas.

| Parcours partiel | Images | Moyenne FPS | Médiane ms | p95 ms | Images > 4,167 ms |
|---|---:|---:|---:|---:|---:|
| R80 | 3 597 | 92,47 | 10,173 | 17,648 | 3 564 |
| Cocos, groupes R80 désactivés | 4 474 | 115,21 | 8,446 | 13,465 | 4 181 |

R80 a soumis 714 dessins sur 584 images. Les positions ont été prêtes
890 fois et tardives 2 267 fois. Aucun échec de vérification signalé.
La référence n'a enregistré aucune soumission ni position R80. Ce premier
essai R80 précède l'ajout de l'empreinte du niveau et le changement de
fenêtre du compteur FPS. Ces parcours incomplets sont des diagnostics.
Ils suffisent pour écarter la cadence constante sur ces essais. Ils ne
permettent ni de certifier la fin ni d'attribuer la mort à un mod.

## Defeated Circles, parcours complets sur le profil personnel

Deux parcours de la copie auto 127429461 v1 (85 412 objets), sans mort,
avec la même installation, le même auditeur et 35 modules chargés.
Les intervalles sont mesurés entre retours de présentation, démarrage inclus.

| Mode avec Chlorium | Images | FPS | p99 ms | Images > 4,167 ms |
|---|---:|---:|---:|---:|
| R80 avec projection | 5 958 | 96,24 | 22,05 | 5 744 |
| Cocos, projection coupée | 6 993 | 112,84 | 15,11 | 6 592 |

Le parcours R80 a produit 644 dessins, 828 poses prêtes et 3 959 tardives.
Une seule paire ne permet pas de quantifier un gain. La projection vérifiée
reste expérimentale et sur demande (`pose-replay`, désactivée par défaut).
Les mesures R80 demandent explicitement la projection sur la scène privée.
Les compteurs de coût du profil installé sont inclusifs et peuvent se
recouvrir. Ne pas additionner ces durées. Ces deux parcours conservent le
shake et sont distincts de la campagne isolée ci-dessous.
