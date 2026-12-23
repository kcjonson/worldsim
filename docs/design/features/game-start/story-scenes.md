# Story scenes

Three short scenes carry the story between the screens: the departure, the awakening, and the crash. Each one starts on the picture the player is looking at and ends on the next one.

## Rules for every scene

- **Drawn live, in the game's own art.** Scenes use the same vector art and the same figures as play. The crew in them are the crew the player made, in the clothes they chose. No scene is a recorded video.
- **No words.** No dialogue, narration, or captions. Sound, light, and what people do carry it. The writing on pods and consoles is part of the picture.
- **Short.** The departure runs about 15 seconds and the awakening about 45. The crash lasts as long as loading does.
- **Skippable at once.** Esc or a click on Skip ends the scene. Skip appears when the player moves the mouse or presses a key, and is otherwise hidden.
- **Frightening, never cruel.** People are confused and scrambling, and nobody is shown dying. Pods that don't open stay dark, and that's all that's said.

A scene is data: an ordered list of shots, each with its layers, its camera move, its sound, and the parts that need casting. A scenario names its scenes, so a mod's ship brings its own.

## Departure

Plays when the player presses Depart.

1. The controls slide away and leave the launch site. The ship that was sitting there powers up. Dust, steam, gulls going up.
2. It lifts off, and the camera follows it up. The colony field, the plant, or the city falls away.
3. The sky darkens to black and the stars come out. The ship is small against them.
4. A pass along the hull, in through a window, to a cryo bay. Lids closing, frost on the glass, lights going down one by one. The shot settles into the [crew screen](./crew.md).

No faces are shown, since the player hasn't made anyone yet.

| Ship | Its departure |
|---|---|
| Colony ship | Enormous and slow. A crowd waves from the fence |
| Mining expedition | Loud and dirty. Nobody watches but the next shift walking in |
| Private pleasurecraft | Quick and pretty. It banks over the city to show off |

## Awakening

Plays when the player leaves the crew screen. It's assembled from the crew they made.

1. **The bay.** Quiet. The camera drifts along the pods, close enough to read the names the player gave.
2. **Something's wrong.** A readout stutters. Then the next. Screens fill with noise and go blank in a line down the bay, and the lights go with them. Red emergency lamps come up.
3. **The pods.** Every pod tries to open. Most give up and go dark. The crew's don't.
4. **Out.** The player's people climb and fall out, one after another, and look at each other.
5. **The window.** One of them gets to a window and wipes it. A planet fills it, close, lit only along one edge. No land or sea can be made out.
6. **The seat.** Another gets to the pilot's seat. Half the controls light up. The planet slides across the glass, and it's getting bigger.
7. **Dark.** The last lights go out, and the planet is all there is to see. The controls of the [landing screen](./landing.md) come up around it.

### Who wakes where

The backstory says whether each person was crew or passenger ([Crew](./crew.md#backstory)).

| The crew the player made | The scene shows |
|---|---|
| All ship's crew | the crew bay: a dozen pods beside the bridge |
| All passengers | the passenger bay: hundreds of pods on the colony ship, a bunk row on the mining ship, a lounge on the pleasurecraft |
| Some of each | both bays, cut together, and the two groups meet in a corridor |

### Who does what

Each part goes to the first person who fits, and nobody gets a second part while somebody else has none.

| Part | Goes to |
|---|---|
| Pilot's seat | a captain, then a pilot, then whoever has the most Intelligence |
| At the window | someone with a passenger backstory, then anyone |
| Helping somebody out of a pod | a medic, then whoever has the most Kindness |
| Hitting a dead console | a mechanic or engineer, then somebody Volatile |

A lone survivor does the window and the seat, and the other two parts are left out. The shots of an empty bay run longer instead.

How a person plays a part comes from who they are. A pilot's hands go straight to the right switches. A trillionaire in evening wear presses everything.

## Crash

Plays when the player begins the descent, and it's the loading screen: a progress bar runs along the bottom.

1. **Going in.** The ship hits the air and starts to glow.
2. **Breaking up.** Panels peel off, then a whole section goes. Cargo spills out behind and burns: crates, containers, everything they'd packed for. This is where the rest of the hold went.
3. **Through the cloud.** The ground opens out below in the colours of the place chosen: dark forest, pale grassland, the glint of a river.
4. **Down.** Treetops, trees going over, and black.
5. The game fades in on the [crash site](./landing.md#the-crash-site).

Shot 2 runs as long as loading needs. New pieces keep breaking off, so it never looks like a loop or a stall. Shots 3 and 4 play when the game is nearly ready, so the impact and the full bar arrive together.

Skipping goes to a still of the falling ship over the progress bar if the game isn't ready, and straight to the crash site if it is.

The wreck lies the way the ship was flying in the last shot, with its trail of debris behind it.

---

## Addendum: decisions

A record of how the design was settled, not part of it. Kevin, 2026-12-23.

- Departure: "very quick, just a thematic interlude (skippable). the ship flying through space, maybe taking off from the background in the previous screen, linking things together."
- Awakening: "computers go on the fritz then go blank, you can see the cryopods going into emergency state and opening. (many cropods dont, this is how we explain a whole colony ship only having a few survivors). I think we can stitch together a story based on the characters here. if one had a backstory/trait/skill that was a pilot or captain, it would show the crew cryopods opening. if the party is all farmers, then it would be the colonist cryopods opening, or a mix of them."
- The window, the featureless planet, the pilot's seat, and the lights going out are his.
- Crash: "a ship tearing apart in the atmosphere, cargo and assets burning up. this is the actual loading screen, progress bar at the bottom."
