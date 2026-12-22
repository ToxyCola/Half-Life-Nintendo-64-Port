**Back**

- **Map decals:** the signs, warning stripes, stains, scorch marks and graffiti the maps place (`infodecal`) are drawn on the surfaces they touch, lined up with the texture and lit by it. Decals a map adds later appear when it does, and saves remember them. The builder converts them from `valve/decals.wad`.
- **Room echo:** `env_sound` sets the room acoustics as you move around, and being under water muffles everything. Tunnels, vents, chambers and canyons have their echo and reverb.

**Fixes**

- **Leeches** (and ichthyosaurs) stay in the water: they no longer chase you out of it onto dry land, and lose interest while you're out.
- **Third-person cheat:** Gordon wears his own textures. The builder now converts `models/player/gordon/gordon.mdl`; `player.mdl`, used before, has only the animations and no textures, so he was drawn with whatever texture came last.
