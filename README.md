# Mafia VR

A standalone VR port of *Mafia: The City of Lost Heaven* (2002) for Meta Quest 2
and Quest 3. The game runs entirely on the headset.

**You can play the game from start to finish in VR.** All gameplay mechanics
work, including driving, shooting, melee combat and interacting with the world.

<a href="https://buymeacoffee.com/zobnin"><img src="https://cdn.buymeacoffee.com/buttons/v2/default-yellow.png" alt="Buy me a coffee" height="40"></a>

## Playing in VR

- **On foot**, click the right stick to switch between first and third person.
  In first person, aim with the right Touch controller. In third person,
  aim by turning your head without changing Tommy’s direction of travel.
  The rifle scope uses the right controller in both views. Set the snap angle
  or choose smooth turning for both views under **Options → VR → Stick Turning**.
- **Tommy has a full body in first person.** Look down to see his torso, arms
  and legs as he walks, runs, crouches or jumps. His upper body follows your
  headset, his hands follow both controllers and his fingers respond to the
  grips and triggers. Where available, Tommy wears the matching cutscene outfit.
- **Hold weapons with both hands.** In first person, Tommy automatically
  grabs the weapon when you bring your left hand into position. For a pistol
  or revolver, place it beside your shooting hand. For a long gun, reach for
  the fore-end. On a bat or crowbar, reach just above your right hand.
  Move your left hand away to let go. Your right hand controls the aim or swing.
- **Swing melee weapons to attack.** Swing your right controller to strike
  with a bat, crowbar, knife or broken bottle. No trigger press is needed.
  To punch, squeeze either grip and throw a jab, inward hook or uppercut. Use your
  right fist for brass knuckles. In first person, you can still punch with
  your free left hand while holding a weapon. Hits register on contact, once
  per strike. Faster strikes deal up to the damage of a fully charged hit.
  A short pulse in the striking hand confirms damage.
- **In a car**, Tommy grips the steering wheel in the cockpit. Click the
  right stick to switch between cockpit and exterior cameras. Changing the
  driving camera leaves your on-foot view unchanged.
- **Weapon selection** uses the right stick up or down. Hold **X** and
  squeeze the **right grip** to crouch. The grips alone are free for your hands.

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

## Credits and license

Mafia VR is based on [The Familia](https://github.com/rzrbld/TheFamilia)
by Aleksandr Petruhin. The [original PortMaster README](docs/PORTMASTER.md)
covers the Linux handheld version.

Illusion Softworks created *Mafia*. This unofficial port uses
[PCRecomp](https://github.com/sp00nznet/pcrecomp) to translate the original
PC binaries to ARM64. The [MIT license](LICENSE) covers the port’s own code.
The original game and its translated code remain outside that license.
See [third-party notices](THIRD_PARTY.md) for the other components.
