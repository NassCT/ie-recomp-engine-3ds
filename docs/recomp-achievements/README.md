# Recomp Achievements Lists (Inazuma Eleven 3 — 3DS)

These files define IE Recomp's Nintendo 3DS achievement sets in the [Recomp Achievements](https://github.com/elripalda/RecompAchievements) format (`source: "events"`, `console: "3ds"`, format 1) for RecompLauncher:

- [`ie3ogre.json`](ie3ogre.json) — *Inazuma Eleven 3: Team Ogre Attacks!* (EN/FR/DE `CTR-P-AXGP`, EN/ES/IT `CTR-P-AXGZ`, 20 achievements)
- [`ie3bomb.json`](ie3bomb.json) — *Inazuma Eleven 3: Bomb Blast* (EN/FR/DE `CTR-P-AXBP`, EN/ES/IT `CTR-P-AXBZ`, 20 achievements)
- [`ie3spark.json`](ie3spark.json) — *Inazuma Eleven 3: Lightning Bolt* (EN/FR/DE `CTR-P-AXSP`, EN/ES/IT `CTR-P-AXSZ`, 20 achievements)

They are generated from [`config/ie3_eur/achievements/achievements.json`](../../config/ie3_eur/achievements/achievements.json) (localized in all 6 project languages `en`/`fr`/`it`/`ja`/`es`/`de`) by [`tools/recomp_achievements.py`](../../tools/recomp_achievements.py) so every event name matches the engine's built-in achievement IDs.

Both regional cartridge variants of each edition (`AXGP`/`AXGZ`, `AXBP`/`AXBZ`, `AXSP`/`AXSZ`) keep separate `.ini` and `saves/<stem>/` paths locally while reporting the same canonical Recomp Achievements tile slug (`ie-recomp--ie3ogre`, `ie-recomp--ie3bomb`, `ie-recomp--ie3spark`).

## Regenerate and check

```sh
python3 tools/recomp_achievements.py
python3 tools/recomp_achievements.py --check
```

## Local Test Mode (without RecompLauncher)

Run the engine outside RecompLauncher with `RL_ACH_TEST` pointing to one of these lists:

```sh
RL_ACH_TEST=docs/recomp-achievements/ie3ogre.json ./build/clockwork path/to/dump.3ds
```

Every emitted event, save load, casual marker, and rich presence update is printed to `stderr` and written to `rl_achievements_test.log` (override with `RL_ACH_TEST_LOG`). Any event name absent from the list is flagged with `PROBLEM`.

## Publishing on RecompLauncher

RecompLauncher hosts live achievement lists on `recompstore.com/hub` (under PC recomps › Achievements). **Do not upload or publish these 3DS lists until IE3 3DS ships** in a public release containing this runtime support (DS lists ship first). If the catalog slug assigned by RecompLauncher differs from `ie-recomp`, update the `"game"` prefix (`<slug>--ie3ogre`, `<slug>--ie3bomb`, `<slug>--ie3spark`) when uploading.
