# Sound system

## Live engine audio

All live engine sounds are generated procedurally at runtime by
`source/audio/synth.c`. The game does not play pre-rendered engine loops.
This is intentional: a sampled loop would mask part of the engine voice and
make some mechanical upgrades unable to affect the sound consistently.

The procedural voice models the firing sequence, exhaust-bank resonances,
intake resonance, combustion roughness, valvetrain/injector noise, engine-body
harmonics and induction sounds. Its inputs come from the active vehicle
definition and state, so RPM, load, boost, engine family and installed parts
are evaluated together on every audio buffer.

The same synthesis path is used for all engine families. Engine-specific
firing patterns and parameters preserve their individual character. The
outside/cockpit perspective is rendered from the same mechanical state with
different filtering and balance.

The sampled-bank parser and `tools/gen_engine_banks.c` remain available for
offline experiments and regression comparisons, but sampled engine banks are
not part of the live game audio path. The old generated
`data/eng_banks.bin` asset has been removed from the game data to avoid
shipping an unused 2.4 MB blob.

## Other sound sources

The tyre, rolling, wind, rain, turbo/induction and city sounds are generated
by code. The nature ambiences are field recordings from
[Freesound](https://freesound.org) published under
[CC0 1.0](https://creativecommons.org/publicdomain/zero/1.0/) (public domain).
No attribution is required; the recordists are thanked here.

| File | Recording | Recordist | Used part |
|---|---|---|---|
| `data/amb_birds.bin` | [Forest quiet atmosphere with some birds](https://freesound.org/s/414098/) | felix.blume | 20 s from 0:03 |
| `data/amb_crickets.bin` | [Crickets (close recording)](https://freesound.org/s/476672/) | felix.blume | 8 s from 3:10 |
| `data/amb_waves.bin` | [Crashing Waves - Pacific Ocean](https://freesound.org/s/817075/) | SecureSubset | 20 s from 2:43 |
| `data/amb_stream.bin` | [Relaxing River Sound](https://freesound.org/s/722875/) | IceVFX | 8 s from 1:05 |

Obtained from the edited copies in
[funcoder/omarchy-ambient](https://github.com/funcoder/omarchy-ambient) (commit
`2686c861`), whose `CREDITS.md` lists these titles, authors and the CC0 licence.

How far the licence was checked (1 December 2026):

- felix.blume states that he publishes all his sounds under CC0
  ([Freesound blog interview](https://blog.freesound.org/Freesound%20-%20be-steele/?paged=15)).
- For the waves and the river recordings, only the statement of the repository above
  could be read: their Freesound pages were not opened. Check them before any
  redistribution that depends on it.

`tools/make_sounds.py` turns the copies into the loops of `data/` (mono,
22050 Hz, G.711 mu-law, end crossfaded into the start).

## Procedural engine-bank experiments

`tools/gen_engine_banks.c` can still render short synthetic engine banks for
offline comparison and testing. They are not loaded by the game. The bank
format is documented in `include/forza3ds/enginebank.h`.

    cc -O2 -Itests -Iinclude/forza3ds tools/gen_engine_banks.c \
       source/audio/synth.c source/audio/enginebank.c source/vehicle/engines.c \
       -lm -o gen_engine_banks
    ./gen_engine_banks /tmp/eng_banks.bin

## Synthèse v4 (17/12)

`synth.c` a été réécrit en modèle physique : le vilebrequin déclenche chaque
cylindre (ordre d'allumage de `engine_firing`), chaque explosion envoie une
impulsion dans des tubulures (lignes à retard par banc), puis collecteur, tube
principal, silencieux (passe-bas) ; l'admission est une ligne à retard
alimentée par la charge ; le bloc résonne ; turbo à inertie (sifflement,
blow-off), compresseur, moteur électrique (ordres moteur + onduleur) ; pneus par
surface, bruit de joints, gravillons, éclaboussures, crissement en
stick-slip, vent à rafales, pluie sur la carrosserie, chocs. Suréchantillonnage
interne ×2 (×1 en mode `lite`), sortie 22 050 Hz. Pétarades uniquement en
lâcher de gaz ; le limiteur coupe l'allumage sans pétarade.
