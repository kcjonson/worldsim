# Game Naming

The search for the shipping title. The repo's working title is **World-Sim** (rendered `WORLD-SIM` on the
splash and main-menu screens, tagline *Prospecting Expedition 28-B*), which is a placeholder.

Nothing here is final until a name is picked, its domain and handles are secured, and a trademark search
clears it.

## Direction

Settled over several brainstorm rounds:

- Two words, or one closed compound. No opaque single coinages.
- The name should hint at the game or setting: the crash-landing, the planet surface, the frontier, the
  colony, or the unknown.
- Grounded used-future sci-fi with an ominous edge. The corporate-prospecting framing (colonists as contract
  labor on a prospecting expedition) is on-brand.
- Plain English compounds, or an obscure Latin/Greek word paired with a plain English setting-noun. No
  Nordic styling (-heim, -holt, rime, frost).
- Short, sayable, searchable, and available as both a Steam title and an exact-match domain.

What's off the table, and why, is in the [no list](#no-list).

## Test list

These four go to player testing (r/IndieDev, see below).

| Name | Form | Availability | Notes |
|------|------|--------------|-------|
| **Hardfall** | compound (the crash) | `hardfall.io` open (screened) | Blunt and ominous. Common English word, so music/film prior art needs clearing. |
| **Dirtside** | compound (spacer slang) | Steam, Xbox, PlayStation clear (deep-checked); `.com`/`.net` taken by an unrelated company, `dirtside.io` open | Long-standing sci-fi slang (Heinlein, 1953), so weak as a trademark. Two tabletop games use the word, and the *DiRT* racing franchise crowds search. |
| **Aspera Frontier** | Latin + setting-noun | `asperafrontier.com` open (screened) | *Aspera* means harsh, from *per aspera ad astra*. Always both words: *Aspera* alone collides with IBM Aspera. |
| **Groundlock** | compound (spacer slang) | `groundlock.io` open (screened) | Stuck planetside with no ride up. Generic compound, likely used for hardware; the weakest of the four to own. |

### Also considered

Liked but not in the test: **Wrackfall** (`wrackfall.com`, *wrack* means wreckage; a cleaner Hardfall) and
**Tacet Frontier** (`tacetfrontier.com`, *tacet* means "it is silent"; pronunciation splits between
TAY-set and TAH-set).

Other candidates that passed the availability screen: Hush Claim, Bootmire, Ignota Coast, Wreckward,
Drop Lease, Silent Holding, Pale Foothold, Claim Unknown, Sleetfall, Gelida Reach, Ferus Holding,
Vorago Ground.

## No list

### Vetoed

- **Albedo**: medical connotation. It also collides with a Genshin Impact character and the physics term.

### Taken or colliding

- **Groundfall**: a live Steam game already has the exact title (*GroundFall* by Snow Creature, AppID
  934260), and Steam blocks duplicate exact names. An iOS app and a mixed-reality attraction use the word too.
- **Coldside**: a published, reviewed horror game on Steam.
- **Permia**, **Far Meridian**: existing properties under those names.
- **Holdfast 28-B**: too close to *Holdfast: Nations at War*.
- **Gravewell**: collides with a security product of nearly the same spelling, and reads as a surname.
- **Aspera** on its own: IBM Aspera (file-transfer software). *Aspera Frontier* is fine.
- Soundalikes of existing games: Planetfall, Frostpunk, The Long Dark, Against the Storm, Lost Colony,
  Grounded, Godfall, Earthfall, Greedfall, Subnautica.
- Known titles avoided outright: Arcanum, Penumbra, Abzu, Hades, Erebus, Nadir, Obduction, Stygian,
  Tartarus, Elysium.

### Style ruled out

- Nordic/Germanic styling: Svalheim, Firnhold, Vornholt, Greywick, Fenholm, Tollund, Driftmarrow,
  Harrowmere, Karsk, Snovar, Skelve, Rimegate, Rimecrest, and anything with -heim, -holt, -holm, -wick,
  -gard, rime, or frost.
- Opaque single Latin/Greek coinages, which don't describe the game: Occasor, Barathron, Chasmara,
  Caligar, Katabane, Achlyon, Krypsa, Umbralis, and the rest of that round.
- Tired patterns: `-craft`, `-topia`, `Project ___`, `___ Survival`.

### Flawed

- **Casperra**: reads as "Casper."
- **Kataract**: "cataract" respelled.
- **Decidence**, **Occulta**: near-homophones of decadence and occult.
- **Lapsis**, **Lapsus**: existing software and medical terms.
- **Abyssa**, **Vesper**: prior brand use.
- **Pale Outpost**, **Nameless Coast**, **Strange Camp**, **Bleak Expanse**: ordinary phrases, likely with
  scattered prior uses and weak trademarks.

## Player test

Post to r/IndieDev as a text post (no poll).

1. List the names without the pitch and ask in the comments what kind of game each one suggests. This tests
   whether the name describes the game on its own.
2. Put the pitch behind a spoiler tag.
3. Leave one top-level comment per name and ask people to upvote their pick, so the votes can be counted.
4. Read the comments for misreadings, pronunciation trouble, and "isn't that already a game?"

The upvote counts are a tiebreaker. The blind answers carry more weight.

## Availability method

Each candidate was screened automatically: a Steam / SteamDB search for the exact title, a web search for
same-name games or dominant brands, and a DNS check of `.com`, `.io`, `.gg`, and `.game` (a domain that
doesn't resolve was read as possibly available). Dirtside and Groundfall also got a full per-platform check
across Steam, Xbox, PlayStation, the web, domains, and handles.

That is a screen, not clearance. Before spending money on a name:

1. Check the domain with a registrar or WHOIS. DNS can lag registrations.
2. Search trademarks (USPTO and EUIPO) in the software and games classes.
3. Re-check the exact Steam title close to launch.
4. Register the matching `.com` even if `.io` is primary, and claim the Steam developer page, X, Discord,
   and itch.io handles.

## Once a name is picked

Replace `WORLD-SIM` in the UI prototype (`docs/ui-prototype/src/data/mock.ts`), the splash and main-menu
screen specs, and the build targets.

## Historical Addendum

Every brainstorm round, in order, with what it produced and where it led. Domains are the ones the
availability screen showed open at the time.

### Round 1: broad brainstorm

Six creative lenses, 54 names, each web-checked for existing games, then ranked by three judges.

Shortlist: Albedo, Driftfall, Groundfall, Obliquity, Hardscrabble, Coldstart, Dirtside, Isotherm,
Lapse Rate, Stelvik. Also ranked: Coldhold, Permia, Coldside, Coldspire, Mudfoot, Far Meridian, Lowsun,
Terraskein.

Outcome: Albedo vetoed. Dirtside and Groundfall liked, then deep-checked across Steam, Xbox, PlayStation,
the web, and domains. Dirtside came back usable with caveats; Groundfall came back taken.

### Round 2: thirty available names

Nine lenses (coined, invented place names, arrival compounds, spacer slang, corporate prospecting,
climate, celestial, tonal, two-word), screened until 38 cleared.

- Frozen frontier: Svalheim (svalheim.com), Cryostead (cryostead.com), Tundric (tundric.io), Firnhold
  (firnhold.com), Rimegate (rimegate.io), Rimecrest (rimecrest.com), Hibernal (hibernal.io)
- Invented outposts: Vornholt (vornholt.io), Crevarn (crevarn.com), Greywick (greywick.io), Tollund
  (tollund.io), Fenholm (fenholm.com), Harrowmere (harrowmere.io), Driftmarrow (driftmarrow.com)
- Single syllable: Karsk (karsk.gg), Skelve (skelve.com), Brundle (brundle.io), Snovar (snovar.io),
  Brunmark (brunmark.io)
- Arrival: Hardfall (hardfall.io), Comedown (comedown.io), Setdown (setdown.gg), Breakset (breakset.io),
  Reachdown (reachdown.io), Lightset (lightset.io)
- Corporate prospecting: Mudlog (mudlog.io), Holdfast 28-B (holdfast28b.com), Obliquade (obliquade.com),
  Obliqua (obliqua.io), Lethfrost (lethfrost.com), Nevera (nevera.gg)

Outcome: Hardfall was "alright." The direction changed to the crash-landing theme, kept mysterious, with
Latin or Greek roots and no Nordic styling.

### Round 3: Latin and Greek, crash and mystery

Six lenses (the fall, the abyss, darkness, the far world, classical coinages, two-word), 37 cleared.

- The fall: Occasor (occasor.io), Katabane (katabane.com), Praecep (praecep.com), Piptos (piptos.com),
  Ruinos (ruinos.com), Lapsis (lapsis.io), Ruinasc, Casavox, Praevell
- The abyss: Barathron (barathron.io), Chasmara (chasmara.com), Bathyx (bathyx.com), Katoptera
  (katoptera.com), Katophos (katophos.com), Abyssa (abyssa.io), Bathasm, Kataract
- Darkness: Caligar (caligar.io), Achlyon (achlyon.com), Umbralis (umbralis.io), Occase (occase.io),
  Tenebrast (tenebrast.com)
- The hidden and far: Krypsa (krypsa.io), Crypsia (crypsia.io), Longinqua (longinqua.com), Occulta
  (occulta.io), Decidence (decidence.io)
- Two-word: Occasus Deep, Caligo Hollow, Ignota Coast, Achlys Field, Vesper Wastes, Incognita Station,
  Lapsus Reach, Ruina Shore, Praeceps Landing, Casperra

Outcome: single coinages were too opaque. The preference became two words or a compound that describes
the game or setting.

### Round 4: descriptive two-word and compound names

Five lenses (crash compounds, colony two-word, classical plus setting-noun, world descriptors, prospecting),
29 cleared.

- Crash and hold: Wreckward (wreckward.com), Wreckground (wreckground.com), Fallground (fallground.com),
  Crashreach (crashreach.com), Downholding (downholding.com), Wreckshore (wreckshore.com)
- The claim: Drop Lease (droplease.io), Claim Unknown (claimunknown.com), Seam Holding (seamholding.com),
  Lease Frontier (leasefrontier.io), Seam Country (seamcountry.com), Avara Holding (avaraholding.com)
- Pale and silent: Silent Holding (silentholding.io), Pale Foothold (palefoothold.com), Tacet Frontier
  (tacetfrontier.com), Greyfrontier (greyfrontier.com), Pale Outpost (paleoutpost.com), Holding Grey
  (holdinggrey.com)
- Nameless and lost: Erro Outpost (errooutpost.com), Strange Foothold (strangefoothold.com), Strange Camp
  (strangecamp.com), Nameless Camp (namelesscamp.com), Nameless Coast (namelesscoast.com)
- Latin desolation: Caligo Reach (caligoreach.com), Glacies Reach (glaciesreach.com), Cana Wastes
  (canawastes.com), Cinis Landing (cinislanding.com), Vastus Country (vastuscountry.com), Bleak Expanse
  (bleakexpanse.com)

Outcome: Tacet Frontier liked. With Dirtside and Hardfall, that made three anchors.

### Round 5: more like the three anchors

Four lenses modeled on Dirtside, Hardfall, and Tacet Frontier, 24 cleared.

- Like Dirtside: Gravewell (gravewell.com), Bootmire (bootmire.com), Groundlock (groundlock.io), Sumpworld
  (sumpworld.com), Crustwork (crustwork.com)
- Like Hardfall: Wrackfall (wrackfall.com), Sheardown (sheardown.io), Slagdown (slagdown.com), Sleetfall
  (sleetfall.io), Vorago Ground (voragoground.com)
- Like Tacet Frontier: Aspera Frontier (asperafrontier.com), Ignota Coast (ignotacoast.com), Gelida Reach
  (gelidareach.com), Ferus Holding (ferusholding.com), Hush Claim (hushclaim.com)

Outcome: the lean went to Aspera Frontier, Wrackfall, and Groundlock, and then settled on the test list
of Hardfall, Dirtside, Aspera Frontier, and Groundlock.
