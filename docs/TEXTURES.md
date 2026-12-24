# Textures photographiques

Le sol (herbe, terre) et le grain de la roche viennent de vraies photos libres de droits.

- Source : https://github.com/Calinou/seamless-textures, licence **CC0 1.0** (domaine public, aucune attribution requise).
- Fichiers utilisés : `grass03_c.jpg`, `grass04_c.jpg`, `gravel02_c.jpg`, `rocks01_c.jpg`.
- Conversion : `tools/make_photo_plates.py SOURCE_DIR data` (éclairage à grande échelle aplati, moyenne 0,5, mosaïque sans raccord, réduction à 512²). Sorties dans `data/` : `tex_ground.bin` (RGB565) et `tex_rockgrain.bin` (multiplicateur 8 bits), intégrées au programme.
- La couleur du biome s'applique par-dessus (couleur des sommets × plaque), donc la plaque ne porte que le détail.
- Le style cel shading et les autres textures (route, bâtiments, feuillages, eau, nuages) restent peints par le code.
