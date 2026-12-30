# Third-party assets

Everything in `assets/` that the studio did not make itself is listed here, with where it came from and what it may be used for. Keep the source page link and the licence text next to the entry when you have them: a download page can change or disappear, and a game that ships has to be able to show where each asset came from.

| Asset | In the repo | Source | Licence (as told by the owner) |
|---|---|---|---|
| AK-47 gun model | `assets/models/guns/ak47.glb` (from `art_src/guns/AK47.fbx`) | uploaded by the owner, 2026-12-18; source page: **to be added** | free, commercially usable (the owner's word; the file carries no licence text) |
| Desert Eagle gun model | `assets/models/guns/deagle.glb` (from `art_src/guns/DesertEagle.fbx`) | uploaded by the owner, 2026-12-18; source page: **to be added** | free, commercially usable (the owner's word; the file carries no licence text) |
| PSX First Person Arms (Free) | `assets/models/arms/arms_rig.glb` | `psx-first-person-arms-free-game-assets.zip`, uploaded 2026-12-18; source page: **to be added** | free game asset (the zip has no licence file); check whether credit is required |
| Free 3D Modular Game Assets For Prototyping | `assets/models/modular/` (from the pack's FBX, run through `tools/convert_model.sh` and `tools/glb_bake.py`) | Rgsdev (rgsdev83@gmail.com, @rgs_dev), uploaded by the owner 2026-12-18 | **CC0**, public domain, free for any project including commercial, credit not required (`assets/models/modular/LICENSE_CC0.txt`) |

The arms and the two guns are also in the game as `src/weapons/vm_data.h`, baked from those files by `tools/vm_bake.py` without altering them; the arms' skin is the pack's own `arms_01.png`, copied to `assets/models/arms/`. The arms pack appears to be Drillimpact's "PSX First Person Arms" (drillimpact.itch.io/psx-first-person-arms-free), matched by name and contents: confirm, and check whether it asks for credit.

**To do:** add the page address of each download and copy its licence wording here. If a licence asks for credit, it goes in the game's credits screen too.

**Not unpacked yet:** `SBS - Horror Texture Pack 128x128` (a `.rar`, uploaded 2026-12-18; texturing waits). Its licence is to be read when it is opened.

**Props (round R6):** the first prop set (`assets/props/props.json`, baked to `src/dungeon/prop_data.h`) is made of generated primitives only: no outside model, nothing to credit. A `.glb` part of a prop needs its line in the table above first.
