# Sound sources

The engine sounds are sampled from `data/eng_banks.bin`: four seamless loops per
engine family, one per RPM band, rendered offline by `tools/gen_engine_banks.c` from
the engine voice (see below). The tyre, rolling, wind, rain, turbo/induction and city
sounds are still made by the code. The nature ambiences are field recordings from
[Freesound](https://freesound.org) published under
[CC0 1.0](https://creativecommons.org/publicdomain/zero/1.0/) (public domain). No
attribution is required; the recordists are thanked here.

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

`tools/make_sounds.py` turns the copies into the loops of `data/` (mono, 22050 Hz,
G.711 mu-law, end crossfaded into the start).

## Engine banks

`data/eng_banks.bin` holds one bank per engine family (14 today): four RPM bands,
each with two 0.5 s mono 16-bit loops at 22050 Hz (closed and open throttle). At
play time the player picks the two bands around the current RPM, crossfades them,
blends the two load layers and shifts each loop's rate with the RPM; exhaust and
intake levels only filter the result. The format is documented in
`include/forza3ds/enginebank.h`.

The loops are generated, not recorded: `tools/gen_engine_banks.c` renders the same
engine voice the game synthesises, folds each loop's end into its start and
normalises the family together. They can be replaced by real recordings without
touching the player:

    cc -O2 -Itests -Iinclude/forza3ds tools/gen_engine_banks.c \
       source/audio/synth.c source/audio/enginebank.c source/vehicle/engines.c \
       -lm -o gen_engine_banks
    ./gen_engine_banks data/eng_banks.bin

Turbo, supercharger and anti-lag sounds are still synthesised at runtime: the bank
format can carry more layers, but no sampled induction layers exist yet.
