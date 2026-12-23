# Story scenes

Three short scenes carry the story between the screens: the departure, the awakening, and the crash. Each one starts on the picture the player is looking at and ends on the next one.

## Rules for every scene

- **Custom art, in a style of its own.** Every shot is made for its scene. It doesn't use the game's assets or figures, doesn't have to look like play, and isn't limited by what the engine can draw. The style is the same across all three scenes and all three ships.
- **A narrator, and people who talk.** A narrator tells the story, and the people in the scenes have lines of their own. Both are captions on the picture. Recorded voices are a much later addition, if they ever come, and nothing in the scenes waits on them.
- **Short.** The departure runs about 15 seconds and the awakening about 45. The crash lasts as long as loading does.
- **Skippable at once.** Esc or a click on Skip ends the scene. Skip appears when the player moves the mouse or presses a key, and is otherwise hidden.
- **Frightening, never cruel.** It's confusion and scrambling, and nobody is shown dying. Pods that don't open stay dark, and that's all that's said.

A scene is data: an ordered list of shots, each with its finished art, its sound, its captions, how long it runs, and which crews it's for. A scenario names its scenes, so a mod's ship brings its own.

The pictures the scenes begin and end on are part of the same art: the launch site behind the [scenario screen](../../ui/screens/scenario-select.md) and the cryo bay behind the [crew screen](./crew.md). That's what lets a scene start without a cut. The person standing in the bay on the crew screen is the game's own figure, since that's who the player will be looking at in play.

### People are hardly seen

The art is made before the player has made anyone, so it can't know anybody's size, gender, or clothes. The scenes show what people do to the ship around them: a lid swinging up, a clear patch wiped in the frost, a row of switches going on.

- The most that's ever seen of anyone is a shadow, thrown long and out of shape by the emergency lights, or a blur behind frosted glass. No hands, no backs, no outlines clear enough to say who it is.
- The captions say who's there, and the names on the pods are the names the player gave.
- Which shots are used follows from who's in the crew.
- The crowds at the launch sites are specks in the distance.

### The narrator and the lines

The narrator isn't anyone aboard, and never appears. It's written in the same voice as the [story moments](./story-moments.md#words): dry, warm, and brief, and able to be funny about bad news. The narrator knows how this crew got here. They never explain what the zone is or why the ship went dark.

- Narration says what the picture can't, and leaves room around it. It never describes what's on screen.
- People say short things, the way people do when they've just woken up in the dark.
- A crew member's caption starts with the name the player gave them, so it's clear which of their people is speaking when nobody is in the shot. The narrator's has no name and is set apart in italics.
- A caption is one or two lines at the foot of the picture, up long enough to read without hurrying.
- Which lines are heard follows from which shots are used.

## Departure

Plays when the player presses Depart.

1. The controls slide away and leave the launch site. The ship that was sitting there powers up. Dust, steam, gulls going up.
2. It lifts off, and the camera follows it up. The colony field, the plant, or the city falls away.
3. The sky darkens to black and the stars come out. The ship is small against them.
4. A pass along the hull, in through a window, to a cryo bay. Lids closing, frost on the glass, lights going down one by one. The shot settles into the [crew screen](./crew.md).

| Ship | Its departure | Narrator |
|---|---|---|
| Colony ship | Enormous and slow. A crowd waves from the fence | "Everyone's cousin has a story about the forbidden zone. Four hundred people heard all of them, looked at that much empty space, and saw room for a town." |
| Mining expedition | Loud and dirty. Nobody watches but the next shift walking in | "Nobody is allowed into the forbidden zone, so nobody has ever got rich there. This crew only heard the second half." |
| Private pleasurecraft | Quick and pretty. It banks over the city to show off | "There was one place left in the galaxy that money couldn't get you into. It turned out a fast ship could." |

## Awakening

Plays when the player leaves the crew screen. It's put together from shots picked to suit the crew they made.

1. **The bay.** Quiet. Narrator: "Nobody dreams in cryo. So nobody noticed." The camera drifts along the pods, close enough to read the names.
2. **Something's wrong.** The ship's own voice says "All systems are nor-" and stops. A readout stutters. Then the next. Screens fill with noise and go blank in a line down the bay, and the lights go with them. Red emergency lamps come up.
3. **The pods.** Every pod tries to open. Most give up and go dark. The crew's don't.
4. **Out.** The lids of the crew's pods swing up, one after another, spilling cold fog into the red light. Shadows move across the wall.
5. **The window.** Frost covers it. A clear patch is wiped in the middle, and then a wider one. A planet fills it, close, lit only along one edge. No land or sea can be made out. "That's not on the chart."
6. **The seat.** The empty chair swings round, and half the controls light up. The planet slides across the glass, and it's getting bigger.
7. **Dark.** The last lights go out, and the planet is all there is to see. Narrator: "They had never seen it before. They were about to get to know it quite well." The controls of the [landing screen](./landing.md) come up around it.

### Who wakes where

The backstory says whether each person was crew or passenger ([Crew](./crew.md#backstory)).

| The crew the player made | The scene shows |
|---|---|
| All ship's crew | the crew bay: a dozen pods beside the bridge |
| All passengers | the passenger bay: hundreds of pods on the colony ship, a bunk row on the mining ship, a lounge on the pleasurecraft |
| Some of each | both bays, cut together, and the two groups meet in a corridor |

### Which shots are used

| Moment | The crew has | The shot | The line |
|---|---|---|---|
| Out | one person | one lid opens in a long row of dark pods | "Hello?" |
| | a medic | a stuck lid is forced up from outside | "Easy. I've got you." |
| | anyone else | lids open one after another down the row | "Are we there?" |
| The seat | a captain or pilot | the right switches go on, in order | "I can steer it. A bit." |
| | neither | every light on the board goes on, and an alarm, and the wipers | "Which one's the brake?" |
| A dead console, between the window and the seat | a mechanic or engineer | its cover is off, and sparks come from inside | "It isn't broken. It's just off." |
| | somebody Volatile | it jumps, and a dent appears in it | "Come on. Come ON." |
| | neither | left out | |

The first row that fits is the one used. For a lone survivor the shots of the empty bay run longer.

## Crash

Plays when the player begins the descent, and it's the loading screen: a progress bar runs along the bottom.

1. **Going in.** The ship hits the air and starts to glow. Narrator: "There's a right way to land one of these. It needs engines."
2. **Breaking up.** Panels peel off, then a whole section goes. Cargo spills out behind and burns: crates, containers, everything they'd packed for. This is where the rest of the hold went.
3. **Through the cloud.** The ground opens out below, in a version for each broad kind of country: forest, grassland, desert, and snow.
4. **Down.** "Hold on!" Treetops, trees going over, and black.
5. The game fades in on the [crash site](./landing.md#the-crash-site).

Shot 2 runs as long as loading needs. It's made of many short pieces of the ship coming apart, played in a changing order, so it never looks like a loop or a stall. Nobody speaks in it, since a line seen twice would give it away. Shots 3 and 4 play when the game is nearly ready, so the impact and the full bar arrive together.

Skipping goes to a still of the falling ship over the progress bar if the game isn't ready, and straight to the crash site if it is.

The wreck lies the way the ship was flying in the last shot, with its trail of debris behind it.

---

## Addendum: decisions

A record of how the design was settled, not part of it. Kevin, 2026-12-23.

- The art: "these will be custom art, with its own style, not limited by what the engine/game can do." Drawing the scenes live with the game's own figures was drafted and turned down.
- The voices: "we'll have dialog and voiceover from the narrator." Then: "the voice narration is WAY later if ever. for now we just have captions for the scenes." Scenes with no words at all were drafted and turned down.
- People: "we should avoid showing people in much form at all, maybe shadows. but we don't know their size, gender or what they're wearing."
- Departure: "very quick, just a thematic interlude (skippable). the ship flying through space, maybe taking off from the background in the previous screen, linking things together."
- Awakening: "computers go on the fritz then go blank, you can see the cryopods going into emergency state and opening. (many cropods dont, this is how we explain a whole colony ship only having a few survivors). I think we can stitch together a story based on the characters here. if one had a backstory/trait/skill that was a pilot or captain, it would show the crew cryopods opening. if the party is all farmers, then it would be the colonist cryopods opening, or a mix of them."
- The window, the featureless planet, the pilot's seat, and the lights going out are his.
- Crash: "a ship tearing apart in the atmosphere, cargo and assets burning up. this is the actual loading screen, progress bar at the bottom."
