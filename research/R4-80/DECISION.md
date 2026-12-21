# R80 — Programmes de déplacement partagés sur GPU

Prototype pour GD 2.2091 et Geode 6.0.0, isolé du paquet standard. Les
résultats des anciennes versions ne valident pas ce code. Aucun test ni
chronométrage n'a été exécuté pendant cette étape.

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
