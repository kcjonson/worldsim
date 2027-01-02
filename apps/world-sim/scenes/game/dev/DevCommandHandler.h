#pragma once

// DevCommandHandler - the dev/test verbs (/api/dev/<verb>) and world-state views
// (/api/state?what=) against the live game. Dev-only. Split out of GameScene so the scene
// class stays focused on the frame loop, not the (large) cheat + inspection surface.
//
// The dev server (salal's app) stays domain-agnostic: GameScene constructs one of these after
// its systems exist and registers its routes and providers (registerWith), which the server
// answers on the game thread, before the frame's update and after its render respectively.

#include "scenes/game/dev/ChunkDrawMemory.h"
#include "scenes/game/dev/DevCoordinate.h"
#include "scenes/game/dev/DevParams.h"
#include "scenes/game/world/Arrival.h"

#include <DevServer/DevServer.h>
#include <ecs/EntityID.h>
#include <ecs/Goods.h>
#include <ecs/SystemCosts.h>
#include <cedar/math/Types.h> // cedar::Vec2

#include <glm/vec2.hpp>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

namespace ecs {
	class World;
	class NavigationSystem;
	struct Inventory;
	struct Thoughts;
	struct NeedsComponent;
}
namespace worldview {
	class DrawnMovers;
}

namespace world {
	class WorldCamera;
}
namespace world::globe {
	class GroundKeeper;
}
namespace assets {
	class PlacementExecutor;
	struct AssetDefinition;
	struct EntryLibrary;
}
namespace ecs {
	class WildAnimals;
}
namespace construction {
	using FoundationId = std::uint64_t;
}
namespace worldgen {
	struct GeneratedWorld;
}
namespace worldgen::globe {
	struct Landing;
}
namespace worldview {
	class NightShade;
	class VisibilityCoverRenderer;
	class RoomFillCache;
	class RoomShadeRenderer;
	enum class WallLook : std::uint8_t;
}

namespace world_sim {

	class DrawingSystem;
	class GameSimulation;
	class GameTicks;
	class PlacementSystem;
	class SelectionSystem;
	class GameUI;

	/// Non-owning pointers to the game systems the dev verbs act on, plus the colonist-spawn
	/// helper that lives on GameScene (it is also used at world init). GameScene outlives the
	/// handler, so the raw pointers are safe for the handler's lifetime.
	struct DevCommandContext {
		ecs::World*					 world = nullptr;
		GameSimulation*				 simulation = nullptr; // its fields
		world_sim::DrawingSystem*	 drawing = nullptr;
		world_sim::PlacementSystem*	 placement = nullptr;
		world_sim::SelectionSystem*	 selection = nullptr;
		world_sim::GameUI*			 ui = nullptr;
		const world::globe::GroundKeeper* ground = nullptr;
		ecs::NavigationSystem*		 navigation = nullptr; // the ground gates (isValidPosition and the build predicates)
		const assets::PlacementExecutor* placementIndex = nullptr; // placed statics, for the flora view
		const world::WorldCamera*		 camera = nullptr;		   // the flora view's default rect
		float							 pixelsPerMeter = 0.0F;	   // world-to-screen at zoom 1
		std::function<bool()>			 dialogOpen;			   // a dialog is open over the game (the drawing view's dialogOpen)
		const worldview::VisibilityCoverRenderer* cover = nullptr; // the cover view
		const worldview::NightShade*			  nightShade = nullptr; // the night over the view, for the time view's light
		const worldview::RoomFillCache*			  roomFills = nullptr; // the rooms' areas, for the rooms view
		const worldview::RoomShadeRenderer*		  roomShade = nullptr; // the enclosed shade, for the rooms view
		const assets::EntryLibrary*				  entries = nullptr; // the behavior library, naming a running chain
		const GameTicks*						  ticks = nullptr; // the speed reached, for the time view
		ecs::SystemCost*						  collectCost = nullptr; // collecting the entities for drawing, for the cost view
		const worldview::DrawnMovers*			  movers = nullptr; // where the animals the mark verb finds are drawn
		const ecs::WildAnimals*					  wildAnimals = nullptr; // the wild creatures, which spawn= spawns as animals
		std::function<ChunkDrawMemory(world::ChunkCoordinate)> chunkDrawing; // what drawing holds for a chunk, for the chunks view

		// Planet used for the current session; populated from GameStartConfig. Used by
		// serializeLanding (/api/state?what=landing) for biome + water readback. May be
		// null for test/fallback sessions that have no planet (readback degrades gracefully).
		std::shared_ptr<const worldgen::GeneratedWorld> planet;
		const worldgen::globe::Landing* landing = nullptr; // the origin, its tile, and the raw drop, for the landing view

		// GameScene::spawnColonists: the ids, in the order asked.
		std::function<std::vector<ecs::EntityID>(std::span<const Arrival>)> spawnColonists;
		// PlacementSystem::dropPiles: the one loose-ground drop path (merge, then stack-capped piles).
		std::function<void(ecs::Goods goods, world::WorldPoint at)> dropLoose;
		// The unique items in drops waiting for the end of the tick (PendingSpawns).
		std::function<std::vector<ecs::EntityID>()> queuedItems;
		// GameScene::setWallLook: the wall view, as the GameplayBar's button sets it.
		std::function<void(worldview::WallLook)> setWallLook;
	};

	/// What a verb that can refuse returns: a message answers a 400 {"error":message}, and none
	/// answers {"status":"ok","verb":...}.
	struct DevRefusal {
		std::string message;
		/// Extra JSON members (each led by a comma) added to the ok answer when there is no message.
		std::string okFields;
	};

	/// The dev verbs and world-state views. Read+write surface for /api/dev/<verb> and
	/// /api/state. Dev builds only. Every x,y a verb takes (at, to, target, pt, near, pts items) is a
	/// dev coordinate (DevCoordinate.h): an offset from the landing unless an anchor follows it.
	class DevCommandHandler {
	  public:
		explicit DevCommandHandler(DevCommandContext context) : m_ctx(std::move(context)) {}

		/// Registers every verb as a route and every view as a state provider, for as long as the
		/// returned registrations live. Every verb answers a 400 with {"error":...} for a parameter it does not take, a
		/// required one left out, or a value of the wrong kind or out of its range (DevParams.h), and when it did not do what
		/// it was asked, but for thought (created false) and mark (count 0), which say so in an ok answer. Most answer
		/// {"status":"ok","verb":...} otherwise, with what they did, and flora answers with its measurement. The views are
		/// camera, checksum, clothing, colonists, construction, cost, decisions, doors, drawing, items, rooms, placement, stations, storage, time, landing, tunables, summary and chunks.
		std::vector<app::DevServer::Registration> registerWith(app::DevServer& server);

	  private:
		// --- write verbs ---
		DevRefusal devFreeBuild(const DevCall& cmd);
		// cost?movers=1|0&reset=1: time each mover apart, which costs something itself, or stop; reset= starts the counts of
		// the cost and decisions views again
		DevRefusal devCost(const DevCall& cmd);
		// reveal?on=1|0: player visibility off or on (player-visibility.md 3.10)
		DevRefusal devReveal(const DevCall& cmd);
		// give?material=&n=&where=site|loose|colonist|storage&at=x,y&slot=pack|hands|belt&madeOf=: answers ok with
		// added and asked, and with shortfall (what was in the way) when it added fewer than asked. A give
		// that added nothing is a 400 naming why, as is one with nowhere or nothing to give. madeOf= is the item a
		// unique item was made of, and a 400 for a counted one.
		app::DevResponse devGive(const DevCall& cmd);
		// owner?thing=<id>[&colonist=<id>|&communal=1]: gives a unique item (or the one in a pile), a bed, or a storage
		// container to a colonist, or sets a bed communal; with neither it is shared. A 400 for anything else, and for an
		// id that is no colonist.
		DevRefusal devOwner(const DevCall& cmd);
		// spawn?def=&at=x,y&n=&scatter=&turn=: spawnGroundRefusal at the centre and at each scattered spot, which is
		// snapped off water and skipped when refused; a 400 when nothing is spawned. turn= is degrees clockwise,
		// the front down the screen at 0 (default), set as each entity's ecs::Rotation rounded to the turn
		// quantum (rotatable-placed-items 3); it is for a parts def only, and a 400 for another def. Answers ok with the ids of the entities it created, in the order spawned.
		app::DevResponse devSpawn(const DevCall& cmd);
		// spawn with a wild creature's def: n animals around at, scatter metres apart (default
		// 1), the centre and each spot refused as spawn refuses a tree (spawnGroundRefusal: meshed clear ground only, since an
		// animal meshes none). Answers as spawn does.
		app::DevResponse devSpawnAnimals(const DevCall& cmd, const std::string& creature, long count, float scatter);
		// The most n= takes of spawn and colonist.
		static constexpr double kMostSpawned = 500.0;
		// colonist?at=x,y&n=&name=: refused on water or a placed obstacle (moverGroundRefusal).
		DevRefusal devColonist(const DevCall& cmd);
		DevRefusal devNeed(const DevCall& cmd);
		/// Sets one attribute (its condition name, e.g. kindness or social_need) on one colonist, 0 to 20.
		DevRefusal devAttribute(const DevCall& cmd);
		/// wear?colonist=&outfit=: dresses one colonist in one of the human's outfits as its def writes it, in place of
		/// what they wore, which is gone. wear?colonist=&item=: puts on that one garment (wearGarmentItem).
		/// wear?colonist=&garment=&madeOf=: puts on a new one of `garment`, made of `madeOf` or else of what it usually is
		/// (wearNewGarment).
		DevRefusal devWear(const DevCall& cmd);
		/// dress?colonist=&wear=&for=&off=: he goes and puts on the garments of `wear` in order, each for the condition of
		/// its place in `for`, and takes off those of `off`, between jobs (ecs::changeClothes). All are lists split by commas.
		DevRefusal devDress(const DevCall& cmd);
		/// outfit, condition, clothing: the player's clothing setup (ClothingCommand.h).
		DevRefusal devOutfit(const DevCall& cmd);
		DevRefusal devCondition(const DevCall& cmd);
		DevRefusal devClothing(const DevCall& cmd);
		/// stow?item=&in=: puts one garment in a colonist's pack or a storage container (stowGarmentItem).
		DevRefusal devStow(const DevCall& cmd);
		/// mood?colonist=&value=: sets one colonist's mood, 0 to 100, which then eases toward its target as ever.
		DevRefusal devMood(const DevCall& cmd);
		/// posture?colonist=&posture=: holds one colonist in one of the human's postures whatever his mood, until
		/// posture=mood gives it back to his mood.
		DevRefusal devPosture(const DevCall& cmd);
		// time?speed=0..3&set=HH:MM&skip=<n>[m|h|d]: set moves the clock forward to the next HH:MM on the planet's
		// clock (today when still ahead, else tomorrow), refused past the solar day's last minute and on a planet whose sun
		// stands still; skip advances planet time by minutes (no unit, or m), hours (h) or solar days (d).
		DevRefusal devTime(const DevCall& cmd);
		// teleport?colonist=<id>&to=x,y: refused for an entity that does not exist, and on water or a placed
		// obstacle (moverGroundRefusal); ground no mover has meshed takes him.
		DevRefusal devTeleport(const DevCall& cmd);
		// select?colonist=<id>, at=x,y (the colony member nearest), or entity=<id> (anything with a panel that is an entity:
		// a colonist, animal, station, piece of furniture, crate, pile, or loose thing): one of the three, else a 400, as is
		// a colonist who is no colony member. Answers the colonist or the entity it selected.
		DevRefusal devSelect(const DevCall& cmd);
		// place?def=<asset>: starts placing the def as the Production menu does, its ghost at the turn last used for it.
		// An unknown def is a 400.
		DevRefusal devPlace(const DevCall& cmd);
		// package?def=<parts def>&at=<x>,<y>&target=<x>,<y>&turn=<degrees>: a crated item at `at` waiting to be installed
		// at the target, as a crate the player has placed is; the target held to the placement rules. Without a target
		// it waits for the player to place it, as a crafted crate does, and takes no turn.
		DevRefusal devPackage(const DevCall& cmd);
		// view-config: reads the view config (rendering/view.xml, the copy the game loaded beside the exe) again and runs
		// it (assets::reloadViewConfig): placed items, their ghosts, and crated items follow, each view drawing until its
		// rebuild is up. Then construction/rendering.xml and the pattern blocks of construction/materials.xml, the same
		// way (reloadViewConfigs). Answers ok with each file's changed keys and revision; a file that can't be read, has
		// a bad value, or changes a key a running game takes only at an asset load is a 400 naming why, its running
		// config kept.
		DevRefusal devViewConfig(const DevCall& cmd);
		// wall-view?view=short|full: sets the wall view (walls-with-height 10.3), as the GameplayBar's button does. Any
		// other view is a 400.
		DevRefusal devWallView(const DevCall& cmd);
		// kill?colonist=<entity id>: removes it. A 400 for no such entity, and for one with a construction record.
		DevRefusal devKill(const DevCall& cmd);
		// leave-colony?colonist=<id>: ends his colony membership through the path a <leave_colony/> step runs. Refused
		// for an entity that is no colony member.
		DevRefusal devLeaveColony(const DevCall& cmd);
		// episode?colonist=<id>&behavior=<full id>[&target=<id>]: starts that low-mood behavior as his episode whatever its
		// requirements, his roll, and his cooldown (AIDecisionSystem::startEpisode). Refused when no low-mood behavior is
		// loaded, for one he does not include, while he is in an episode or asleep, for a target given to a behavior with none, and
		// when its target query finds nothing for him (or not the target given).
		DevRefusal devEpisode(const DevCall& cmd);
		// order?colonist=<id>&order=<order id>&at=x,y: gives him the player's order on the ground at `at`, where he stands
		// without one, as issueOrder does. Refused for an entity that does not exist or is no colony member, one under direct
		// control, an order the library lacks, and an order given on a thing.
		DevRefusal devOrder(const DevCall& cmd);
		// mark?kind=chop&at=x,y marks the nearest thing of that kind within 2 m (a wild animal where it stands now, for
		// hunt); box=x0,y0;x1,y1 marks every one in the box instead. clear=1 takes marks off the same way (kind
		// optional), or every mark with neither at nor box.
		DevRefusal devMark(const DevCall& cmd);
		// work-priority?colonist=<id>|everyone&row=<id>&set=1..9|on|forbid|inherit (WorkPriorityCommand.h)
		DevRefusal devWorkPriority(const DevCall& cmd);
		DevRefusal devComplete(const DevCall& cmd);
		// work?id=<wall entity>&done=<share>: sets the work done on a wall to that share of its total, from 0 to under
		// 1. A blueprint takes it as its build so far. A built wall takes it as a teardown that far along: it is
		// ordered demolished as its info panel orders it, and its teardown marked begun. With down=1 a blueprint is
		// ordered taken down again the same way, from the share given. Refused for an entity that is no wall, a share
		// outside the range, and a wall no demolition order can be given on.
		DevRefusal devWork(const DevCall& cmd);
		DevRefusal devFoundation(const DevCall& cmd);
		// foundation-modify?id=<foundationId>&pts=x0,y0;x1,y1;...&subtract=0|1 runs the Modify
		// tool's own validate + apply path on a finished chain, both ends on the foundation's outline (subtract=1 cuts, else it adds);
		// answers ok with what it changed (the extension of a built foundation, the removal a cut ordered, the entity
		// carrying the work, and the outline's area), or a 400 with the reason the tool would give.
		DevRefusal devFoundationModify(const DevCall& cmd);
		// field?pts=x0,y0;x1,y1;...&rows=<degrees>: a field, by the checks and the function a player's is made by, its rows
		// clockwise from east; answers ok with its id and entity.
		DevRefusal devField(const DevCall& cmd);
		// field-crop?id=<field>&crop=<defName>: picks its crop, seen by a colonist or not; without one it has none.
		DevRefusal devFieldCrop(const DevCall& cmd);
		// field-remove?id=<field>: what kill refuses, since a field's entity goes with its record.
		DevRefusal devFieldRemove(const DevCall& cmd);
		// till?id=<field>&area=<square metres>: works so much of the field's open ground (TillCommand.h).
		DevRefusal devTill(const DevCall& cmd);
		// sow?id=<field>&area=<square metres>&degreeDays=<n>&daysSinceRipe=<n>: sows so much of the field's Tilled ground with its
		// crop, taking no seed (TillCommand.h), and with either of the last two sets all it has sown today as far on as that.
		DevRefusal devSow(const DevCall& cmd);
		// pixel?at=<coordinate> or pixel?x=&y= (the window's logical pixels): a place and its pixel (cameraPixelJson).
		app::DevResponse devPixel(const DevCall& cmd);
		// flora?rect=x0,y0,x1,y1[@anchor] (metres from the landing or the anchor, default the camera's view): the trees in the rect
		// per def and age class, canopy cover, and expected wood (assets::measureFlora). With
		// age=<name>&near=x,y (and optionally def=) it lists the nearest trees of that age class
		// instead (assets::nearestTreesOfAge). A route, not a state view, because a state
		// provider is given no query parameters.
		app::DevResponse devFlora(const DevCall& cmd);
		// ground?pts=x0,y0;x1,y1;... (dev coordinates): what each point is to the nav mesh (onMesh; valid:
		// clear to stand on; buildable: a foundation or a wall may go there once a tree or rock on it is
		// cleared, isPointBuildableOnceCleared; buildableNow: furniture may go there as the ground stands,
		// isAreaBuildableNow on the point) beside what its chunk's ground answers there, and the
		// mesh's live triangle count: surface (the one drawn, and the one movement walks at), inWater, and toWaterM (null when no
		// shore is near). chunk is false, with no terrain fields, when the point's chunk is not ready.
		// Read-only. No pts, or a point that is not finite, is a 400.
		app::DevResponse devGround(const DevCall& cmd);
		DevRefusal devWalls(const DevCall& cmd);
		// test-base?at=x,y&buildings=n&colonists=n: built foundations, each with a closed room of built walls and a door, half
		// square to the screen and half at free angles (TestBase.h), laid out as a pure function of the world, at and buildings, and
		// colonists set walking through the doors. Answers ok with what was built. buildings is 1 to 200 (default 12); colonists is at
		// most a quarter of the buildings built by default and fewer where a doorstep is blocked. Any cell the ground refuses, or a base
		// that cannot be completed, is a 400 (the last leaves it partly built).
		DevRefusal devTestBase(const DevCall& cmd);
		// opening?seg=<id>&t= | pt=x,y&type=&thickness=&built=: refused unless validateOpening accepts the placement.
		// thickness is an opening thickness preset, the registry's default when left out.
		DevRefusal	devOpening(const DevCall& cmd);
		// door?id=<opening id>&set=ordinary|always-open|locked-closed (DoorCommand.h)
		DevRefusal	devDoor(const DevCall& cmd);
		// craft?recipe=<def>&n=&at=x,y: queues at the nearest installed station the recipe names, blocked or not; none is
		// a 400.
		DevRefusal	devCraft(const DevCall& cmd);
		// storage?at=x,y&item=<def>|*&category=&priority=&min=&max=&takes=: sets a rule of the nearest storage container
		// (StorageConfiguration::setRule: a category's takes nothing more), or with takes= only ticks or unticks the item or
		// the category. A named item's category comes from its definition (category= may only repeat it); an unknown
		// item is a 400. category= picks the wildcard's category, RawMaterial by default.
		app::DevResponse devStorage(const DevCall& cmd);
		// thought?colonist=<id>&type=<thought type>&subject=<entity id>: creates the thought the way a source
		// would, the colonist's feeling and line picked from the type. Answers created (false when none of
		// the type's feelings applies) with the thought's id, feeling and line. An unknown colonist, type or
		// subject is a 400.
		app::DevResponse devThought(const DevCall& cmd);
		DevRefusal	devTunable(const DevCall& cmd);

		// Logs and toasts a verb's refusal message, when it is not empty, and returns it as the refusal.
		DevRefusal refuse(const std::string& message);

		// --- entity lookup helpers ---
		ecs::EntityID	nearestColonist(world::WorldPoint at);
		ecs::Inventory* nearestColonistInventory(world::WorldPoint at);
		ecs::EntityID	nearestStorageEntity(world::WorldPoint at);
		/// The definition a storage entity was placed from; null when it has none.
		const assets::AssetDefinition* storageDefinition(ecs::EntityID storage) const;

		// --- state serialization ---
		void serializeColonists(std::ostringstream& out);
		// Every wild animal: its id, creature, place, what it is doing, and whether it is walking.
		void serializeAnimals(std::ostringstream& out);
		// A colonist's "thoughts": held (type, feeling, mood, left in game hours or "while", count) and the
		// most recent few, newest first, with the rendered line.
		void serializeThoughts(std::ostringstream& out, const ecs::Thoughts& thoughts);
		// A colonist's "episode" (its behavior, its target as an entity or a place, whether its act has begun; null with
		// none), "affinities" (each low-mood behavior he includes: the whole affinity and his baseline), and "lastRoll" (what his
		// last roll that reached the pick weighed each behavior taking part).
		void serializeEpisodes(std::ostringstream& out, ecs::EntityID colonist);
		// A colonist's "movement", "route", and "nav" readouts. The route's "sightStop" is where his stride toward the
		// next waypoint stops for sight; equal to "next" when sight does not hold him.
		void serializeMovement(std::ostringstream& out, ecs::EntityID colonist, world::WorldPoint position);
		void serializeConstruction(std::ostringstream& out);
		void serializeStations(std::ostringstream& out);
		void serializeStorage(std::ostringstream& out);
		// The placement tool's state and ghost (def, position, turnDegrees, valid), and every placed parts item's
		// position and turn.
		void serializePlacement(std::ostringstream& out);
		void serializeTime(std::ostringstream& out);
		void serializeMarks(std::ostringstream& out);
		void serializeLanding(std::ostringstream& out);
		void serializeSummary(std::ostringstream& out);
		void serializeThoughtTypes(std::ostringstream& out);
		// sight?name=<tunable>&value=<whole number>, or sight?reset=1: sets one sight tunable (or all to
		// their start values) through VisionSystem's clamping setter and answers every tunable with its
		// range. An unknown name or a value that is not a whole number is a 400.
		app::DevResponse devSight(const DevCall& cmd);
		// /api/state?what=sightBodies: each colonist's sight bodies from vision's last pass.
		std::string sightBodiesView();
		// The seen record's totals, and with a point (metres from the landing) whether it is seen and visible
		// (/api/state?what=visibility takes no parameters; /api/dev/visibility?x=&y= answers the point).
		std::string visibilityJson(std::optional<glm::dvec2> point);

		// --- pure parsing helpers ---
		static ecs::EntityID				 parseEntity(const std::string& spec);
		// The slot of the colonist's need whose id, or else label, is `name`, in any case.
		static std::optional<std::size_t>	 parseNeed(const ecs::NeedsComponent& needs, const std::string& name);
		static bool							 equalsIgnoreCase(const std::string& a, const char* b);
		// "HH:MM" as game seconds since midnight; none unless whole hours and minutes 0 to 59.
		static std::optional<double>		 parseClock(const std::string& spec);
		// A number with m (or no unit), h or d, as game seconds: a d is a solar day, none when it is endless.
		static std::optional<double>		 parseDuration(const std::string& spec, double solarDaySeconds);
		// The point a coordinate parameter names (DevCoordinate.h): the landing when it is absent, the 400's message
		// when it is no coordinate or names no place.
		DevPoint						pointParam(const DevCall& cmd, const std::string& key) const;
		// The points of a ';' list parameter; none when it is absent.
		DevPoints						pointsParam(const DevCall& cmd, const std::string& key) const;
		// `,"point":{...}` for a view (devPointJson), empty for an entity with no Location.
		std::string						pointField(ecs::EntityID entity) const;
		static cedar::Vec2				 spreadOffset(long i, long n, float radius);

		DevCommandContext m_ctx;
	};

} // namespace world_sim
