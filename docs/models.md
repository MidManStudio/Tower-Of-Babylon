# Character models (Blockbench to the game)

The four characters (Steve, Brou, Khan, Lele) are modelled by the owner in **Blockbench** (Android app) and exported as **`.glb`**. This page is the rules the models follow, so the game can load them and a model can be checked before it is shipped. The loader in the game is **not written yet** (it waits for the first real model, so it can be tried on one); what exists is the rules and the checker.

## Scale (the numbers come from the game's code)

- In Blockbench **16 units is one block**, and at the default **Model Export Scale of 16** a 16-unit cube exports as 1 metre.
- The game's world is built for a small player: the standing eye is **0.63 m** above the floor (`player_controller.c`: 0.35 of a 1.8 m capsule, 0.40 m when sliding or diving), the figure other players see is about **0.75 m** tall, a player's hit area (`vitals.mdix`) is a cylinder **0.6 m wide and 0.8 m tall**, a tile is 2 m and a wall 6 m. So a character 0.75 m tall is **12 Blockbench units** tall at export scale 16, eyes about 10 units up.
- The model can be made at **any size** as long as all four characters use the **same scale** and their heights relate the way the owner wants. The game scales each to the height set in `characters.mdix` when it loads it (the file's own height is measured by `tools/glb_check.py`). A 1.8 m player would be a rescale of the whole world, so that is a decision before modelling more, not a model setting.

## Export (File, Export, glTF Model)

- Encoding **glTF Binary (`.glb`)**: one file per character.
- **Export Animations** on. **Embed Textures** on. **Model Export Scale** 16 (the default).
- **Export Groups As Armature** on when the skeleton is made of groups (with Blockbench 5's Armature tool nothing extra is needed). A skeleton (a *skin*) is **required**: raylib only plays skeletal animations and cannot animate a model without one.

## Rules

- Origin: **feet on the ground at y = 0**, standing on the origin (x = 0, z = 0), every character facing the same way (the first test export tells which way the front points; the game turns it with a constant in `characters.mdix`).
- Budget: **3,000 triangles or fewer** per character (5,000 is the most; four players and creatures on a Galaxy A13), **24 bones or fewer**, **one texture 512x512 or smaller** (256x256 of flat colours is plenty; no per-vertex colour: Blockbench paints a texture).
- Bones named **`hand_r`** and **`hand_l`**: a weapon model is attached to them.
- Animations named exactly **`idle`, `walk`, `run`, `slide`, `downed`, `punch_l`, `punch_r`, `swing`**, each about a second or less. raylib plays **one clip at a time and does not blend**, so each clip is a whole-body pose; a missing clip falls back to `idle`. Guns are separate models in the hands, not part of the character.

## `tools/glb_check.py`

`python3 tools/glb_check.py steve.glb [brou.glb ...]` (standard library only, runs in Termux). Prints `PASS` / `WARN` / `FAIL` lines for the triangle count, the size (metres and Blockbench units), the feet and the centre, the skeleton (a `FAIL` without one), the bones (a `FAIL` without `hand_r` or `hand_l`), the clips (missing, unknown and long ones), and the texture size. Exit status 1 when any file has a `FAIL`, 0 otherwise (warnings do not fail), 2 with no argument. It reads the file's JSON only, so it needs no graphics. A skinned mesh's own node transform is ignored in the bounds (glTF says so); a static mesh's world transform is the chain of its parents' transforms.

## `tests/glb_check_test.py`

Builds small `.glb` files (a skinned character with a given triangle count, height, bones, clips and texture) and checks the tool on a good one and on one thing wrong at a time: no skeleton, each hand bone missing, the triangle limits at both sides (3000, 3001, 5000, 5001), the bone limits (24, 25, 40, 41), feet below and above the floor, off the origin along x and z, missing, unknown and long clips (1.5 s and 1.6 s), the texture limit (512 and 513), no texture, the node transforms (a static mesh moves with its node, a skinned one does not, a parent's translation and scale count, in the right order), things that are not a `.glb` (garbage, empty, a `.gltf` text file, a cut-short file, version 1, no mesh), and the command line's exit status. Registered in `tools/run_tests.sh`. Each rule was broken one small change at a time (32 breakages): every one is caught (run such breakages with `PYTHONDONTWRITEBYTECODE=1`: a same-size edit made within the same second is otherwise run from the old bytecode).

## Not done / known limits

- The loader (`raylib` `LoadModel` + `LoadModelAnimations`, a `characters.mdix` entry per character for height and facing, the figure drawn from it with the clip chosen from the remote player's flags and hands byte) waits for the first real `.glb`. It cannot be tested here without a window, so it is written against a real file.
- A weapon is attached to `hand_r` by the loader; the first-person hands and guns are separate models later.
- The checker cannot tell which way the front faces; that is read from the first test export.
