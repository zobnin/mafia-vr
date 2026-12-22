# Mafia VR

A standalone VR port of *Mafia: The City of Lost Heaven* (2002) for Meta Quest 2
and Quest 3. The game runs entirely on the headset.

**All core gameplay mechanics work**, including driving, shooting, melee combat
and interacting with the world. So far, only about half of the story has been
tested.

## Playing in VR

- **On foot**, click the right stick to switch between first and third person.
  In first person, aim with the right Touch controller. In third person,
  aim by turning your head without changing Tommy’s direction of travel.
  The rifle scope uses the right controller in both views. Set the snap angle
  or choose smooth turning for both views under **Options → VR → Stick Turning**.
- **In a car**, click the right stick to cycle between the cockpit and exterior
  cameras. Changing the driving camera leaves your on-foot view unchanged.
- **Melee combat** in first person follows your hand. Equip a baseball bat
  and swing your right controller to strike. With brass knuckles equipped,
  a quick forward punch also works.

**First-person hands are currently visible only in the car**, on the
steering wheel. On foot, you see only the weapon you’re holding.

Open **Options → Controls** to [remap Touch buttons](quest/README.md#remap-touch-buttons)
separately on foot and in a car. See the [default controls](quest/README.md#default-controls)
for movement, weapons, driving and camera options.

## Quest 3 performance

At the native resolution of **2064 × 2208 per eye**, the game runs at **72 FPS**
most of the time. At night or in heavy traffic, it can drop to about **50 FPS**.

## Fixes to the original game

- **Vincenzo’s shotgun handoff.** At Salieri’s, Vincenzo could walk past his
  spot at the counter and get stuck against the wall, leaving the player
  unable to move. He now steps back into position so the scene can continue.
- **Flickering bar stools.** During the celebration after the *Fair Play*
  race, the bar and the cutscene both placed stools in the same spots with
  different lighting. The game now draws just one set.
- **Dropped umbrellas.** An open umbrella could balance upright on its handle.
  It now tips over and rests on the handle and the rim of the canopy.
- **Square sun flares.** Sun flares are off by default. If you enable
  **Lens Flare** in [Options → VR](quest/README.md#vr-settings), the edges
  fade out in a circle to hide the square corners of the textures.

## Getting started

You need your own Steam copy of **Mafia 1.2**. This repository contains no
game files.

1. [Download the latest APK](https://github.com/zobnin/mafia-vr/releases/latest)
   or [build it yourself](quest/README.md#build). Install it on the headset.
2. Copy the installed Mafia folder or a ZIP of it to `Download` on the Quest.
   Leave about 3 GB free in addition to the source copy.
3. Open **Mafia VR** under **Unknown Sources**. Select **Choose ZIP** or
   **Choose folder**, then select your copy. When the import finishes,
   select **Play in VR**.

The [installation guide](quest/README.md#install-and-launch) also covers
USB import and where to find your saves.

## TODO

- [ ] Show Tommy’s hand on foot in first person and let players throw a
      bare-fisted punch by swinging the right controller.

## Credits and license

Mafia VR is based on [The Familia](https://github.com/rzrbld/TheFamilia)
by Aleksandr Petruhin. The [original PortMaster README](docs/PORTMASTER.md)
covers the Linux handheld version.

Illusion Softworks created *Mafia*. This unofficial port uses
[PCRecomp](https://github.com/sp00nznet/pcrecomp) to translate the original
PC binaries to ARM64. The [MIT license](LICENSE) covers the port’s own code.
The original game and its translated code remain outside that license.
See [third-party notices](THIRD_PARTY.md) for the other components.
