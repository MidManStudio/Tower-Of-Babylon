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

## Guns and arms from outside (FBX and GLB), and who sees what

**Who sees what (decided 2026-12-18).** The player sees only **their own hands and the gun** (the first-person "view model"); every other player sees the **full character model** (`characters.mdix`, the Blockbench `.glb`s) holding the gun. So there are two sets of art: the arms rig and the guns below for the view model, and the four characters for the figures. The view model is drawn in its own depth range (`viewmodel.c`) and is never the character's body.

**Files** (`assets/models/`, loaded or baked from there; the whole `assets/` folder is packed into the web and Android builds):

| File | What | Notes |
|---|---|---|
| `arms/arms_rig.glb` | first-person arms, "PSX First Person Arms (Free)" | 1176 triangles, one skinned mesh, **52 joints**, UVs and one texture embedded in the file, **18 clips**: `finger_gun_idle/fire/fix/broken`, `grab.L/R`, `guard_draw/idle`, `jab.L/R`, `knife_draw/idle/hit_01/hit_02`, `push.L/R`, `relax`, `rest`. Made for a camera at (0, 1.743, 0) **looking along +Z**; the arms are built in a T-pose and the clips bring them into view. Left / right are the bones' `.L` / `.R`. |
| `guns/ak47.glb` | AK-47 | 5525 triangles in 2 meshes (`AKBody`, `AKMag`), **no UVs and no textures: flat colours** (grey metal, brown wood), nodes carry the FBX's centimetre scale (about 9.5 x 2.7 x 0.37 "units" for an 0.87 m rifle). **Muzzle toward +X**, up +Y, stock at the -X end. |
| `guns/deagle.glb` | Desert Eagle | 2888 triangles, one mesh, flat near-black colour, 9.8 x 5.7 x 1.4 units for a 0.27 m pistol. **Muzzle toward -X**, up +Y. |

`art_src/guns/*.fbx` are the originals (outside `assets/`, so they are not packed into the game). The arms pack's `.blend` and `.fbx` and its `Old Versions` folder are not kept (the `.glb` has everything; the `.blend` is 600 KB and the `.fbx` 5 MB).

**Units.** Each gun was modelled at its own scale, so none of the numbers above can be used as metres. Whoever places a gun gives it a **length in view-model units** and a grip point; nothing in the converter tries to guess.

**raylib.** `LoadModel` + `LoadModelAnimations` read the arms (checked headless under software GL with raylib 6.2, which has the same `ModelSkeleton` / `currentPose` / `keyframeCount` structs as the repo's 6.1-dev): 18 clips, 52 bones, `currentPose[bone]` is **model space** (a gun can be attached by turning a hand bone's `Transform` into a matrix). Skinning is on the CPU (the mesh is small). Guns have no skeleton: their meshes load as plain triangles.

**Tools.**
- `tools/convert_model.sh in.fbx out.glb`: FBX to GLB with FBX2glTF (an x86-64 program: not on an ARM phone; on the phone, give Claude the `.fbx`).
- `tools/glb_info.py file.glb ...`: triangles, size, joints, clips, materials; standard library only, so it runs in Termux. `tests/glb_info_test.py` checks it against these three files and some small ones it builds.

**Wired in (`weapons.md`, "vm_model.h and vm_model.c"):** the arms and both guns are baked by `tools/vm_bake.py` and drawn by the view model; the two-handed rifle pose the pack lacks is made by the rig itself (forward and inverse kinematics), not by a clip. The text that follows is what that step needed, kept for the record. Swapping in these needed (1) the gun meshes put into the existing hand space (the procedural pistol's grip is at about (0.20, -0.25, 0.44), its muzzle at z = 0.74; the rifle's muzzle at z = 1.13) with the existing ADS, recoil, pump and muzzle flash kept, and (2) a decision on the hands: the arms pack has **no two-handed rifle pose** (only fists, knife swings and a right-hand "finger gun"), so a rifle or shotgun held in two hands needs either a custom clip or one hand drawn procedurally.

## Modular prototyping pack (CC0) and `tools/glb_bake.py`

`assets/models/modular/` holds Rgsdev's "Free 3D Modular Game Assets For Prototyping" (CC0, `LICENSE_CC0.txt` is its text), uploaded 2026-12-18 as FBX and converted with `tools/convert_model.sh`: 75 pieces (walls, doors, windows, stairs, ramps, ladders, railings, fences, pillars, ground, cubes, cylinders, spheres, spikes, a key, a coin, a switch), `character.glb` (a rigged mannequin, 556 triangles, a skin and no clips: **not** run through the baking below) and `samples/sample_1..5.glb` (the pack's five demo scenes, as converted). `texture.png` is the pack's colour strip. **No texturing yet** (the owner's call: later): the GLBs carry FBX2glTF's one-pixel placeholder and the pack's UVs. Nothing in the game loads any of it yet; they are for prototyping rooms.

**`tools/glb_bake.py in.glb out.glb [--keep-offset]`.** FBX2glTF leaves a piece as a node scaled 100, tilted -90 degrees about X (the FBX's Z up) and placed where the pack's demo scene had it. This bakes that into the vertices (positions and normals), drops the offset, resets the node, fixes the accessor bounds, and prints the size: every piece in `modular/` is in metres, Y up, at its own origin (a cube 2 m, a wall 4 x 4 x 1 m, a stair block 2 x 2 x 2 m). It refuses a file with a skin or animations, and a mesh two nodes share. Standard library only (Termux). **`tests/glb_bake_test.py`** builds a box the way FBX2glTF leaves it and checks the size, the dropped offset, the normals, the identity node, the bounds, `--keep-offset` and the refusals; `tools/run_tests.sh` runs it.
