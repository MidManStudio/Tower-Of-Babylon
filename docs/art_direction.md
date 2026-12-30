# Art direction

**Read this before touching anything visual.** Set by the owner, December 2026.

## What is in the game now is placeholder

The boxes, blobs, flat colours and procedural props are stand-ins so the mechanics can be built. They are **not** a style. Never match, extend or "stay consistent with" them.

## The target

The level of the two reference sheets in `docs/art/`:

| | ![warrior](art/ref_warrior.jpg) | ![ghoul](art/ref_ghoul_gvex_x0_01.jpg) |
|---|---|---|
| Sheet | the warrior | G.V.E.X-X0-01, the ghoul (rat and roach hybrid, baseline swarmer) |
| Size | 642 polygons | 248 vertices, 482 polygons |
| Texture | 128x128, painted | painted pixels |

Low polygon counts, sharp silhouettes, hand-painted pixel textures that carry the detail (skin patches, cloth wear, markings), dark and dirty colour. The counts are small: this is affordable on the target phone.

**Order of work: mechanics first, visuals later.** Do not start a visual pass unasked.

## Rules for models and textures the owner supplies

1. **Show them as their author made them:** their geometry, their textures at their own resolution, their material colours and settings, their animations.
2. **Add nothing.** No clothing, parts, tints or effects on a model that nobody asked for.
3. **Change nothing for convenience.** No downscaling, palette reduction, recolouring or trimming. Framing problems are solved by moving the camera or the pose, not by cutting the model.
4. If something really must change (the phone cannot afford it, the format cannot be read), say what and why, and ask first.
5. Before calling a model "in", compare it with the author's own view of it (their camera, their texture).

These exist because the first arms integration broke them: an orange sleeve nobody asked for, the 512 px skin shrunk to 128 px and 64 colours, both guns recoloured, the AK's stock flattened, and the pack's animations and camera ignored.
