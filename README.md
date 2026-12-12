# Forza3DS

Jeu de conduite 3D natif pour la famille **Nintendo 3DS**, écrit en C pour ARM11 avec **devkitARM, libctru et Citro3D**. Application homebrew native, pas un émulateur.

## État du projet

Le dépôt contient déjà un jeu de conduite jouable : île procédurale, simulation automobile, atelier, deux modes de jeu, circulation, courses point-à-point, progression, sauvegardes, import de carrosseries OBJ, audio moteur échantillonné et synthèse pour le reste.

Le code et les tests PC ne garantissent pas l'absence de bugs. « Implémenté », « testé automatiquement », « vérifié dans un émulateur » et « testé sur une vraie 3DS » sont des états distincts.

**Règle obligatoire : toute fonctionnalité qui peut être testée individuellement par le développeur doit aussi être essayée sur une vraie New 3DS.** Les tests PC restent nécessaires ; l'émulateur complète les essais mais ne remplace pas la console. Si un test dépend d'un autre joueur, d'un périphérique ou d'une condition indisponible, documenter la limite et tester séparément chaque partie possible.

Ne jamais déclarer une validation New 3DS sans essai réel documenté. Un test réussi ne prouve pas l'absence de bugs.

## Fonctionnalités présentes dans le code

### Monde et exploration
- Île procédurale déterministe de 2 à 12 km : montagnes, volcan, côtes, forêts, bambouseraies, campagnes, villes, villages, zone industrielle, port, rivières, lacs et cascades.
- Réseau routier généré : routes principales et secondaires, rues, chemins, pistes, ponts, terrassements et tunnels.
- Bâtiments, végétation, obstacles, rampes et points d'intérêt générés selon les graines.
- Carte, sélection de destination et déplacement rapide en Mode Libre.
- Chargement des décors par secteurs et niveaux de détail ; cache de la dernière île sur la carte SD.

### Véhicules, atelier et mécanique
- Catalogue de **32 véhicules fictifs** et **32 moteurs interchangeables**.
- Atelier : moteur, suralimentation (turbo, bi-turbo, turbo séquentiel, compresseur), anti-lag, régime, admission, échappement, arbre à cames, injecteurs, pistons, boîte, différentiels, suspensions, pneus, freins, peinture et jantes.
- Banc de puissance avec courbes de couple et de puissance.
- Import de carrosseries personnalisées OBJ/MTL depuis la carte SD, aperçu 3D, assignation et réglage du placement des roues. Sous-ensemble OBJ/MTL documenté ; textures MTL non chargées.
- Les modifications mécaniques influencent la simulation et le son.

### Simulation et dégâts
- Corps rigide à six degrés de liberté, quatre roues indépendantes, suspensions, transferts de charge, pneus, moteur, embrayage, boîte et différentiels.
- Adhérence dépendante des pneus, de la charge et des surfaces : asphalte, gravier, herbe, terre, sable et eau.
- Boîte automatique/manuelle, sauts, réceptions, tonneaux et aides ABS/TCS/ESC indépendantes.
- Collisions avec les obstacles et les véhicules.
- Déformation visuelle de la carrosserie par points d'impact, conservée jusqu'à réparation.
- Les dégâts mécaniques localisés aux roues et suspensions restent un axe d'amélioration prioritaire : les dégâts visuels ne signifient pas que chaque pièce possède déjà une simulation complète.

### Modes, circulation et courses
- **Mode Libre** : toutes les voitures et pièces disponibles, réglages libres, garage indépendant et sauvegarde manuelle.
- **Mode Progression** : voiture de départ, collection, achats, récompenses, épaves, moteurs à récupérer, garages physiques, réparations payantes, essence, stations-service et dépanneuse. Sauvegarde manuelle distincte.
- Circulation réglable Aucun/Faible/Normal, conduite à gauche et désactivée pendant les courses.
- Courses point-à-point générées sur les routes, checkpoints, compte à rebours, classement, adversaires IA sur trois difficultés, contre-la-montre, fantôme et records.
- Les pilotes de référence des classements de garage sont des temps calculés, pas des adversaires simulés en course.
- Disciplines : route, rallye, montagne et drift (score).

### Graphismes, météo et audio
- Rendu Citro3D pour le GPU PICA200 ; styles réaliste et cel shading sélectionnables.
- Textures procédurales, ombres, reflets, cycle jour/nuit, éclairage dynamique, brume, nuages, particules, poussière, fumée, projections d'eau et traces de pneus.
- Pluie, météo automatique/soleil/pluie et surfaces mouillées qui modifient l'adhérence. Une météo dynamique plus complète reste prévue.
- Audio moteur joué depuis des banques échantillonnées par architecture (générateur hors-ligne, remplaçables par de vrais enregistrements), synthèse pour les pneus, les surfaces, la suralimentation et les ambiances naturelles par biome, vue cockpit, pluie, spatialisation 3D et réverbération environnementale. Leur restitution doit être écoutée et validée sur console réelle.
- HUD et carte sur l'écran inférieur.

## Priorités de développement

Priorité actuelle : **validation sur New 3DS** des systèmes récents, puis enrichissement des pièces interchangeables et du réalisme sonore (suralimentation échantillonnée, vrais enregistrements), météo dynamique, régions plus distinctes sur une grande île et réalisme visuel.

Voir [TODO.md](TODO.md) pour l'état détaillé, les règles de validation et la feuille de route.

## Cible et performances
- Cible principale : New Nintendo 3DS / New Nintendo 3DS XL, ARM11.
- Old 3DS / 2DS restent prises en charge ; performances et limites mémoire à mesurer séparément.
- Objectif de conception : 30 FPS stables minimum sur New 3DS, à mesurer sur la version testée et dans des scènes représentatives.
- Pas de 3D stéréoscopique prévue.
- Aucun résultat PC ou émulateur ne prouve les performances sur console.

## Compilation

Installer devkitPro avec devkitARM, libctru, picasso et Citro3D.

```sh
make
```

Produit `forza3ds.3dsx`. Pour activer le profilage :

```sh
make PROFILE=1
```

Copier le 3DSX sur la carte SD et le lancer depuis Homebrew Launcher. Le firmware DSP est nécessaire pour le son : `sdmc:/3ds/dspfirm.cdc`.

## Tests et intégration continue

Tests indépendants de la console, avec AddressSanitizer et UndefinedBehaviorSanitizer :

```sh
git clone https://github.com/devkitPro/citro3d.git /tmp/citro3d
CITRO3D_DIR=/tmp/citro3d tests/run.sh
```

GitHub Actions compile le 3DSX avec devkitARM/Citro3D, publie l'artefact, vérifie les relocations et exécute les tests hôte.

Pour chaque changement significatif, tester sur une vraie New 3DS les fonctions concernées, les contrôles, le son, le rendu, la stabilité et les performances selon ce qui est testable. Consigner commit, modèle de console, réglages, scénario, résultat et bugs observés. Build réussi et tests PC ne remplacent pas ces essais.

## Limites connues et travaux restants
- Le GPS calcule l'itinéraire, guide et recalcule ; restent des essais de parcours variés et la validation sur console.
- Les bosses visibles dérivent maintenant des dégâts mécaniques du coin touché ; chaque pièce n'a pas encore sa simulation complète.
- L'IA existe, mais son agressivité, sa défense de position et ses dépassements doivent être améliorés.
- Courses point-à-point, rallye, montagne et drift existent (validés sur PC) ; d'autres disciplines restent à réaliser.
- La météo actuelle couvre principalement soleil, pluie, nuages et humidité du sol ; transitions dynamiques plus riches et effets associés restent à développer.
- L'île existe déjà, mais les régions doivent être davantage différenciées.
- Le moteur est échantillonné mais la suralimentation reste synthétisée ; l'écoute et la validation sur New 3DS sont requises.
- Le parseur OBJ/MTL ne lit pas les textures et ne prend en charge qu'un sous-ensemble des directives.
- Comportement, performances et budgets mémoire doivent être vérifiés sur les deux générations de consoles. Aucune affirmation d'absence de bugs.

## Documentation
- [TODO.md](TODO.md) — état, validations, exigences et feuille de route
- [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md) — architecture
- [docs/COORDINATE_CONVENTIONS.md](docs/COORDINATE_CONVENTIONS.md) — repères et unités
- [docs/ASSET_PIPELINE.md](docs/ASSET_PIPELINE.md) — import OBJ/MTL
