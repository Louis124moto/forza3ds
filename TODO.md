# Forza3DS — état de référence et feuille de route (11/12/2026)

> **Cette section est la référence actuelle du projet.** Les anciennes listes et décisions datées plus bas sont conservées comme historique. Lorsqu'une ancienne case ou phrase contredit cette section, l'état décrit ici et confirmé par le code prévaut ; vérifier les sources avant de modifier un statut.

## Convention obligatoire de validation

Le projet n'est pas considéré exempt de bugs. « Implémenté », « testé automatiquement », « vérifié dans un émulateur » et « testé sur une vraie 3DS » sont quatre états différents.

- **Implémenté** : le code correspondant existe.
- **Test PC** : les tests automatisés ou manuels sur ordinateur ont été exécutés.
- **Émulateur** : le scénario a été essayé dans un émulateur 3DS.
- **New 3DS réelle** : le scénario a été exécuté sur la console physique et le résultat observé.
- **Non testable seul** : expliquer la dépendance manquante (autre joueur, accessoire, condition matérielle ou service), puis tester séparément chaque partie possible.
- Ne jamais cocher « validé sur console » sur la seule base d'une compilation, d'un test PC ou d'un émulateur.
- Toute fonctionnalité pouvant être testée individuellement par le développeur doit être testée sur une vraie New 3DS, au minimum dans un scénario représentatif.
- Un test réussi valide uniquement le scénario observé : il ne prouve pas l'absence de bugs. Consigner les anomalies, limites, conditions et résultats reproductibles.
- Après chaque changement important, retester sur console les fonctions touchées et leurs interactions avec les systèmes voisins.

Format conseillé : `[date] [commit] [console/modèle] [réglages] [scénario] [résultat] [bugs/limites]`.

## État actuel synthétique (code et documentation recoupés)

| Système | État du code | Travail restant / validation |
|---|---|---|
| Physique | Simulation 6-DOF, quatre roues, pneus combinés, suspensions, transmission, aides, appui aérodynamique et poussée latérale, camber et trainée d'alignement (11/12), collisions réalistes par matériau et à deux corps (12/12) | Reste les tests console |
| Collisions | Empreinte en boîte orientée, contacts multiples en deux passes, parcours anti-traversée, matériaux d'impact (béton, bois, pierre, métal), restitution avec écrasement, friction de contact sous pression, raclement (dégâts et secousse), point d'appui au coin sur choc oblique, réponse à deux corps à impulsion partagée et lacet, effets par matériau et intensité | Validation console ; mesurer le coût CPU des contacts et des bursts sur New 3DS |
| Dégâts carrosserie | Bosses visuelles par impact et persistance en Progression | Améliorer et synchroniser avec dégâts mécaniques |
| Dégâts roues/suspensions | Débattement perdu, ressort/amortisseur affaiblis, toe et camber pilotés par le coin touché ; réparation et sauvegarde en Progression (11/12) | Validation console |
| GPS | Carte, destinations, itinéraire, guidage et recalcul sur le graphe routier | Essais de parcours variés et validation console |
| Météo | Soleil/pluie/auto, brouillard, brumes, rafales, humidité, visibilité et sol mouillé | Validation console ; transitions et effets encore plus riches |
| Monde | Île procédurale 2–12 km, biomes et réseau routier | Différencier davantage les régions |
| IA | Trois difficultés, dépassement par le côté libre, défense de ligne, anticipation et erreurs contrôlées, même physique que le joueur | Validation console ; adaptation aux surfaces |
| Circulation | Aucun/Faible/Normal, conduite à gauche, désactivée en course | Validation console |
| Courses | Point-à-point, rallye, montagne, drift, contre-la-montre, checkpoints, fantôme et records | Validation console ; équilibrage et variété des parcours |
| Mécanique | 32 moteurs interchangeables, pièces discrètes (admission, échappement, AAC, injecteurs, pistons, suralimentation, anti-lag), cinq suralimentations et anti-lag | Enrichir les pièces ; aucune usure générale |
| Audio | Moteur échantillonné par banques (4 boucles RPM par famille, crossfade et pitch au runtime), synthèse pour pneus, vent, surfaces, ambiances, turbo/compresseur/anti-lag, spatialisation et réverbération | Échantillonner la suralimentation, remplacer les banques générées par de vrais enregistrements ; écoute et validation sur New 3DS |
| Graphismes | Renderer Citro3D, styles réaliste/cel, météo, lumières et effets | Réalisme maximal, mesures et validation visuelle |

## Feuille de route priorisée

### P0 — Physique, collisions et dégâts (priorité absolue)
- [x] Auditer détection, contacts, impulsions, friction, rotation, pénétration et stabilité numérique. Fait le 11/12 : relecture de physics.c et collision.c ; relevés (empreinte en trois cercles ne couvrant ni le nez ni les coins, aucun test de parcours entre deux pas, chocs sans dégât de roue) et corrigés ci-dessous. La friction et la restitution restent inchangées (à revoir en P1).
- [x] Améliorer les volumes/points de contact pour représenter l'avant, l'arrière, les flancs et les coins du véhicule. Fait le 11/12 : empreinte en boîte orientée sur la carrosserie visible (jamais plus petite que voie/empattement), testée face avant, arrière, flanc et coin dans tests/test_collision.c.
- [x] Gérer les contacts multiples avec murs, obstacles, arbres, relief et autres véhicules. Fait le 11/12 : deux passes de résolution pour un coin ou un trottoir touché sur deux côtés à la fois (test « corner ») ; relief géré par le modèle de contact au sol existant ; autres véhicules résolus par paire à chaque pas. Depuis le 12/12, les deux voitures partagent une seule impulsion et chacune tourne autour de son propre centre de gravité (collision_resolve_pair, voir « Ajouts du 12/12 »).
- [x] Éviter les traversées d'obstacles et les réponses instables à grande vitesse. Fait le 11/12 : collision_resolve_swept teste le parcours depuis la pose précédente et s'arrête au premier choc ; vérifié à 12, 25 et 45 m/s sans pénétration ni emballement (tests/test_collision.c).
- [x] Relier intensité et direction du choc aux dégâts localisés. Fait le 11/12 : l'impact alimente les dégâts du coin le plus proche selon le point de contact et la vitesse (roues avant/arrière, gauche/droite), testé frontale, arrière et flanc.
- [x] Implémenter les dégâts mécaniques des quatre roues et suspensions : géométrie, alignement, débattement et comportement. Fait le 11/12 : un coin touché perd 35 % de débattement (moins bas au repos, butée avant), perd en raideur de ressort (−25 %) et en amortissement (−55 %), prend du toe qui tire la voiture sur le côté et du camber vers l'extérieur qui pousse latéralement (camber thrust) ; le même valeur sert à la géométrie physique et au rendu (fonction partagée vehicle_camber).
- [x] Faire ressentir ces dégâts dans la conduite sans effets arbitraires excessifs. Fait le 11/12 : tout part du débattement et de l'alignement réels du coin, sans multiplicateur caché ; vérifié en tests : tirage latéral qui persiste en conduite, amortisseurs abîmés qui rebondissent plus longtemps, roue qui pend moins bas, butée atteinte plus tôt à la réception, camber qui pousse latéralement (tests/test_physics.c).
- [x] Persister les dégâts en Mode Progression et vérifier leur restauration après chargement. Fait le 11/12 : career_store_damage/career_apply_damage par voiture, memcmp après career_save/career_load dans tests/test_career.c.
- [x] Réparer les composants concernés et vérifier coût et remise en état. Fait le 11/12 : career_repair_cost proportionnel aux quatre coins, career_repair remet dégâts, bosses et enregistrement (tests/test_career.c).
- [x] Synchroniser dégâts visuels de carrosserie, roues et suspensions avec l'état mécanique. Fait le 11/12 pour les roues/suspensions : position, toe et inclinaison visibles viennent des mêmes états et fonctions que la physique (compression, vehicle_toe, vehicle_camber). Fait le 12/12 pour la carrosserie : collision.c ne raconte plus les bosses à part, la fonction bend() ajoute le dégât mécanique du coin puis la bosse avec la profondeur de ce même dégât (un choc léger ne laisse qu'une marque cosmétique, sans dégât) ; le raclement ajoute une bosse proportionnelle à l'usure. Test « synced » de tests/test_collision.c.
- [x] Ajouter des tests déterministes : chocs frontaux, latéraux, arrière, obliques, multiples, vitesses différentes, collisions répétées et sauvegarde/réparation. Fait le 11/12 pour tous les scénarios de collision (tests/test_collision.c) et pour la sauvegarde/réparation des dégâts (tests/test_career.c, points 49 et 50).
- [ ] Tester sur New 3DS réelle chaque scénario reproductible et mesurer l'impact CPU/stabilité.

### P1 — Simulation automobile
- [x] Vérifier transferts de charge, modèle de pneu, freinage, motricité et transitions grip/glisse. Couvert par les tests PC : `full_lock` (pneu près de son pic en virage serré), `braking_and_surfaces` (freinage sec/mouillé), `slides`, `understeer_and_saturation`, `oversteer_and_countersteer`. Reste à juger au volant sur console.
- [x] Améliorer les suspensions sur bosses, compressions, sauts et réceptions. Tests PC `jumps`, `landings` (débattement, butée, dégâts d'un coin abîmé), `ruts_and_digging`. Reste la validation sur console.
- [x] Vérifier les réglages différentiels, boîte, pneus et suspensions sur des véhicules représentatifs. Tests PC `gearbox`, `tuning`, `definitions` sur toutes les voitures, `test_workshop_audio` sur tout l'atelier. Reste la validation sur console.
- [x] Vérifier l'indépendance réelle des aides ABS, TCS et ESC. Test PC `driving_aids` : chaque aide n'agit que si elle est activée, quelles que soient les autres, et l'ESC ne coupe que du couple moteur.
- [x] Garder le contre-braquage au conducteur lorsque les aides sont désactivées. Test PC `oversteer_and_countersteer` : sans ESC, la glisse part et c'est le braquage du conducteur qui la rattrape.
- [x] Ne pas ajouter de système d'usure générale : seuls les dégâts sont souhaités. Aucun système d'usure n'existe ; les dégâts de collision sont les seuls dommages persistants.
- [ ] Valider les comportements sur New 3DS réelle, pas seulement avec les tests PC.

### P2 — GPS complet
- [x] Réutiliser le graphe routier existant pour calculer un itinéraire entre joueur et destination. Fait le 12/12 : source/world/gps.c, Dijkstra du graphe existant depuis la route la plus proche de la voiture.
- [x] Permettre de choisir une destination sur la carte. Fait : pause > Carte, croix déplacée au D-pad, A pose ou annule la destination (accrochée à la route la plus proche, 140 m maximum).
- [x] Afficher l'itinéraire sur carte et mini-carte. Fait : trait cyan et drapeau jaune.
- [x] Afficher direction, distance jusqu'au prochain changement de route et distance restante. Fait : flèche gauche/droite/tout droit, distance au virage et kilomètres restants à côté de la mini-carte.
- [x] Recalculer l'itinéraire si le joueur quitte le parcours. Fait : après 2 s à plus de 45 m, nouvelle recherche depuis la route où se trouve la voiture ; « Hors route » si aucune n'est proche.
- [x] Gérer intersections, routes inaccessibles et destinations hors réseau. Fait : refus « Aucune route ici », « Rejoignez une route d'abord », « Lieu inaccessible » sans perdre l'ancien itinéraire.
- [ ] Tester trajets courts, longs, boucles, embranchements et plusieurs graines.
- [ ] Valider lisibilité et stabilité sur les deux écrans de la New 3DS.

### P3 — Île, régions et météo
- [ ] Conserver une grande île procédurale unique avec plusieurs régions très différentes.
- [ ] Renforcer identité régionale : relief, architecture, végétation, routes, densité et ambiance.
- [ ] Assurer des transitions géographiques crédibles.
- [x] Météo étendue : mode brouillard, brumes automatiques (≈ 28 % des tranches, jamais la première), rafales de pluie, transitions lentes (brouillard 0,012/s). Validé sur PC seulement.
- [x] Humidité (la brume mouille le sol jusqu'à 25 %, la pluie jusqu'à 100 %), adhérence via wet, visibilité (weather_visibility), distance de brume réduite jusqu'à 80 %, horizon et ciel grisés, soleil et ombres atténués. Rendu non vu sur console.
- [x] Tunnels : matériau tunnel non embrumé, pas de pluie ni de reflets dedans (déjà en place, inchangé).
- [ ] Tester plusieurs graines, tailles et conditions sur New 3DS réelle.

### P4 — IA et disciplines
- [x] IA : dépasse une voiture lente par le côté libre, défend sa ligne face à une voiture qui arrive derrière (niveaux moyen/difficile), voir « IA » ci-dessous. Validé sur PC seulement.
- [x] Anticipation des collisions (freinage si temps avant choc < 1,6 s), erreurs contrôlées (survitesse de 14 % pendant 1,2 s, fréquence selon le niveau), récupération après sortie de route (retour progressif à ≤ 14 m/s avant le repositionnement existant).
- [x] Même base physique que le joueur : l'IA ne modifie que sa ligne (≈ 1,6 m/s latéral) et un plafond de vitesse ; aucune adhérence ni puissance ajoutée.
- [x] Épreuves de rallye : spéciales chronométrées de 1,2 à 7 km, ≥ 60 % de terre/gravier, avec checkpoints, départ/arrivée nommés, résultats et records (voir « disciplines » ci-dessous). Validé sur PC seulement.
- [x] Adaptation de l'IA aux surfaces : limites de virage selon l'adhérence par surface et par pneu (existant), vitesse des rivaux réduite en rallye/montagne, pneus rallye montés quand la route est à ≥ 50 % de terre (test tyres_by_surface). Pas de réglages de suspension par surface ; validé sur PC seulement.
- [x] Drift (score) et montagne (montée chronométrée) en complément des courses point-à-point.
- [ ] Tester le nombre maximal d'adversaires sur New 3DS réelle.

### P5 — Mécanique, audio et immersion
- [x] Pièces interchangeables : admission, échappement, arbre à cames, injecteurs, pistons, suralimentation et anti-lag sont des pièces discrètes (plus de niveaux infinis pour elles), une par emplacement, appliquées exactement et réversibles (`parts_apply`). Le garage les garde dans ses enregistrements existants (les anciens niveaux se lisent comme la pièce la plus proche), l'atelier les fait défiler, la Progression achète les niveaux atteints. Testé sur PC (`test_parts`, `test_workshop_audio`, `test_career`, `test_saves`).
- [ ] Ne pas introduire d'usure générale ou de maintenance périodique.
- [ ] Écouter sur console signatures moteur, pneus, pluie, ambiances, spatialisation et réverbération.
- [ ] Corriger défauts de mixage, coupures, latence, saturation et positionnement.
- [ ] Approfondir les sons de transmission, suspensions et carrosserie lorsque les événements physiques existent. Fait le 12/12 : sifflement de boîte (plus fort en marche arrière et rapports bas, selon régime et charge, absent à l'arrêt et en électrique) et claquement de suspension sur compression rapide au sol (test gearbox_and_knock) ; reste la carrosserie (grincements) et l'écoute sur console.
- [ ] Tester cockpit, extérieur, tunnel, garage, forêt, côte et pluie.

### P6 — Réalisme visuel et performances
- [ ] Privilégier réalisme des matériaux, éclairages, ombres, reflets, carrosseries et environnements.
- [ ] Garder le cel shading comme option distincte.
- [ ] Améliorer effets météo, poussière, fumée, projections et traces selon les surfaces.
- [ ] Mesurer CPU, GPU, mémoire, génération d'île, streaming et temps de frame sur console.
- [ ] Définir les budgets à partir de mesures réelles.
- [ ] Tester forêt dense, ville, pluie, nuit, collisions et cinq adversaires.
- [ ] Préserver l'Old 3DS sans promettre des performances identiques.

### P7 — Qualité, documentation et livraison
- [ ] Corriger divergences restantes entre README, TODO, architecture et code.
- [ ] Maintenir GitHub Actions : build natif, vérification 3DSX et tests hôte.
- [ ] Compléter tests automatiques des modules indépendants.
- [ ] Vérifier données invalides, limites mémoire, sauvegardes et migrations.
- [ ] Consigner validations New 3DS avec commit, scénario et résultats.
- [ ] Ne jamais déclarer le projet ou une fonctionnalité « sans bug ».

---

## Physique et camera — 25/11/2026
- [x] Remplacer la reponse de lacet trop amortie par un modele de bicyclette (vitesse / empattement × tan(angle de braquage)), avec inertie de lacet bornee et influence moderee du differentiel.
- [ ] Verifier sur New 3DS que le Circle Pad fait tourner le cap et la trajectoire dans les deux sens, a basse et haute vitesse.
- [ ] Mesurer la synchronisation camera/voiture en conduite ; la camera de poursuite est calculee directement depuis la pose de la voiture apres les sous-etapes physiques, confirmer visuellement en jeu.
- [ ] Refaire des essais freinage, marche arriere, frein a main et collisions apres validation du virage.

# Forza3DS — TODO

> Cahier des charges consolidé le 25 novembre 2026.
> [x] = code écrit et vérifié par la compilation ou les tests automatiques sur PC. Cela ne vaut **pas** validation sur console : les points qui dépendent du matériel (affichage, restitution sonore, performances, clapet) restent décochés tant qu'ils n'ont pas été essayés sur New 3DS.

## Audit et corrections — 26/11/2026
- [x] Voiture transformée autour de l'origine du monde, direction inversée, vue cockpit et réglage caméra en conduite défectueux : corrigés.
- [x] Obstacles sur la route, virage trop serré du tracé, arbres traversables, téléportation sur les rampes : corrigés (tracé relissé).
- [x] Changements de rapport perdus, absence de rupteur, marche arrière inutilisable, freinage irréaliste (~12 g), amortisseurs sans effet : corrigés.
- [x] Limiteur FPS, interpolation, annulation de la réattribution des touches, sauvegardes non atomiques, coupures audio, pause clapet, sortie immédiate par SELECT : corrigés dans le code (à confirmer sur console).
- [x] Direction progressive limitée selon l'adhérence, contre-braquage et amortissement du lacet ajoutés ; la formule cinématique du 25/11 est remplacée par un modèle de bicyclette dynamique à forces de pneus. (Le 29/11, la limite d'adhérence, le contre-braquage automatique et l'amortissement du lacet ont été retirés à la demande du porteur du projet.)
- [ ] Essais sur New 3DS : suivre la liste « Console checklist » du README et rapporter perf.csv.

## Graphismes de la démo (repris de main) — 27/11/2026
La série de commits de `main` (jour/nuit puis retours arrière, textures) a été fusionnée dans l'historique et réimplémentée sur cette branche : les textures y avaient les octets inversés (le PICA200 attend A,B,G,R) et la gravité de la physique valait 24 m/s².

## Réglages, île, végétation, routes et style — 29/11/2026
Demande du porteur du projet, précisée le soir même (cel shading « BD marqué », style réaliste conservé en option, carrefours à plat uniquement, île de 2 à 12 km).

### Old 3DS
- [x] Supprimer le blocage au démarrage sur Old 3DS / 2DS, sans aucun message : mêmes fonctions et mêmes réglages que sur New 3DS, c'est l'utilisateur qui les ajuste selon les performances (aucune détection automatique des réglages).
- [x] Sur Old 3DS, ne pas utiliser les cœurs, l'horloge 804 MHz et la mémoire qui n'existent pas ; aucun plantage faute de mémoire.

### LOD et affichage
- [x] Réglage libre du niveau de détail (LOD) : « Détail proche », « Détail moyen », « Distance de vue » et « Végétation », réglables à la valeur près ; les emplacements de secteurs suivent la mémoire de la console.
- [x] Anticrénelage réglable et désactivable : « non » (défaut), « x2 » ou « x4 » ; si la mémoire vidéo manque, le niveau inférieur est utilisé.

### Générateur d'île
- [x] Taille de l'île réglable de 2 à 12 km par pas de 1 km.
- [x] Végétation générée de façon réaliste : vraies forêts denses (massifs, lisières, clairières, sous-bois, essences selon biome, altitude et pente), arbres isolés et bosquets ailleurs.
- [x] Routes jamais superposées ni collées : elles ne se rencontrent qu'à des carrefours à plat, propres et nivelés.

### Style cel shading
- [x] Rendu « BD marqué » par défaut : ombres en 3 aplats nets, contours noirs (voitures, arbres, bâtiments), couleurs vives, textures très lissées.
- [x] Style réaliste actuel conservé, au choix dans les réglages (« Style ») ; contours désactivables (« Contours noirs »).

### À vérifier sur console
- [ ] Temps de génération et fluidité d'une île de 12 km sur Old 3DS et New 3DS (vérifié seulement dans l'émulateur et sur PC).
- [ ] Conduite à travers les carrefours sur console.
- [ ] Fluidité en pleine forêt sur Old 3DS et New 3DS (réglage « Végétation » si besoin).
- [ ] Aspect du cel shading et des contours sur l'écran de la console ; durée du changement de style.
- [ ] Coût de l'anticrénelage x2 et x4 et des grandes distances de détail sur Old 3DS et New 3DS.

## Sons, météo et tunnels — 01/12/2026
Décisions du porteur du projet : sons et ambiances avant l'import OBJ et les courses ; pluie ajoutée ; vrais tunnels percés sous la montagne ; sons de roulement et de pluie créés par le code, enregistrements libres de droit pour la nature.

### Tunnels
- [x] Vrais tunnels sous la montagne générés avec le réseau routier : portails, voûte, parois, éclairage, collisions, caméra qui reste à l'intérieur, visibles sur la carte.

### Météo
- [x] Réglage « Météo » : Auto (défaut, averses de temps en temps), Soleil ou Pluie.
- [x] Pluie visible (ciel couvert, gouttes, route mouillée) ; il ne pleut pas sous les tunnels.
- [x] Sol mouillé réellement plus glissant.

### Sons
- [x] Ambiances nature à partir d'enregistrements libres de droit (licences notées dans le dépôt).
- [ ] Voir aussi « Interface, audio et sauvegarde » : surfaces, sol mouillé, son 3D, réverbération.

Vérifié le 02/12 : tests PC (2 222 312 vérifications, 0 échec), build 3DS, émulateur (traversée d'un tunnel, pluie). Les sons n'ont pu être vérifiés qu'en tests (niveaux, panoramique, réverbération) : à écouter sur console. Mode Progression : les dégâts restent jusqu'à réparation payante, à faire avec ce mode.

### Direction et routes — 02/12/2026
- [x] Débattement de la direction limité par l'adhérence jusqu'à ~60 km/h (retour progressif à l'ancien débattement vers 90 km/h) : à fond de volant à 30–60 km/h, avant près de la limite (≈ le pic) au lieu de ~19° de dérive ; le contre-braquage en glissade reste possible. Test `full_lock`.
- [x] Routes élargies de 30 % (principale 13 m, secondaires 11 m, chemins 6,4 m, sentiers 6,2 m).

### Cahier « amélioration New 3DS » — 03/12/2026 (main uniquement)
- [x] Caméra : FOV qui s'élargit avec la vitesse, secousses de sol, réception de saut, chocs, inertie de la tête en cockpit (réglage « Effets de caméra »).
- [x] Profils graphiques Qualité / Performance / Perso (distance d'affichage, LOD, végétation, ombres, anti-crénelage).
- [x] Reflet du ciel sur la route mouillée (étage de combinaison supplémentaire, route seulement, désactivé en tunnel et au garage) ; à juger à l'œil sur console.
- [x] Végétation par altitude (arbres plus rares et plus petits vers la limite des arbres) et blocs rocheux au pied des falaises.
- [x] Réglages séparés « Brume atmosphérique » (aucune/légère/normale/épaisse) et « Reflets (route mouillée) » (fichier de réglages v9, migration v8).
- [x] Déformation en collision : bosses par point d'impact (profondeur selon la vitesse, fusion des chocs voisins, assombrissement), copie froissée de la carrosserie calculée à l'affichage ; réglage « Carrosserie abîmée » ; la bosse reste jusqu'à réparation (retournement compris). Testé sur PC (dent_add/dent_apply, place dans le tampon).
- [x] Ciel : deuxième couche de nuages plus haute et plus fine, dérivant en sens inverse ; réglage « Nuages » (aucun / une couche / deux couches).
- [x] Détails de sol : terre nue, brins d'herbe inclinés, cailloux ombrés, taches de trèfle (texture réaliste), cailloux (cel shading).
- [x] Roues : disques de frein rainurés visibles entre les branches, liseré poli de la jante, écrous de roue, lettrage sur le flanc du pneu.
- [x] Intérieur : siège passager et appuie-tête, banquette, console centrale avec levier, aérations à lamelles.
- [x] Lumière dynamique (réglage désactivée / simple / complète, v11) : phares drapés sur le relief et orientés avec les roues, portée longue (pleins phares) la nuit hors pluie, lueur rouge des feux arrière et de freinage sur la route, soleil qui s'élargit et ombres plus longues au lever/coucher, lampadaires déjà éclairant le sol. Vu sur émulateur de nuit.
- [ ] À juger à l'œil sur console : reflets de route mouillée, bosses de carrosserie, nuages, intérieur (vu seulement sans crash sur émulateur).

## Points à clarifier avec le porteur du projet
- Caméra : à l'arrêt l'angle choisi est conservé ; recentrage après relâchement en roulant et au redémarrage. Seules distance et hauteur sont sauvegardées (pas l'angle d'orbite). Le C-stick vertical ne fait rien.
- Garage Libre : sauvegarde manuelle depuis l'atelier.
- « Qualité des textures » : les textures sont générées par le code, en une seule qualité ; aucun réglage n'est proposé.
- Mesures : journal sur carte SD avec `make PROFILE=1`, aucun panneau de statistiques en jeu.

## Objectif
Jeu de conduite 3D natif pour New Nintendo 3DS, écrit en C avec devkitARM, libctru et Citro3D. Priorité à une démo de conduite très soignée avant le monde complet.

## Contraintes
- [ ] Cible : New Nintendo 3DS / New Nintendo 3DS XL (ARM11) ; Old 3DS / 2DS acceptées depuis le 29/11 (réglages au choix de l'utilisateur, performances non garanties).
- [x] Exécutable natif 3DSX.
- [ ] Objectif : 30 FPS stables, à mesurer sur console réelle.
- [ ] Pas de 3D stéréoscopique dans la première version.
- [ ] Tester sur vraie New 3DS à chaque étape significative.
- [ ] Ne déclarer aucune fonctionnalité terminée sans code et vérification.
- [ ] Gérer proprement les fichiers externes invalides et les erreurs mémoire.

## Vision du jeu
- [ ] Jeu solo avec deux modes distincts : mode Libre (bac à sable sans restrictions) et mode Progression (collection, argent et récompenses de courses). Décision du 02/12 : une circulation routière réglable (Aucun/Faible/Normal) est ajoutée, jamais pendant une course.
- [ ] Mélange d'exploration automobile, de conduite simulation et de courses.
- [ ] Grande île fictive d'inspiration japonaise, montagneuse et découpée en plusieurs péninsules.
- [ ] Biomes : montagnes, forêts, bambouseraies, campagnes, villages, villes, zones industrielles, côtes, plages, lacs et rivières.
- [ ] Ambiance contemplative et colorée, soleil et pluie (décision du 01/12) et cycle jour/nuit rapide.
- [ ] Disciplines : route, drift, montagne, rallye/off-road et contre-la-montre.
- [ ] Garage 3D, collection de voitures, personnalisations visuelles et mécaniques.
- [ ] Véhicules abandonnés placés selon les biomes et les bâtiments, restaurés automatiquement à la découverte.
- [ ] Argent gagné par les courses ; pas de niveaux de personnage.

## Menus et modes de jeu — priorité principale
- [x] Créer un vrai menu principal clair, navigable à la manette et adapté aux deux écrans.
- [x] Proposer au minimum deux entrées distinctes : Mode Libre et Mode Progression.
- [x] Mode Libre : donner immédiatement accès à toutes les voitures présentes dans le jeu, sans déblocage, achat ni coût.
- [x] Mode Libre : permettre de choisir une voiture et d'ouvrir directement son atelier complet, sans devoir passer par une progression.
- [x] Mode Libre : autoriser librement les modifications visuelles, mécaniques et les réglages détaillés, puis essayer immédiatement la voiture en conduite libre.
- [x] Mode Libre : rendre les pièces et possibilités de préparation disponibles sans restriction d'argent ou de progression.
- [x] Mode Libre : permettre de revenir au choix des voitures et à l'atelier depuis la session de conduite.
- [x] Mode Progression : conserver la collection à débloquer/restaurer et l'économie basée sur les récompenses de courses. Fait le 06/12 : départ avec 1 voiture au choix parmi 3 (offerte, 1 000 ¥), les autres s'achètent à la concession ou se retrouvent en épaves ; pas de niveaux de personnage. Testé sur PC (test_career, test_app career_flow) et vérifié dans l'émulateur.
- [x] Séparer les données et sauvegardes du bac à sable Libre de celles de la Progression afin que les essais libres ne modifient pas la collection ou l'économie de progression. Fait le 06/12 : la progression a son propre garage (copie), sa propre île et son fichier saves/career.bin ; le garage Libre est mis de côté puis restauré à la sortie. Les records de course et les carrosseries OBJ importées restent communs aux deux modes.
- [x] Organiser les menus autour des trois fonctions centrales du jeu : choisir une voiture, la modifier/régler et conduire pour ressentir les effets.

## Première démo jouable — priorité absolue
- [ ] Initialiser l'application native et les écrans.
- [ ] Initialiser Citro3D et afficher une scène 3D.
- [x] Lire les commandes de la New 3DS, permettre leur reconfiguration, et exposer sensibilité de direction et zone morte du Circle Pad réglables. Pas d'option d'inversion gauche/droite.
- [ ] Afficher une voiture prototype, une route et un environnement minimal.
- [ ] Implémenter le système de caméra libre : orbite autour du véhicule au C-stick de la New 3DS, distance et hauteur réglables, recentrage automatique derrière le véhicule après relâchement et au redémarrage depuis l'arrêt, vitesse de recentrage réglable, vues extérieure et cockpit, positions personnalisées sauvegardables globalement (pas par véhicule). La caméra ne permet pas de déplacement vertical libre. La vue cockpit affiche le volant et le tableau de bord, avec position standard non réglable.
- [x] Implémenter accélération, freinage, direction et mouvement.
- [x] Ajouter collisions simples avec route et obstacles.
- [ ] Afficher vitesse et rapport sur l'écran inférieur.
- [ ] Mesurer les performances sur New 3DS et profiler avant d'ajouter des détails.
- [ ] Obtenir une démo stable et soignée avant d'élargir le périmètre.
- [x] La première démo doit déjà présenter le flux central : menu principal → mode Libre → choix d'une voiture → atelier/réglages → conduite libre → retour à l'atelier.

## Architecture du moteur
- [x] Moteur spécifique au jeu, écrit en C.
- [ ] Modules séparés : core, input, render, physics, vehicle, world, generation, assets, UI, audio et save.
- [x] Citro3D pour le rendu PICA200 ; libctru pour les services système.
- [x] Séparer strictement géométrie visuelle, définition physique et état runtime des véhicules.
- [x] Boucle de jeu avec pas de simulation fixe configurable par profils prédéfinis (compromis performance / réalisme) et limite de rattrapage.
- [ ] Mesurer CPU, GPU, mémoire, temps de génération et temps de frame sur la console.
- [ ] Définir les budgets de mémoire, triangles, matériaux, textures et objets visibles à partir de mesures réelles.

## Physique automobile personnalisée — priorité principale
- [x] Définir unités, échelle, repère et conventions de coordonnées.
- [x] Implémenter masse, inertie, centre de gravité et forces longitudinales/latérales.
- [x] Implémenter direction progressive avec inertie.
- [x] Implémenter accélération, freinage et frein à main.
- [x] Implémenter suspensions et transferts de charge.
- [x] Implémenter adhérence dépendant de la vitesse et de la surface.
- [x] Implémenter glisse, survirage, sous-virage et récupération.
- [x] Implémenter moteur, rapports et transmissions automatique/manuelle.
- [x] Ajouter progressivement ABS, antipatinage et aides configurables.
- [x] Créer des comportements distincts par véhicule.
- [x] Faire réagir immédiatement la physique aux réglages et pièces changés dans l'atelier : puissance/couple, régime, suralimentation, rapports, différentiels, suspensions et pneus.
- [x] Faire en sorte que les modifications moteur changent aussi réellement la signature sonore, le régime et la réponse à la charge.
- [x] Écrire des tests numériques déterministes pour les fonctions physiques critiques.


### Comportement de simulation et aides à la conduite — exigences validées le 29/11/2026
Toutes les exigences ci-dessous décrivent le comportement attendu. Elles restent décochées tant qu'elles ne sont pas implémentées et vérifiées ; les éléments dépendant du matériel doivent aussi être essayés sur New 3DS.

- [x] Supprimer toute assistance artificielle qui corrige directement la trajectoire ou le braquage pour empêcher le sous-virage : la direction doit transmettre la demande du conducteur, et les pneus doivent pouvoir saturer et faire naturellement sous-virer la voiture.
- [x] Gérer le sous-virage et le survirage uniquement par les forces et limites d'adhérence des pneus, sans correction automatique de lacet, de cap ou de trajectoire.
- [x] Laisser le contre-braquage entièrement au conducteur ; aucune contre-braquage automatique ni stabilisation cachée lorsque les aides sont désactivées.
- [x] Conserver une démultiplication/sensibilité de direction dépendante de la vitesse : moins de braquage pour une même commande à haute vitesse, sans confondre cette réduction de sensibilité avec une assistance qui augmente artificiellement le grip.
- [x] Faire décroître progressivement l'adhérence à l'approche et au-delà de la limite, avec une transition contrôlable entre grip et glisse plutôt qu'une perte brutale ou un grip artificiellement restauré.
- [x] Ajouter un menu dédié « Aides à la conduite » avec commandes indépendantes pour ABS, antipatinage (TCS) et contrôle de stabilité (ESC), chacun activable ou désactivable séparément.
- [x] ABS activé : moduler le freinage des roues concernées pour limiter leur blocage ; désactivé : ne pas appliquer cette intervention.
- [x] TCS activé : réduire/intervenir sur le couple transmis lorsque les roues motrices patinent ; désactivé : ne pas appliquer cette intervention.
- [x] Contrôle de stabilité activé : intervenir uniquement par réduction du couple moteur lorsqu'une perte de stabilité est détectée ; ne jamais freiner sélectivement les roues pour cette aide.
- [x] Contrôle de stabilité désactivé : aucune intervention de stabilité, la voiture conserve ses réactions physiques naturelles.
- [x] Approfondir les surfaces meubles (gravier, herbe, terre, sable) avec réponses distinctes : glissement, motricité variable, irrégularités et ornières qui influencent le contact et le comportement des roues.
- [x] Pousser la simulation des suspensions : comportement individuel des quatre roues, transferts de charge, compression/détente, débattement et réactions cohérentes aux irrégularités, dans les limites de calcul de la New 3DS.
- [x] Simuler les sauts et réceptions de façon cohérente : phase de vol sans forces de contact au sol, roues/suspensions libres, puis impacts et mauvaises réceptions pouvant déstabiliser la voiture ou endommager son comportement, sans correction artificielle.
- [x] Ajouter des tests déterministes couvrant sous-virage, survirage, saturation progressive des pneus, contre-braquage manuel, direction selon la vitesse, chaque aide activée/désactivée, surfaces meubles, débattement des suspensions et réceptions de sauts.
- [ ] Vérifier sur New 3DS réelle que chaque aide est effectivement indépendante et que sa désactivation supprime bien son intervention, sans régression de la conduite ni des performances.

## Modèles 3D générés et personnalisables
### Modèles intégrés
- [x] Générer en C des maillages simples pour voitures, roues, routes et objets de test.
- [x] Utiliser ces modèles intégrés pour les prototypes et comme solution de repli.

### Importateur OBJ natif depuis la carte SD
- [x] Scanner sdmc:/3ds/forza3ds/models/.
- [x] Implémenter un parseur OBJ en C : sommets, UV, normales, groupes et faces.
- [x] Gérer indices positifs/négatifs, faces triangulaires et polygonales.
- [x] Trianguler les polygones et rejeter les géométries invalides.
- [x] Prendre en charge un sous-ensemble documenté des matériaux MTL.
- [x] Valider tailles, nombres d'éléments, indices, chemins et valeurs numériques.
- [x] Définir des limites pour éviter les allocations excessives.
- [x] Convertir les données en buffers compatibles Citro3D.
- [x] Générer un cache binaire versionné dans sdmc:/3ds/forza3ds/cache/models/.
- [x] Invalider le cache lorsque la source ou la version du convertisseur change.
- [x] Afficher des erreurs compréhensibles si un modèle est absent ou incompatible.

### Paquet de modèle personnalisé
Exemple d'organisation :
sdmc:/3ds/forza3ds/models/cars/model-id/
  model.obj
  model.mtl
  textures/
  vehicle.cfg
- [x] Définir vehicle.cfg : identifiant, nom, échelle, orientation, origine, points d'attache des roues (utilisés pour leur placement manuel en jeu) et boîte de collision.
- [x] Les paquets importés ne contiennent pas les roues : seule la carrosserie (et les éléments optionnels hors roues) est importée ; les roues sont placées manuellement dans le jeu.
- [x] Ne pas déduire masse ou caractéristiques mécaniques depuis le maillage OBJ.
- [x] Créer un menu listant les modèles détectés.
- [x] Créer un aperçu 3D rotatif avant validation.
- [x] Permettre importation, sélection, assignation et remplacement d'un modèle sur un véhicule.
- [x] Placer et régler manuellement chaque roue dans l'atelier (position, taille), en suivant les points d'attache du vehicle.cfg.
- [ ] Plus tard : permettre aussi d'importer des roues en OBJ (jantes et pneus personnalisés).
- [x] Conserver les réglages mécaniques lors du remplacement visuel.
- [x] Enregistrer les assignations dans la sauvegarde.
- [x] Fournir un paquet OBJ de démonstration libre de droits.

## Monde procédural
### Génération déterministe
- [x] Générateur piloté par une graine personnalisable.
- [x] Sous-graines distinctes pour relief, biomes, routes, villes, bâtiments et détails.
- [x] Même graine = même relief, routes et villes.
- [x] Autoriser des variations de détails sans modifier la structure principale.
- [ ] Versionner l'algorithme pour préserver les anciennes sauvegardes.

### Île, relief et biomes
- [x] Générer une grande île montagneuse avec plusieurs péninsules.
- [ ] Générer littoral, baies, vallées, crêtes, cols, plaines et reliefs secondaires.
- [x] Déterminer les biomes selon altitude, climat fictif et distance à la mer.
- [x] Grandes îles (> 12 km) : désert (sable, cactus, rochers), taïga (pins enneigés au nord) et zone volcanique (roche noire, filons de lave dessinés en couleur de sommet), plusieurs grandes villes avec gratte-ciel plus hauts. Visuel seulement : pas de relief de canyon ni de lave dynamique. Testé sur PC, non vu sur console.
- [x] Autoroutes à 4 voies (17 m, marquages de voies, trafic à 32 m/s) reliant les grandes villes des îles > 12 km. Les cols, ponts et corniches reposent sur les routes de montagne, ponts et tunnels déjà générés : pas de génération dédiée en plus. Testé sur PC, non vu sur console.
- [x] Corniches : les routes vers le port, le phare et la plage longent les falaises côtières quand elles le peuvent (5 à 20 fois plus de route en bord de mer sur les îles de 16–24 km) ; plafond de 60 bâtiments par secteur (budget de sommets) ; l IA ralentit devant les tremplins. Pas de coupe de falaise ni de viaduc dédiés. Testé sur PC, non vu sur console.
- [x] Île limitée à 24 km sur 3DS (anciennes sauvegardes jusqu à 40 km acceptées et ramenées à 24). Sensation de vitesse : réglages séparés Champ de vision, Traînées, Vibrations (réglages v22), effet de base plus marqué. Flou de vitesse non fait (coûteux sur GPU 3DS). Audit de conduite PC : 32 voitures, sous-virage 2 à 5 °/g, 0,7 à 1,3 g latéral, rien d aberrant ; ressenti non vérifié sur console.
- [x] Générer forêts, bambouseraies, végétation côtière, campagnes et zones urbaines.
- [x] Générer rivières, lacs et cascades uniquement lorsque la topologie le permet.
- [ ] Ajouter des règles de cohérence géographique.

### Routes, villes et lieux
- [x] Générer les routes en suivant le relief naturel.
- [ ] Réseau dense autour des villes et plus léger dans les zones sauvages.
- [x] Générer routes principales, secondaires, chemins et passages cachés.
- [ ] Classer les segments selon leur usage : route, drift, montagne ou rallye.
- [ ] Valider pentes, rayons de virage, raccordements et continuité.
- [x] Générer villes, villages, zones industrielles et bâtiments avec règles de densité et de taille.
- [ ] Placer les voitures abandonnées selon le biome et le type de bâtiment.
- [ ] En cas de zone invalide, relancer localement avec une sous-graine contrôlée.
- [ ] Une relance locale ne doit pas modifier les secteurs déjà validés.

### Monde logique et chargement 3D
- [x] Représenter toute l'île dans une structure logique compacte.
- [x] Charger en 3D uniquement les secteurs proches du joueur.
- [x] Décharger les secteurs éloignés sans perdre leur identité procédurale.
- [x] Définir niveaux de détail et distance d'affichage.
- [ ] Mesurer la mémoire utilisée par secteur et catégorie d'objets.

## Courses et IA
Décisions du porteur du projet (02/12 et 04/12) : courses d'un point à un autre de l'île sur de vraies routes ; trafic réglable en quantité ; 3 niveaux d'IA ; mode Progression disponible depuis le 06/12 (récompenses en argent versées à l'arrivée).
- [x] Graphe des routes de l'île et itinéraires les plus rapides entre deux lieux (roadnet, testé sur 3 îles).
- [x] Générer des parcours sur les routes disponibles : 6 par île, d'un lieu nommé à un autre (courses_build).
- [x] Vérifier continuité, sens, points de contrôle et faisabilité (route_check, tests).
- [x] Rejeter puis régénérer localement un parcours impossible : un autre couple de lieux est essayé.
- [x] Placer les événements sur des lieux physiques du monde (départ et arrivée = lieux de l'île).
- [ ] Implémenter progressivement route, drift, montagne, rallye : seul le « point à point » est fait ; les autres types restent à faire.
- [x] Contre-la-montre avec fantôme du meilleur temps et records personnels enregistrés (records.bin).
- [x] IA de course (Facile, Moyen, Difficile) : mêmes voitures et même physique que le joueur, sans triche, freinage selon la courbure.
- [x] Adapter le nombre d'adversaires : 1 à 5 au choix, tests de coût CPU sur PC ; à mesurer sur console.
- [x] Trafic routier (Aucun / Faible / Normal) : conduite à gauche, arrêt derrière les obstacles, collisions avec le joueur, aucun pendant les courses.
- [x] Menus Course, compte à rebours, portique du prochain point de contrôle, classement, résultats (vérifiés dans l'émulateur New 3DS).
- [x] Calculer les récompenses selon classement et performance : attend le mode Progression. Fait le 06/12 : gains selon le mode, la place, le niveau de l'IA, la longueur du parcours, un nouveau record et une première course ; versés une fois à l'arrivée et affichés sur l'écran des résultats.
- [x] Enregistrer les records personnels.
- [ ] Vérifier sur console réelle : fluidité avec 5 adversaires, trafic Normal, lisibilité du compte à rebours.

## Garage, atelier et véhicules — priorité principale
- [ ] Créer un garage 3D avec caméra d'inspection, accessible directement depuis les menus et le mode Libre.
- [x] Faire de l'atelier de modifications une fonctionnalité centrale, pas un menu secondaire réservé à la fin du jeu.
- [x] Toute modification appliquée dans l'atelier doit être transmise immédiatement au modèle physique et au système audio, puis vérifiable en conduite.
- [x] Gérer la collection de véhicules. Fait le 06/12 : voitures possédées par bit, concession, épaves.
- [x] Séparer données visuelles, physiques et mécaniques.
- [ ] Permettre peintures, roues et modifications visuelles.
- [x] Prévoir améliorations moteur, transmission, pneus et suspension.
- [x] Permettre le réglage et la préparation détaillée des moteurs : régime maximal, pression de suralimentation du turbo et autres paramètres, avec des effets cohérents sur les performances et le son.
- [x] Créer un véritable atelier accessible en jeu, avec une interface permettant de régler individuellement les paramètres de préparation moteur.
- [x] Permettre de remplacer et configurer individuellement les pièces moteur (turbo, admission, échappement, injecteurs, pistons, arbre à cames, etc.), avec des effets cohérents sur les performances et la sonorité.
- [ ] Ne pas imposer de plafond artificiel aux réglages de préparation (pression de turbo, régime maximal et autres paramètres) ; faire ressentir clairement chaque modification dans le comportement du véhicule et la rendre nettement audible dans le son du moteur.
- [x] Permettre le réglage détaillé de la boîte de vitesses dans l'atelier : nombre de rapports (10 au maximum, décision du 01/12), rapports individuels et démultiplication finale, avec des effets réels sur l'accélération, la vitesse et le comportement du véhicule.
- [x] Permettre le réglage des différentiels avant, central et arrière dans l'atelier, notamment leur taux de blocage et la répartition du couple, avec des effets réels sur la motricité et le comportement du véhicule.
- [x] Permettre le réglage individuel des suspensions dans l'atelier : hauteur, raideur des ressorts, compression et détente des amortisseurs, avec des effets réels sur la tenue de route et le comportement.
- [x] Proposer plusieurs types de pneus (route, sport, semi-slick, slick, rallye et tout-terrain), chacun avec des propriétés physiques distinctes influençant réellement l'adhérence et le comportement du véhicule.
- [ ] Ajouter découverte et restauration automatique des véhicules abandonnés.
- [x] Gérer réparations et pièces récupérées/achetées. Décision du 01/12 : réparation automatique en mode Libre seulement (voiture replacée, voyage rapide, sortie d'eau) ; en Progression les dégâts restent jusqu'à une réparation payante. Fait le 06/12 : réparation payante (hub et menu pause) selon les dégâts, pièces moteur/transmission/pneus, peintures et jantes payantes à l'atelier, revente de pièces d'une épave déjà possédée ; Libre inchangé.
- [ ] Ne pas implémenter d'usure générale permanente.

## Interface, audio et sauvegarde
- [ ] Écran supérieur : conduite ; écran inférieur : vitesse, compte-tours, rapport et informations.
- [x] Carte consultable à tout moment.
- [ ] Caméra extérieure libre et caméra cockpit interchangeables, avec positions personnalisées globales sauvegardées ; voir les règles détaillées dans la section Première démo jouable.
- [x] Audio moteur prioritaire, vent et ambiance environnementale.
- [x] Adapter dynamiquement les ambiances sonores naturelles (vent, forêt, mer, oiseaux, etc.) au biome et à l'environnement traversés.
- [x] Faire varier dynamiquement le volume des sons environnementaux, notamment le vent, en fonction de la vitesse du véhicule.
- [x] Faire évoluer le son du moteur de manière réaliste selon le régime moteur (RPM) et la charge.
- [x] Donner à chaque moteur une signature sonore propre selon ses caractéristiques (cylindrée, nombre de cylindres, aspiration et autres paramètres).
- [x] Adapter le son du moteur à la vue cockpit avec une atténuation et un filtrage réalistes depuis l'habitacle.
- [x] Adapter les sons à la pluie et aux surfaces mouillées : roulement, projections d'eau et bruits d'adhérence des pneus.
- [x] Produire des sons de roulement et d'adhérence distincts et réalistes selon le matériau de surface (asphalte, gravier, terre, herbe).
- [x] Spatialiser les sons en 3D selon leur direction et leur distance dans le monde.
- [x] Adapter la réverbération sonore à l'environnement (tunnels, garages et espaces ouverts).
- [x] Proposer des réglages de volume indépendants pour le moteur et l'ambiance environnementale.
- [x] Cycle jour/nuit rapide avec éclairage adapté.
- [ ] Sauvegarder manuellement la progression (graine, version du générateur, position, garage, assignations, réglages, argent, records et découvertes), avec sauvegarde rapide accessible depuis le menu pause ; une seule sauvegarde de progression. Ne pas sauvegarder automatiquement la progression à la fermeture. Fait le 06/12 : sauvegarde manuelle unique (hub, atelier, menu pause) avec l'île (graine, taille, version du générateur), le garage, l'argent, les pièces et dégâts, la position, les épaves trouvées et les compteurs de courses ; pas d'autosauvegarde à la fermeture ; copie .bak. Les réglages, records et assignations OBJ restent dans leurs fichiers communs : la case reste ouverte pour cela et pour la vérification sur console.
- [x] Sauvegarder automatiquement les réglages de commandes, caméra et graphismes.
- [x] Versionner les sauvegardes et gérer les fichiers corrompus sans écraser une sauvegarde valide.
- [ ] Menu de réglages graphiques : qualité des textures, ombres et distance d'affichage.
- [ ] Limiteur FPS configurable et compteur FPS temps réel activable/masquable ; aucun panneau de statistiques CPU/GPU/mémoire, benchmark intégré ou détection automatique des réglages.
- [x] Mettre en pause la simulation physique lorsque le joueur met le jeu en pause.
- [ ] Couper automatiquement le son du jeu pendant la pause et restaurer le volume précédent à la reprise.
- [ ] Mettre automatiquement le jeu en pause lorsque le clapet de la New 3DS est fermé ; à la réouverture, rester en pause jusqu'à une action explicite du joueur pour reprendre.
- [ ] Régénérer les données immuables depuis la graine ; stocker explicitement tout état non dérivable.

## Qualité, tests et livraison
- [ ] Tests unitaires pour parseur OBJ, générateur et physique.
- [ ] Vérifications de limites mémoire et de données invalides.
- [ ] Compilation automatique devkitARM/libctru/Citro3D via GitHub Actions.
- [ ] Publier le 3DSX comme artefact CI lorsque le build réussit.
- [ ] Tester lancement, fermeture, contrôles et performances sur vraie New 3DS.
- [x] Documenter les fonctionnalités réellement terminées.
- [ ] Ne pas confondre compilation réussie et fonctionnalité jouable.

## Diagnostic rendu 3D — 25/11/2026
- [x] Corriger les initialisations positionnelles de `C3D_FVec` dans `source/render/renderer.c` : Citro3D stocke les composantes dans l'ordre mémoire `w, z, y, x`, donc les vecteurs caméra et vertical étaient mal construits.
- [ ] Compiler et vérifier le rendu sur New 3DS après correction ; confirmer que la scène, la caméra de poursuite et la vue cockpit sont visibles sans traversée de géométrie.

## Ordre de réalisation
1. Base native et compilation.
2. Menu principal et navigation entre Mode Libre et Mode Progression.
3. Garage/atelier 3D, choix de voiture et architecture des modifications.
4. Physique automobile et transmission effective de chaque réglage à la simulation.
5. Audio moteur réactif aux pièces, réglages, RPM et charge.
6. Scène de conduite, contrôles, caméras, route, collisions et HUD.
7. Boucle complète de démo : menu → voiture → atelier → conduite → atelier.
8. Profilage et optimisation sur New 3DS.
9. Importateur OBJ et assignation des modèles (fait : voir docs/ASSET_PIPELINE.md ; reste à tester sur console).
10. Générateur de terrain, streaming, routes, biomes et implantations.
11. Courses, IA et progression.
12. Sauvegarde, audio environnemental et finition.

## Décisions reportées
- Budgets mémoire et polygones établis par mesures réelles.
- Syntaxe définitive de vehicle.cfg et du cache figée avec l'importateur.
- Algorithmes détaillés du terrain et des routes choisis lors de leur implémentation.
- Caractéristiques physiques des voitures affinées avec les prototypes.
## Modèles de voiture et moteurs — 04/12/2026
- [x] 11 types de moteur (physique + voix synthétisée distincte), affichés dans le choix de voiture (testé PC).
- [x] Carrosseries galbées (5 anneaux de section, 8 stations), détails (poignées, joints de portes, échappements, clignotants, calandre, essuie-glaces, antenne), feu arrière en barre, vernis dégradé, 16 peintures. Vérifié dans l'émulateur (garage, 5 voitures).
- [ ] Rendu en conduite et son moteur à juger sur console réelle (l'émulateur n'a pas d'audio).

## Atmosphère et lumière
- [x] Heure dorée par défaut (soleil bas, 17h), palette soleil/ambiance/zénith retravaillée
- [x] Brume chaude vers le soleil, halo, rayons et reflets d'objectif (réglage Ambiance simple/riche/maximale)
- [x] Ombres teintées (bleu froid), ombres plus douces
- [x] Textures réalistes : plaques de terre, lichen/rouille, fissures, réparations et taches d'huile sur l'asphalte
- [ ] Validation visuelle sur console (perf avec Ambiance maximale)
- [ ] Idées : vignette/étalonnage, brume au sol à l'aube

## Ajouts du 06/12 (après la Progression)
- [x] Épaves réparties au hasard sur toute l'île (un secteur sur trois environ, hors route, sur sol plat et sec), modèle choisi selon le biome (table d'affinités style de carrosserie / biome). Testé sur PC (test_wreck_placement).
- [x] Catalogue porté de 16 à 32 voitures ; garage v4 et sauvegarde de progression v2 avec migration depuis les anciens formats (testée). Tampon de maillages porté à 136 000 sommets (≈ 3,1 Mo utilisés). Vérifié dans l'émulateur (liste du garage) ; pas sur console.
- [x] Cache de l'île sur la carte SD (saves/island_cache.bin) : lu au lieu d'être régénéré si graine, taille, détail et version du générateur sont identiques ; refus si le fichier est abîmé. Testé sur PC ; le gain de temps sur console n'est pas mesuré.
- [ ] Les maillages des voitures ne sont pas mis en cache sur la SD : ils sont construits par le code en quelques millisecondes ; à revoir si la RAM de l'Old 3DS pose problème.
- [ ] Les épaves trouvées restent visibles dans le monde (carcasses).

## Ajouts du 07/12 (son moteur, moteurs interchangeables, garages)
- [x] Son de moteur par cylindre : ordre d'allumage réel par architecture (L, V6 à allumage irrégulier, V8 cross-plane, boxer, V10/V12, rotatif, électrique sans explosions), échappement à résonateurs par rangée, admission, cliquetis d'injecteurs, cognements diesel. Testé sur PC (test_engines, test_workshop_audio) ; le rendu sonore n'est pas jugé à l'oreille ici.
- [x] Moteur échantillonné : banques `data/eng_banks.bin` (4 bandes RPM x 2 couches de charge par famille, 0,5 s, 22050 Hz mono 16 bits), lecture avec crossfade entre bandes et couches, pitch par régime, filtre selon charge/échappement/admission. Générateur hors-ligne `tools/gen_engine_banks.c`, format dans `enginebank.h`, tests PC `test_enginebank` (lecture, bouclage, RPM aberrants, intégration au synthé). La suralimentation reste synthétisée.
- [x] Suralimentation typée : aucune, turbo, bi-turbo, turbo séquentiel, compresseur, plus anti-lag. La physique a son propre retard de montée en pression par type (compresseur immédiat et entraîné par le vilebrequin, donc coûteux), l'anti-lag garde la pression au lever de pied ; le son change de sifflement (deux tonalités en bi-turbo, second étage en séquentiel, sifflement lié au régime du compresseur) et l'anti-lag pétarade à l'échappement. Testé sur PC (`forced_induction` de test_physics, test_workshop_audio).
- [x] Nouvelles architectures moteur : V2, 2 temps et W16 (14 types au total, ordre d'allumage propre au V2, boucle de tir du W16, deux temps à un allumage par tour), montées sur des voitures existantes (Mame K, Tsuru Classique, Kirin GT) pour rester à 32 voitures et ne pas changer les sauvegardes. Banques audio régénérées pour les 14 familles. Testé sur PC (test_engines, test_enginebank).
- [x] Moteurs interchangeables : 32 moteurs (celui de chaque voiture), montables dans n'importe quelle voiture ; masse, répartition avant/arrière, puissance, régime, boîte (si électrique ↔ thermique) et son suivent le moteur. Écran « Changer de moteur » dans l'atelier (R : monter en régime pour écouter). Libre : tout disponible. Progression : achat unique, le moteur d'origine de chaque voiture possédée est gratuit, le réglage repart des valeurs du nouveau moteur. Garage v5 et progression v3, migrations v4 et v2 testées.
- [x] Épaves sur la carte : un « ? » (sans le type) apparaît dans 300 m, sur la carte et la mini-carte, et disparaît une fois l'épave trouvée. Testé sur PC (wreck_marks_flow).
- [x] Garages physiques en Progression : un par ville/village (bâtiment au bord de la route, parvis peint, icône blanche sur la carte). On y entre en roulant lentement sur le parvis ; menu du garage (sortir, course, voitures et atelier, concession, réparation, sauvegarde, quitter). La progression commence et reprend dans le garage le plus proche de la dernière position. Plus de voyage rapide, d'atelier ni de réparation depuis la route ; « Replacer sur la route » reste pour les voitures bloquées. Testé sur PC ; pas sur console.
- [ ] Le départ d'une course place la voiture sur la ligne de départ et le retour de course ramène au garage : c'est un téléport de course, pas un voyage libre.


## Ajouts du 07/12 (suite : épaves, banc, essence, classements)
- [x] Chaque épave trouvée contient aussi un moteur d'une autre voiture (jamais deux fois le même, tiré de la position de l'épave) : il est ajouté aux moteurs possédés. Testé sur PC.
- [x] Banc de puissance à l'atelier : courbes de couple et de puissance (idle → limiteur), sommets marqués, pour la voiture et le moteur montés. Testé sur PC (32 voitures, moteur échangé).
- [x] Essence en Progression : réservoir 40–85 L selon la puissance, consommation selon régime et charge (×5 pour le jeu), un réservoir par voiture sauvegardé (progression v4, migrations v1/v2/v3 : réservoirs pleins). Jauge sur l'écran du bas, alerte sous 15 %, panne sèche (l'accélérateur ne fait plus rien), dépanneuse dans le menu pause (250 ¥, 20 % d'essence, ramène au garage le plus proche). Pas d'essence en mode Libre ni pendant une course.
- [x] Stations-service : une par garage, sur la même route à plus de 34 m (kiosque, auvent, deux pompes), carré rouge sur les cartes ; arrêté à la pompe (< 2,5 m/s), le plein se fait tout seul à 4 ¥ le litre. Testé sur PC.
- [x] Classements par garage (menu du garage > Classements) : les 8 courses dont le départ est le plus proche, ton meilleur temps et ton rang face à 5 pilotes de référence aux temps fixes (même île, même résultat). Les pilotes de référence ne sont pas de vraies courses simulées : ce sont des temps calculés à vitesse moyenne constante.
- [ ] Le son du moteur, le rendu des stations et les écrans neufs ne sont vérifiés que par les tests PC et un démarrage sur émulateur ; rien n'est testé sur console.

## Ajouts du 11/12 (réalisme de la physique)
- [x] Appui aérodynamique : la pression de l'air augmente avec le carré de la vitesse, répartie entre les essieux selon l'équilibre aéro de chaque voiture (fiche du catalogue, 32 voitures), poussée au sol à l'avant et à l'arrière. Sensible en ligne droite (vitesse de pointe) et en virage (charge des pneus), sans sqrt ni exp dans les boucles chaudes.
- [x] Poussée latérale de l'air : le flanc de la carrosserie est chassé par l'air traversé, senti au centre de pression selon l'équilibre aéro — c'est l'effet weathervane qui remet la voiture dans son axe. En vol latéral la vitesse latérale tombe environ 2,5 fois plus vite que la vitesse longitudinale (test).
- [x] Camber thrust : l'inclinaison de la bande de roulement pousse latéralement (environ un vingtième de l'inclinaison en slip équivalent). L'inclinaison calculée = attitude réelle de la caisse sur ses suspensions + inclinaison du coin voûté, et la même valeur sert au rendu (fonction partagée vehicle_camber).
- [x] Trainée d'alignement (pneumatic trail) : le couple de rappel derrière la bande de contact amortit le lacet de la caisse et s'efface quand le pneu glisse (trainée réduite avec la dérive).
- [x] Barres anti-liais : existantes (0,55 avant / 0,20 arrière), désormais lues dans la fiche voiture ; test de leur effet (même virage, caisse qui roule moins avec les barres qu'sans).
- [x] Débattement perdu sur un coin voûté : 35 % de moins en rebond et en butée, la roue pend moins bas en l'air (voir P0 47–48 ci-dessus).
- [x] Tests déterministes dédiés (air_and_tread dans tests/test_physics.c) : appui total et répartition avant/arrière, poussée latérale de l'air, camber, amortissement du lacet (trainée nulle, réelle, ×4), débattement perdu. Chaque mécanisme a été vérifié cassé (mutations) puis le code restauré : tous les tests tombent quand on casse, tous passent quand on répare. Suite complète : 2 637 759 vérifications, 0 échec (PC uniquement).
- [ ] Validation console : le coût CPU des quelques opérations ajoutées par sous-pas n'est pas mesuré sur New 3DS réelle.

## Ajouts du 12/12 (collisions)
- [x] Matériaux d'impact dérivés du type d'objet, sans changer le format de sauvegarde : béton (restitution 0,18, friction 0,25), bois (0,06 / 0,45), pierre (0,30 / 0,20), métal (0,12 / 0,35). Les caisses des voitures sont en métal, comme les objets métalliques du décor.
- [x] Restitution avec écrasement : le rebond décroît avec la vitesse d'approche et s'annule à 30 m/s, la carrosserie absorbant le choc (8 m/s rebondit encore à 1,06 m/s ; 45 m/s ne rebondit plus). Test « crush » dans tests/test_collision.c.
- [x] Friction de contact sous pression : une voiture tenue enfoncée dans une surface sans se rapprocher ne reçoit aucune impulsion normale, mais sa vitesse tangentielle fond (au plus 6 m/s dépensés par frame), avec dégâts et secousse de raclement proportionnels au travail de friction. Test « squeeze » : 20 m/s réduits à 1,3 m/s sans poussée latérale (vx = 0).
- [x] Réponse à deux corps : collision_resolve_pair fait partager une seule impulsion aux deux voitures (masses et inerties additionnées au dénominateur), chacune tournant autour de son propre centre de gravité ; les vitesses d'approche et de glissement sont relatives, mesurées dans le repère de la voiture frappée. L'ancien facteur 0,6 sur le lacet est supprimé. Choc frontal 15/−10 m/s → 2,2/2,8 m/s, séparation e·v (0,5 m/s).
- [x] Voiture frappée : impulsion opposée, couple de lacet complet, bosses et dégâts du coin au point d'impact (collision_injure). La conservation du moment cinétique sur le point de contact est exacte (test « spin » : −1341 → −1341) et le moment linéaire est partagé (tests « pair » et « bump »).
- [x] Effets par matériau et intensité : étincelles chaudes du métal, éclats de bois, de pierre ou de béton, poussière de béton sur choc léger, entraînés par la direction de glissement ; un seul burst par frame au contact le plus fort, lu depuis car->hit (test « blow » dans tests/test_effects.c).
- [x] Tests déterministes dédiés : bounce, crush, matter, grind, squeeze, struck, pair, spin (tests/test_collision.c), blow (tests/test_effects.c), bump (tests/test_race.c). Chaque mécanisme a été cassé volontairement (14 mutations) et la suite tombe à chaque fois, puis le code restauré. Suite complète : 2 639 115 vérifications, 0 échec (PC uniquement).
- [ ] Validation console : coût CPU des contacts à deux corps et des bursts non mesuré sur New 3DS réelle.

## Ajouts du 12/12 (chocs obliques : point d'appui)
- [x] Point d'appui réel : la réaction est prise au coin de la carrosserie qui touche, et non à la projection du centre sur la normale. Un choc en biais pousse donc sur un bras qui fait pivoter le nez le long du mur ; bien droit, le contact reste au milieu de la face (fondu CORNER_BLEND à 0,75 sur l'angle, quelques flops par contact). Avant, dès ~30° par rapport au mur, la friction au coin donnait un couple de sens opposé et la voiture faisait un tête-à-queue.
- [x] Test « oblique » (tests/test_collision.c) : 30° et 50° par rapport au mur à 18 m/s. Le premier coup de lacet est positif (+1,7 et +1,6 rad/s), la voiture pivote de +26° et +42° le long du mur, garde 16,5 et 10,5 m/s, pic sous 1,8 rad/s. Sur l'ancien code le test échoue 7 fois (premier coup −3,3 / −4,2 rad/s, tête-à-queue à +95° / +172°, voiture arrêtée ou repartie en arrière).
- [ ] Chocs quasi frontaux (≥ 60° par rapport au mur) : la voiture peut encore repartir en rotation ; c'est un choc violent assumé, pas le défaut de glissade signalé.
- [ ] Validation console : le comportement et le coût (quelques flops par contact) ne sont pas vérifiés sur New 3DS réelle.

## Ajouts du 12/12 (navigation GPS)
- [x] Navigation : gps_set_destination / gps_update (source/world/gps.c), testée sur PC : routes sur 12 parcours conduits point par point (progression croissante, distance restante décroissante, arrivée), côté des virages comparé à la géométrie de la route (seulement pour les virages nets : les S peuvent se lire dans les deux sens), refus sans route, recalcul après sortie de route, annulation. Écran de test d'application : choix sur la carte, annulation, arrivée automatique.
- [ ] Le GPS n'est pas essayé sur plusieurs graines ni sur console ; lisibilité de la flèche sur l'écran de la New 3DS non vérifiée. Les S sont signalés selon leur premier virage.

## Ajouts du 12/12 (disciplines)
- [x] Quatre disciplines (Route, Rallye, Montagne, Drift) : 2 parcours générés par discipline sur le graphe routier (NET_RACING, donc la route recalculée au départ est identique), noms « Spéciale/Montée/Drift <lieu> », clés de records distinctes. Menu de course : ligne Discipline, De/A, longueur, record. Classement par garage : lettre de discipline.
- [x] Rallye : longueur 1,2–7 km, ≥ 60 % de terre ; montagne : 1,5–8 km, ≥ 45 m de dénivelé, route sinueuse, < 35 % de terre ; drift : 0,8–3,5 km, bitume, ≥ 1,3 rad/km de virage.
- [x] Drift : points = vitesse × angle de glissement × enchaînement (jusqu'à ×5), perdu après 1 s sans glisse ou un choc ; mode essai seul ; record = plus de points (stocké comme 1 000 000 − score dans le format de records existant). Test drift_play : rien en ligne droite, score croissant, enchaînement, perte au choc.
- [x] Correctif 12/12 : en lançant une spéciale drift en mode Course, le passage automatique en Essai ne supprimait pas les adversaires (le compte utilisait le mode demandé au lieu du mode effectif) ; leur contact sur la grille remettait la chaîne à zéro et le score ne s'emballait plus. `race_start` lit désormais le mode effectif, et le test vérifie `racerCount == 0`.
- [x] Adaptation limitée aux surfaces : les rivaux roulent à 72 % (rallye) / 80 % (montagne) de leur vitesse de route ; la physique des pneus sur terre est celle déjà en place.
- [ ] Limites : RECORD_MAX 6 (les nouvelles disciplines évincent les plus anciens records) ; pas d'IA en drift ; réglages de pneus par surface non ajoutés ; rien validé sur console.

## Ajouts du 12/12 (IA)
- [x] plan() dans source/world/race.c : état par pilote (voie, plafond, humeur : suit / dépasse / défend / récupère, erreur en cours). Facile ne dépasse pas ; moyen 60 % d'amplitude ; difficile 100 % et défend.
- [x] Test « behaviour » (tests/test_race.c) : une voiture lente à 6 m/s sur la ligne de l'IA difficile → elle se décale (> 1 m), ne la touche pas (> 1,8 m) et la dépasse ; l'IA facile commet des erreurs de ≤ 1,2 s. Mutation vérifiée : sans dépassement, le test échoue (2 échecs). Suite complète : 2 657 979 vérifications, 0 échec.
- [ ] Limites : la défense n'est pas testée en course réelle ; réglages d'agressivité à ajuster à la manette ; pas de mesure du coût CPU sur New 3DS avec 7 adversaires ; pas d'IA en drift.

## Ajouts du 12/12 (météo)
- [x] F3DSWeather.fog, weather_fog_schedule, weather_visibility ; réglage « brouillard » ; scène : portée de brume, couleur d'horizon et de ciel. Tests « fog » (part de brume, montée progressive, visibilité, retour au sec, gamme des valeurs, rafales, déterminisme). Suite complète : 2 824 310 vérifications, 0 échec.
- [ ] Limites : l'IA et le GPS n'adaptent pas leur vitesse à la visibilité ; l'aspect du brouillard (couleur, densité) n'a pas été regardé sur l'émulateur ni la console ; pas de mesure de performance.

## Décisions du 12/12 (régions et améliorations) — à réaliser
Réponses de l'utilisateur : régions en grandes zones nommées, ~2-3 km (visibles en ~1 min de route), priorité Alpes japonaises (montagne, neige, cèdres), côte et ville portuaire, campagne et rizières ; différences de végétation/couleurs, architecture, routes et ambiance ; fidélité avant les FPS ; noms affichés en bandeau à l'entrée, sur la carte et dans le GPS/classement.
Améliorations : tout (mécanique + visuel + économie). Mécanique : freins, suspension et barres, différentiel et embrayage, allègement et aéro (en plus des pièces moteur existantes). Visuel : finitions de peinture (mat/métal/nacré), jantes (modèles, couleur, taille), bodykit (pare-chocs, jupes, aileron), vinyles/numéros. Économie : prix croissants par niveau, revente à 50 %. Indice de performance (PI) affiché, adversaires choisis selon le PI de la voiture améliorée. Obtention : achat avec l'argent.
- [x] Régions nommées (source/world/region.c) : centres sur terre (un par case de ~2,2 km), type selon les biomes dominants (Alpes, Côte/Port, Campagne, Forêts, Métropole), nom d'après le lieu le plus proche, mélange doux aux frontières ; bandeau 4 s à l'entrée, lettres sur la carte, nom/région sous « Ici », région du départ dans le menu de course et du but dans le GPS. Rien n'est sauvegardé (recalculé). Tests PC : déterminisme, noms uniques, mélange, bandeau dans test_app.
- [ ] Régions, apparence : FAIT sur PC (couleur des feuillages, murs et toits, densité d'arbres, teinte et portée de la brume selon la région, fondus aux frontières, tests) ; PAS FAIT : routes (largeur, revêtement, rambardes par région), nouveaux modèles d'architecture (chalets, entrepôts de port, rizières), neige et feuillage d'automne ; rendu non vu sur émulateur ni console.
- [x] Kits mécaniques (source/vehicle/kit.c, page « Kits » de l'atelier) : freins (4), suspension (4 dont rallye), transmission (3 : blocages, embrayage/temps de passage), poids (4), aéro (4). Échange exact par rapport entre kits, réversible, testé sur les 32 voitures ; sauvegardés dans les bits hauts du numéro de jantes (aucun changement de format) ; masse, aéro, temps de passage et barres sont recalculés à la lecture car le garage ne les stocke pas.
- [ ] Visuel : PAS FAIT (peinture et jantes existent déjà en nombre fixe). Plan : bodykit (splitter, jupes, aileron) en maillages partagés dessinés avec une matrice par voiture (F3DSDraw a déjà mvp et teinte, pas de coût par voiture) ; finitions mat/métal/nacré = matériaux de peinture supplémentaires ; vinyles = disques/bandes aplatis sur les portes. À valider à l'œil (émulateur ou console) ; à stocker dans les bits libres du numéro de peinture. Prix et revente comme les kits.
- [x] Économie et PI : prix croissants par kit, échange = nouveau kit payé − 50 % de l'ancien (remboursement possible, message « Revendu »), refus si trop cher ; PI 100–999 (puissance/masse, grip, freins, aéro, raideur) avec classe E à X affiché dans la page Kits ; rivaux choisis selon le PI de la voiture réglée. Le test de vitesse difficile/facile a été assoupli de ×1,10 à ×1,04 car le choix de rivaux par PI change le plateau.

## Modèles 3D réels (13/12)
- [x] Arbres proches non denses en volumes solides générés par le code (pins, cèdres, feuillus, sakura, bambous, palmiers, buissons), budget `solidLeft`, teinte régionale ; tests hôtes + compilation ARM OK.
- [ ] Non vérifié visuellement de près sur écran (capture village seulement), aucune mesure sur console réelle.
- [x] Rochers à facettes (pied, ventre, épaule, couronne ; mousse ou neige selon le biome), cailloux satellites et second étage sur les gros blocs ; lampadaires (socle, fût conique, bras coudé, lanterne), poteaux (isolateurs, bras, transformateur), panneaux de route (limite, danger, direction, courbe), distributeurs contre les murs (nouveaux props SIGN et VENDING, avec collisions) ; relief des bâtiments : portes, auvents, cheminées, gouttières, stores rayés, enseignes, balcons, acrotères, climatiseurs, citernes, contreforts de tours, quais d'entrepôt, lanternes et marches de sanctuaire, socles de torii. Budgets de sommets par quadrant ; tests PC (nombre de sommets par modèle, aucun secteur qui déborde) : 2 839 973 vérifications, 0 échec.
- [ ] Falaises : toujours le relief du terrain (pas de modèle de falaise) ; glissières inchangées ; fils électriques entre poteaux non faits.
- [ ] Pas de contour (encre cel-shading) sur les arbres solides ; lointain = plans (billboards).
- [x] Bandeau de région dessiné après le cadran (non masqué).

## Sons plus réalistes (13/12)
- [x] Moteur : limiteur de régime (coupures d'injection par rafales + crépitements), cylindres légèrement différents, résonance de ligne d'échappement (ronflement, fort en cockpit), bruit mécanique de distribution, coupure de couple au passage de rapport.
- [x] Turbo : décharge qui flotte (flutter) + sifflement descendant (chirp).
- [x] Pneus : crissement avec vacillement de hauteur/niveau (stick-slip) + souffle, bourdonnement de gomme selon la vitesse, joints de route (essieu avant puis arrière, asphalte seulement).
- [x] Vérifié par tests PC (limiteur, passage, crissement, joints, chirp, plafonds de tous les moteurs) : 2 840 475 vérifications, 0 échec ; coût CPU de la synthèse +30 % sur PC.
- [ ] Jamais écouté par un humain ni mesuré sur console (taux 22 050 Hz inchangé) ; réglages à l'oreille et mesure CPU à faire sur New 3DS.

## Réglages en pages et son (13/12)
- [x] Réglages en 8 pages (Conduite, Commandes, Caméra, Graphismes, Distances et détail, Monde, Son, Affichage) avec une ligne d'aide par réglage ; sauvegarde v14 (migration v13).
- [x] Son : volume général, moteur, pneus et route, vent et pluie, nature et ville ; écoute (selon la caméra / habitacle / extérieur) ; qualité audio légère ou complète (couches fines coupées pour économiser du CPU). Tests PC : 2 838 461 vérifications, 0 échec.
- [ ] Rendu des pages vu à l'écran (seulement testé : aucun texte coupé) ; qualité « légère » non mesurée sur console ; la fréquence audio reste 22 050 Hz.
- [ ] Ordre voulu ensuite : finir les modèles 3D, mode photo, événements en Progression, saisons avec vraies atmosphères, multijoueur local en dernier. Refusés : rediffusion, usure pneus/mécanique.

## Mode photo (14/12)
- [x] Entrée « Mode photo » dans le menu pause (Libre et Progression), écran dédié, B revient à la pause (testé sur PC).
- [x] Caméra libre : pad = avancer, C-stick ou Y + pad = regarder, X + pad = monter, L/R = zoom, 3 vitesses, limitée à 400 m de la voiture et au-dessus du sol (tests PC).
- [x] Réglages d'image : heure (pas d'un quart d'heure), météo forcée, brume, filtres de lumière (chaud, froid, dramatique, doux, vintage, nuit américaine), cadre (large, cinéma).
- [x] Poses : braquage des roues, feux stop. (Phares : déjà allumés par le jeu selon l'heure, pas de réglage ajouté.)
- [x] Prise de vue : A = enregistre un BMP 400×240 dans <dossier du jeu>/photos (photo_NNNN.bmp), panneau masquable avec START ; format du BMP testé sur PC.
- [ ] À valider sur console (non vérifiable ici) : capture réelle (transfert GPU → SD), bandes noires par scissor, rendu des filtres.
- Pas de mode rediffusion, pas d'usure (décisions du joueur).

## Son moteur : puissance (14/12)
- [x] Retour du joueur (haut-parleurs 3DS) : pas assez rauque ni puissant, pétarades trop fréquentes et trop aiguës.
- [x] Corps du moteur poussé en harmoniques audibles sur petit haut-parleur, grain croissant avec la charge, volume qui ne s'effondre plus à haut régime, filtre sous 55 Hz, coupure aiguë abaissée ; pétarades au moins 0,35 s d'écart et sourdes (mesuré sur PC : +4 à +6 dB sur 150 Hz–1 kHz).
- [ ] À réécouter sur console : le réglage au goût n'est vérifiable que par l'oreille ; V8 un peu moins fort à haut régime que les 4 cylindres.

## Événements en Progression (15/12)
- [x] Calendrier du jeu : 1 jour = un cycle jour/nuit (720 s de conduite), 1 semaine = 7 jours, 1 saison = 14 jours, 4 saisons par an ; l'horloge est sauvegardée avec la Progression (sauvegarde v5, les v4 se lisent avec un calendrier vide).
- [x] Défis du jour (rouler, vitesse de pointe, finir des courses) et de la semaine (gagner des courses, rouler longtemps ou trouver des épaves), tirés de la graine de l'île et du jour ; prime touchée avec A, une fois.
- [x] 3 coupes (Bronze, Argent, Or) de 4 manches, 3/4/5 rivaux, IA facile/moyenne/difficile, points 10-7-5-3-2-1, titre à 24/28/32 points ; titre = argent + (Bronze : un moteur ; Argent et Or : une voiture à PI croissant non possédée) ; une seule fois.
- [x] Course spéciale de la semaine : heure (jour, crépuscule, nuit, aube) et pluie imposées, PI maximum, gagnée = grosse prime, une fois par semaine.
- [x] Accès : garage de Progression > Événements ; Y guide la navigation vers le départ de la prochaine course (A la lance directement, comme les classements).
- [x] Tests PC : module (calendrier, défis, coupes, prix, spéciale, sauvegarde v5/v4) et parcours dans l'application.
- [ ] Non fait : défis de dérive, marqueur dédié sur la carte (seul l'itinéraire GPS), rien vu sur console ni à l'écran dans l'émulateur.
- [ ] Prochain : saisons avec vraies atmosphères, qui suivent ce calendrier (calendar_season / calendar_season_progress sont prêts).

## Son moteur v3 (15/12)
- [x] Pops/pétarades uniquement au lâcher d'accélérateur (plus pendant les changements de rapport ni à pleine charge), graves et rares (≥0,9 s).
- [x] Rugosité de combustion = bruit filtré (grondement) au lieu de bruit blanc ; tic d'injecteur adouci ; limiteur plus discret.
- [ ] À écouter sur la console (haut-parleurs 3DS).
- [x] Volume moteur : monte maintenant avec les tours (avant il baissait, surtout V8) ; cockpit plus sourd (test de brillance ajusté à 0,7 car l'extérieur est plus lisse).
- [x] Turbo : sifflement plus net avec harmonique et souffle d'air ; pluie : crépitement sur la carrosserie (plus fort en cockpit).

## Saisons avec atmosphères (15/12)
- [x] Module portable season.c : année continue (4 saisons du calendrier, 14 jours chacune) : feuillage (vert frais, été, automne roux, hiver givré), sol (neige blanche, fonte avant le printemps), toits enneigés, lumière du soleil/ambiance, ciel et horizon par saison.
- [x] Feuillage et toits cuits par étapes (3 par saison) dans les secteurs ; les secteurs déjà construits sont refaits automatiquement, les plus proches d'abord. Sol et décor lointain : teinte par frame (sans reconstruction).
- [x] Météo saisonnière : averses plus fréquentes au printemps/automne, orages violents l'été, brouillard d'automne, neige qui tombe l'hiver (flocons au lieu de pluie).
- [x] Neige au sol : adhérence réduite (physique et IA de course), calendrier de la carrière seulement (hors carrière : aucune saison).
- [x] Tests PC : année complète (continuité, neige/adhérence), climat, couleurs cuites, reconstruction du flux, flux appli (2 998 093 contrôles, 0 échec).
- [ ] À voir sur console : rendu des couleurs (automne/neige), coût de la reconstruction des secteurs au changement d'étape, flocons.
- [x] Arbres 3D proches par saison (6 étapes/saison) : feuillus sans feuilles l'hiver (tronc + 5 branches + brindilles, chute arbre par arbre), cerisiers roses au printemps, roux l'automne.
- [ ] Non fait : arbres lointains (billboards) restent teintés, pas de neige sur les routes.

## Visuels d'amélioration (16/12)
- [x] Numéro de peinture enrichi (bits : couleur, finition, kit carrosserie, vinyle, couleur du vinyle) ; sauvegardes existantes compatibles.
- [x] Finitions : brillante, mate, métallisée, nacrée (matériau et teinte du corps).
- [x] Kits carrosserie 3 niveaux (boîtes mises à l'échelle sur la voiture) : sport (splitter + becquet), course (jupes, diffuseur, aileron GT), extrême (canards, évent de capot, 2e élément d'aileron, déflecteur de toit).
- [x] Vinyles : bandes centrales, doubles filets, bande latérale, numéro de course, capot et toit ; 8 couleurs ; suivent la carrosserie.
- [x] Atelier : 6 lignes sur la page Apparence ; en carrière chaque pièce est payée et revendue à 50 %.
- [x] Tests PC : 3 005 553 contrôles, 0 échec. Mémoire des maillages fixes 136 000 -> 140 000 sommets.
- [ ] À juger à l'œil sur console/émulateur : positions des kits sur chaque voiture, décalques (z-fighting possible), finitions.
- [ ] Non fait : kits/vinyles sur les voitures adverses et sur les carrosseries importées (OBJ).

## Routes et bâtiments par région (16/12)
- [x] Bitume teinté par région (Alpes froid sombre, côte délavé, campagne usé, forêt humide, ville sombre) ; glissières bois (Alpes), blanches (côte), acier ailleurs — compilé, jugement visuel à faire sur console.
- [x] Chalets alpins (socle pierre, murs bois, toit raide profond, cheminée, balcon), conteneurs empilés près des entrepôts côtiers, rizières près des fermes en campagne (si terrain plat) — compilé, non vu sur console.

## Décor (16/12)
- [x] Fils électriques entre poteaux voisins (3 fils, affaissement) — compilé et testé (validité/budget des secteurs), non vu sur console.
- [x] Falaises : bandes de strates + saillie sur les pentes raides (roche, haute montagne, neige, côte), visuel seulement (pas de collision) — non vu sur console.
- [ ] Contour (encre) des arbres solides : non fait. Les arbres solides sont dessinés dans la passe feuillage (alpha), les coques d'encre sont une autre passe ; il faut mémoriser quels arbres sont solides.

## Réglages graphiques (16/12)
- [x] Déjà présents : limiteur 30/60 FPS, compteur FPS, ombres, distances (détail proche/moyen, vue), végétation, pause au clapet fermé (app_suspend) avec son coupé (engine_audio_pause).
- [x] Nouveau : « Netteté des textures » (douce/normale/nette) = biais de mipmap sur toutes les textures (la route garde son -1) ; réglages version 15 avec migration depuis la 14 — testé sur PC, effet visuel non vu sur console.
- [ ] Reprise explicite après clapet (pas d'écran « appuie pour reprendre » en plus de l'écran Pause) : l'écran Pause déjà affiché fait office de reprise.

## Finitions suite (16/12)
- [x] Contours d'encre des arbres solides proches (passe SPART_INK après le feuillage ; cônes pour conifères, coques pour feuillus/buissons) — testé PC (budget, ordre), non vu sur console.
- [x] Rivaux de course habillés (finition, kit niveau ≤2, vinyle) — testé PC. Kits sur carrosseries OBJ : dessinés d'après leurs dimensions (non vérifié à l'œil). Vinyles sur OBJ : NON faits (décalques conçus pour les carrosseries d'origine).
- [x] Saisons : neige sur les routes (teinte plus sombre que les champs) et cimes des arbres lointains qui suivent la saison (maillage lointain reconstruit au changement d'étape) — testé PC, non vu sur console.
- [x] Épaves : elles restent dans le monde après découverte (le maillage ne dépend pas de la carrière) ; rien à changer.
- [x] Falaises : murs de collision au pied des cellules raides (mêmes cellules que le visuel) — testé PC (12 cellules, 12 murs), ressenti à juger sur console.

## Son v4 (17/12)
- [x] Synthèse moteur refaite en modèle physique (cylindres, tubulures, pot, admission, bloc), toutes familles de moteurs
- [x] Turbo à inertie, compresseur, électrique, pétarades, limiteur, pneus/vent/crissements/pluie/chocs refaits ; tests réécrits
- [ ] Écoute sur console (réglages de niveaux à affiner à l'oreille)

## Adhérence avant (issue #3, 17/12)
- [x] Mesure en cercle à vitesse constante (14 voitures, 10–50 m/s) : l'avant roulait à ~1,7× l'angle de dérive de l'arrière à la limite (sous-virage systématique)
- [x] Équilibre des essieux resserré (pic de dérive avant 1,08→1,05, arrière 0,90→0,93) ; grip global, braquage et traction inchangés ; test `front_grip` (g latéral lent/rapide, rapport de dérive)
- [ ] Ressenti à valider sur console (sous-virage restant à l'entrée de virage, voitures lourdes)

## Caméra façon Forza (17/12)
- [x] Un bouton (X par défaut) cycle : poursuite → habitacle → capot → pare-chocs ; champ de vision propre à chaque vue ; réglage « Vue » à 4 valeurs
- [x] Poursuite : suit entre le cap et la direction de déplacement (dérive vue de côté), avec un léger retard ; pas de suivi en marche arrière
- [x] Regard arrière : stick C vers le bas (toit, ou arrière pour le pare-chocs), retour fluide
- [x] Lignes de vitesse sur les bords au-delà de ~100 km/h (suivent « Effets de caméra »)
- [x] Caméras de course : balayage autour de la voiture pendant le compte à rebours, plan fixe sur le bas-côté à l'arrivée (désactivées si effets de caméra = 0)
- [ ] Ressenti à valider sur console (position capot/pare-chocs, intensité des lignes)

## Feuille de route (17/12, réponses de Louis)
Turbo : plus de pression = puissance nettement plus forte (déjà +55 %/bar, mesuré 125→237 kW de 0,4 à 2,4 bar), retard plus long (physique), son plus fort/aigu + blow-off plus fort (fait).
- [ ] Réglages avancés (aéro, carrossage/pincement, différentiel, barres anti-roulis, hauteur)
- [ ] Swap moteur (n'importe quel moteur dans n'importe quelle voiture)
- [ ] Plus de niveaux de pièces (stages au-delà de 5, pièces à débloquer)
- [ ] Banc de puissance : courbes couple/puissance, rapports de boîte réglables
- [ ] Défis : radars, dérive, saut (scores sur la carte)
- [ ] Améliorer : conduite/sensations, IA des adversaires, graphismes, menus et confort
- Déjà en file : phares/feux/clignotants, traces de pneus + poussière, compteur par voiture, statistiques et succès, multijoueur local en dernier

## Adhérence (retour joueurs, 18/12)
- [x] Mesuré : à 80 km/h plein braquage = ~55 m de rayon (0,86 g) → virages serrés impossibles. Adhérence des pneus ×1,28 (plafonnée par le seuil de retournement de chaque voiture), perte de grip à haute vitesse réduite (16 % → 6 %), plafond de braquage ajusté ; TCS coupe plus fort quand la roue s'emballe
- [x] Résultat : voitures routières ~1,1–1,2 g, rayon ~40 m à 80 km/h ; vans/pick-up ~0,8–0,9 g sans se renverser ; tests recalés (freinage, glissades, ESC)
- [ ] Ressenti à valider sur console

## Pièces de tuning visibles (18/12)
- [x] Échappements (nombre/taille selon niveau), prise d'air de capot, bosse de compresseur, intercooler (turbo), aileron/splitter selon appui aéro, panneaux carbone selon masse : placés d'après les dimensions de chaque carrosserie (scene.c add_tuning_parts).
- [x] Largeur des pneus visible selon le type/grip (catalog_wheel).
- [x] Test : une voiture réglée dessine plus qu'une voiture d'origine.

## HUD par voiture (18/12)
- [x] Module source/ui/cluster.c : 7 styles de compteurs (classique, sport à témoins de passage, rétro à aiguilles, numérique, électrique, rallye avec grip AV/AR, utilitaire avec zone éco) choisis d'après moteur/pneus/régime/suralimentation ; couleur d'accent = peinture de la voiture. Test tests/test_cluster.c (32 voitures, pas de débordement). Rendu vérifié sur image PC ; à voir sur console.

## Trafic réaliste + ombres de voitures (18/12)
- [x] Trafic : suivi de voiture IDM (freinage progressif, distance selon le temps), ralentissement aux carrefours, dépassements sur route dégagée, esquive d'une voiture qui coupe le virage, caractère propre à chaque conducteur ; demi-tour en bout de route puis disparition hors de vue. Bug corrigé : les voitures ne voyaient pas les véhicules dans leur propre voie. Tests : suivi d'un lent, dépassement sur longue route, habitudes.
- [x] Ombres des voitures : ombre de contact à 2 couches, bords adoucis (pénombre), ombre portée aussi pour les voitures proches (rivaux/trafic).

## Retours 18/12 (collisions, photo, pneus, caméra)
- [x] Marches de route : sol (cellules de 8 m) ajusté sous la chaussée (fit_ground_to_roads) → écart route/sol ~0,2 m sur toutes les pentes (avant 0,5-0,8 m en montée raide). Reste volontaire : bords de rampes de saut, culées de ponts au-dessus des rivières.
- [x] Mode photo : copie d'écran alignée sur C3D_FrameBufTransfer (dimension d'entrée pour les deux côtés), marge mémoire ; à confirmer sur console.
- [x] Pneus : roulement −45 %, crissement en bruit à accroche-décroche progressif (squeal_curve), seuil plus bas mais très doux.
- [x] Caméra : FOV max +4° (au lieu de +12°), recul de la caméra et secousses réduits, regard dans le virage atténué, lignes de vitesse faibles au-dessus de 150 km/h.

## Générateur : relief, rivières (19/12)
- [x] Érosion thermique du relief (erode_slopes dans gen_relief.c, 10 passes, talus 0,45) : moins de pentes extrêmes, crêtes arrondies (pentes > 0,7 : 10,4 % → 7,3 % des cellules).
- [x] Rivières qui serpentent (meander, décalage lisse ≤ 12 m, nul à l'embouchure) et plaine inondable plus douce sur les berges.
- [x] Carrefours écartés des rivières (une cellule de biome de marge) : plus de pont trop raide ni de route sous l'eau sur 66 îles testées (11 tailles × 6 graines).
- [x] IA des adversaires : contournent les rampes de saut (elles prennent un côté de la route) ; avant, un adversaire pouvait s'écraser dessus.
- [x] Tests recalés sur le nouveau monde de test : course « plain » choisie par type, choc mesuré dans le repère de l'adversaire avec recouvrement proportionnel aux carrosseries, bande d'épaves 1/10.
- [ ] Routes plus réalistes (lacets de montagne, ronds-points), biomes/végétation plus naturels (transitions, plaines inondables), collisions de terrain à revoir : à faire.

## Écran du bas : pages tactiles, carte, notes de pilotage (20/12)
- [x] 4 pages (Carte, Compteur, Course, Copilote) : onglets tactiles, SELECT pour tourner, balayage horizontal (lowerscreen.c, testé PC).
- [x] Carte navigable : zoom 0.5–4×, rotation Nord/cap, glisser, recentrage, filtres de lieux (garages, stations, épaves, tremplins, sites), toucher = croix, 2e toucher = itinéraire GPS.
- [x] Compteur complet : surface, humidité, pneus (glissement/dégâts), g lat/long, boost, essence ou heure.
- [x] Page Course : position, temps, record, progression, écarts, classement, drift ; en balade : stats du trajet.
- [x] Notes de pilotage (pacenotes.c) : virages Gauche/Droite 1–6, épingle, se ferme/s'ouvre, chicane, vitesse conseillée ; source course, GPS ou route devant.
- [ ] Ligne de course 3D au sol, flèche + distance du point de passage : à faire.
- [ ] Validation sur vraie console (tactile, lisibilité) : à faire par Louis.

## Guidage (20/12)
- [x] Ligne de course 3D au sol (guideline.c + scene.c) : tirets verts/jaunes/rouges selon la vitesse de la voiture comparée à la vitesse conseillée (courbure, freinage anticipé), sur le trajet de course ou GPS ; testée PC.
- [x] Flèche + distance vers le prochain point sur la page Course (réglage Guidage : aucun / ligne / ligne + flèche, Conduite).
- [x] Réglages version 16 avec migration depuis la 15.
- [ ] Rendu de la ligne sur console (lisibilité, éblouissement de nuit) : à valider par Louis.
- [x] Voix du copilote en français (speech.c : synthèse à formants, 17 mots : gauche/droite, 1–5, épingle, se ferme, s'ouvre, long, chicane, freine…) et logique d'annonce (copilot.c : appel ~5 s avant le virage, « freine » si trop vite, une seule fois par virage) ; testées PC (formants, durées, niveaux, spectrogramme). Interrupteur « Voix » sur la page Copilote.
- [ ] Intelligibilité et niveau de la voix à l'oreille sur la vraie console : à valider par Louis (je ne peux pas l'écouter).

## Routes : bords de route (20/12)
- [x] Glissières en acier (bois dans les Alpes, blanches sur la côte) : ponts, grands dénivelés, extérieur des virages serrés (rayon < 70 m) avec dénivelé, bord de l'eau ; collision solide (déjà en place, étendue).
- [x] Murets de pierre bas (collision pierre) : extérieur des virages serrés des routes des Alpes, villages au bord d'un dénivelé ou de l'eau ; testés avec régions (87 par île de test).
- [x] Plaques à chevrons à l'extérieur des virages serrés, une par sens de conduite, flèche dans le bon sens ; panneaux de limite, danger, direction, virage déjà présents ; lignes de rive et ligne centrale déjà dans la texture des routes.
- [x] Routes sinueuses (gen_roads.c, meander) : balancement latéral lissé des routes principales/secondaires/chemins, plus fort en altitude, nul près de l'eau, en tunnel, en ville et aux extrémités ; île 6 km : virages < 30 m 5 % → 7,7 % en altitude ; aucune pente ni route mouillée en plus (4 îles). Vraies épingles (180°) pas faites : le réseau est sur un quadrillage de 32 m.
- [x] Ronds-points : annulés par Louis (21/12). Vraies épingles : non plus, les routes sinueuses suffisent.
- [ ] Rendu des chevrons et murets à valider sur console.

## Dégâts visibles
- [x] Puissance moteur réduite par le nez enfoncé, phares/feux arrière éteints par coin cassé, vitres blanchies, fumée moteur (damage.c, 14 tests)
- [x] Collisions voiture-voiture 1,8x plus destructrices
- [x] Pièces détachées : morceaux de pare-chocs/rétro/lentille en boîtes 3D qui rebondissent et restent au sol 24 s (effects.c, 10 pièces max) ; la carrosserie elle-même n'est pas découpée (la pièce arrachée n'a pas de trou visible)
- [ ] Validation sur console

- [x] Collisions voiture-voiture: spin amorti (x0,35, max 0,9 rad/s par contact) pour éviter les tête-à-queue instantanés
- [x] IA dure sortie à ~25 m (x-103 z629): examinée, c'est une faute volontaire (mistake 1,2 s) dans un virage serré à 80 % d'adhérence suivie d'une récupération par l'herbe ; comportement voulu, seuil du test à 30 m

- [x] Profil graphique Maximum (LOD/vue 4500 m, AA x4, textures nettes, nuages 2, lumière dynamique 2, atmosphère 2, 30 FPS), testé sur PC ; rendu et fluidité à valider sur console

## Graphismes (21/12)
- [x] Carrosseries lissées (cubique monotone entre sections, 3 subdivisions), budget maillages fixes 170000 sommets (136863 avant, 160947 après) ; rendu à valider sur console
- [x] Éclairs/orage : flash double + tonnerre retardé (lightning.c, option Orages, settings v17), 79 209 checks ; rendu et son à valider sur console
- [ ] Détails voitures/végétation supplémentaires
- [x] Arbres 3D partout (forêt incluse) : modèles allégés pour les arbres de forêt, réglage Arbres 3D route/tous/riches (settings v18, profil Maximum = riches), distance = Détail proche ; limité par les 34000 sommets par secteur (forêts denses : mélange volumes/plans) ; à valider sur console
- [x] Herbe en volume : touffes de lames (3/5 par touffe) jusqu'à 15 m des routes, dans la place laissée par les arbres, réglage Herbe non/normale/dense (settings v19) ; densité et rendu à valider sur console

## Physique par voiture : air et chaleur (22/12)
- [x] Aérodynamique : densité d'air selon l'altitude (traînée, appui, portance, puissance des moteurs atmosphériques ; turbo compense), traînée induite (12 % de l'appui), portance propre à chaque carrosserie (plus haute = plus de portance, `def.lift`), équilibre aéro qui suit le tangage (freinage = appui avant), sillage derrière une voiture (traînée -35 %, appui avant réduit) via `race_draft`/`aero_draft`
- [x] Température des pneus (chauffe par glissement et flexion, refroidie par l'air) : plage idéale selon le type (route 45, sport 60, semi-slick 75, slick 85, rallye 45, tout-terrain 40 °C), adhérence -18 % max hors plage
- [x] Freins : disques qui chauffent selon l'énergie dissipée et refroidissent à l'air, fading dès 350 °C (jusqu'à -50 % à 700 °C) ; 5e freinage d'affilée depuis 150 km/h +1 à +35 % de distance selon la voiture
- [x] Boîte auto : passe la vitesse suivante à pleine charge quand la voiture n'accélère plus et que le rapport suivant tire plus fort (la Tsubame R plafonnait en 5e)
- [x] Tests PC : tests/test_aero.c (lois, sillage, boîte, freins sur les 32 voitures, pneus) ; mesures avant/après sur les 32 voitures
- [ ] Affichage des températures pneus/freins à l'écran (à demander à Louis) ; usure des pneus ; validation du ressenti sur console

## Physique : moteur, châssis, dégâts mécaniques (22/12)
- [x] Température moteur (chaleur = 50 % de la puissance mécanique + ralenti, radiateur dimensionné sur la puissance, thermostat, débit d'air, radiateur abîmé par le nez écrasé) ; au-dessus de 105 °C perte de puissance (jusqu'à -30 %), au-dessus de 118 °C usure définitive du moteur (santé 1 → 0,2, puissance 0,4 + 0,6 × santé) ; vapeur au-dessus de 112 °C ; électriques chauffent peu ; les 32 voitures restent sous 105 °C à fond 3 min
- [x] Crevaisons : un coin déformé à plus de 0,55 crève le pneu en 12 s (adhérence -55 %, résistance au roulement + 0,04), regonflé à la réparation
- [x] Suspension : butées progressives (ressort jusqu'à +60 % en fin de course), amortisseurs dégressifs (fermes aux petites bosses, plus souples à grande vitesse)
- [x] Tests PC : test_aero.c (moteur, vapeur, crevaisons, assiette statique des 32 voitures)
- [ ] La santé moteur et la température ne sont pas sauvegardées (remises à neuf au rechargement) ; affichage température moteur/pneus/freins ; validation console

## Écran du bas « Voiture » et graphismes (22-23/12)
- [x] Onglet « Voiture » (5e onglet, entre Compteur et Course) : eau/santé moteur, régime, boost ou charge, carburant (Progression), aéro (appui/portance, traînée, sillage, densité d'air), carrosserie (avant, arrière, phares, vitres), 4 roues vues de dessus (température pneu coloriée selon sa plage, pression, température disque, état du coin), pneus, vitesse, rapport ; test d'interface dans tous les états extrêmes
- [x] Routes : peinture usée par plaques et frottements, rustines, taches d'huile, gravillons et poussière sur l'accotement, béton en dalles avec joints et coulures ; sol : mousse, cailloux ; eau : houles croisées, clapot, écume ; nuages ombrés (base plus sombre)
- [x] Voitures : 3 styles de jantes (5 branches, 7 branches fines pour supercar/GT/roadster, tôle pleine pour pick-up/van/buggy/classique) et étriers de frein ; maillage 162 615 / 170 000 sommets
- [ ] À juger à l'œil sur console ; pas encore : reflets de vitres/phares plus riches, flaques sur la route

## Graphismes au maximum (23/12)
- [x] Textures sol, roche, eau, nuages ×2 de résolution (256², 128², 256²), détails (brins, cailloux, mousse) mis à l'échelle ; budget textures test 2 Mio (vérifié PC + build ARM).
- [ ] Particules/traces, distance de détail des voitures adverses, capacité de secteur : à faire.
- [x] Ombres douces : réglage « Ombres douces » (net / doux / plus doux / max, profil Maximum = 3 anneaux × 8 directions), réglages v20 avec migration (vérifié PC + ARM).
- [x] Palette « cinéma chaud » : soleil plus doré, heure dorée plus longue, ombres bleutées, horizon chaud ; carte d'environnement des reflets en 128² avec reflet de soleil chaud.
- [x] Style réaliste par défaut (profils Qualité/Maximum, migration v19/v20) ; réglage « Effets d'image » (vignettage cinéma 0/1/2, réglages v21) — vérifié PC + ARM.
- [ ] « Forza Horizon » : végétation plus dense, voitures plus détaillées (vitres/phares), ciel/nuages plus dramatiques, route/sol (flaques, mouillé) : à faire.
- [x] Textures photographiques CC0 (Calinou/seamless-textures) : sol herbe/terre en 512² depuis de vraies photos (plaque de détail), roche = blocs peints + grain réel ; sources et licence dans docs/TEXTURES.md ; outil tools/make_photo_plates.py (vérifié PC + ARM, pas sur console).
- [ ] Bâtiments, feuillages, asphalte, eau, nuages : toujours peints par le code (pas de photo adaptée trouvée en CC0 sur GitHub à cette échelle).

## Flou de vitesse (26/12)
- [x] Réglage « Flou de vitesse » (aucun / léger / normal / fort, défaut normal, réglages v23) ; flou radial : l'image rendue est recopiée par le moteur de copie du GPU dans une texture en mémoire normale puis redessinée 4 fois en zoom croissant (centre net, bords étirés) dès ~100 km/h, plein à 250 km/h. La première version (cible hors écran) ne s'activait jamais : citro3d refuse une cible hors VRAM. Vérifié : émulateur (flou forcé à l'arrêt, garage) ; coût GPU à mesurer sur console.

## Graphismes (27/12, ordre choisi)
- [x] Halo lumineux (bloom) : réglage aucun / léger / normal / fort (défaut normal, réglages v24) ; parties vives sur trois petites cibles (64x128, 32x64, 16x32) lissées puis ajoutées à l'image ; conduite et mode photo, bandes cinéma préservées. Vérifié : émulateur (garage, halo forcé) ; pas vu de nuit avec les phares ni sur console.
- [x] Éclairage par pixel de la carrosserie : éclat du soleil (lobe net + halo) calculé par fragment sur peinture, vitres et jantes, Fresnel par table ; réglage « Reflets voitures » (simples / légers / normaux / forts, défaut normaux, réglages v25). Sans effet en cel shading. Vérifié : émulateur (garage) ; pas vu en extérieur ni sur console.
- [x] Asphalte détaillé et route mouillée : grain en relief (normal map) éclairé par pixel, flaques qui foncent la chaussée et reflètent le ciel à incidence rasante, éclat du soleil et de la lune, traînées des lampadaires la nuit sous la pluie ; réglage « Route détaillée » (simple / légère / normale / forte, défaut normale, réglages v26). Sans effet en cel shading. Vérifié : émulateur (ville, sec, mouillé forcé, nuit forcée) ; pas vu sur console, coût GPU non mesuré.
- [x] Profondeur de champ et étalonnage : lointain légèrement flou (copie de la profondeur, netteté jusqu'à environ 25 m, flou complet au-delà de 100 m, moitié moins en vue cockpit ; conduite et mode photo), étalonnage cinéma (ombres froides, lumières chaudes) ; réglages « Flou du lointain » et « Étalonnage cinéma » (aucun / léger / normal / fort, défaut normal, réglages v27). Vérifié : tests PC, émulateur (garage, ville) ; pas vu sur console, coût GPU non mesuré.

## Graphismes, demandes du 28/12 (dans cet ordre)
- [x] Démarrage en plein midi (le cycle jour/nuit continue) et route lisse et propre. Vérifié : tests PC, émulateur ; pas sur console.
- [ ] Façades à l'ombre encore très sombres à midi ; marquage au sol encore en blocs de près.
- [x] Voitures : flancs et épaules arrondis, toit bombé, pare-brise et lunette courbes, pneus à épaules et jantes avec branches en relief (24 côtés), boîtiers de phares, cerclages chromés, antibrouillards, troisième feu stop, intérieur plus détaillé, peinture métallisée sobre, ombre portée calculée sur une coque légère. Réserve de sommets 340 000 (306 000 utilisés). Vérifié : tests PC, émulateur (garage, ville) ; vue intérieure non contrôlée à l'image, pas sur console. Les vitres restent opaques de l'extérieur.
- [x] Nature : herbe haute très dense, tapis de fleurs, fougères et buissons (parcelles instanciées, portée et densité réglables, settings v31), vent sur herbe et feuillage, troupeaux qui fuient la voiture, vols d'oiseaux (source/render/flora.c). Vérifié : tests PC, build ARM, émulateur (forêt). Pas vus à l'image : mouvement du vent, animaux, oiseaux. Pas testé sur console.
- [ ] Rochers (non redemandés le 30/12).
- [ ] Ciel et eau (PROCHAINE ÉTAPE) : gros cumulus en volume qui dérivent, couchers de soleil colorés, orages sombres avec éclairs, brume du matin, arc-en-ciel après la pluie ; vagues animées, écume sur les rivages, reflet du soleil, gerbes et freinage en eau peu profonde ; montagnes au loin.
- [ ] Ville : façades détaillées et variées ; néons style japonais très colorés ; feux, bancs, arrêts de bus qui volent en éclats au choc ; voitures garées ; trafic réaliste (respect des feux, comportement vivant, pas des voitures sur un rail).
- [ ] Immersion : vue intérieure (volant et mains qui tournent, compteurs, rétroviseur à image réelle, essuie-glaces et gouttes) ; poussière, fumée, particules.
- [ ] Ensuite : plus de voitures, courses et défis, musique et radios, multijoueur local. Si la fluidité chute : réduire d'abord bloom et flous.
- [ ] Soleil « qui suit la voiture » : à revérifier sur console après le correctif du miroir.
- [x] Carrefours reconstruits (fentes fermées, coins arrondis, lignes d'arrêt, trottoirs avec bordures visuels en ville), filtrage mip linéaire, réglage « Lissage des bords » (settings v29), capacité d'un secteur détaillé 34000 → 42000 sommets ; à valider sur console
- [x] Arbres à 3 niveaux avec fondu (modèle détaillé, simplifié, image), distances réglables (settings v30) ; modèles et textures dans le romfs (tools/make_trees.py) ; en style cel les anciens arbres sont gardés ; vu en émulateur (forêt), à valider sur console
- [x] Textures HD du sol et des façades, un jeu par type de région, lues depuis la carte SD par morceaux de 32 Ko par image (tools/make_hd_textures.py, réglage « Textures HD ») ; à valider sur console (fluidité, changement de région)
