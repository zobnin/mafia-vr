# Mafia VR on Quest 2 and Quest 3

Experimental standalone Android ARM64 build. The game runs locally on the
headset. [Download the APK](https://github.com/zobnin/mafia-vr/releases/latest)
or build it with your installed copy of Mafia 1.2. The APK contains code
translated from the original PC binaries. You still need to import your
own Steam game files. Keep locally built APKs private.

## Build

Use Linux, Python 3.11+ with `pefile` and `capstone`, a JDK compatible with
the Gradle wrapper, the Android SDK (platform 36, CMake 3.22.1, NDK
29.0.14206865 and platform-tools), Make, curl, unzip and tar.
Set `ANDROID_HOME` if the SDK is outside `~/Android/Sdk`. The build uses
[PCRecomp](https://github.com/sp00nznet/pcrecomp) for translation. The first
Quest build used revision `a23ba8b9f765946714590b475222050608df9bfa`.

From the repository root, point `game` at the folder containing the actual
Game.exe, LS3DF.dll, IJoy.dll, rw_data.dll, archives and sounds. A Steam
installation can have a second Mafia directory inside the first.

```sh
game="$HOME/.local/share/Steam/steamapps/common/Mafia/Mafia"
export PCRECOMP=/path/to/pcrecomp
quest/prepare.sh
python3 -P tools/translate.py "$game" --out build/quest/gen
python3 quest/compact.py
quest/build-native.sh
(cd quest && ./gradlew :app:assembleDebug)
```

The translation and compilation steps can take several minutes. The optional
`compact.py` step shares identical translated function bodies within each
compilation unit. The build uses five compile jobs by default. Set `JOBS` to
adjust memory usage. For runtime-only changes, repeat the last two commands.
Gradle packages the native libraries already installed under `build/quest/jni`.

If you generated the translation before the sprite or umbrella hooks were added, run
`python3 -P tools/native_hooks.py build/quest/gen` once before rebuilding
the native libraries. Fresh translations include the hooks automatically.

The camera and control hooks depend on the [1.2 layouts](../docs/BUILDING.md).
The Steam Game.exe used for development has SHA-256
`303eb95ee2de3433511ce0cb518921dcb96b62b0f64ebfcc436723ff5083f298`.
Use the same modules at build time and on the device.

## Install and launch

Install the APK on the headset and open **Mafia VR** under Unknown
Sources. The first launch opens a 2D panel on Quest. Existing installations
made with `install.sh` are detected automatically.

GitHub releases and local debug builds use different signing keys. Android
cannot install one over the other. If you switch builds, back up
`userdata/` before uninstalling, then restore it after installation.

1. Copy the installed Steam **Mafia** folder or a ZIP of that folder to
   **Download** on the headset. Either the outer `Mafia` folder or its inner
   `Mafia` folder works. Keep the archives, movies, DLLs and `sounds` together.
2. Select **Choose ZIP** or **Choose folder**. Grant access to that item.
   Allow about 3 GB of free space in addition to the source copy. A single
   ZIP avoids opening thousands of individual files through Android.
3. Wait for the import to finish, then select **Play in VR**. You can now
   delete the source copy from the headset.

If the system file picker is missing, launch the app once, then copy the
folder or ZIP over USB into
`Android/media/io.github.thefamilia.quest/Import/` on the headset. Reopen
the app and select the copy listed under **From headset**. An item in this
folder keeps the panel available for reinstalling. Empty it to go straight
to VR on future launches.

The importer targets the original Steam 1.2 files. It checks the translated
modules against the APK's `modules.json`, verifies the archives and videos
against [the Steam checksums](app/src/main/assets/steam.json), and checks
the audio headers and file counts. Disc images and store setup programs
are unsupported. The import uses a temporary directory and only replaces
`data/` after verification. The next launch recovers an interrupted swap.

Developers can also select a headset from `adb devices -l` and use the
existing shortcut. Omit the second argument to update just the APK.

```sh
quest/install.sh "$serial" "$game"
adb -s "$serial" shell am start -n io.github.thefamilia.quest/.InstallerActivity
```

The directory
`/sdcard/Android/data/io.github.thefamilia.quest/files/` holds the game in
`data/`, saves and settings in `userdata/`, and the latest run's
`familia.log`. Back up `userdata/` before uninstalling or clearing app data.

## APK updates

On a cold start the panel checks the latest stable GitHub release for up
to 2.5 seconds. Offline launches continue automatically. Choose **Download
and install**, **Later** or **Skip this version**. Android asks for
confirmation before replacing the app. Updates leave game data, profiles
and settings in place. Starting the immersive activity directly uses the
same check. Resuming a game or running a scripted debug test skips it.

The default feed is `zobnin/mafia-vr`. Set `-PquestUpdateRepo=owner/repository`
at build time to use another public GitHub repository. The feed expects
a tag `vX.Y.Z` and an asset named `TheFamilia-Quest-vX.Y.Z-arm64-v8a.apk`.
The download must match the asset size and GitHub SHA-256 digest, or the
matching `.apk.sha256` file if the digest is absent. The APK must have the
same package and signing certificate, a higher `versionCode`, and a
`versionName` of `X.Y.Z`. A missing release or an unreachable feed has no
effect on the local installation. No APK or game files are uploaded.

Run `:app:testDebugUnitTest` from the Quest Gradle project for offline
import, recovery, release selection and download integrity tests.

## Controls and rendering

Use the left stick to navigate, A to accept and B to go back. An amber
outline replaces the underline on the selected control and also highlights
video and audio sliders. On first
launch, move the cursor onto **OK** with the right stick and click the
right trigger to accept the default profile name. Press **A** on the right
controller to skip a cutscene. A tap during the opening fade is queued
until the scene accepts it. Release A between scenes. The left Menu
button pauses the game.

### Remap Touch buttons

Open **Options → Controls** from the main menu or while paused. Select
**On Foot** or **In a Car** with the left stick and A. Highlight an action,
press and release A, then press the Touch button, grip, trigger or stick
click you want to use. The two actions swap buttons. Press the left Menu
button to cancel while waiting for input.

The map button also controls the right-stick shortcuts and modifies the
crouch button in VR. Finger movement always follows the physical grips
and triggers, even after swapping the buttons. On foot in VR, the
view button switches cameras on a tap and shows objectives on a hold.
On the virtual screen, press it once for objectives. The on-foot hints
show the weapon controls for the current screen mode. Assigning
a pedal to a digital button gives full throttle or braking when pressed.
Stick directions, tracked aiming, menu navigation, cutscene skipping and
the two-stick screen shortcut stay fixed. **Guide** lists menu controls
and VR gestures.

Changes take effect immediately and persist across game profiles in
`userdata/quest-controls.cfg`. **Reset on foot** and **Reset car** each
restore only the current page. Quest leaves the original profile's PC
bindings intact and uses its own Touch layout.

### Default controls

| Touch input | On foot | In a car |
|---|---|---|
| Left stick | Move relative to Tommy's heading, tilt for speed | Steer progressively |
| Right stick left / right | Snap or smooth turn in both views (default 45°) | No camera movement |
| Right stick up / down | Next / previous weapon, zoom in / out while scoped | Unassigned |
| Headset | Look around, aim guns in third person | Look around |
| Right Touch pose | Aim in first person or through the scope, swing or punch in VR | Unused |
| Left Touch pose | Punch with a free hand or reach for a firearm, bat or crowbar to support it automatically | Unused |
| Right / left trigger | Fire or throw / toggle rifle scope | Accelerate / brake or reverse |
| B | Reload | Toggle speed limiter |
| A | Climb an obstacle or jump | Handbrake |
| X | Tap to open / close map | Tap to open / close map |
| Y | Interact, enter car | Stop engine, then exit |
| Left / right grip | Close the corresponding hand | Look left / right, hold both to look back |
| Hold X + right grip | Crouch | Unassigned |
| Click left stick | Toggle run | Horn |
| Click right stick | Switch between first and third person | Cycle camera |
| Press and hold right stick (R3) | Objectives | Same as a click |
| Hold X, move right stick left / right | Unassigned | Shift down / up |
| Hold X, move right stick up / down | Holster / drop | Down toggles manual gears |

On the flat screen the left grip still opens the inventory, the right
grip crouches and the right trigger attacks.

Both Touch controllers vibrate when Mafia sends force feedback for weapon
recoil, hits and vehicle impacts. When effects overlap, the stronger one
takes precedence. Sustained vehicle effects play for one cycle (up to
200 ms). Steering spring and friction simulate resistance on a wheel and
stay silent on Touch.

Tap X on the left controller to show or hide the map on foot or in a car.
Using X with the right stick leaves the map as it was.

In first person, press A with the left stick centred to jump straight up.
Tilt the stick to jump about 4 m on level ground in any direction without
turning the camera. If Tommy is crouching, stand up first.
You can move again as soon as he lands. Double-tapping left or right keeps
Tommy strafing. Third person keeps the original jumps and sideways rolls.
In both views, takeoff and landing cause no controller vibration.

In either view, face a climbable ledge and press A to climb onto it.
In first person, Tommy climbs at 1.5 times the original speed. On a
high ledge you can move again after about 0.9 seconds. The camera follows
Tommy as he dips, pulls himself up and rocks back.

In **Just for Relaxation — The Harbor**, back the truck up to the loading
platform and wait for the foreman to leave. Face a Scorsese Import crate
and press Y on the left controller. If several crates are within reach,
select **Pick up box** with A. In first person Tommy holds the crate
below eye level with both hands. You can look around freely while carrying
it. The crate moves with Tommy and turns with the right stick.

Follow the amber arrow into the truck bed, toward the cab for the first
crate. When the arrow changes to a button, press it to put the crate down.
Tommy's hands then follow your controllers again in first person. Both
VR views show your current **Interact** binding (Y by default).

Inside the elevated train, use the left stick to walk and the right
stick to turn. The view stays in first person until you get off.
At a stop, stand near an open door, face it and press **Interact**
(Y by default). Stepping onto the platform restores your walking view.

To leave a car, come to a stop and release the accelerator. Press Y on the
left controller to switch off the engine, then press Y again to get out.
If the engine is already off, one press is enough. Click both sticks
together to recenter and toggle between the virtual screen and stereo.

The stereo HUD plane sits about 12° below eye level, inside the field of
view shared by both eyes. On foot and in every exterior camera the HUD
keeps its original layout. Switching out of the cockpit returns the radar
and compass to the upper left, the mission stopwatch to the upper right,
the driver status to the lower left and the gauges to the lower right.
The radar, compass and stopwatch sit 8% of the HUD width closer to the centre.

In the cockpit the radar and compass sit to the left of the steering wheel.
The speedometer, fuel gauge, gear indicator, stopwatch, driver status and
frame counter sit on the right. Crew health bars and numbers stay
together below the gauges. Their placement follows the car and uses
the steering column and driver's seat as reference points. Turning or
leaning changes the viewing angle. Directions, messages, subtitles and
menus stay on the HUD plane. The counter reports game frames once per
second. A stereo pair counts as one frame.

The radar shows nearby vehicles in their original colours. Wider markers
make them easier to see at headset resolution.

In Fair Play the track edges and the other cars share the radar in both
cockpit and exterior views. The Miller carries the radar and gauges on
opposite sides of the wheel. The rival's Bugatti fits both clusters inside
the rim. The damage bar sits below the radar. Race time, lap times,
position and lap count stay together on the upper-right HUD.

In-engine cutscenes omit the cinema bars. Black fades, the orange flash
when the tanker explodes in `15i` and the white fades in `08b` and `20x`
cover the entire view in both eyes. Titles, subtitles and the photos in
`08b` stay on the HUD plane.

During the newspaper montages in `i04`, `15a` and `20x`, the background
stays black in every direction. Opening the pause menu hides the papers
until play resumes.
At Salieri's, each paper appears as its animation begins. When the
camera cuts to the bar, the stack under the table disappears and the
newspaper in Salieri's hands stays visible.

Local lamp glows follow their scene nodes with per-eye depth during
gameplay and cutscenes.
The virtual screen and prerecorded videos keep their original framing.

At checkpoints such as 11-03 and 11-05, the screen stays black while the
mission script moves Tommy out of a temporary car. The scene fades in
with Tommy already on foot.

The hanging chains at Salieri's, on the crane and at the factory entrance
stay upright when you lean or turn your head. Lamp housings behave the same
way. These flat objects turn horizontally as your character walks around
them so they remain visible from either side. Lamp glows still face the viewer.

Trees that used to turn towards the camera now use two fixed, double-sided
planes at right angles through the trunk. The game builds these meshes in
memory when loading the models. Existing crossed trees keep their original
geometry.

Foam and boat wakes lie on the water surface. Wave crests stay upright
so they rise above the water. In the hotel bathroom cutscene, the foam
follows the scripted camera and stays in place as you move your head.
Fountains and spray keep their original behaviour.

In the celebration after the Fair Play race, the bar stools at Salieri's
used to flicker because the room and the cutscene each supplied a copy
with different lighting. When both copies occupy the same spot, the
renderer draws only the cutscene stool.

In **15-03 You Lucky Bastard! – Vincenzo**, the armory chair stays
hidden while the cutscene shows Vincenzo on its animated copy. The
room's own chair returns when the scene ends or you skip it.

When Vincenzo brings the sawn-off shotgun to the counter at Salieri's,
he can slide past his mark and get stuck by the wall. If that happens,
he moves back along the counter so the dialogue can continue. The game
still handles the turn, the handoff and the return of player control.

In stereo, a fixed exterior view shows Tommy getting in and out of a car,
picking a lock, changing seats or climbing out of a wreck. The same view
shows Tommy pulling a driver or passenger out, or someone pulling Tommy
out. Head tracking remains active throughout. A short fade returns you to
the cockpit or your selected walking view once the animation finishes.
For flat steering wheels the cockpit renderer reads the cutscene
props and their textures from the installed game. The taxi uses `volant`,
the Blackhawk uses `FMVvolant` and the Cadillac roadster uses `FMVvolant2`.
Other cars use a similar style based on the vehicle family. Each prop
follows the animated wheel and keeps the car's steering column.
Other views and unrecognised meshes keep the stock model.

In the cockpit Tommy's hands follow the size, tilt and position of the
rim, including on flat wheels with a mirrored back. The renderer adjusts
his elbows and wrists for the driving pose only. If a mission script puts
Tommy back behind the wheel in a static seated pose, the game resumes its
steering animation when you regain control. Shooting, entering and leaving
a car, exterior views and cutscenes keep their original animations.

Click the right stick once for the second chase view. Further clicks
cycle through the remaining stock views and back to the cabin. Grips let
you glance left and right. Hold both to look back through the rear window.
Release one to look to the other side, or both to face forward again.
Turning your head never steers the vehicle.
Steering, accelerator and brake use smoothed analog input. Small steering
corrections are gentler around centre. In first person, glass keeps 50% of
its original opacity in open cars, including the Lassiter V16 Charon hearse.
Enclosed cabins keep 12%. Convertibles follow the position of the roof.
The renderer follows the car's marked glass panels and also checks for
unmarked glass near the driver's seat. These windows still test against
the car body but leave the depth buffer unchanged so bridge railings
drawn later stay visible. Exterior views retain normal glass.

When a pedestrian drops an open umbrella, it tips onto its handle and
canopy rim. The game uses the umbrella's shape for ground contact and
keeps the original animation while the pedestrian carries it.

In the villa (`mise11-vila`), shattered glass settles on the window sill
when the game's collision test misses the narrow frame. The upper and
lower panes share the same sill.

On foot in stereo, click the right stick to switch between first and third
person. Hold the click for at least 0.35 seconds to see objectives. The
walking view starts in first person and is independent of the driving view.
In both views, flick the right stick up or down once to cycle weapons
when the scope is closed.
Return the stick to centre before the next selection.
Flicking the stick while a script controls Tommy won't trigger a snap
turn when you regain control. The left stick controls direction and speed.
In first person, switching or holstering a weapon takes effect in the
same tick that the game accepts the change.
Inventory limits and reload timing stay the same.
In first person, a nonlethal hit still costs health, but Tommy can keep
moving and firing through it. A red arc and a soft glow point toward
the attacker relative to your head, with front at the top and rear at
the bottom. They fade over 0.8 seconds. An unknown source produces a
ring. First person hides Tommy's blood spray and screen splatter.
Other characters and the third-person view retain their usual effects.
Crouching lowers the viewpoint from 1.68 m to 1.03 m over 240 ms.
In first person on foot, Tommy's torso follows headset motion and both
hands follow Touch. Turning your wrist rotates the hand fully. The sleeve
turns gradually from the elbow to the cuff, keeping the elbow crease in place.
Tommy grabs the weapon automatically when your left hand is in position.
For a pistol or revolver, bring your left controller beside the right one.
Tommy cups his shooting hand below the trigger guard. For a long gun,
reach for the fore-end. On rifles and shotguns his right wrist sits
beside the stock and his left palm supports the wood from below.
On a bat or crowbar, reach for the handle just above your right hand.
For a plank, grab the opposite edge. Move your left hand away to let go.
The right controller sets the aim and drives the swing.
Losing tracking on either side releases the two-handed hold.

The suit, suit with hat, overcoat, taxi uniform and work clothes use the
more detailed cutscene models from the installed game. Each hand blends
four poses. Squeezing the grip curls the fingers and the trigger moves
the index finger. Holding an item closes the right hand around its
handle. With brass knuckles, the right hand closes fully into a fist.
Squeeze a grip fully to tuck the index finger into the fist. Special
outfits and missing model or texture files keep the original VR mesh.

Looking down bends the upper back while the hips stay over the feet.
For the first-person view, the renderer builds a separate surface from
the selected mesh. It removes the head, hat and neck, follows the
outfit's neckline to close the collar with a recessed lining, and adjusts
the front of the jacket for clearance around the eyes. The game files
and the meshes used by third-person and scripted views stay intact.

The renderer solves the elbows and knees with two-bone inverse kinematics.
Actual travel sets the pace. When Tommy runs, he leans forward, pushes
off his toes and lifts both feet clear of the ground between strides.
He takes longer steps as he speeds up. Click the left stick to toggle
running. His hands still follow the controllers.

Tommy lifts a knee to clear ledges, bends both knees during a jump
and absorbs the landing at the hips. Both feet use the
player's ground height, so they can float or clip on individual stairs.
You can play seated or standing. Lowering the headset moves your view
without bending Tommy's knees. Use **Crouch** (X + right grip by default)
to lower both Tommy's body and his collision height.
Body sway leaves the camera and shot direction unchanged. The renderer
submits the skin and weapon separately with scene lighting and depth.
Tommy's shadow includes his head and follows the VR pose of his body
and both hands. The renderer restores the original pose after each draw.
The scope, vehicles, trains and scripted camera views keep their own rendering.

In third person, turn your head to aim a gun. The crosshair stays 10 m
straight ahead of the headset. You can look up at a window or shoot to
one side while walking straight ahead. The right stick still turns Tommy
and the exterior camera together. If Tommy has lowered his gun, a short
trigger press raises it. Press again to fire. Aiming works even when the
headset loses sight of the right controller.

In VR, equip the Mosin-Nagant and tap the left trigger in either walking
view to open the scope. Point the right controller to aim and press the
right trigger to fire. The scope starts at 4×. Flick the right stick up
to zoom in or down to zoom out, returning it to centre between steps.
The number below the circular sight shows the current magnification
(2×, 4× or 8×). Tap the left trigger again to return to your previous
view. Your zoom setting lasts until you quit the game. If the right
controller loses tracking, magnification and firing pause until it returns.

You see Tommy in third person when he kicks in a door or reaches for
an item, including the keys in the bank and medicine in first aid kits.
His weapon stays out of sight during the reach. The keys move from the
hook to his hand when he takes them. He uses first aid kits empty-handed.
The camera also switches to third person when he climbs out of Carlo's
apartment window (`mise13-zradce`). Your selected walking view returns
after each animation.

In **09-05 A Trip to the Country – Return Journey**, Tommy fires from
the truck bed while Paulie drives. Press the right trigger to shoot and
B to reload. In stereo, click the right stick to switch views. Aim with
the right controller in first person or use both axes of the right stick
in third person. The first-person view faces the tailgate as the truck
turns. Turning your head lets you look around without moving the gun.
In first person, you can fire once the camera is attached to the truck
and the headset is tracking the right controller.

At the airport (`mise16-letiste`), get into the front passenger seat of
Paulie's car. Tommy takes out the Thompson automatically as the chase
begins. In first person, you stay in the cabin and fire through the
windscreen. The first shot forward cracks the glass and the second
shatters it. Aim at the plane's two engines with the right controller,
hold the right trigger to fire and press B to reload. Click the right
stick to switch between first and third person.
The takeoff timer keeps at least 15 seconds in reserve until you board,
so a delay on foot won't leave Paulie chasing an empty runway. The
plane still takes off when Paulie's car gets close.

In VR, squeeze either grip to make a fist, then punch forward, hook inward
or throw an uppercut up and forward. Keep the grip squeezed through the
stroke. Moving an open hand, turning your wrist, leaning or pulling back
after a jab won't punch. Both hands share the game's combo timing, so
punching with both at once counts as one attack. The triggers alone
cannot start a melee attack. If you draw a gun with the trigger held,
release it before firing.

With brass knuckles, punch forward with the right hand. In first person
you can also punch with your free left hand while holding a weapon in
your right. The left hand deals bare-fist damage. If your left hand is
supporting the weapon, pull it away before starting a punch.

In first person, the first player tick that recognises a strike checks the outward path
already travelled, including the curve of a hook. Each subsequent tick
checks only new travel. Contact runs Mafia's normal target, collision
and damage checks immediately. A single strike can hit once. A block
or an impact against scenery also ends the strike.

Swing the right controller to use a bat, crowbar, knife or broken bottle.
Equipped melee weapons need no grip press. A standard swing needs at least
12.5 cm of hand travel within 85 ms. Aim for at least 2.5 m/s on a
sustained swing or 3.34 m/s on a short flick.

In first person, the baseball bat also responds to a shorter swing with
a quick turn of the wrist. Within 85 ms, move the hand at least 6 cm at
1.15 m/s or faster and the tip at least 18 cm at 3.34 m/s or faster.
Turning the wrist in place cannot start a strike. The game checks ten
points along the bat and follows the tip through the end of its outward
arc, even as the handle starts to come back. Hand speed still sets damage.

In first person, you can pull a melee weapon back or raise it overhead
and swing straight into a strike. An empty windup neither advances the
combo nor delays the strike. If you hit something on the way back, the
usual recovery time applies, including when an opponent blocks the blow.
The minimum interval between attacks is 220 ms with fists or brass knuckles
and 320 ms with a melee weapon. The fourth attack in a chain is a finisher.
A gap of 1.2 seconds resets the chain. Third person uses the original
character animation, collision path and damage. Only this view queues
a follow-up gesture for up to 200 ms while waiting for the animation.

In first person, the fastest part of the outward movement up to contact
sets the damage bonus. Speed is averaged over up to 55 ms of movement,
excluding movement shared with the headset.
For bats and blades, ordinary damage rises smoothly from 1× at 2.5 m/s
to 1.5× at 3.5 m/s and 2× at 4.5 m/s. Fists and brass knuckles use
the same curve from 1.15 to 3.65 m/s. The bonus stops at the game's
charged damage and does not stack with an already charged hit or combo
finisher. A hit that costs the opponent health gives the striking hand
a short pulse. Faster hits give a stronger pulse.

In first person, a wall between you and the hand or between the grip
and a weapon's contact point blocks that strike there. After a miss,
only the new part of the swing can hit a target.

Grenades and Molotov cocktails still use the right trigger. For a Molotov
cocktail, hold it for more than 0.4 seconds and release. A shorter press cancels
the windup. The game controls the release and flight.

In first person, point the right Touch controller to aim independently of
your gaze. Both eyes see the crosshair 10 m from the controller along
the barrel. The sight can move off-screen. If the headset loses track of
the controller, the weapon stays visible at the lower right. The sight
disappears and firing pauses until tracking returns.

In both walking views, the crosshair stays at a fixed distance as you aim
across railings or past the edge of cover. It stays level as you tilt
your head or roll your wrist. The gap between its strokes follows the
game's spread. Press the right trigger to fire. The game finds the target
under the crosshair as seen from between your eyes. The shot travels
from the muzzle toward that point. Weapon spread and cover in front of
the muzzle can still affect where the shot lands.

In first person in a vehicle, aim along the barrel. The flash and smoke
start at the tracked muzzle, including when firing from the moving truck.
The smoke then drifts independently of the weapon.

The virtual screen retains the game's
external camera and continuous right-stick look. On that screen click the
right stick for objectives and hold X while moving it left or right to
cycle weapons.

New installs and the original Quest low preset start at maximum graphics quality.
Changes made afterwards in Options → Audio & Video are kept.
Stereo rendering compensates for the wider visibility angle when choosing
object detail. Mipmapped world textures use trilinear filtering and up to
8× anisotropy. The base colour uses a half-level bias towards sharper
textures except on alpha-tested surfaces.

### VR settings

Open **Options → VR** from the main menu or the pause menu. Select a value
with the left stick and press A to cycle through the choices. Changes apply
immediately. **Reset to Defaults** restores all VR settings and leaves
the regular controls, audio and graphics preferences unchanged.

**Video**

* **Resolution** sets the size per eye. It starts at the physical panel
  resolution of 1832 × 1920 on Quest 2 and 2064 × 2208 on Quest 3. Lower
  choices include the OpenXR recommendation when smaller, 1440 × 1440 and
  1280 × 1280. The game keeps the current size if allocation fails.
* **Refresh Rate** starts at the system rate and lists the frequencies
  reported by OpenXR. The headset may display repeated frames when the
  game cannot reach the selected rate. The FPS counter shows game frames.
* **Lens Flare** is off by default. Turn it on to see coloured rings when
  looking towards the sun. The rings fade at the edges to hide the square
  texture corners. Lamp glows stay visible either way.
* **Subtitles** are off by default. Turn them on to see dialogue on the HUD
  in VR and on the virtual screen. The original PC profile stays unchanged.

**Controls**

* **Stick Turning** applies to both first and third person on foot. Choose a
  snap angle of 15°, 30°, 45° (default), 60° or 90°. Return the right stick
  to centre between turns. Choose **Smooth** for continuous turning.
  Push the stick further left or right to turn faster, up to 120° per second.
* **Crosshair** starts on. Turning it off hides both the fixed-distance VR
  crosshair and the original HUD sight. In first person, shots then follow
  the barrel directly. In third person you still aim with your head.
  This setting has no effect on the rifle scope.

The game saves these settings in `userdata/quest-display.cfg`. It reads
older numeric profiles and writes named settings such as `turn=smooth`,
`turn=snap 30`, `lens_flare=on`, `subtitles=on` and `crosshair=off` the next
time you change a setting.

### Rendering

Menus and videos use a 4:3 panel. In stereo mode the renderer targets a
texture array with two layers. It adjusts the LS3D camera for
visibility, renders both views with GLES multiview and restores the camera
for simulation. In first person the player tick and the visible equipped
model use the right controller's OpenXR aim pose. In third person on foot,
the player tick traces from the tracked exterior camera and the game
fires from the animated muzzle. Both poses use the predicted display time.
During play OpenXR paces frames in place of the game's 16 ms minimum.

The GLES thread runs the driver on the same EGL context and pbuffer used
to create the OpenXR session. At Present it finishes queued draws, submits
the image and acquires the next one. The game thread then samples input
and poses. If EGL cannot transfer the context, the game tries to restore
it on the game thread. Check `[glthread]` in `familia.log` for the active
mode. Setting `FAMILIA_GLTHREAD=0` before startup disables the worker.

For stereo world draws the game uploads the world-view transform and
OpenXR supplies each eye's projection. Switching back to the virtual screen
restores the game's projection.

LS3D updates some static city buffers when you drive into a new district.
Four closely spaced updates put a buffer in the GPU streaming ring. After
three full frames without a write, the next draw updates the static GPU
copy with all pending changes. This keeps occasional updates during a long
drive from turning into permanent per-frame uploads.

Face groups that share frequently rewritten 24- or 32-byte vertices reuse
one copy of the buffer (up to 128 KiB) in the current ring segment. Unlocking
the buffer, changing the stride or rotating the ring invalidates that copy.
Full copies can use up to 2 MiB per frame, half a segment. Further misses
upload just the requested vertex range. The log reports streamed bytes and
mid-frame rotations under `[stream]`, and static buffer updates and reused
vertex ranges under `[gpu]`.

## Developer checks

```sh
cc -std=c11 -Ibuild/quest/deps/loader/prefab/modules/headers/include \
    quest/checks/view_math.c -lm -o build/quest/check-view
build/quest/check-view
cc -std=c11 quest/checks/trees.c -o build/quest/check-trees
build/quest/check-trees
cc -std=c11 $(pkg-config --cflags sdl2) quest/checks/controls.c -lm -o build/quest/check-controls
build/quest/check-controls
cc -std=c11 quest/checks/wheel.c -lm -o build/quest/check-wheel
build/quest/check-wheel
cc -std=c11 -O2 -fno-strict-aliasing -Ithird_party/pcrecomp/recomp32 -Ithird_party/pcrecomp/win32hle \
    quest/checks/grip.c quest/native/grip.c -lm -o build/quest/check-grip
build/quest/check-grip
cc -std=c11 -O2 -fno-strict-aliasing -Ithird_party/pcrecomp/recomp32 -Ithird_party/pcrecomp/win32hle \
    quest/checks/body.c quest/native/body.c quest/native/body_mesh.c quest/native/costume.c -lm -o build/quest/check-body
build/quest/check-body
cc -std=gnu11 -ffunction-sections -Wl,--gc-sections \
    -Iruntime -Ithird_party/pcrecomp/recomp32 -Ithird_party/pcrecomp/win32hle \
    quest/checks/display.c quest/native/display.c -lm -o build/quest/check-display
build/quest/check-display
cc -std=c11 -O2 -fno-strict-aliasing -Ithird_party/pcrecomp/recomp32 -Ithird_party/pcrecomp/win32hle \
    quest/checks/armory.c quest/native/armory.c -lm -o build/quest/check-armory
build/quest/check-armory
cc -std=c11 -O2 -fno-strict-aliasing -DFAMILIA_QUEST -Ithird_party/pcrecomp/recomp32 -Ithird_party/pcrecomp/win32hle \
    quest/checks/umbrella.c runtime/native_umbrella.c -lm -o build/quest/check-umbrella
build/quest/check-umbrella
cc -std=c11 -O2 -fno-strict-aliasing -Ithird_party/pcrecomp/recomp32 -Ithird_party/pcrecomp/win32hle \
    quest/checks/glass.c quest/native/glass.c -lm -o build/quest/check-glass
build/quest/check-glass
clang -std=gnu11 -O2 -fno-strict-aliasing -ffunction-sections -fdata-sections -Wl,--gc-sections -DFAMILIA_QUEST \
    -Iquest/native -Iruntime -Ithird_party/pcrecomp/recomp32 -Ithird_party/pcrecomp/win32hle \
    $(pkg-config --cflags sdl2) quest/checks/draw.c runtime/gl_load.c -lm -o build/quest/check-draw
build/quest/check-draw
clang -std=gnu11 -O2 -fno-strict-aliasing -ffunction-sections -fdata-sections -Wl,--gc-sections -DFAMILIA_QUEST \
    -Iquest/native -Iruntime -Ithird_party/pcrecomp/recomp32 -Ithird_party/pcrecomp/win32hle \
    $(pkg-config --cflags sdl2) quest/checks/stream.c runtime/gl_load.c -lm -o build/quest/check-stream
build/quest/check-stream
clang -std=gnu11 -O2 -fno-strict-aliasing -ffunction-sections -fdata-sections -Wl,--gc-sections \
    -Ithird_party/pcrecomp/recomp32 $(pkg-config --cflags-only-I sdl2) \
    quest/checks/audio.c -pthread -lm -o build/quest/check-audio
build/quest/check-audio
pc=third_party/pcrecomp/win32hle
ffmpeg -nostdin -loglevel error -f lavfi -i sine=frequency=440:duration=0.1 -c:a libvorbis -y build/quest/tone.ogg
clang -std=gnu11 -O1 -g -fno-strict-aliasing -ffunction-sections -fdata-sections -Wl,--gc-sections \
    -Iruntime -Ithird_party/pcrecomp/recomp32 -I"$pc" $(pkg-config --cflags-only-I sdl2) \
    quest/checks/dsound.c runtime/com.c runtime/dsound8.c runtime/vorbis.c \
    "$pc/guest_mem.c" "$pc/host_lite.c" "$pc/ole32.c" -pthread -lm -lSDL2 -lvorbisfile -o build/quest/check-dsound
build/quest/check-dsound build/quest/tone.ogg
clang -std=gnu11 -O1 -fno-strict-aliasing -ffunction-sections -fdata-sections -Wl,--gc-sections \
    -Iquest/native -Iruntime -Ithird_party/pcrecomp/recomp32 -I"$pc" $(pkg-config --cflags-only-I sdl2) \
    quest/checks/haptics.c quest/native/haptics.c runtime/com.c \
    "$pc/guest_mem.c" "$pc/host_lite.c" "$pc/ole32.c" -pthread -lm -o build/quest/check-haptics
build/quest/check-haptics
jdk=${JAVA_HOME:-$(dirname "$(dirname "$(readlink -f "$(command -v javac)")")")}
clang -std=gnu11 -O1 -g -fno-strict-aliasing -ffunction-sections -fdata-sections -Wl,--gc-sections -DFAMILIA_QUEST \
    -Iquest/checks/host -Iquest/native -Iruntime -I"$jdk/include" -I"$jdk/include/linux" \
    -Ithird_party/pcrecomp/recomp32 -Ithird_party/pcrecomp/win32hle \
    -Ibuild/quest/deps/loader/prefab/modules/headers/include $(pkg-config --cflags sdl2) \
    -D_GNU_SOURCE quest/checks/openxr.c runtime/gl_thread.c runtime/gl_load.c \
    -pthread -lm -lSDL2 -lGLESv2 -o build/quest/check-openxr
build/quest/check-openxr
```

A fresh debug launch accepts `--es test menu` to skip movies, `--es test park`
to start Free Ride without driving, or `--es test ride` to also accelerate.
Start from a stopped app with the first profile available. Tests use a copy
of the registry and first profile under the app cache. The timed inputs
assume the default menu order. During these runs, creating an empty file named
`capture` beside `familia.log` requests a readback. Each captured layer is
bottom-up RGBA8 in `left.rgba` or `right.rgba`. The panel only uses the left
layer. The last `[xr]` images line in the log gives the width and height
per layer. The capture lines identify the layers that were read back.
Use `capture-shot` to capture the next shot in either walking view or from the
truck. To check the muzzle flash in 09-05, set `hand -17 -7` after
`level`, create `capture-shot` and send `rt`. Check that the flash touches
the end of the barrel in both eyes.

For an unattended stereo check when the headset rests face down, write
`level` to a readable `control` file beside `familia.log` during a debug
test. This holds the game camera forward for the test and retains the two
OpenXR eye offsets and fields of view. Write `track` to restore tracking.
In a test cockpit use `wheel taxi`, `wheel blackha` or `wheel cad_road` to
preview a prop on the current car. `wheel auto` restores vehicle selection.
The test also accepts `up`, `down`, `left`, `right`, `look`, `a`, `b`, `x`, `y`,
`lt`, `rt`, `lb`, `rb`, `l3`, `r3`, `holdr3`, `stickup`, `stickdown`, `both`,
`menu`, `map`, `a+left`, `a+right`, `a+up`, `a+down`, `x+up`, `x+down`
and `move DX DY` for controller inputs and cursor movement.
Use `turn 90` after `level` to test a rightward head turn, then `turn 0`
to reset. `tilt 85` looks down toward the player’s feet and `tilt 0` resets
pitch. In the opening of `mise15-saliery`, check both eyes between
`[papers] start` and `[papers] end`. Look forward for one paper followed
by two more spinning into the stack. No papers should wait at the edges.
Use `menu` to pause. The controls should appear on black with no papers.
Use `menu` again to resume the animation. At `turn 110` the entire view
should be black. Return to `turn 0` to check the cut to the bar.
Use `roll 25` to check the crosshair against a horizontal edge with
the headset tilted, then `roll 0` to reset. `walk`, `drive`, `glance`,
`rear` (both grips) and `duck` hold inputs longer, and
`tap` presses the right trigger for two frames. On foot, `sidestep` taps
left twice and presses A during the second strafe. Check for a leftward
jump in first person and a roll in third person. Use `duck` to check the `[pov]`
height during both transitions and `stickup` to check `[fps] switched weapon`.
In first person on level ground compare `a` from a standstill, `runjump`
with running enabled and `jump X Y` with a specified stick direction.
Try `jump -1 0` for left, `jump 1 -1` for forward right and `jump 0 1`
for backwards. Check the stick and velocity in `[launch]` and the heading
in `[fps]`. With the stick centred, both horizontal speeds should be zero
and Tommy should land where he started. Directional jumps should cover
about 4 m. Each jump should enter action 11, pose `0x61`, keep the same
heading and return control on landing. Check for `[jump] muted`
and no `[haptic]` pulse, then fire to check recoil. Repeat `a` facing a
ledge. The duration in `[climb]` is the original track length. For a
1600 ms track, check that `[fps]` leaves action 4 after about 900 ms
and that holding the stick resumes movement immediately. For both low
and high ledges, check that `view` in `[jump]` follows the dip and backward
motion of `root`, with the eyes 1.68 m above it.
In first person, `hurt 90` previews a hit from the right without changing
health. Use `hurt -90`, `hurt 0` and `hurt 180` for left, front and rear.
Use `hurt` without an angle for damage from an unknown source.
In the isolated debug profile on foot, `wound` calls the player's actual
hit handler for 12 points of damage without an attacker. Check the
`[hit]` health and HUD values, the ring in both eyes and suppression of
Tommy's spray in first person. Press R3 and repeat to check third person.
After `wound`, check the `[haptic]` lines for a pulse on each hand followed
by a stop. Each line gives the amplitude, remaining time in milliseconds
and OpenXR result (0 on success). The visual preview `hurt` alone should
produce no vibration.
The `[touch]` lines in the log show active gamepad action indices in hex.
Use `axes X GAS BRAKE` in a car or `axes X Y 0` on foot to hold normalized
inputs for 72 frames. `snap` holds the right stick left for 60 frames,
and `look` flicks it right. After `level`, `hand YAW PITCH` sets the
controller angles in degrees relative to the tracking origin. Use
`offhand X Y Z [ROLL]` for a left palm in metres right, up and forward from the
level walking camera. To check the sleeve at `tilt 60`, vary the final angle
in `offhand -.20 -.39 .44 90` from -90 to 90 degrees. The hand should turn
without pinching or twisting the cloth at the elbow.
With the Thompson, try `hand -22 -20` and `offhand .07 -.28 .56`.
For a pistol, try `hand 0 0` and `offhand .09 -.19 .40`.
With the Mosin (scope off) or Springfield, try `hand 0 0` and
`offhand .12 -.21 .69`. Check the wrist beside the stock and the index
finger inside the trigger guard. The left hand should attach without
pressing any buttons and stay in place as you squeeze and release the
left grip. Try `offhand -.22 -.27 .34` to check that the hand lets go
even with the grip squeezed.

For a fresh load of the Old Prison tower checkpoint in `mise17-vezeni`,
set `level`, `hand 0 -45` and `offhand -.23 -.33 .40` before confirming
the save. Stay in first person. The first `[body]` line should have a
nonzero skin, even if it reports action 2. Look down with `tilt 68` and
check that the coat and hands are visible without pressing `r3`.

`offhand` alone restores live left tracking. Check both eyes at `tilt 83`
during a walk, a jump and a crouch. With `level` active, use `lean 0 -.45 0`
to simulate sitting down. In the `[body]` lines the eye height should drop
while the hips stay at standing height until you send `duck`. Restore the
head offset with `lean 0 0 0`. Check the collar at `tilt 90` and again with
`lean 0 -.08 0`. Reset both offsets, switch to third person with `r3` and
check that the original head is visible. Switch back before testing hands.
In daylight, face away from the sun and look down at Tommy's shadow.
Compare `offhand -.63 .12 .28` with `offhand`. The left arm should rise
and fall while the silhouette stays connected at the waist.
After `hand 0 0`, use `punch` to simulate a closed-fist jab and return or `swing`
to rotate the wrist in place. With a bat or knife, `series` simulates
four 24 cm sweeps lasting 65 ms each, 780 ms apart. Use `series CM MS`
to vary hand travel independently of the 38-degree wrist rotation.
`series 24 75` should register a swing. `series 12 30`, `series 24 110`
and `swing` should produce no `[touch] swing` lines. In first person
the trigger stays up even for a recognised strike. In third person
each attack should produce one press and release. Holster with `x+up`. Check
that `tap` and `rt` leave the hands in place without attacking, and `punch`
produces one `[touch] punch right` with no second swing on return.
Look for `[touch] contact` when an opponent takes damage. The line
reports controller speed in m/s, the VR multiplier and health lost.
With brass knuckles equipped, only `punch` should produce a
`[touch] punch` line. The `[fps]` lines
show the equipped item class and the game's action. `lost`
simulates controller loss. `track` restores live head and hand tracking.
The `[axes]` entries record game input values. The `[snap]` and `[smooth]`
entries show the angle applied and the resulting heading. The `[ray]`
entries record the actual in-game shot vectors. For single projectiles,
`[ray] queued` gives the segment length from the muzzle before moving
objects are tested. For a shot with a visible crosshair, `[sight]` reports
the centre and the projected shot's offset in pixels for each eye. On foot
it samples the shot at the target depth along the controller or headset
axis. In a vehicle it samples at 10 m. In first person with `level` and
`hand 0 0`, fire at a nearby wall. The two eyes should show opposite
horizontal offsets and no consistent vertical bias over several shots.
In third person on foot, use `lost`, `turn -45` and `tilt 15` to aim down
and left without controller tracking. Check that `[ray]` follows the head
and `walk` keeps the original heading. The shot frame can already show
camera recoil. Compare against the frame just before firing.
Reset with `turn 0` and `tilt 0`.
With the Mosin-Nagant in VR, use `level`, `hand 0 -6` and `lt` to enter
camera 5. Check the circular sight and magnification in both eyes.
Send `stickup`, `stickdown`, `stickdown` at least one second apart.
On a fresh launch the `[scope]` lines should show 4×, 8×, 4× and 2×
with no weapon change. Use `tap` to compare the `[ray]` direction with
the scope axis. Send `lt` to exit, then `r3` and `lt` to test the other
walking view.
The app consumes the file once. An ordinary launch ignores these files.
