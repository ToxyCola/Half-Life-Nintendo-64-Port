# Half-Life 64

**The bulk of this project was done with Claude Opus 5.5, with the exception of menus and assets built by UnhealthyGrapejuice.**

A Nintendo 64 port of Half-Life's single-player campaign: the original maps, textures and
lighting, played with Valve's own player-movement code, running on stock N64 hardware with an
Expansion Pak. It also has the PlayStation 2 version's two-player split-screen **Head-To-Head**
mode, built from your own copy of the PS2 game.

**Current release: 1.5.3** ([what's new](#whats-new-in-153), [1.5.2](#whats-new-in-152), [1.5.1](#whats-new-in-151), [1.5](#whats-new-in-15), [1.4.6](#whats-new-in-146), [1.4.5](#whats-new-in-145), [1.4](#whats-new-in-14), [1.3.3](#whats-new-in-133), [1.3.2](#whats-new-in-132), [1.3.1](#whats-new-in-131), [1.3](#whats-new-in-13)). Get the builder for Windows, Linux or macOS from the [Releases](../../releases) page; it
builds the ROM from your own copy of Half-Life (see
[Building the ROM with the builder](#building-the-rom-with-the-builder-the-easy-way)). Notes for
earlier versions are on their release pages.

It is built from:

* **Valve's Half-Life SDK** (`github.com/ValveSoftware/halflife`). Valve's player physics,
  `pm_shared/pm_shared.c` and `pm_math.c`, is compiled for the N64's VR4300 CPU **unmodified**.
  Walking, running, air control, jumping, ducking, stair-stepping, ladders, swimming, friction
  and footstep materials all come from the real code.
* **Your own copy of Half-Life.** The maps, textures, skies, character models, fonts, HUD
  sprites, titles and sounds are converted from your Steam install by the tools in `tools/`.
  No Valve game data is included in this source.
* **A new N64 engine** written for this port, because the GoldSrc engine (`hw.dll`) has never
  been released as source. It uses [libdragon](https://github.com/DragonMinded/libdragon) and
  [tiny3d](https://github.com/HailToDodongo/tiny3d).

## What's new in 1.5.3

**Back**

- **Map decals:** the signs, warning stripes, stains, scorch marks and graffiti the maps place (`infodecal`) are drawn on the surfaces they touch, lined up with the texture and lit by it. Decals a map adds later appear when it does, and saves remember them. The builder converts them from `valve/decals.wad`.
- **Room echo:** `env_sound` sets the room acoustics as you move around, and being under water muffles everything. Tunnels, vents, chambers and canyons have their echo and reverb.

**Fixes**

- **Leeches** (and ichthyosaurs) stay in the water: they no longer chase you out of it onto dry land, and lose interest while you're out.
- **Third-person cheat:** Gordon wears his own textures. The builder now converts `models/player/gordon/gordon.mdl`; `player.mdl`, used before, has only the animations and no textures, so he was drawn with whatever texture came last.

## What's new in 1.5.2

**Back to 1.4.6's game logic**

The Dreamcast-based logic overhaul in 1.5 caused more problems than it fixed, so 1.5.2 returns doors, triggers, monsters, weapons and sound to how they were in 1.4.6. Map decals and room echo go with it. Everything else from 1.5 and 1.5.1 stays: the flashlight, the start-up intro and logos, the third-person cheat, and the fixes for #37 and #41.

**Flashlight**

- The lit spot fades out smoothly to its edge and runs into the light it spills on the surfaces around it, with no hard ring.
- It is semitransparent, like the PC version: surfaces stay visible under the light instead of being washed out to white.

**Third-person cheat**

- Gordon's model could turn into a mirror-like smear, and the game crashed on the next level change. Both are fixed: the model is now loaded again after each level change.

## What's new in 1.5.1

**New**

- **Start-up intro:** the game opens with Valve's own intro video, converted by the builder from your copy's `media/valve.avi`. The libdragon and tiny3d logos then fade in and out, three seconds each. Start skips each one.
- **Third-person cheat:** Options → Cheat Codes → Third person puts the camera behind Gordon, as on PC (`thirdperson`). He runs, crouches, jumps and aims with the weapon in his hand (#33).

**Fixes**

- **MP5 grenades and other explosions:** blasts reach things the way the original's `RadiusDamage` does. Anything whose box reaches into the blast is hit, with damage falling off from the nearest point, and gun targets and shootable buttons are hit as well as breakables. Grenades and rockets go off a little out from the surface they hit, as on PC. The Hazard Course's grenade targets can be hit again (#37).
- **Black Mesa Inbound:** characters block pushable objects, so the chair under the seated scientist in c1a0 can no longer be dragged through him (#41).

## What's new in 1.5

*Rolled back in 1.5.2: of what's below, only the flashlight is still in the game. Map decals and room echo came back in 1.5.3.*

**A logic overhaul based on the Dreamcast port**

Version 1.5 goes back over the game's logic and rebuilds it against the source of Half-Life's cancelled Dreamcast port, which is far closer to what an N64 can do than the PC game. Doors, buttons, lifts, trains, triggers, sounds, monsters and every weapon were checked line by line against it and brought into line, within what the N64 and libdragon allow.

**New**

- **Map decals:** the signs, warning stripes, stains, scorch marks and graffiti the maps place (`infodecal`) are drawn, lined up with the surface's texture and lit by it, as the engine lays them. Decals that a map adds later appear when it does, and saves remember them. The builder converts them from `valve/decals.wad`.
- **Room echo:** `env_sound` picks the room acoustics as the player moves around, and being under water muffles everything. Tunnels, vents, chambers and canyons have their echo and reverb.
- **Flashlight:** the beam is the Dreamcast one: an 80-unit light where the view lands, falling off with distance, lighting walls, characters and brush entities. The spot is kept to the surface it hits, so it no longer spills off the edge of a wall.
- **Crossbow scope:** alternate fire zooms in, as on PC.

**Map logic**

- Doors: locked and unlocked sounds and sentences, masters, use-only and touch-only doors, doors that heal or hurt, partner doors that reverse together when blocked, and targets fired at the bottom as well as the top.
- Buttons: lit button textures, sparking buttons, shootable and touch buttons, masters, and the original sound for each button type.
- Lifts, trains and track trains: lift trigger zones, blocking damage, start and stop sounds, volumes, and riders carried properly on everything that turns.
- Triggers, relays and switches follow the game's on, off and toggle rules (`ShouldToggle`), including `trigger_counter`, fire-once relays, kill targets and delayed kill targets.
- Breakables: damage by material, touch and pressure breaking, and the right break sounds.
- Fans and rotating machinery spin up and down, with their sounds, as on PC. `ambient_generic` has all 27 dynamic pitch and volume presets.

**Monsters**

- Monsters judge distance and aim as the original game does: they turn to face you before attacking and use each monster's own attack ranges. Each type has its own field of view.
- Pain, flinching and idle sounds follow each monster's own rules. Soldiers usually run for cover when hit.
- Baby headcrab health and the vortigaunt's zap range match the original.

**Weapons**

- Every weapon was audited against the original:
  - The MP5 and shotgun have their real spreads.
  - The gauss gun drains cells while charging, bites if held too long, reflects off walls at shallow angles and punches through thin ones.
  - Hornets hunt, turn and dive as on PC.
  - RPG rockets accelerate and steer like the originals.
  - The egon has its real damage and ammo use.
  - The crowbar does half damage on quick swings.
  - Grenades are thrown harder the higher you aim.
- **Snarks** are little hunters again: they look for the nearest target, bounce after it, bite and grow a bigger pop with every bite, and can be shot. Like on PC, they don't care who threw them.

**Player**

- Drowning, surfacing, fatal falls, the death sound and the view kick from damage behave as in the original.

**Fixes**

- A shot or beam with an invalid aim could freeze the game; it no longer can.

## What's new in 1.4.6

**Fixes**

- **Apprehension:** triggers placed with a direction fire where they are again. The HECU ambush in c2a3d now plays out and ends the level (#35), and the level change out of the garbage compactor in c2a3e works (#36).
- **Blast Pit:** the swinging buckets and arms in c1a4f carry the player with them, and turning doors push the player around instead of turning back (#34).
- **Office Complex:** when memory runs short, the game drops sounds that are not playing so the weapon model can load, and skips a sound instead of crashing with an out-of-memory assertion (#32).

## What's new in 1.4.5

**Fixes**

- **Blast Pit:** the rocket engine can be fired again after switching on the oxygen, fuel and power (#30), and the big fan in c1a4e lifts the player and grenades (#19).
- **Power Up:** the large door in c2a1 opens once the generator in c2a1a is on (#24), and the Gargantua stays in its arena instead of following the player into the corridors (#23).
- **On A Rail:** shooting the track switches flips them and changes the track (#27), the mounted guns stop firing when the soldier manning them dies (#28), and a satchel thrown onto a lift rides up with it (#29).
- **Questionable Ethics:** the "psycho surgery" machine in c2a4e hurts whoever gets in its way again (#22).
- **Surface Tension:** the door between c2a5b and c2a5c no longer sends the player back to the map they just left when it closes behind them (#21).
- **Lambda Core:** the spinning platforms in c3a2c carry the player around with them (#20).
- **c2a4b:** the conveyor belts are in the right place and move the player (#18).
- **c1a1c:** the headcrabs slide off the ledge onto the lift as they should (#16).
- Tripmines placed on floors and ceilings face out of the surface (#25).
- Crossbow bolts stuck in a wall no longer replay their hit sound (#26).
- Walls, breakables and other brushes placed with a direction are no longer drawn and solid in the wrong place.

## What's new in 1.4

**New: the builder's Experimental tab**

- **Map loader:** add a folder of custom .bsp maps. They're listed under a new **Custom maps** item on the main menu, and in Head-To-Head's map choice (R / Z switches between the official and the custom maps).
- **Mods:** build a Half-Life mod (pick its folder, the one with liblist.gam) instead of Half-Life. The ROM plays the mod's maps from its start map, with its own models, sounds and textures over Half-Life's.
- **Expansions:** build **Blue Shift** or **Opposing Force** from your Steam install (they sit next to `valve` in the Half-Life folder).
- Only one of these at a time: a mod, Blue Shift or Opposing Force. Choosing one leaves out Head-To-Head, the map loader and the language choice.
- Mods and the expansions get the **PC version's menu** instead of the PS2-style one, using the game's own menu background and title where it has them (an older mod's splash screen counts), with PC-style New Game, Load/Save and Leave dialogs.

What works in the expansions so far:

- **Blue Shift** should be playable from start to end. Its armour vest, helmet and Rosenberg are in, its HUD comes with no HEV voice, and its maps are read in Blue Shift's own format.
- **Opposing Force** loads and plays, but **can't be finished yet**. Its new weapons are swapped for the nearest Half-Life ones (the Desert Eagle is the .357, the M249 is the MP5, the sniper rifle is the crossbow ...). Its new people and monsters use their own models and voices with the nearest Half-Life behaviour. There's no barnacle grapple, rope climbing, Pit Worm or Gene Worm yet.

**Fixes**

- The Geiger counter's clicks (and the hazard icons) no longer carry on after you leave the radiation, load another map or start a new game, and they no longer come through walls.
- Scientists no longer get stuck running in place: one left wedged against furniture by a scripted pose (the one behind c1a0's front desk when the buzzer is pressed) now steps free and runs off, a scripted run no longer waits for ever on the player standing nearby, and a fleeing scientist picks another place to run when the way to the first is blocked.
- Some older custom maps whose lighting data was cut short now convert.
- Without the Expansion Pak, the ROM now says that it needs one instead of running out of memory.

## What's new in 1.3.3

- The Builder now compiles ROMs under 64 MB.

## What's new in 1.3.2

* **Fixed a crash on the tram ride** ("Wrong compressed size") in ROMs built with the Windows
  builder: compressing a model or map over itself could leave the old file's end behind it. The
  builder now compresses into a separate folder and checks every file before using it.

## What's new in 1.3.1

**New**

* **Language option in the builder:** speech and on-screen text in the language Half-Life is set
  to in Steam (Steam keeps each language in a `valve_<language>` folder next to `valve`). The
  builder lists the languages your install has, starts on Steam's setting, and remembers your
  choice. The text font now has accented letters (Latin-1). For Japanese, Korean, Chinese, Thai
  and Vietnamese only the speech changes, as the N64 font can't show those scripts. If a
  translation's speech would make the ROM larger than 64 MB, the builder compresses that speech
  harder until it fits (and warns at the end if it still doesn't).
* **Button icons:** the Hazard Course's instructions show the icon of the button each action is
  on, following your button mapping and control scheme ("PRESS (B) TO PUSH A BUTTON" instead of
  "PRESS YOUR USE KEY"). The Button Mapping screen shows the icons too.
* **Flashlight battery on the HUD,** as on PC: the flashlight icon empties as its battery runs
  down (it turns red below 20 %) and refills while it's off.
* **A new lambda** on the loading screen.
* **Hazard icons on the HUD,** as on PC: heat, cold, drowning (O2), radiation, chemicals,
  poison, nerve gas and shock each show their pulsing icon above the health while they hurt you.
* **Drowning, as on PC:** 12 seconds of air under water, then damage that grows every second;
  once you surface, the health drowning took comes back (up to 10 every 2 seconds).
* **The Geiger counter:** radiation clicks faster and louder the closer you are to it.

**Fixed**

* **EverDrive 64 X5/X7:** release ROMs no longer write a debug log. On an EverDrive with no PC
  connected, every log line could stall the game for up to a tenth of a second.
* **Hazard Course:**
  * The light-up progress displays light up, the flashlight room's lights go out, and the
    shooting range's lights work. Lights sharing a name were each toggling the same light style,
    so an even number of them cancelled out.
  * The spinning bridge turns with its wheel and swings back when you let go.
  * Pushed crates fall, so the crate drops into its pit and you can cross on it.
  * The shooting range works: the targets rise and fall, take hits, light up and score, and
    autoaim helps with them as on PC.
  * The guards at the end no longer shoot the switched-off turrets.
* Light switches keep their state when you save and load.
* Momentary wheels and valves are no longer solid (as on PC).

## What's new in 1.3

**New**

* **Head-To-Head:** the PlayStation 2 version's two-player split-screen deathmatch. Player 1 is
  on the top half with controller 1, player 2 on the bottom half with controller 2. It has the
  PS2 version's ten maps (Basement, Debris, Water Canal, Skirmish, Waypoint, Signal, Office,
  Snark Pit, Datacore and Stalkyard) plus **Crimson**, a new map by UnhealthyGrapejuice, and its
  six characters (Gordon Freeman, Security Guard, Gina, Colette, Scientist and Soldier). The rules
  are the PC's deathmatch rules: frag and time limits, respawning with a crowbar and a pistol,
  weapons and items coming back after a while, and a dead player's gun dropped where they fell.
  Each player sees the other holding their gun, and players fall over when killed. It needs the
  PS2 game's files when you build the ROM (see
  [Adding Head-To-Head](#adding-head-to-head-from-the-playstation-2-version)).
* **Head-To-Head menus:** a character select screen for both players, then a match screen with
  the map (with a preview of each), the frag limit (5–50) and the time limit (none, or up to 30
  minutes).
* **The builder** has an optional field for the PS2 files, and now checks the Half-Life folder
  before starting, naming any files that are missing.

**Fixed**

* Characters no longer disappear in large maps, or after loading a save of one.
* A band from the shotgun (and other weapons) no longer covers the lower part of the screen while
  you walk.
* Lasers, electricity, beams and particles no longer show through walls, objects and see-through
  textures. They are hidden by what's in front of them, and seen through glass and grates as they
  should be.
* Electric beams look like lightning again instead of plain blue lines, and the tripmine laser is
  its textured beam again instead of a thin red line.
* Crates can be pushed straight forward, not only from the side.
* The muzzle flash sits just in front of the barrel and the gun hides the part of it behind the
  barrel, like the beams.
* The elevator in Anomalous Materials (c1a0b and c1a0c) only moves when you press its button.
* The scientist at the console in Anomalous Materials no longer stays hunched over the console
  while he talks to you.
* The scientists who fall down the elevator shaft at the start of Unforeseen Consequences now die
  at the bottom and burst into gibs. Damage areas (`trigger_hurt`) hurt characters as well as the
  player, as on PC.
* Going back from some maps to the one before (Questionable Ethics' c2a1b to c2a1a) no longer runs
  out of memory.

## What works

| Area | Status |
|---|---|
| The whole campaign | All 103 maps, Black Mesa Inbound → the G-Man ending, plus the Hazard Course, played through in order with the PC's level changes. New game (Easy / Medium / Hard or the Training Room), Continue, Load game (autosaves and manual saves) |
| Saving | Battery-backed SRAM, like a cartridge save, and the Controller Pak when one is in controller 1: autosaves at the maps' trigger_autosave points (where the PC autosaves), plus manual saves from the pause menu (Save game). A save holds the player, the level's doors, lifts, triggers and characters, global states (Blast Pit's fuel, oxygen and power) and Xen's gravity. Maps remember what was done in them when you backtrack. Dying reloads the last save |
| World rendering | BSP + PVS culling, frustum culling, original textures, baked lighting, light styles (switchable and flickering lights), skyboxes, see-through grates (alpha-tested) and glass/water (translucent, drawn after the effects so beams and glows behind them show through correctly) |
| Characters | Scientists, Barney, the G-Man and every monster are placed with their original models, skins, heads and animations (studio models converted by `tools/mdl2n64.py`, skinned on the RSP). They are solid, lit by the floor beneath them, and follow the player through level transitions |
| Navigation | Characters walk on the map's own node graph (`info_node`), like `dlls/nodes.cpp`: `tools/navgen.c` links the nodes offline with the same 18-unit step test the PC does at load time, and the N64 finds routes with A*. Movement is collision-checked against the world, doors, other characters and the player, with step-up, gravity and riding lifts |
| Scripted sequences | `dlls/scripted.cpp`: a scene waits (retrying every second) until its character is free, the character walks or runs to its mark along the node graph, turns, plays its animation and fires its events; the scene's target fires when the animation ends |
| Talking characters | `talkmonster.cpp`: +use makes a scientist or Barney follow you (or wait), pre-disaster staff decline, greetings, idle chatter, questions and answers between characters, remarks about your health, scientists heal you when you're below half health, getting shot makes them angry |
| Speech and music | All of `sentences.txt` (the engine's VOX system: word lists, per-word pitch/volume/start/end, groups), scripted_sentence, speaker announcements, ambient_generic, env_message sounds, the HEV suit voice, and the CD-audio music (trigger_cdaudio / target_cdaudio) from the game's MP3s. 3D panning and distance falloff follow the engine's `S_Spatialize`. Audio is compressed with libdragon's ULC codec |
| HEV suit | Picking up the suit starts the HEV logon (with its music in Anomalous Materials), turns on the HUD, and unlocks the map logic that waits for it. Health, armour, batteries, medkits, wall health and HEV chargers, fall damage, drowning (with the health coming back after you surface), trigger_hurt, the hazard icons (heat, cold, O2, radiation, chemicals...), the Geiger counter, the flashlight battery, the suit's damage reports, death and restart |
| Weapons | All 14 weapons with their first-person models and animations, ammo, reloads and alternate fire: crowbar, glock, .357, MP5 + grenades, shotgun, crossbow, RPG (laser-guided), gauss (charged shot), egon, hivehand, hand grenades, satchels, trip mines, snarks. Placed where the maps put them, in crates (`func_breakable` spawn objects) and dropped by soldiers. Autoaim as in single player. HUD ammo counters, weapon selection, crosshairs, damage indicators |
| Combat | Monsters see, hear and chase you along the node graph, and use their own attack animations: zombie claws, headcrab leaps, houndeye blasts, vortigaunt zaps, soldiers' MP5s, shotguns and grenades (they take cover when hurt), alien grunt hornets, bullsquid spit, gargantua flames, turrets, barnacles, tentacles. Monstermakers bring in reinforcements. Barney fights alongside you, scientists flee. Damage, pain, deaths. Bodies (killed monsters and the maps' placed corpses) take hits like on PC: bullets draw blood, the crowbar and explosions gib them (`DeadTakeDamage`). Values come from the game's `skill.cfg` (difficulty from the New Game dialog) |
| Bosses | Nihilanth (arenas, teleport balls, crystal recharging, opening head), Gonarch (node path with per-node health, mortar, baby headcrabs), Apache (path, strafing, rockets), Osprey (drops soldiers) |
| Effects | The PC's own sprites: explosions, muzzle flashes (at the weapon model's muzzle), gluon gun beams (xbeam1/xspark1), lightning and laser beams, sparks, blood, gibs, bullsquid/Gonarch spit, alien-controller balls, Nihilanth zaps and teleport balls, and every env_sprite/env_glow in the maps (portals, including the G-Man's at the end, light glows, Xen flares) animated at their framerate. Glows follow GoldSrc's `R_GlowBlend`: hidden by walls in front, constant size on screen, fading with distance. Everything else is depth-tested against the world, so walls and grates hide it |
| Brush entities | Doors (sliding and rotating), buttons, lifts/plats, func_train, rotating objects, walls, water, ladders, breakables (shoot or hit them; they drop their items) |
| Trains | `func_tracktrain` ported from `plats.cpp`/`pathcorner.cpp`: path_track switching (alternate paths, disabled tracks), track-change lifts, dead ends, and **player-driven trains** (On A Rail) with the HUD speed gauge |
| Map logic | trigger_once/multiple/auto/relay/push/teleport/hurt (including the monster-only ones: the vortigaunts that flash into the test chamber during the resonance cascade are sent on as on PC), multi_manager, multisource masters (sources are everything that targets them plus the multi_managers that list them, as in `CMultiSource::Register`; their state is saved), trigger_changetarget, trigger_camera, env_fade, env_message, env_shake, env_explosion, env_spark, game_text, env_render, env_sprite/env_glow, env_shooter, env_funnel, env_blood, env_beverage, env_global (global states carried between maps and saves), trigger_gravity (Xen's 0.6 gravity), trigger_autosave, player_loadsaved, func_friction, func_pendulum, func_mortar_field, momentary_rot_button + momentary_door, func_tank family, killtarget, `globalname` carry-over |
| Text | Half-Life's own font (`gfx.wad` CREDITSFONT) for menus and HUD messages. `titles.txt` is parsed at run time: intro credits, chapter titles, Hazard Course instructions and end credits use their original positions, colours and fade/type-on effects (`cl_dll/message.cpp`) |
| Menus | Animated title screen with music and menu sounds: Continue / New game / Head-To-Head (when built with it) / Load game / Options; Resume / Save game / Load game / Options / Leave game in the pause menu; New Game, Load and Save (SRAM and Controller Pak), Options (controls, button remapping, audio/video, cheats, credits) and a "Loading..." box |
| Level transitions | trigger_changelevel with landmarks, as on PC, carrying over characters that follow you, `changetarget` events (Office Complex's elevator) and global states. The intro tram plays through c0a0–c0a0e. Your health, suit, weapons and ducking carry over. Options → Cheat Codes can also jump straight to any map, placing you where the level is normally entered (or at the map's own start point when that spot is over a drop or outside the new map) |
| Player physics | Valve's pm_shared.c, unmodified (including the long jump module) |
| Performance | About 30–60 fps at 320×240 in ares (cycle-accurate emulator), averaging ~47 fps over an automated tour of the campaign's maps; the busiest scenes dip to the high 20s. PVS + frustum culling of world faces and brush entities, characters drawn as triangle strips, fixed poses (gibs, mines, items, bodies) computed once and shared, view-culled gibs and projectiles, billboards drawn as texture rectangles, monster sight checks that test the nearest targets first and skip those outside the PVS, throttled route searches, idle monsters out of sight think at 4 Hz, and a deeper RSP command queue so the CPU and RSP work in parallel |
| Head-To-Head | Two-player split screen (`src/h2h.c`) on the PS2 version's ten maps plus Crimson, with its six characters and their guns in hand. Deathmatch rules from `multiplay_gamerules.cpp`: frags, frag and time limits, respawns at the maps' deathmatch spawn points, item and weapon respawns, the deathmatch weapon values and shotgun spreads. Both players share the world (doors, items, projectiles, mounted guns) |
| HUD | HEV HUD and title credit inset for CRT overscan; the crosshair (on once you have the suit) slides onto the enemy the auto-aim locks on to |

## Known issues

* Tested mainly in the ares emulator. Speed on real hardware should be similar but hasn't been
  measured scene by scene.
* The heaviest scenes (the tram ride and busy parts of Unforeseen Consequences, Office Complex and
  "We've Got Hostiles", with many characters on screen) run in the high 20s fps.
* A few of the largest maps use nearly all of the Expansion Pak's memory.
* The Debug map loader's arrival spot is worked out from the previous map's level change; on a
  few maps it falls back to the map's own start point, which can be a little off the usual path.
* With the flashlight on and the view held still, a character walking into the beam can take a
  few frames to be lit.
* The Controller Pak, GameCube controller and Head-To-Head support have been tested in the
  emulator only.
* In Head-To-Head, sounds are heard from player 1's position.
* The macOS builders are built by GitHub Actions and haven't been tried on a Mac yet.

## What is not there (yet)

* The monster AI is a compact rewrite of the SDK's schedule system, not a port of it: no squad
  tactics, and the bosses and flying machines are simplified versions of the PC behaviour.
* No smoke puffs.
* Sprites missing from the `sprites` folder you build from are replaced by the nearest one you
  have (for example the G-Man's `E-Tele1` portal by the Xen `exit1` portal); the asset build
  prints which. Building from a full Half-Life install uses the exact art.

## Controls (N64 pad)

| Button | Action |
|---|---|
| Analog stick | Move and strafe |
| C buttons | Look (left/right turn, up/down look) |
| Z | Fire |
| R | Alternate fire (MP5 grenade, double barrel, gauss charge, RPG laser, satchel detonator...) |
| A | Jump |
| L | Duck (hold A while ducking for the long jump) |
| B | Use: doors, buttons, chargers and valves (hold), scientists and Barney (follow / wait). On a train or a mounted gun: take or leave the controls |
| D-pad left / right | Previous / next weapon |
| D-pad down | Reload |
| D-pad up | Flashlight |
| Stick up/down while driving a train | Faster / slower (four steps each way, as on PC) |
| Start | Pause menu (in Head-To-Head, either player can pause) |
| Cheats (tick "Enable cheats" in Options → Controls → Advanced first): L + D-pad up | Noclip |
| Cheats: L + D-pad down | Every weapon and full ammo (impulse 101) |
| Cheats: Options → Cheat Codes | God mode, noclip, give everything, and go to any map |

Four other layouts are in **Options → Controls**: stick looks / C buttons move (Turok style),
stick moves and turns (GoldenEye 1.1), D-pad moves / stick looks, and D-pad moves / C buttons look
(the input those leave free takes over weapons, reload and flashlight). Every action can be
remapped, and look sensitivity and "Reverse up-down axis" are there too. A GameCube controller
works as well: X reloads, Y uses and the C-stick looks. In menus, use the D-pad or stick, A to choose, B to go back, Z/R to change tabs.

**An Expansion Pak (8 MB) is required.** Large maps decompress to about 3 MB. Saves use the
cartridge's 32 KB SRAM (set the save type to SRAM 256k on a flashcart or emulator), and a
Controller Pak if one is inserted.

### Running it

* **Emulator:** use an accurate, LLE emulator such as [ares](https://ares-emu.net/) (tested) or gopher64.
* Older HLE emulators (Project64 with default plugins, mupen64plus with
  HLE plugins) cannot run libdragon ROMs. Enable the Expansion Pak.
* **Real hardware:** copy `hl64.z64` to a flashcart that supports 64 MB ROMs (SummerCart64,
  EverDrive-64 X7/V3, 64drive). The ROM uses libdragon's open-source IPL3 boot code, so no CIC
  setting is needed.

## Building the ROM with the builder (the easy way)

Download the builder for your computer from this repository's [Releases](../../releases) page:
**HL64Builder.exe** (Windows), **HL64Builder-linux-x86_64.tar.gz** (Linux) or
**HL64Builder-macos-arm64.zip** / **HL64Builder-macos-x86_64.zip** (Apple silicon / Intel Macs).
It needs Half-Life installed through Steam (or any copy of the game's `valve` folder) and nothing
else: the N64 engine (compiled from this repository for that release), libdragon's asset tools and a
private copy of Python are inside it, and no Valve game data is.

1. Run it (Linux: extract the archive and run `HL64Builder`; macOS: unzip and open `HL64Builder.app`).
   A window opens with the Half-Life folder filled in when Steam has it (every Steam library is
   checked); otherwise pick it with **Browse...**. Choose where the ROM is saved (next to the builder
   by default) and, optionally, where the temporary files are kept. The choices are remembered.
2. Press **Build ROM**. It converts the maps, textures, models, sprites, sounds and music (30–90
   minutes, most of it compressing the maps), then writes **`hl64.z64`**; "Show the ROM" opens its folder.
3. Build again later and it reuses the converted data, so only the ROM is rebuilt; tick
   "Convert everything again" to redo it.

**Language:** the builder's Language list shows English and every language your Half-Life install
has the files for, starting on the one Half-Life is set to in Steam (Properties → General →
Language; Steam then downloads that language's `valve_<language>` folder). The ROM gets that
language's speech and, for languages the font can show, its on-screen text. Changing the language
makes the next build convert everything again.

### Adding Head-To-Head from the PlayStation 2 version

Head-To-Head's maps, characters and menu art come from the PS2 version of Half-Life, so you need
your own copy of that game. It's optional: without it the ROM has the full campaign but no
Head-To-Head.

1. **Extract the PS2 disc image.** The game comes as a `.bin` disc image; the builder can't read
   that directly. Extract its contents into a folder with a disc-image tool (for example 7-Zip:
   right-click the `.bin` → 7-Zip → Extract to...). If your tool won't open the `.bin`, convert it
   to an `.iso` first (for example with `bchunk` on Linux or AnyBurn on Windows) and extract that.
   The folder you end up with should contain `SLUS_200.66`, `SYSTEM.CNF` and a `VALVE` folder with
   `PAK0.PAK` in it.
2. In the builder, tick **Add Head-To-Head from the PlayStation 2 version** and choose that
   extracted folder (the one with `SLUS_200.66` and `VALVE` in it, not the `VALVE` folder itself).
3. Press **Build ROM**. Head-To-Head then appears on the title screen's main menu.

Adding (or removing) the PS2 folder after a ROM was already built makes the next build convert
everything again (30–90 minutes). Like the ROM itself, the PS2 game's files are yours: don't share them.

The temporary files (the unpacked tools and the converted data, about 300 MB) go to
`%LOCALAPPDATA%\HL64Builder` on Windows, `~/.cache/HL64Builder` on Linux and
`~/Library/Caches/HL64Builder` on macOS unless another folder is chosen. The builders aren't
code-signed: on Windows choose "More info" → "Run anyway"; on macOS right-click the app and choose
Open (or run `xattr -dr com.apple.quarantine HL64Builder.app`). The ROM contains Half-Life's game
data, so keep it for yourself and don't share it.

To make the builders yourself: `builder/build_windows.sh` (HL64Builder.exe, on Linux with
mingw-w64) and `builder/build_unix.sh linux-x86_64` / `macos-arm64` / `macos-x86_64` (the Mac ones
on a Mac); see the comments at their tops. Releases are built by GitHub Actions
(`.github/workflows/release.yml`): changing `builder/VERSION` on `main` builds all four builders
and publishes them as release `v<VERSION>`. "Run workflow" on the Actions tab builds them too, and
with "publish" ticked publishes them to (or replaces them in) the release for the current
`builder/VERSION`. The builder's version includes the commit, so a new builder never reuses files
an older one unpacked or converted.

## Building from source

You need Linux or WSL, Python 3 with `numpy` and `Pillow`, and your Half-Life install.

```sh
# 1. Toolchain + libraries
#    libdragon "preview" branch (toolchain .deb from its GitHub releases), then:
export N64_INST=/opt/libdragon
git clone -b preview https://github.com/DragonMinded/libdragon
#    bigger RSP command queue: lets the CPU run game logic while the RSP/RDP draws (~+30% fps in big maps)
git -C libdragon apply ../tools/libdragon-rspq-buffer.patch
make -C libdragon install tools-install
git clone https://github.com/HailToDodongo/tiny3d && (cd tiny3d && ./build.sh)

# 2. Convert your game data (maps, node graphs, textures, skies, models, fonts, sounds, music) into filesystem/
python3 tools/build_assets.py "/path/to/Half-Life/valve" filesystem
#    Head-To-Head: add --ps2 "/path/to/extracted PS2 disc" (the folder with SLUS_200.66 and VALVE/)
#    another language: add --lang spanish (or french, german ...: its valve_<language> folder next to valve)
#    --models-only / --ui-only rebuild just the characters or the fonts, HUD/effect sprites and titles
#    options: --maps c1a0 c1a1 ...   (subset)   --grid 64 --tol 12 (lighting detail vs triangles)

# 3. Build the ROM
make T3D_INST=/path/to/tiny3d
#    -> hl64.z64   (HL64_DEBUG=1 adds the debug log over IS-Viewer/USB, for emulator tests)
```

The asset build takes about 45 minutes, most of it Shrinkler compression of the maps
(`--compress-level 3`, ~20% smaller than aPLib). That, and libdragon's ULC audio codec for the
2,500 sounds and 27 music tracks, is what makes everything fit in one 64 MB cartridge image
(about 63 MB). `--maps-only`, `--models-only`, `--ui-only` and `--sounds-only` rebuild one part.
Building needs a host C compiler (`cc`) for `tools/navgen.c`.

## How the conversion works

* **Textures:** Half-Life textures are 8-bit with a 256-colour palette, which matches the N64's
  CI8 format. They are resampled to power-of-two sizes of at most 2048 texels (the N64's texture
  memory holds 4 KB including the palette) and re-indexed into the *original* palette.
  Duplicates across maps are stored once in `textures.pak`.
* **Lighting:** The N64 has no room for a second lightmap texture, so each face's lightmap is
  baked into vertex colours. Faces are subdivided on their lightmap grid only as finely as the
  light actually varies (`--tol`). A T-junction welding pass, like qbsp's `tjunc.c`, removes
  cracks between faces.
* **Collision:** The BSP clipnodes for all four GoldSrc hulls are kept bit-for-bit. Hull 0 is
  generated from the nodes the way the engine does it. `src/bsp.c` implements the
  recursive hull trace that `pm_shared.c` expects from the engine, including rotated brush
  entities.
* **Visibility:** The original PVS is kept (run-length compressed) and decompressed per leaf.
* **Entities:** The entity lump is kept verbatim and interpreted on the N64 in `src/entities.c`,
  following the SDK sources (`doors.cpp`, `buttons.cpp`, `plats.cpp`, `pathcorner.cpp`,
  `triggers.cpp`, `effects.cpp`, `scripted.cpp`).
* **Characters:** `tools/mdl2n64.py` reads studio models (v10, including `*t.mdl` texture files
  and `*01.mdl` sequence groups) and keeps the sequences the maps use: idles, walks and runs,
  every animation named by a scripted_sequence, dead and sitting poses. Vertices are grouped by
  bone so tiny3d can skin them with one matrix per batch. Textures become CI8.
* **Effect sprites:** `tools/spr2n64.py` converts every sprite the maps' env_sprite, env_glow and
  cycler_sprite entities use (and those the game code uses) into N64 frame strips: single-hue art
  as 8-bit intensity tinted at draw time, coloured art as RGBA32 tiles. Additive art is drawn as
  alpha blending with alpha = brightness, because the RDP's additive blend wraps around instead
  of saturating.
* **Fonts and UI:** `tools/ui2n64.py` converts `gfx.wad`'s CREDITSFONT into three sizes of
  I4 glyph atlas, the 320×240 HUD sprites (`sprites/320hud3.spr`: train gauge and title) and the
  menu logo (`resource/logo.tga`). Colours and layout come from `resource/TrackerScheme.res`
  and `GameMenu.res`.

## Source layout

```
src/lights.c      light styles: switchable and flickering lights relight the baked vertex colours
src/main.c        main loop, input, view, trigger_camera, level changes, saves, the Head-To-Head frame
src/h2h.c         Head-To-Head: the two players' contexts, deathmatch rules, respawns, the split screen
src/render.c      tiny3d renderer: PVS, batching, CI8 textures, skybox, characters
src/bsp.c         map loader, PVS, hull traces, texture-under-point, light sampling
src/pmove.c       engine callbacks for Valve's pm_shared.c (incl. monster box hulls)
src/entities.c    doors, buttons, trains, tanks, triggers, multi_managers, global states, fades ...
src/studio.c      studio model loading and skinned drawing
src/font.c        Half-Life font drawing
src/hud.c         titles.txt messages, screen fades, game title, train gauge
src/menu.c        title screen, pause menu and dialogs
src/sound.c       channels, 3D sound, sentences.txt speech, music
src/npc.c         monsters, NPCs, items: AI, talking, following, scripted sequences
src/nav.c         node graph routes (A*)
src/player.c      health, HEV suit, damage, items, health/armour HUD
src/weapons.c     weapons, projectiles, view model, ammo HUD, effects and env_sprites
src/skill.c       skill.cfg
valve_sdk/        files from Valve's Half-Life SDK (see valve_sdk/LICENSE)
tools/            bsp2n64.py, mdl2n64.py, ui2n64.py, spr2n64.py, sky2n64.py, spr.py, navgen.c, build_assets.py,
                  ps2h2h.py + bs2bsp.py (the PS2 version's Head-To-Head maps and characters)
assets/           title screen and menu art, the pad's button icons (buttons/), menu sounds and music, Head-To-Head menu art, Crimson (crimson.bsp)
builder/          the ROM builders: Windows (hl64builder.c, packer, build_windows.sh), Linux/macOS (build_unix.sh + tools/builder_gui.py)
test/             PC test harness: runs the same game code on a converted map
```

The only change to Valve's files is in `pm_defs.h`: `MAX_PHYSENTS` is wrapped in `#ifndef` so the
N64 build can use 128 entries instead of 600 (only nearby brush entities are passed in, as the PC server does), to save RAM.

## Legal

This project contains code from Valve's Half-Life 1 SDK, distributed under Valve's SDK licence
(`valve_sdk/LICENSE`): non-commercial use only, with the licence included. A ROM built with
`tools/build_assets.py` contains converted Half-Life game data from *your* copy of the game (and,
with Head-To-Head, from your copy of the PS2 version).
Keep it for personal use and do not distribute it. Half-Life is a trademark of Valve
Corporation. This is an unofficial fan project, not affiliated with Valve or Nintendo.
