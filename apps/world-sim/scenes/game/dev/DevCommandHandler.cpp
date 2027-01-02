#include "DevCommandHandler.h"

#include "UserSettings.h"
#include "scenes/game/dev/CameraStateJson.h"
#include "scenes/game/dev/ChunkMemoryJson.h"
#include "scenes/game/dev/ClothingCommand.h"
#include "scenes/game/dev/ConstructionStateJson.h"
#include "scenes/game/dev/DevCoordinate.h"
#include "scenes/game/dev/DevJson.h"
#include "scenes/game/dev/DevParams.h"
#include "scenes/game/dev/DevWorldRefusal.h"
#include "scenes/game/dev/DoorCommand.h"
#include "scenes/game/dev/DrawingStateJson.h"
#include "scenes/game/dev/GarmentMoves.h"
#include "scenes/game/dev/GiveShortfall.h"
#include "scenes/game/dev/GroundRefusal.h"
#include "scenes/game/dev/EpisodeJson.h"
#include "scenes/game/dev/ItemsStateJson.h"
#include "scenes/game/dev/MovementJson.h"
#include "scenes/game/dev/RoomStateJson.h"
#include "scenes/game/dev/SightJson.h"
#include "scenes/game/dev/SimulationJson.h"
#include "scenes/game/dev/WallViewCommand.h"
#include "scenes/game/dev/TestBase.h"
#include "scenes/game/dev/TillCommand.h"
#include "scenes/game/dev/ViewConfigCommand.h"
#include "scenes/game/dev/WorkPriorityCommand.h"
#include "scenes/game/dev/WorkRowsJson.h"
#include "scenes/game/ui/GameUI.h"
#include "scenes/game/world/GameSimulation.h"
#include "scenes/game/world/GameTicks.h"
#include "scenes/game/world/construction/DrawingSystem.h"
#include "scenes/game/world/orders/OrderTool.h"
#include "scenes/game/world/placement/PlacementSystem.h"
#include "scenes/game/world/selection/SelectionSystem.h"
#include "scenes/game/world/selection/SelectionTypes.h"

#include <assets/AssetBootstrap.h>
#include <assets/AssetRegistry.h>
#include <assets/ConstructionRegistry.h>
#include <assets/Entries.h>
#include <assets/MoodConfig.h>
#include <assets/TurnQuanta.h>
#include <assets/placement/FloraMeasure.h>
#include <assets/placement/PlacementExecutor.h>

#include <sitka/components/Toast.h>

#include <construction/ConstructionValidator.h>
#include <construction/ConstructionWorld.h>
#include <construction/FloorShape.h>
#include <construction/SnapEngine.h>

#include <debug/Tunables.h>

#include <fields/CropGrowth.h>
#include <fields/FieldEntity.h>
#include <fields/FieldStore.h>

#include <ecs/systems/PlacedItemSystem.h>
#include <ecs/components/Packaged.h>
#include <ecs/ClothesChange.h>
#include <ecs/ColonyClothing.h>
#include <ecs/InventoryMass.h>
#include <ecs/Ownership.h>
#include <ecs/ColonyMembership.h>
#include <ecs/StorageChanges.h>
#include <ecs/UniqueItems.h>
#include <ecs/Wearing.h>
#include <ecs/World.h>
#include <ecs/WorldSource.h>
#include <ecs/components/Action.h>
#include <ecs/components/Posture.h>
#include <ecs/components/Appearance.h>
#include <ecs/components/Attributes.h>
#include <ecs/components/Body.h>
#include <ecs/figure/WornLooks.h>
#include <ecs/figure/WornRoll.h>
#include <ecs/components/Colonist.h>
#include <ecs/figure/BodyRoll.h>
#include <ecs/components/Inventory.h>
#include <ecs/components/Location.h>
#include <ecs/components/LowMood.h>
#include <ecs/components/Mood.h>
#include <ecs/components/Movement.h>
#include <ecs/components/NavPath.h>
#include <ecs/components/Needs.h>
#include <ecs/components/PlayerControlled.h>
#include <ecs/components/StorageConfiguration.h>
#include <ecs/components/Structure.h>
#include <ecs/components/StructureBlueprint.h>
#include <ecs/components/StructureHealth.h>
#include <ecs/components/Traits.h>
#include <ecs/components/UniqueItem.h>
#include <ecs/components/Task.h>
#include <ecs/ChunkHolding.h>
#include <ecs/EntityPosition.h>
#include <ecs/FieldSeed.h>
#include <world/coordinates/CornerBox.h>
#include <world/coordinates/Frame.h>
#include <world/coordinates/WorldGrid.h>
#include <ecs/components/Transform.h>
#include <ecs/components/WildAnimal.h>
#include <ecs/components/WorkQueue.h>
#include <ecs/WildAnimals.h>
#include <ecs/WorkingStation.h>
#include <ecs/systems/AIDecisionSystem.h>
#include <ecs/systems/ConstructionSystem.h>
#include <ecs/systems/CropSystem.h>
#include <ecs/systems/MarkSystem.h>
#include <ecs/systems/NavigationSystem.h>
#include <ecs/systems/PlayerVisibilitySystem.h>
#include <ecs/systems/ThoughtSystem.h>
#include <ecs/systems/DoorSystem.h>
#include <ecs/systems/VisionSystem.h>
#include <ecs/systems/TimeSystem.h>
#include <ecs/systems/WeatherSystem.h>
#include <ecs/systems/WorkHistorySystem.h>
#include <ecs/DayPhase.h>
#include <worldgen/orbit/Season.h>

#include <assets/RecipeRegistry.h>

#include <cedar/utils/Log.h>

#include <world/camera/WorldCamera.h>
#include <world/globe/GroundKeeper.h>
#include <world/rendering/NightShade.h>
#include <world/rendering/WallView.h>

#include <cedar/primitives/Primitives.h>

#include <polygon/Polygon.h>
#include <predicates/Predicates.h>

#include <worldgen/data/Biome.h>
#include <worldgen/data/GeneratedWorld.h>
#include <worldgen/globe/PlaceLatLon.h>
#include <worldgen/globe/PlanetLanding.h>

#include <algorithm>
#include <cassert>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <format>
#include <iomanip>
#include <limits>
#include <map>
#include <numbers>
#include <sstream>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace world_sim {

	namespace {

		std::string errorBody(const std::string& message) {
			return "{\"error\":\"" + jsonEscape(message) + "\"}";
		}

		// Points in millimetres east and south of `middle`.
		geometry::Ring millimetersFrom(world::WorldPoint middle, const world::PointRing& points) {
			geometry::Ring ring;
			for (const world::WorldPoint& point : points) {
				const glm::dvec2 meters = world::offsetExact(middle, point);
				ring.push_back({std::llround(meters.x * 1000.0), std::llround(meters.y * 1000.0)});
			}
			return ring;
		}

		app::DevResponse badRequest(const std::string& message) {
			return {.status = 400, .body = errorBody(message)};
		}

		std::vector<DevParam> colonistParams(double mostSpawned) {
			std::vector<DevParam> params{
				DevParam::text("at"), DevParam::whole("n", 1.0, mostSpawned), DevParam::text("name"), DevParam::whole("skin"),
				DevParam::whole("hairColor"), DevParam::text("hairStyle"), DevParam::text("beard"), DevParam::number("turn")
			};
			for (const ecs::BodyField& field : ecs::kBodyFields) {
				params.push_back(DevParam::number(field.id));
			}
			return params;
		}

		constexpr std::size_t kFoundationLeastPoints = 3;
		constexpr std::size_t kFieldLeastPoints = 3;
		constexpr std::size_t kWallsLeastPoints = 2;
		constexpr std::size_t kModifyLeastPoints = 2;

		constexpr double	  kMostTestBaseBuildings = 200.0;
		constexpr double	  kMostAttribute = 20.0;

		double degreesOfQuanta(uint32_t turnQuanta) {
			return static_cast<double>(turnQuanta) * assets::kTurnQuantumDegrees;
		}

		// An entity's turn in degrees clockwise, the front down the screen at 0 (rotatable-placed-items 3); 0 without one.
		double turnDegreesOf(ecs::World& world, ecs::EntityID entity) {
			const auto* rotation = world.getComponent<ecs::Rotation>(entity);
			return rotation != nullptr ? degreesOfQuanta(assets::turnQuantaFromRadians(rotation->radians)) : 0.0;
		}

		const char* useStateName(ecs::UseState use) {
			switch (use) {
				case ecs::UseState::Usable:
					return "usable";
				case ecs::UseState::Unexplored:
					return "unexplored";
				case ecs::UseState::Blocked:
					return "blocked";
			}
			return "usable";
		}

		/// {"Wood":46,"AxePrimitive":2}: each item once, whatever slots it is in.
		std::string totalsJson(const std::vector<ecs::ItemStack>& stacks) {
			std::map<std::string, uint32_t> totals;
			for (const ecs::ItemStack& stack : stacks) {
				totals[stack.defName] += stack.quantity;
			}
			std::string json = "{";
			for (const auto& [defName, quantity] : totals) {
				json += (json.size() > 1 ? ",\"" : "\"") + jsonEscape(defName) + "\":" + std::to_string(quantity);
			}
			return json + "}";
		}

		// Whether a colonist can use the item (rotatable-placed-items 12): `,"blocked":...,"use":"..."`; an entity that is
		// no placed parts item is usable.
		std::string useFields(ecs::World& world, ecs::EntityID entity) {
			const ecs::PlacedItemSystem*	   items = world.tryGetSystem<ecs::PlacedItemSystem>();
			const ecs::PlacedItemIndex::Entry* entry = items != nullptr ? items->items().find(entity) : nullptr;
			const ecs::UseState				   use = entry != nullptr && !entry->pending ? entry->use : ecs::UseState::Usable;
			return std::string(",\"blocked\":") + (use == ecs::UseState::Blocked ? "true" : "false") + ",\"use\":\"" + useStateName(use) + "\"";
		}

	} // namespace

	std::vector<app::DevServer::Registration> DevCommandHandler::registerWith(app::DevServer& server) {
		std::vector<app::DevServer::Registration> registrations;
		// A route with the parameters it takes, which are checked before it runs (DevParams.h).
		const auto route = [&](const char* name, std::vector<DevParam> declared, auto run) {
			registrations.push_back(server.route(name, [this, declared = std::move(declared), run](const app::DevRequest& request) {
				if (const std::string refusal = devParamRefusal(request.name, declared, request.params); !refusal.empty()) {
					return badRequest(refuse(refusal).message);
				}
				return run(DevCall{.name = request.name, .params = request.params, .declared = declared});
			}));
		};
		// A verb that returns a DevRefusal answers its message as a 400. One that takes pts= says how many it needs.
		const auto verb = [&](const char* name, std::vector<DevParam> declared, DevRefusal (DevCommandHandler::*run)(const DevCall&),
							  std::size_t leastPoints = 0) {
			route(name, std::move(declared), [this, run, leastPoints](const DevCall& cmd) {
				DevRefusal outcome;
				if (leastPoints > 0) {
					const DevPoints points = pointsParam(cmd, "pts");
					outcome = refuse(
						!points.error.empty() ? cmd.name + ": " + points.error : pointCountRefusal(cmd.name, leastPoints, points.points.size())
					);
				}
				if (outcome.message.empty()) {
					outcome = (this->*run)(cmd);
				}
				if (!outcome.message.empty()) {
					return badRequest(outcome.message);
				}
				return app::DevResponse{.body = "{\"status\":\"ok\",\"verb\":\"" + jsonEscape(cmd.name) + "\"" + outcome.okFields + "}"};
			});
		};
		verb("freebuild", {DevParam::flag("on"), DevParam::flag("freebuild")}, &DevCommandHandler::devFreeBuild);
		verb("construction", {DevParam::flag("on"), DevParam::flag("freebuild")}, &DevCommandHandler::devFreeBuild);
		verb("cost", {DevParam::flag("movers"), DevParam::flag("reset")}, &DevCommandHandler::devCost);
		verb("reveal", {DevParam::flag("on")}, &DevCommandHandler::devReveal);
		verb("colonist", colonistParams(kMostSpawned), &DevCommandHandler::devColonist);
		verb("need",
			 {DevParam::id("colonist").required(), DevParam::text("need").required(), DevParam::number("value", 0.0, 100.0)},
			 &DevCommandHandler::devNeed);
		verb("attribute",
			 {DevParam::id("colonist").required(), DevParam::text("attribute").required(),
			  DevParam::number("value", 0.0, kMostAttribute).required()},
			 &DevCommandHandler::devAttribute);
		verb("owner", {DevParam::id("thing").required(), DevParam::id("colonist"), DevParam::flag("communal")}, &DevCommandHandler::devOwner);
		verb("wear",
			 {DevParam::id("colonist").required(), DevParam::text("outfit"), DevParam::id("item"), DevParam::text("garment"), DevParam::text("madeOf")},
			 &DevCommandHandler::devWear);
		verb("dress",
			 {DevParam::id("colonist").required(), DevParam::text("wear"), DevParam::text("for"), DevParam::text("off")}, &DevCommandHandler::devDress);
		verb("outfit",
			 {DevParam::text("name").required(), DevParam::text("slot"), DevParam::text("types"), DevParam::flag("delete")}, &DevCommandHandler::devOutfit);
		verb("condition",
			 {DevParam::text("is"), DevParam::text("outfits"), DevParam::text("work"), DevParam::number("from", 0.0, 24.0), DevParam::number("to", 0.0, 24.0),
			  DevParam::id("colonist"), DevParam::whole("delete")},
			 &DevCommandHandler::devCondition);
		verb("clothing",
			 {DevParam::id("colonist").required(), DevParam::text("outfit"), DevParam::text("slot"), DevParam::text("types"), DevParam::id("wear")},
			 &DevCommandHandler::devClothing);
		verb("stow", {DevParam::id("item").required(), DevParam::id("in").required()}, &DevCommandHandler::devStow);
		verb("mood",
			 {DevParam::id("colonist").required(), DevParam::number("value", 0.0, ecs::kFullMood).required()},
			 &DevCommandHandler::devMood);
		verb("posture", {DevParam::id("colonist").required(), DevParam::text("posture").required()}, &DevCommandHandler::devPosture);
		verb("time", {DevParam::whole("speed", 0.0, 3.0), DevParam::text("set"), DevParam::text("skip")}, &DevCommandHandler::devTime);
		verb("teleport", {DevParam::id("colonist").required(), DevParam::text("to").required()}, &DevCommandHandler::devTeleport);
		verb("select", {DevParam::id("colonist"), DevParam::text("at"), DevParam::id("entity")}, &DevCommandHandler::devSelect);
		verb("place", {DevParam::text("def").required()}, &DevCommandHandler::devPlace);
		verb("package",
			 {DevParam::text("def").required(), DevParam::text("at").required(), DevParam::text("target"), DevParam::number("turn")},
			 &DevCommandHandler::devPackage);
		verb("view-config", {}, &DevCommandHandler::devViewConfig);
		verb("wall-view", {DevParam::text("view")}, &DevCommandHandler::devWallView);
		verb("kill", {DevParam::id("colonist").required()}, &DevCommandHandler::devKill);
		verb("leave-colony", {DevParam::id("colonist").required()}, &DevCommandHandler::devLeaveColony);
		verb("episode",
			 {DevParam::id("colonist").required(), DevParam::text("behavior").required(), DevParam::id("target")},
			 &DevCommandHandler::devEpisode);
		verb("order",
			 {DevParam::id("colonist").required(), DevParam::text("order").required(), DevParam::text("at")},
			 &DevCommandHandler::devOrder);
		verb("mark",
			 {DevParam::text("kind"), DevParam::text("at"), DevParam::text("box"), DevParam::flag("clear")},
			 &DevCommandHandler::devMark);
		verb("work-priority",
			 {DevParam::text("colonist").required(), DevParam::text("row").required(), DevParam::text("set").required()},
			 &DevCommandHandler::devWorkPriority);
		verb("complete", {DevParam::id("id").required()}, &DevCommandHandler::devComplete);
		verb("work",
			 {DevParam::id("id").required(), DevParam::number("done", 0.0, 1.0).required(), DevParam::flag("down")},
			 &DevCommandHandler::devWork);
		verb("foundation",
			 {DevParam::text("pts").required(), DevParam::text("material"), DevParam::flag("built")},
			 &DevCommandHandler::devFoundation, kFoundationLeastPoints);
		verb("foundation-modify",
			 {DevParam::id("id").required(), DevParam::text("pts").required(), DevParam::flag("subtract")},
			 &DevCommandHandler::devFoundationModify, kModifyLeastPoints);
		verb("field", {DevParam::text("pts").required(), DevParam::number("rows", 0.0, 180.0)}, &DevCommandHandler::devField, kFieldLeastPoints);
		verb("field-crop", {DevParam::id("id").required(), DevParam::text("crop")}, &DevCommandHandler::devFieldCrop);
		verb("field-remove", {DevParam::id("id").required()}, &DevCommandHandler::devFieldRemove);
		verb("till", {DevParam::id("id").required(), DevParam::number("area", 0.0).required()}, &DevCommandHandler::devTill);
		verb("sow",
			 {DevParam::id("id").required(), DevParam::number("area", 0.0).required(), DevParam::number("degreeDays", 0.0),
			  DevParam::number("daysSinceRipe", 0.0)},
			 &DevCommandHandler::devSow);
		verb("walls",
			 {DevParam::text("pts").required(), DevParam::text("material"), DevParam::text("thickness"), DevParam::id("host"),
			  DevParam::flag("built"), DevParam::flag("close")},
			 &DevCommandHandler::devWalls, kWallsLeastPoints);
		verb("test-base",
			 {DevParam::text("at").required(), DevParam::whole("buildings", 1.0, kMostTestBaseBuildings),
			  DevParam::whole("colonists")},
			 &DevCommandHandler::devTestBase);
		verb("opening",
			 {DevParam::id("seg"), DevParam::text("pt"), DevParam::text("type"), DevParam::number("t", 0.0, 1.0),
			  DevParam::text("thickness"), DevParam::flag("built")},
			 &DevCommandHandler::devOpening);
		verb("door", {DevParam::id("id").required(), DevParam::text("set").required()}, &DevCommandHandler::devDoor);
		verb("craft", {DevParam::text("recipe"), DevParam::whole("n", 1.0), DevParam::text("at"), DevParam::text("madeOf")}, &DevCommandHandler::devCraft);
		verb("tunable", {DevParam::text("name"), DevParam::text("value"), DevParam::text("reset")}, &DevCommandHandler::devTunable);
		route("give",
			 {DevParam::text("material"), DevParam::whole("n", 1.0), DevParam::text("where"), DevParam::text("at"),
			  DevParam::text("slot"), DevParam::text("madeOf")},
			 [this](const DevCall& cmd) { return devGive(cmd); });
		route("spawn",
			 {DevParam::text("def").required(), DevParam::text("at"), DevParam::whole("n", 1.0, kMostSpawned),
			  DevParam::number("scatter", 0.0), DevParam::number("turn")},
			 [this](const DevCall& cmd) { return devSpawn(cmd); });
		route("flora",
			 {DevParam::text("rect"), DevParam::text("age"), DevParam::text("near"), DevParam::text("def")},
			 [this](const DevCall& cmd) { return devFlora(cmd); });
		route("ground", {DevParam::text("pts").required()}, [this](const DevCall& cmd) { return devGround(cmd); });
		route("storage",
			 {DevParam::text("at"), DevParam::text("item"), DevParam::text("category"), DevParam::text("priority"),
			  DevParam::whole("min"), DevParam::whole("max"), DevParam::flag("takes")},
			 [this](const DevCall& cmd) { return devStorage(cmd); });
		route("thought",
			 {DevParam::id("colonist").required(), DevParam::text("type").required(), DevParam::id("subject")},
			 [this](const DevCall& cmd) { return devThought(cmd); });
		route("sight",
			 {DevParam::text("name"), DevParam::text("value"), DevParam::flag("reset")},
			 [this](const DevCall& cmd) { return devSight(cmd); });
		route("visibility", {DevParam::number("x"), DevParam::number("y")}, [this](const DevCall& cmd) {
			if (hasParam(cmd, "x") != hasParam(cmd, "y")) {
				return badRequest(refuse("visibility: x= and y= go together").message);
			}
			if (!hasParam(cmd, "x")) {
				return app::DevResponse{.body = visibilityJson(std::nullopt)};
			}
			const glm::dvec2 offset(std::strtod(param(cmd, "x").c_str(), nullptr), std::strtod(param(cmd, "y").c_str(), nullptr));
			// The limit every dev coordinate's offset has.
			if (const DevPoint asked = resolveDevCoordinate({.offsetMeters = offset}, {}); !asked.point) {
				return badRequest(refuse("visibility: " + asked.error).message);
			}
			return app::DevResponse{.body = visibilityJson(offset)};
		});

		route("pixel", {DevParam::text("at"), DevParam::number("x"), DevParam::number("y")}, [this](const DevCall& cmd) { return devPixel(cmd); });

		const auto view = [&](const char* what, void (DevCommandHandler::*serialize)(std::ostringstream&)) {
			registrations.push_back(server.stateProvider(what, [this, serialize] {
				std::ostringstream out;
				(this->*serialize)(out);
				return out.str();
			}));
		};
		view("colonists", &DevCommandHandler::serializeColonists);
		view("animals", &DevCommandHandler::serializeAnimals);
		view("construction", &DevCommandHandler::serializeConstruction);
		registrations.push_back(server.stateProvider("doors", [this] { return doorsJson(m_ctx.drawing->world(), m_ctx.world->getSystem<ecs::DoorSystem>()); }));
		registrations.push_back(server.stateProvider("items", [this] { return itemsStateJson(*m_ctx.world, m_ctx.queuedItems()); }));
		registrations.push_back(server.stateProvider("drawing", [this] {
			return drawingStateJson(
				m_ctx.drawing->snapshot(),
				{.settings = UserSettings::Get().drawing,
				 .keyGuideCollapsed = m_ctx.drawing->keyGuideCollapsed(),
				 .dialogOpen = m_ctx.dialogOpen && m_ctx.dialogOpen()}
			);
		}));
		registrations.push_back(server.stateProvider("camera", [this] {
			int width = 0;
			int height = 0;
			cedar::Primitives::getLogicalViewport(width, height);
			return cameraStateJson(*m_ctx.camera, m_ctx.pixelsPerMeter, width, height);
		}));
		registrations.push_back(server.stateProvider("rooms", [this] {
			return roomStateJson(m_ctx.world->getSystem<ecs::RoomDetectionSystem>().rooms(), *m_ctx.roomFills, *m_ctx.roomShade);
		}));
		registrations.push_back(server.stateProvider("cost", [this] {
			const ecs::World& world = *m_ctx.world;
			std::vector<ecs::SystemCost> costs = world.systemCosts();
			costs.push_back(*m_ctx.collectCost);
			return costJson(
				costs,
				world.getSystem<ecs::VisionSystem>().sightCounts(),
				{.colonists = world.count<ecs::Colonist>(), .animals = world.count<ecs::WildAnimal>()},
				world.timesMovers()
			);
		}));
		registrations.push_back(server.stateProvider("decisions", [this] {
			return decisionsJson(m_ctx.world->getSystem<ecs::AIDecisionSystem>().decisionCounts());
		}));
		registrations.push_back(server.stateProvider("checksum", [this] {
			return checksumJson(
				ecs::checksumOf(*m_ctx.world, &m_ctx.drawing->world(), &m_ctx.simulation->fields(), &m_ctx.simulation->workedGround())
			);
		}));
		view("placement", &DevCommandHandler::serializePlacement);
		view("stations", &DevCommandHandler::serializeStations);
		view("storage", &DevCommandHandler::serializeStorage);
		view("time", &DevCommandHandler::serializeTime);
		view("marks", &DevCommandHandler::serializeMarks);
		registrations.push_back(server.stateProvider("work-priorities", [this] {
			return m_ctx.entries != nullptr ? workPrioritiesJson(*m_ctx.world, *m_ctx.entries) : errorBody("no work table");
		}));
		registrations.push_back(server.stateProvider("clothing", [this] {
			return m_ctx.entries != nullptr ? clothingJson(*m_ctx.world, *m_ctx.entries) : errorBody("no work table");
		}));
		registrations.push_back(server.stateProvider("work-rows", [this] {
			return m_ctx.entries != nullptr
					   ? workRowsJson(*m_ctx.world, *m_ctx.entries, m_ctx.world->getSystem<ecs::WorkHistorySystem>().table())
					   : errorBody("no work table");
		}));
		view("landing", &DevCommandHandler::serializeLanding);
		view("summary", &DevCommandHandler::serializeSummary);
		registrations.push_back(server.stateProvider("chunks", [this] {
			return chunkMemoryJson(
				chunkMemoryReport({.ground = m_ctx.ground, .placement = m_ctx.placementIndex, .drawing = m_ctx.chunkDrawing}), processMemory()
			);
		}));
		view("thoughttypes", &DevCommandHandler::serializeThoughtTypes);
		registrations.push_back(server.stateProvider("visibility", [this] { return visibilityJson(std::nullopt); }));
		registrations.push_back(server.stateProvider("cover", [this] {
			if (m_ctx.cover == nullptr) {
				return errorBody("no cover");
			}
			return coverJson(*m_ctx.cover, m_ctx.world->getSystem<ecs::VisionSystem>().sightTunables().sightFeatherMm);
		}));
		registrations.push_back(server.stateProvider("sightBodies", [this] { return sightBodiesView(); }));
		registrations.push_back(server.stateProvider("sightTunables", [this] {
			return sightTunablesJson(m_ctx.world->getSystem<ecs::VisionSystem>().sightTunables());
		}));
		registrations.push_back(server.stateProvider("tunables", [] { return cedar::Tunables::instance().toJson(); }));
		return registrations;
	}

	DevRefusal DevCommandHandler::devTunable(const DevCall& cmd) {
		// tunable?name=terrain/shore/drySandW&value=1.6 (a color is value=r,g,b), or
		// tunable?reset=terrain/shore/* (a trailing '*' resets the whole group).
		cedar::Tunables& tunables = cedar::Tunables::instance();
		if (hasParam(cmd, "reset")) {
			const std::string name = param(cmd, "reset");
			const size_t	  count = tunables.reset(name);
			if (count == 0) {
				return refuse("tunable: reset='" + name + "' names no tunable");
			}
			LOG_INFO(Game, "[DevAPI] tunable reset '%s': %zu value(s)", name.c_str(), count);
			return {};
		}

		if (!hasParam(cmd, "name") || !hasParam(cmd, "value")) {
			return refuse("tunable: give name= and value=, or reset=");
		}
		const std::string  name = param(cmd, "name");
		const std::string  spec = param(cmd, "value");
		std::vector<float> values;
		if (!cedar::Tunables::parseValues(spec, values)) {
			return refuse("tunable: value='" + spec + "' of '" + name + "' is not a number, or numbers split by commas");
		}
		if (!tunables.set(name, values)) {
			return refuse("tunable: no tunable '" + name + "' takes value='" + spec + "' (unknown name or wrong number of values)");
		}
		LOG_INFO(Game, "[DevAPI] tunable '%s' = %s", name.c_str(), spec.c_str());
		return {};
	}

	app::DevResponse DevCommandHandler::devSight(const DevCall& cmd) {
		// sight?name=wallOpaqueLeastDiameterMm&value=600, or sight?reset=1 for the start values. The
		// answer is every tunable as the setter clamped it.
		ecs::VisionSystem&	  vision   = m_ctx.world->getSystem<ecs::VisionSystem>();
		vision::SightTunables tunables = vision.sightTunables();
		if (devFlag(param(cmd, "reset"))) {
			tunables = {};
		} else {
			const std::string name	= param(cmd, "name");
			const std::string value = param(cmd, "value");
			char*			  end	= nullptr;
			const long long	  number = std::strtoll(value.c_str(), &end, 10);
			if (name.empty() || value.empty()) {
				return badRequest(refuse("sight: give name= and value=, or reset=1").message);
			}
			if (*end != '\0' || !setSightTunable(tunables, name, number)) {
				return badRequest(refuse("sight: no tunable '" + name + "' or no whole number '" + value + "'").message);
			}
		}
		vision.setSightTunables(tunables);
		LOG_INFO(Game, "[DevAPI] sight tunables set");
		return app::DevResponse{.body = sightTunablesJson(vision.sightTunables())};
	}

	std::string DevCommandHandler::sightBodiesView() {
		const ecs::VisionSystem&		 vision = m_ctx.world->getSystem<ecs::VisionSystem>();
		std::vector<ColonistSightBodies> colonists;
		for (auto [entity, colonist, position] : m_ctx.world->view<ecs::Colonist, ecs::Location>()) {
			const std::optional<ecs::VisionSystem::SightBodies> bodies = vision.sightBodies(entity);
			const std::optional<ecs::VisionSystem::SightShape>	shape  = vision.sightShape(entity);
			if (!bodies.has_value() || !shape.has_value()) {
				continue;
			}
			const char* path = shape->path == ecs::VisionSystem::SightPath::Polygon ? "polygon"
							   : shape->path == ecs::VisionSystem::SightPath::Leg	? "leg"
																					: "open";
			const vision::globe::SightFeed* feed = m_ctx.world->getSystem<ecs::PlayerVisibilitySystem>().feedOf(entity);
			colonists.push_back({
				.id			 = static_cast<std::uint64_t>(entity),
				.name		 = colonist.name,
				.eye		 = bodies->eye,
				.leadMm		 = bodies->leadMm,
				.reachMm	 = bodies->reachMm,
				.path		 = path,
				.ranges		 = shape->ranges,
				.rangeChangeMm		   = feed != nullptr ? feed->rangeChangeMm() : 0,
				.greatestRangeChangeMm = feed != nullptr ? feed->greatestRangeChangeMm() : 0,
				.bodies		 = bodies->all(),
				.shadowEdges = bodies->shadowEdges,
			});
		}
		return sightBodiesJson(colonists);
	}

	DevRefusal DevCommandHandler::devReveal(const DevCall& cmd) {
		const bool on = devFlag(param(cmd, "on", "1"));
		m_ctx.world->getSystem<ecs::PlayerVisibilitySystem>().setRevealed(on);
		LOG_INFO(Game, "[DevAPI] reveal %s", on ? "ON" : "OFF");
		m_ctx.ui->pushNotification("Dev", on ? "Reveal ON" : "Reveal OFF", sitka::ToastSeverity::Info);
		return {};
	}

	DevRefusal DevCommandHandler::devCost(const DevCall& cmd) {
		if (hasParam(cmd, "movers")) {
			m_ctx.world->timeMovers(devFlag(param(cmd, "movers")));
		}
		if (devFlag(param(cmd, "reset"))) {
			m_ctx.world->resetSystemCosts();
			*m_ctx.collectCost = {.name = m_ctx.collectCost->name};
			m_ctx.world->getSystem<ecs::AIDecisionSystem>().resetDecisionCounts();
			m_ctx.world->getSystem<ecs::VisionSystem>().resetSightCounts();
		}
		return {};
	}

	DevRefusal DevCommandHandler::devFreeBuild(const DevCall& cmd) {
		// Accept on= (freebuild verb) or freebuild= (construction verb); truthy on 1/on/true/yes.
		std::string value = hasParam(cmd, "on") ? param(cmd, "on") : param(cmd, "freebuild", "1");
		const bool	on = devFlag(value);
		if (on) {
			if (const std::string refusal = freeBuildRefusal(*m_ctx.world, assets::AssetRegistry::Get(), m_ctx.drawing->world());
				!refusal.empty()) {
				return refuse("freebuild: " + refusal);
			}
		}
		m_ctx.world->getSystem<ecs::ConstructionSystem>().setFreeBuild(on);
		LOG_INFO(Game, "[DevAPI] free-build %s", on ? "ON" : "OFF");
		m_ctx.ui->pushNotification("Dev", on ? "Free-build ON" : "Free-build OFF", sitka::ToastSeverity::Info);
		return {};
	}

	app::DevResponse DevCommandHandler::devGive(const DevCall& cmd) {
		const auto reject = [this](const std::string& message) {
			return badRequest(refuse("give: " + message).message);
		};
		const std::string material = param(cmd, "material", "Wood");
		// An inventory takes any string, so a misspelt name would be added as an item that does not exist.
		const auto* def = assets::AssetRegistry::Get().getDefinition(material);
		if (const std::string refusal = giveMaterialRefusal(def, material); !refusal.empty()) {
			return reject(refusal);
		}
		const std::string asked = param(cmd, "madeOf");
		if (const std::string refusal = giveMadeOfRefusal(*def, assets::AssetRegistry::Get().getDefinition(asked), asked); !refusal.empty()) {
			return reject(refusal);
		}
		const std::string madeOf = materialGiven(material, asked);
		const auto		  n = static_cast<uint32_t>(std::strtoul(param(cmd, "n", "100").c_str(), nullptr, 10));
		const std::string where = param(cmd, "where", "site");
		if (hasParam(cmd, "slot") && where != "colonist") {
			return reject("slot= is for where=colonist");
		}
		if (const std::string slot = param(cmd, "slot", "pack"); slot != "pack" && slot != "hands" && slot != "belt") {
			return reject("unknown slot=" + slot + " (pack|hands|belt)");
		}

		// A give that added nothing is a refusal naming what was in the way; one that added fewer than
		// asked answers ok with the count it added and the same reason.
		const auto answer = [&](uint32_t added, const std::string& target, const std::string& shortfall) {
			const std::string count = std::to_string(added) + " of " + std::to_string(n) + " " + material;
			if (added == 0) {
				return reject("added " + count + " to " + target + ": " + shortfall);
			}
			LOG_INFO(Game, "[DevAPI] give: added %s to %s", count.c_str(), target.c_str());
			m_ctx.ui->pushNotification("Dev", "Gave " + count + " to " + target, sitka::ToastSeverity::Info);
			std::string body = "{\"status\":\"ok\",\"verb\":\"give\",\"added\":" + std::to_string(added) + ",\"asked\":" + std::to_string(n);
			if (added < n) {
				body += ",\"shortfall\":\"" + jsonEscape(shortfall) + "\"";
			}
			return app::DevResponse{.body = body + "}"};
		};

		if (where == "site") {
			const uint32_t credited = m_ctx.world->getSystem<ecs::ConstructionSystem>().creditMaterialToSites(material, n);
			return answer(credited, "build sites", "no build site needs more " + material);
		}

		if (where == "loose") {
			// Each new pile is cleared against every pile already placed, so the pile count (not
			// the unit count) is what a big n costs.
			constexpr uint32_t kMaxLoosePiles = 50;
			const uint32_t	   stackSize = def->itemProperties->stackSize;
			const uint32_t	   piles = stackSize == 0 ? 1U : (n - 1U) / stackSize + 1U;
			if (piles > kMaxLoosePiles) {
				return reject(
					std::to_string(n) + " '" + material + "' is " + std::to_string(piles) + " piles, over the " + std::to_string(kMaxLoosePiles) +
					" limit"
				);
			}
			const DevPoint point = pointParam(cmd, "at");
			if (!point.point) {
				return reject(point.error);
			}
			if (const std::string refusal = putDownRefusal(m_ctx.navigation, *point.point); !refusal.empty()) {
				return reject(refusal);
			}
			m_ctx.dropLoose(ecs::makeGoods(*m_ctx.world, material, n, madeOf), *point.point);
			return answer(n, "the ground", {});
		}

		if (where == "colonist" || where == "storage") {
			const DevPoint point = pointParam(cmd, "at");
			if (!point.point) {
				return reject(point.error);
			}
			const world::WorldPoint at = *point.point;
			const ecs::EntityID	   storage = where == "storage" ? nearestStorageEntity(at) : ecs::kInvalidEntity;
			ecs::Inventory*		   inventory =
				   where == "colonist" ? nearestColonistInventory(at)
										   : (storage != ecs::kInvalidEntity ? m_ctx.world->getComponent<ecs::Inventory>(storage) : nullptr);
			if (inventory == nullptr) {
				return reject("no " + where + " to give to");
			}
			// A storage container is given only what its definition holds, the storage verb's rule for a rule: nothing
			// a colonist could not have carried in.
			if (where == "storage") {
				if (const std::string refusal = storageHoldsRefusal(storageDefinition(storage), material, def->category);
					!refusal.empty()) {
					return reject(refusal);
				}
			}

			// where=colonist takes slot=pack|hands|belt (default pack) so every gear
			// surface can be filled for testing. hands respects the two-hand mirror.
			const std::string slot = where == "colonist" ? param(cmd, "slot", "pack") : "pack";
			const uint32_t	  added = std::min(n, giveRoom(*inventory, material, slot));
			ecs::Goods		  goods = ecs::makeGoods(*m_ctx.world, material, added, madeOf);
			const std::vector<ecs::EntityID> items(goods.uniqueItems().begin(), goods.uniqueItems().end());
			if (slot == "hands") {
				const auto& registry = assets::AssetRegistry::Get();
				goods = ecs::itemIsTwoHand(registry, material) ? ecs::addArmful(*inventory, registry, std::move(goods))
															   : inventory->pickUp(std::move(goods));
			} else if (slot == "belt") {
				goods = inventory->stowToBelt(std::move(goods));
			} else {
				goods = inventory->addItem(std::move(goods));
			}
			assert(goods.empty() && "a give made more than its slot takes");
			if (where == "storage" && added > 0) {
				ecs::storageChanged(*m_ctx.world);
				for (const ecs::EntityID item : items) {
					ecs::garmentMoved(*m_ctx.world, item);
				}
			}
			const std::string target = where == "storage" ? "the nearest storage" : "the nearest colonist's " + slot;
			return answer(added, target, added < n ? giveShortfallReason(*inventory, material, slot) : std::string{});
		}

		return reject("unknown where=" + where + " (site|loose|colonist|storage)");
	}

	DevRefusal DevCommandHandler::devOwner(const DevCall& cmd) {
		const ecs::EntityID entity = parseEntity(param(cmd, "thing"));
		const ecs::EntityID thing = ecs::ownedThing(*m_ctx.world, entity);
		const auto*			item = m_ctx.world->getComponent<ecs::UniqueItem>(thing);
		const auto*			appearance = m_ctx.world->getComponent<ecs::Appearance>(thing);
		const std::string	defName = item != nullptr ? item->defName : appearance != nullptr ? appearance->defName : std::string{};
		if (!m_ctx.world->isAlive(thing) || !ecs::canHaveOwner(assets::AssetRegistry::Get().getDefinition(defName))) {
			return refuse("owner: #" + param(cmd, "thing") + " is no tool, garment, bed, or storage container");
		}
		const ecs::EntityID colonist = hasParam(cmd, "colonist") ? parseEntity(param(cmd, "colonist")) : ecs::kInvalidEntity;
		if (hasParam(cmd, "colonist") && !m_ctx.world->hasComponent<ecs::Colonist>(colonist)) {
			return refuse("owner: no colonist #" + param(cmd, "colonist"));
		}
		if (devFlag(param(cmd, "communal", "0"))) {
			if (colonist != ecs::kInvalidEntity || !ecs::isBed(*m_ctx.world, thing)) {
				return refuse("owner: communal=1 sets a bed for anyone, and takes no colonist=");
			}
			ecs::setCommunal(*m_ctx.world, thing);
			LOG_INFO(Game, "[DevAPI] owner: #%llu is communal", static_cast<unsigned long long>(thing));
			return {};
		}
		ecs::giveTo(*m_ctx.world, thing, colonist);
		LOG_INFO(
			Game, "[DevAPI] owner: #%llu is %s", static_cast<unsigned long long>(thing),
			colonist == ecs::kInvalidEntity ? "shared" : (m_ctx.world->getComponent<ecs::Colonist>(colonist)->name + "'s").c_str()
		);
		return {};
	}

	app::DevResponse DevCommandHandler::devSpawn(const DevCall& cmd) {
		const auto reject = [this](const std::string& message) {
			return badRequest(refuse(message).message);
		};
		const std::string def = param(cmd, "def");
		const assets::AssetDefinition* definition = assets::AssetRegistry::Get().getDefinition(def);
		if (definition == nullptr) {
			return reject("spawn: unknown asset '" + def + "'");
		}
		// A figure is drawn only as a mover, which a spawned thing isn't.
		if (definition->figure != nullptr) {
			return reject("spawn: " + def + " is a person, which the colonist verb makes");
		}
		const bool	isAnimal = m_ctx.wildAnimals != nullptr && m_ctx.wildAnimals->isWild(def);
		const float scatter = std::strtof(param(cmd, "scatter", isAnimal ? "1" : "0").c_str(), nullptr);
		// A number that is finite as declared can still be past a float.
		if (!std::isfinite(scatter)) {
			return reject("spawn: scatter='" + param(cmd, "scatter") + "' is not a number of metres");
		}
		const long n = std::strtol(param(cmd, "n", "1").c_str(), nullptr, 10);
		if (isAnimal) {
			return devSpawnAnimals(cmd, def, n, scatter);
		}
		// Degrees clockwise, the front down the screen at 0, rounded to the turn quantum (rotatable-placed-items 3). Only a
		// parts item draws turned, so only a parts def takes one: another's collider would turn and its picture wouldn't.
		uint32_t turn = 0;
		if (hasParam(cmd, "turn")) {
			if (!PlacementSystem::isPartsDef(def)) {
				return reject("spawn: turn= is for a parts def, and " + def + " isn't one");
			}
			turn = assets::turnQuantaFromDegrees(std::strtod(param(cmd, "turn").c_str(), nullptr));
		}
		const DevPoint centre = pointParam(cmd, "at");
		if (!centre.point) {
			return reject("spawn: " + centre.error);
		}
		const world::WorldPoint at = *centre.point;
		if (const std::string refusal = spawnGroundRefusal(*m_ctx.placement, m_ctx.navigation, def, at, turn); !refusal.empty()) {
			return reject(refusal);
		}

		// The gate took the CENTER, but each scattered offset is its own point that can land in a
		// river. Snap every scattered position to the nearest clear ground (a position already clear
		// is kept), then skip one the gate refuses (furniture in a ford, say) or with no mesh anywhere
		// near it.
		std::vector<ecs::EntityID> spawned;
		for (long i = 0; i < n; ++i) {
			const cedar::Vec2 off = spreadOffset(i, n, scatter);
			const std::optional<world::WorldPoint> placed = m_ctx.navigation->nearestPathablePoint(at + glm::dvec2(off));
			if (!placed.has_value() || !spawnGroundRefusal(*m_ctx.placement, m_ctx.navigation, def, *placed, turn).empty()) {
				continue;
			}
			spawned.push_back(m_ctx.placement->setUp(def, *placed, turn));
		}
		const glm::vec2 atMeters(devMetersFromLanding(at));
		if (spawned.empty()) {
			return reject("spawn: none of the " + std::to_string(n) + " scattered spots near (" + std::to_string(atMeters.x) + ", " +
						  std::to_string(atMeters.y) + ") takes " + def);
		}
		LOG_INFO(Game, "[DevAPI] spawn: %zu/%ld x '%s' near (%.1f, %.1f)", spawned.size(), n, def.c_str(), atMeters.x, atMeters.y);
		m_ctx.ui->pushNotification("Dev", "Spawned " + std::to_string(spawned.size()) + " " + def, sitka::ToastSeverity::Info);
		std::string body = "{\"status\":\"ok\",\"verb\":\"spawn\",\"entities\":[";
		for (std::size_t i = 0; i < spawned.size(); ++i) {
			body += (i > 0 ? "," : "") + std::to_string(static_cast<unsigned long long>(spawned[i]));
		}
		return app::DevResponse{.body = body + "],\"point\":" + devPointJson(*centre.point) + "}"};
	}

	app::DevResponse DevCommandHandler::devSpawnAnimals(const DevCall& cmd, const std::string& creature, long count, float scatter) {
		const auto reject = [this](const std::string& message) {
			return badRequest(refuse(message).message);
		};
		const DevPoint centre = pointParam(cmd, "at");
		if (!centre.point) {
			return reject("spawn: " + centre.error);
		}
		const world::WorldPoint at = *centre.point;
		if (const std::string refusal = spawnGroundRefusal(*m_ctx.placement, m_ctx.navigation, creature, at, 0); !refusal.empty()) {
			return reject(refusal);
		}
		std::vector<ecs::EntityID> spawned;
		for (long i = 0; i < count; ++i) {
			const std::optional<world::WorldPoint> placed = m_ctx.navigation->nearestPathablePoint(at + glm::dvec2(spreadOffset(i, count, scatter)));
			if (!placed.has_value() || !spawnGroundRefusal(*m_ctx.placement, m_ctx.navigation, creature, *placed, 0).empty()) {
				continue;
			}
			const ecs::AnimalKey key = m_ctx.world->liveAnimals().nextLooseKey(placed->chunk());
			spawned.push_back(m_ctx.wildAnimals->spawn(*m_ctx.world, key, creature, *placed));
		}
		const glm::vec2 atMeters(devMetersFromLanding(at));
		if (spawned.empty()) {
			return reject("spawn: none of the " + std::to_string(count) + " spots near (" + std::to_string(atMeters.x) + ", " +
						  std::to_string(atMeters.y) + ") takes a " + creature);
		}
		LOG_INFO(Game, "[DevAPI] spawn: %zu/%ld x '%s' (animal) near (%.1f, %.1f)", spawned.size(), count, creature.c_str(), atMeters.x, atMeters.y);
		m_ctx.ui->pushNotification("Dev", "Spawned " + std::to_string(spawned.size()) + " " + creature, sitka::ToastSeverity::Info);
		std::string body = "{\"status\":\"ok\",\"verb\":\"spawn\",\"entities\":[";
		for (std::size_t i = 0; i < spawned.size(); ++i) {
			body += (i > 0 ? "," : "") + std::to_string(static_cast<unsigned long long>(spawned[i]));
		}
		return app::DevResponse{.body = body + "],\"point\":" + devPointJson(at) + "}"};
	}

	DevRefusal DevCommandHandler::devColonist(const DevCall& cmd) {
		const DevPoint point = pointParam(cmd, "at");
		if (!point.point) {
			return refuse("colonist: " + point.error);
		}
		const world::WorldPoint at = *point.point;
		if (const std::string refusal = moverGroundRefusal(m_ctx.navigation, at); !refusal.empty()) {
			return refuse("colonist: " + refusal);
		}
		const long			   n = std::strtol(param(cmd, "n", "1").c_str(), nullptr, 10);
		const std::string	   baseName = param(cmd, "name", "Dev");

		// The body he is given in place of what his roll gave: any of a body's numbers, each inside what a roll can
		// give, skin and hairColor as indices into the figure's palettes, and hairStyle and beard by name.
		const assets::AssetDefinition* human = assets::AssetRegistry::Get().getDefinition(std::string(ecs::kHumanDefinition));
		const assets::BodyDef*		   rules = human != nullptr && human->figure != nullptr ? &human->figure->body : nullptr;
		std::vector<std::pair<float ecs::Body::*, float>>	  numbers;
		std::vector<std::pair<uint8_t ecs::Body::*, uint8_t>> picks;
		for (const ecs::BodyField& field : ecs::kBodyFields) {
			const std::string name(field.id);
			if (!hasParam(cmd, name)) {
				continue;
			}
			if (rules == nullptr) {
				return refuse("colonist: the human is no figure, so it takes no " + name);
			}
			const float		  least = rules->ranges.least(rules->ranges.*field.range);
			const float		  most = rules->ranges.most(rules->ranges.*field.range);
			const std::string text = param(cmd, name);
			const float		  value = std::strtof(text.c_str(), nullptr);
			// A range's end as it is written is inside it, whatever the last bit of the float it reads as.
			constexpr float kEndSlack = 1e-4F;
			if (value < least - kEndSlack || value > most + kEndSlack) {
				std::ostringstream limits;
				limits << least << " to " << most;
				return refuse("colonist: " + name + " '" + text + "' is not a number from " + limits.str());
			}
			numbers.emplace_back(field.value, std::clamp(value, least, most));
		}
		const std::pair<const char*, uint8_t ecs::Body::*> palettes[] = {{"skin", &ecs::Body::skin}, {"hairColor", &ecs::Body::hairColor}};
		for (const auto& [name, member] : palettes) {
			if (!hasParam(cmd, name)) {
				continue;
			}
			if (rules == nullptr) {
				return refuse(std::string("colonist: the human is no figure, so it takes no ") + name);
			}
			const size_t count = member == &ecs::Body::skin ? rules->skins.size() : rules->hairColors.size();
			const size_t index = std::strtoul(param(cmd, name).c_str(), nullptr, 10);
			if (index >= count) {
				return refuse(std::string("colonist: ") + name + " '" + param(cmd, name) + "' is not a whole number from 0 to " + std::to_string(count - 1));
			}
			picks.emplace_back(member, static_cast<uint8_t>(index));
		}

		std::optional<std::string> hairStyle;
		if (hasParam(cmd, "hairStyle")) {
			const std::string name = param(cmd, "hairStyle");
			if (human == nullptr || human->figure == nullptr) {
				return refuse("colonist: the human is no figure, so it takes no hairStyle");
			}
			const std::vector<assets::HairStyleDef>& styles = human->figure->hair.styles;
			const auto								 style = std::ranges::find(styles, name, &assets::HairStyleDef::name);
			if (style == styles.end()) {
				std::string known;
				for (const assets::HairStyleDef& each : styles) {
					known += (known.empty() ? "" : ", ") + each.name;
				}
				return refuse("colonist: hairStyle '" + name + "' is not one of " + known);
			}
			hairStyle = name;
		}
		std::optional<assets::Beard> beard;
		if (hasParam(cmd, "beard")) {
			const std::string name = param(cmd, "beard");
			if (rules == nullptr) {
				return refuse("colonist: the human is no figure, so it takes no beard");
			}
			const auto named = std::ranges::find(assets::kBeardNames, std::string_view(name));
			if (named == assets::kBeardNames.end()) {
				return refuse("colonist: beard '" + name + "' is not one of none, stubble, full");
			}
			beard = static_cast<assets::Beard>(named - assets::kBeardNames.begin());
		}
		// The way he faces, as a figure's turn: degrees clockwise on the screen from facing the viewer.
		std::optional<float> turn;
		if (hasParam(cmd, "turn")) {
			turn = static_cast<float>(std::fmod(std::strtod(param(cmd, "turn").c_str(), nullptr), 360.0));
		}

		std::vector<Arrival> arrivals;
		for (long i = 0; i < n; ++i) {
			arrivals.push_back({.point = at + glm::dvec2(spreadOffset(i, n, n > 1 ? 1.0F : 0.0F)), .name = n == 1 ? baseName : baseName + std::to_string(i + 1)});
		}
		std::string entities;
		for (const ecs::EntityID spawned : m_ctx.spawnColonists(arrivals)) {
			if (auto* body = m_ctx.world->getComponent<ecs::Body>(spawned)) {
				for (const auto& [member, value] : numbers) {
					body->*member = value;
				}
				for (const auto& [member, value] : picks) {
					body->*member = value;
				}
				if (hairStyle.has_value()) {
					body->hairStyle = *hairStyle;
				}
				if (beard.has_value()) {
					body->beard = *beard;
				}
			}
			if (turn.has_value()) {
				if (auto* rotation = m_ctx.world->getComponent<ecs::Rotation>(spawned)) {
					rotation->radians = glm::radians(*turn + 90.0F);
				}
			}
			entities += (entities.empty() ? "" : ",") + std::to_string(static_cast<unsigned long long>(spawned));
		}
		const glm::vec2 atMeters(devMetersFromLanding(at));
		LOG_INFO(Game, "[DevAPI] colonist: spawned %ld at (%.1f, %.1f)", n, atMeters.x, atMeters.y);
		m_ctx.ui->pushNotification("Dev", "Spawned " + std::to_string(n) + " colonist(s)", sitka::ToastSeverity::Info);
		return {.okFields = ",\"entities\":[" + entities + "],\"point\":" + devPointJson(*point.point)};
	}

	DevRefusal DevCommandHandler::refuse(const std::string& message) {
		if (!message.empty()) {
			LOG_WARNING(Game, "[DevAPI] %s, refused", message.c_str());
			m_ctx.ui->pushNotification("Dev", "Refused: " + message, sitka::ToastSeverity::Warning);
		}
		return {message};
	}

	ecs::EntityID DevCommandHandler::nearestColonist(world::WorldPoint at) {
		ecs::EntityID best = ecs::kInvalidEntity;
		double		  bestDistance = 0.0;
		for (auto [entity, member, location] : m_ctx.world->view<ecs::ColonyMember, ecs::Location>()) {
			const double distance = world::distanceMeters(at, location.point);
			if (best == ecs::kInvalidEntity || distance < bestDistance) {
				best = entity;
				bestDistance = distance;
			}
		}
		return best;
	}

	ecs::Inventory* DevCommandHandler::nearestColonistInventory(world::WorldPoint at) {
		const ecs::EntityID id = nearestColonist(at);
		return id == ecs::kInvalidEntity ? nullptr : m_ctx.world->getComponent<ecs::Inventory>(id);
	}

	const assets::AssetDefinition* DevCommandHandler::storageDefinition(ecs::EntityID storage) const {
		const auto* appearance = m_ctx.world->getComponent<ecs::Appearance>(storage);
		return appearance != nullptr ? assets::AssetRegistry::Get().getDefinition(appearance->defName) : nullptr;
	}

	ecs::EntityID DevCommandHandler::nearestStorageEntity(world::WorldPoint at) {
		ecs::EntityID best = ecs::kInvalidEntity;
		double		  bestDistance = 0.0;
		for (auto [entity, storage, location] : m_ctx.world->view<ecs::StorageConfiguration, ecs::Location>()) {
			const double distance = world::distanceMeters(at, location.point);
			if (best == ecs::kInvalidEntity || distance < bestDistance) {
				best = entity;
				bestDistance = distance;
			}
		}
		return best;
	}

	ecs::EntityID DevCommandHandler::parseEntity(const std::string& spec) {
		return static_cast<ecs::EntityID>(std::strtoull(spec.c_str(), nullptr, 10));
	}

	std::optional<std::size_t> DevCommandHandler::parseNeed(const ecs::NeedsComponent& needs, const std::string& name) {
		// An id is unique in a list and a label need not be, so an id is matched before any label.
		for (std::size_t slot = 0; slot < needs.all().size(); ++slot) {
			if (equalsIgnoreCase(name, needs.nameOf(slot).c_str())) {
				return slot;
			}
		}
		for (std::size_t slot = 0; slot < needs.all().size(); ++slot) {
			if (equalsIgnoreCase(name, needs.labelOf(slot).c_str())) {
				return slot;
			}
		}
		return std::nullopt;
	}

	bool DevCommandHandler::equalsIgnoreCase(const std::string& a, const char* b) {
		size_t i = 0;
		for (; i < a.size() && b[i] != '\0'; ++i) {
			if (std::tolower(static_cast<unsigned char>(a[i])) != std::tolower(static_cast<unsigned char>(b[i]))) {
				return false;
			}
		}
		return i == a.size() && b[i] == '\0';
	}

	std::optional<double> DevCommandHandler::parseClock(const std::string& spec) {
		const auto colon = spec.find(':');
		if (colon == std::string::npos) {
			return std::nullopt;
		}
		char*	   hoursEnd = nullptr;
		char*	   minutesEnd = nullptr;
		const long hours = std::strtol(spec.c_str(), &hoursEnd, 10);
		const long minutes = std::strtol(spec.c_str() + colon + 1, &minutesEnd, 10);
		if (hoursEnd != spec.c_str() + colon || colon == 0 || minutesEnd != spec.c_str() + spec.size() || colon + 1 == spec.size() ||
			hours < 0 || minutes < 0 || minutes > 59) {
			return std::nullopt;
		}
		return (static_cast<double>(hours) * ecs::kSimulationSecondsPerGameHour) +
			   (static_cast<double>(minutes) * ecs::kSimulationSecondsPerGameMinute);
	}

	std::optional<double> DevCommandHandler::parseDuration(const std::string& spec, double solarDaySeconds) {
		char*		 end = nullptr;
		const double amount = std::strtod(spec.c_str(), &end);
		if (end == spec.c_str() || !std::isfinite(amount) || amount < 0.0) {
			return std::nullopt;
		}
		const std::string_view unit(end);
		double				   unitSeconds = 0.0;
		if (unit.empty() || unit == "m" || unit == "M") {
			unitSeconds = ecs::kSimulationSecondsPerGameMinute;
		} else if (unit == "h" || unit == "H") {
			unitSeconds = ecs::kSimulationSecondsPerGameHour;
		} else if (unit == "d" || unit == "D") {
			unitSeconds = solarDaySeconds;
		} else {
			return std::nullopt;
		}
		// Far past any test, and near enough that the clock still counts seconds. An endless day fails it too.
		constexpr double kMostSkipSeconds = DevParam::kMostWhole * ecs::kSimulationSecondsPerGameDay;
		const double	 seconds = amount * unitSeconds;
		if (!(seconds <= kMostSkipSeconds)) {
			return std::nullopt;
		}
		return seconds;
	}

	DevRefusal DevCommandHandler::devNeed(const DevCall& cmd) {
		const ecs::EntityID id = parseEntity(param(cmd, "colonist"));
		auto*				needs = m_ctx.world->getComponent<ecs::NeedsComponent>(id);
		if (needs == nullptr) {
			return refuse("need: no colonist #" + param(cmd, "colonist"));
		}
		const std::optional<std::size_t> slot = parseNeed(*needs, param(cmd, "need"));
		if (!slot) {
			std::string known;
			for (std::size_t each = 0; each < needs->all().size(); ++each) {
				known += (known.empty() ? "" : ", ") + needs->nameOf(each);
			}
			return refuse("need: #" + param(cmd, "colonist") + " has no need '" + param(cmd, "need") + "' (" + known + ")");
		}
		const float value = std::strtof(param(cmd, "value", "100").c_str(), nullptr);
		needs->at(*slot).value = value;
		const std::string& label = needs->labelOf(*slot);
		LOG_INFO(Game, "[DevAPI] need: %s=%.1f on #%llu", label.c_str(), static_cast<double>(value), static_cast<unsigned long long>(id));
		m_ctx.ui->pushNotification("Dev", label + " set", sitka::ToastSeverity::Info);
		return {};
	}

	DevRefusal DevCommandHandler::devAttribute(const DevCall& cmd) {
		const ecs::EntityID id = parseEntity(param(cmd, "colonist"));
		auto*				attributes = m_ctx.world->getComponent<ecs::Attributes>(id);
		if (attributes == nullptr) {
			return refuse("attribute: no colonist #" + param(cmd, "colonist"));
		}
		const std::string name = param(cmd, "attribute");
		const auto field = std::ranges::find_if(ecs::kAttributeFields, [&name](const ecs::AttributeField& candidate) {
			return candidate.id == name;
		});
		if (field == ecs::kAttributeFields.end()) {
			return refuse("attribute: no attribute '" + name + "'");
		}
		const float value = std::strtof(param(cmd, "value").c_str(), nullptr);
		attributes->*(field->value) = value;
		LOG_INFO(Game, "[DevAPI] attribute: %s=%.1f on #%llu", name.c_str(), static_cast<double>(value), static_cast<unsigned long long>(id));
		m_ctx.ui->pushNotification("Dev", std::string(field->id) + " set", sitka::ToastSeverity::Info);
		return {};
	}

	DevRefusal DevCommandHandler::devWear(const DevCall& cmd) {
		const ecs::EntityID id = parseEntity(param(cmd, "colonist"));
		if (m_ctx.world->getComponent<ecs::Colonist>(id) == nullptr) {
			return refuse("wear: no colonist #" + param(cmd, "colonist"));
		}
		if (int(hasParam(cmd, "outfit")) + int(hasParam(cmd, "item")) + int(hasParam(cmd, "garment")) != 1) {
			return refuse("wear: takes outfit=, item=, or garment=, one of them");
		}
		if (hasParam(cmd, "madeOf") && !hasParam(cmd, "garment")) {
			return refuse("wear: madeOf= is for garment=");
		}
		if (hasParam(cmd, "garment")) {
			const std::string garment = param(cmd, "garment");
			if (const std::string refusal = wearNewGarment(*m_ctx.world, id, garment, param(cmd, "madeOf")); !refusal.empty()) {
				return refuse("wear: " + refusal);
			}
			LOG_INFO(Game, "[DevAPI] wear: a new %s on #%llu", garment.c_str(), static_cast<unsigned long long>(id));
			m_ctx.ui->pushNotification("Dev", garment + " put on", sitka::ToastSeverity::Info);
			return {};
		}
		if (hasParam(cmd, "item")) {
			if (const std::string refusal = wearGarmentItem(*m_ctx.world, id, parseEntity(param(cmd, "item"))); !refusal.empty()) {
				return refuse("wear: " + refusal);
			}
			LOG_INFO(Game, "[DevAPI] wear: item #%s on #%llu", param(cmd, "item").c_str(), static_cast<unsigned long long>(id));
			m_ctx.ui->pushNotification("Dev", "Garment put on", sitka::ToastSeverity::Info);
			return {};
		}
		const assets::AssetRegistry&   registry = assets::AssetRegistry::Get();
		const assets::AssetDefinition* human = registry.getDefinition(std::string(ecs::kHumanDefinition));
		if (human == nullptr || human->figure == nullptr) {
			return refuse("wear: the human is no figure, so it wears no outfit");
		}
		const std::string		 name = param(cmd, "outfit");
		const assets::OutfitDef* outfit = human->figure->outfit(name);
		if (outfit == nullptr) {
			std::string known;
			for (const assets::OutfitDef& candidate : human->figure->outfits) {
				known += (known.empty() ? "" : ", ") + candidate.name;
			}
			return refuse("wear: no outfit '" + name + "' (" + known + ")");
		}
		for (const ecs::EntityID garment : ecs::wornItems(*m_ctx.world->getComponent<ecs::Inventory>(id))) {
			ecs::spend(*m_ctx.world, ecs::takeOff(*m_ctx.world, id, garment));
		}
		ecs::dressIn(*m_ctx.world, id, ecs::wornOutfit(*outfit, registry));
		LOG_INFO(Game, "[DevAPI] wear: %s on #%llu", name.c_str(), static_cast<unsigned long long>(id));
		m_ctx.ui->pushNotification("Dev", name + " outfit put on", sitka::ToastSeverity::Info);
		return {};
	}

	DevRefusal DevCommandHandler::devDress(const DevCall& cmd) {
		const ecs::EntityID id = parseEntity(param(cmd, "colonist"));
		if (m_ctx.world->getComponent<ecs::Colonist>(id) == nullptr) {
			return refuse("dress: no colonist #" + param(cmd, "colonist"));
		}
		const auto listed = [&cmd](const char* name) {
			std::vector<std::string> entries;
			std::istringstream		 list(param(cmd, name));
			for (std::string entry; std::getline(list, entry, ',');) {
				entries.push_back(entry);
			}
			return entries;
		};
		const std::vector<std::string> wear = listed("wear");
		const std::vector<std::string> reasons = listed("for");
		if (reasons.size() > wear.size()) {
			return refuse("dress: for= names more conditions than wear= names garments");
		}
		std::vector<ecs::ClothesStep> steps;
		for (const std::string& item : listed("off")) {
			steps.push_back({.kind = ecs::ClothesStep::Kind::TakeOff, .item = parseEntity(item), .putOnFor = {}});
		}
		for (std::size_t index = 0; index < wear.size(); ++index) {
			steps.push_back({
				.kind = ecs::ClothesStep::Kind::PutOn,
				.item = parseEntity(wear[index]),
				.putOnFor = {.definition = index < reasons.size() ? reasons[index] : std::string{}},
			});
		}
		const std::vector<ecs::EntityID> refused = ecs::changeClothes(*m_ctx.world, id, steps);
		if (!refused.empty()) {
			std::string items;
			for (const ecs::EntityID item : refused) {
				items += (items.empty() ? "#" : ", #") + std::to_string(static_cast<unsigned long long>(item));
			}
			return refuse("dress: " + items + " is no garment, somebody else's, on another colonist, or somewhere they have never seen; the rest stands");
		}
		LOG_INFO(Game, "[DevAPI] dress: %zu garments for #%llu", steps.size(), static_cast<unsigned long long>(id));
		m_ctx.ui->pushNotification("Dev", "Told to change clothes", sitka::ToastSeverity::Info);
		return {};
	}

	DevRefusal DevCommandHandler::devOutfit(const DevCall& cmd) {
		// A flag may say no.
		return refuse(outfitCommand(*m_ctx.world, [&](const char* name) {
			return std::string_view(name) == "delete" && !devFlag(param(cmd, "delete")) ? std::string{} : param(cmd, name);
		}));
	}

	DevRefusal DevCommandHandler::devCondition(const DevCall& cmd) {
		if (m_ctx.entries == nullptr) {
			return refuse("condition: no work table");
		}
		return refuse(conditionCommand(*m_ctx.world, *m_ctx.entries, [&](const char* name) { return param(cmd, name); }));
	}

	DevRefusal DevCommandHandler::devClothing(const DevCall& cmd) {
		return refuse(clothingCommand(*m_ctx.world, [&](const char* name) { return param(cmd, name); }));
	}

	DevRefusal DevCommandHandler::devStow(const DevCall& cmd) {
		if (const std::string refusal = stowGarmentItem(*m_ctx.world, parseEntity(param(cmd, "item")), parseEntity(param(cmd, "in")));
			!refusal.empty()) {
			return refuse("stow: " + refusal);
		}
		LOG_INFO(Game, "[DevAPI] stow: item #%s in #%s", param(cmd, "item").c_str(), param(cmd, "in").c_str());
		m_ctx.ui->pushNotification("Dev", "Garment put away", sitka::ToastSeverity::Info);
		return {};
	}

	DevRefusal DevCommandHandler::devMood(const DevCall& cmd) {
		const ecs::EntityID id = parseEntity(param(cmd, "colonist"));
		auto*				mood = m_ctx.world->getComponent<ecs::Mood>(id);
		if (mood == nullptr) {
			return refuse("mood: no colonist with a mood #" + param(cmd, "colonist"));
		}
		const float value = std::strtof(param(cmd, "value").c_str(), nullptr);
		mood->value = value;
		LOG_INFO(Game, "[DevAPI] mood: %.1f on #%llu", static_cast<double>(value), static_cast<unsigned long long>(id));
		m_ctx.ui->pushNotification("Dev", "Mood set", sitka::ToastSeverity::Info);
		return {};
	}

	DevRefusal DevCommandHandler::devPosture(const DevCall& cmd) {
		const ecs::EntityID id = parseEntity(param(cmd, "colonist"));
		// PostureSystem gives every creature with a mood its Posture at its first tick.
		auto* posture = m_ctx.world->getComponent<ecs::Colonist>(id) != nullptr ? m_ctx.world->getComponent<ecs::Posture>(id) : nullptr;
		if (posture == nullptr) {
			return refuse("posture: no colonist with a posture #" + param(cmd, "colonist"));
		}
		const assets::AssetDefinition* human = assets::AssetRegistry::Get().getDefinition(std::string(ecs::kHumanDefinition));
		if (human == nullptr || human->figure == nullptr) {
			return refuse("posture: the human is no figure, so it holds no posture");
		}
		const std::string name = param(cmd, "posture");
		if (name == "mood") {
			posture->forced.reset();
		} else if (human->figure->posture(name) != nullptr) {
			posture->forced = name;
		} else {
			std::string known = "mood";
			for (const assets::PostureDef& candidate : human->figure->postures) {
				known += ", " + candidate.name;
			}
			return refuse("posture: no posture '" + name + "' (" + known + ")");
		}
		LOG_INFO(Game, "[DevAPI] posture: %s on #%llu", name.c_str(), static_cast<unsigned long long>(id));
		m_ctx.ui->pushNotification("Dev", "Posture set", sitka::ToastSeverity::Info);
		return {};
	}

	DevRefusal DevCommandHandler::devTime(const DevCall& cmd) {
		auto& timeSystem = m_ctx.world->getSystem<ecs::TimeSystem>();
		if (!hasParam(cmd, "speed") && !hasParam(cmd, "set") && !hasParam(cmd, "skip")) {
			return refuse("time: give speed=0..3, set=HH:MM or skip=<n>[m|h|d]");
		}
		// Each is read, and what can be refused refused, before any of them changes the clock.
		std::optional<double> skip;
		if (hasParam(cmd, "skip")) {
			skip = parseDuration(param(cmd, "skip"), timeSystem.solarDaySeconds());
			if (!skip) {
				return refuse("time: skip '" + param(cmd, "skip") + "' is not a number of minutes, hours (h) or solar days (d), a million 24 hour days at most");
			}
		}
		if (hasParam(cmd, "set")) {
			const std::optional<double> clock = parseClock(param(cmd, "set"));
			if (!clock) {
				return refuse("time: set '" + param(cmd, "set") + "' is not HH:MM");
			}
			if (!std::isfinite(timeSystem.solarDaySeconds())) {
				return refuse("time: the sun stands still on this planet, so the clock has no next " + param(cmd, "set"));
			}
			if (!timeSystem.advanceToClock(*clock)) {
				return refuse("time: set '" + param(cmd, "set") + "' is past the end of the solar day");
			}
		}
		if (skip) {
			timeSystem.skipTime(*skip);
		}
		if (hasParam(cmd, "speed")) {
			timeSystem.setSpeed(static_cast<ecs::GameSpeed>(std::strtol(param(cmd, "speed").c_str(), nullptr, 10)));
		}
		const ecs::ClockTime clock = timeSystem.clockTime();
		LOG_INFO(Game, "[DevAPI] time: day %d, %02d:%02d, speed %d", clock.day, clock.minuteOfDay / 60, clock.minuteOfDay % 60, static_cast<int>(timeSystem.speed()));
		m_ctx.ui->pushNotification("Dev", "Time updated", sitka::ToastSeverity::Info);
		return {};
	}

	DevRefusal DevCommandHandler::devTeleport(const DevCall& cmd) {
		const ecs::EntityID id = parseEntity(param(cmd, "colonist"));
		if (!m_ctx.world->isAlive(id) || m_ctx.world->getComponent<ecs::Location>(id) == nullptr) {
			return refuse("teleport: no entity #" + std::to_string(id));
		}
		const DevPoint destination = pointParam(cmd, "to");
		if (!destination.point) {
			return refuse("teleport: " + destination.error);
		}
		if (const std::string refusal = moverGroundRefusal(m_ctx.navigation, *destination.point); !refusal.empty()) {
			return refuse("teleport: " + refusal);
		}
		// A colonist drops his task, its route and claims, and his action, the way he does when the
		// player takes him over: a task left Moving with no target holds him where he lands. One the
		// player controls stays controlled; any other is released, and decides afresh. One in an episode
		// cannot be taken over, so he is not moved either.
		if (m_ctx.world->getComponent<ecs::Task>(id) != nullptr) {
			auto&	   decisions = m_ctx.world->getSystem<ecs::AIDecisionSystem>();
			const bool controlled = m_ctx.world->getComponent<ecs::PlayerControlled>(id) != nullptr;
			if (decisions.enterControl(id) == ecs::AIDecisionSystem::OrderRefusal::InEpisode) {
				return refuse("teleport: #" + std::to_string(id) + " is in an episode");
			}
			if (!controlled) {
				decisions.releaseControl(id);
			}
		}
		ecs::setPosition(*m_ctx.world, id, *destination.point);
		if (m_ctx.world->hasComponent<ecs::StorageConfiguration>(id)) {
			ecs::storageChanged(*m_ctx.world);
		}
		if (auto* target = m_ctx.world->getComponent<ecs::MovementTarget>(id)) {
			target->active = false;
		}
		const glm::vec2 to(devMetersFromLanding(*destination.point));
		LOG_INFO(Game, "[DevAPI] teleport: #%llu -> (%.1f, %.1f)", static_cast<unsigned long long>(id), to.x, to.y);
		m_ctx.ui->pushNotification("Dev", "Teleported", sitka::ToastSeverity::Info);
		return {.okFields = ",\"point\":" + devPointJson(*destination.point)};
	}

	DevRefusal DevCommandHandler::devSelect(const DevCall& cmd) {
		if (int{hasParam(cmd, "colonist")} + int{hasParam(cmd, "at")} + int{hasParam(cmd, "entity")} != 1) {
			return refuse("select: give one of colonist=<id>, at=x,y, or entity=<id>");
		}
		if (hasParam(cmd, "entity")) {
			const ecs::EntityID					 entity = parseEntity(param(cmd, "entity"));
			if (!m_ctx.world->isAlive(entity)) {
				return refuse("select: no entity #" + param(cmd, "entity"));
			}
			const std::optional<world_sim::Selection> selection = entitySelection(*m_ctx.world, entity);
			if (!selection) {
				return refuse("select: #" + param(cmd, "entity") + " is no entity with a panel (a construction record is clicked)");
			}
			m_ctx.selection->setSelection(*selection);
			LOG_INFO(Game, "[DevAPI] select: entity #%llu", static_cast<unsigned long long>(entity));
			return {.okFields = ",\"entity\":" + std::to_string(static_cast<unsigned long long>(entity))};
		}
		ecs::EntityID id = ecs::kInvalidEntity;
		if (hasParam(cmd, "colonist")) {
			id = parseEntity(param(cmd, "colonist"));
		} else {
			const DevPoint point = pointParam(cmd, "at");
			if (!point.point) {
				return refuse("select: " + point.error);
			}
			id = nearestColonist(*point.point);
		}
		if (id == ecs::kInvalidEntity || !m_ctx.world->isAlive(id)) {
			return refuse("select: no colonist to select");
		}
		if (!ecs::isColonyMember(*m_ctx.world, id)) {
			return refuse("select: #" + std::to_string(static_cast<unsigned long long>(id)) + " is no colony member");
		}
		m_ctx.selection->selectColonist(id);
		LOG_INFO(Game, "[DevAPI] select: colonist #%llu", static_cast<unsigned long long>(id));
		return {.okFields = ",\"colonist\":" + std::to_string(static_cast<unsigned long long>(id))};
	}

	DevRefusal DevCommandHandler::devPlace(const DevCall& cmd) {
		const std::string def = param(cmd, "def");
		if (assets::AssetRegistry::Get().getDefinition(def) == nullptr) {
			return refuse("place: unknown asset '" + def + "'");
		}
		if (!PlacementSystem::isPartsDef(def)) {
			return refuse("place: '" + def + "' is not a parts def, so it can't be placed");
		}
		// One tool owns world input, as when the Production menu picks an item.
		if (m_ctx.drawing != nullptr) {
			m_ctx.drawing->deactivate();
		}
		m_ctx.placement->selectBuildItem(def);
		LOG_INFO(Game, "[DevAPI] place: '%s'", def.c_str());
		return {};
	}

	DevRefusal DevCommandHandler::devViewConfig(const DevCall& /*cmd*/) {
		const ViewConfigAnswer answer = reloadViewConfigs(cedar::findResourceString("assets/config"));
		if (!answer.refusal.empty()) {
			return refuse(answer.refusal);
		}
		return {.okFields = answer.fields};
	}

	DevRefusal DevCommandHandler::devWallView(const DevCall& cmd) {
		const WallViewAnswer answer = parseWallViewCommand(param(cmd, "view"));
		if (!answer.look.has_value()) {
			return refuse(answer.refusal);
		}
		m_ctx.setWallLook(*answer.look);
		LOG_INFO(Game, "[DevAPI] wall-view: %s", worldview::wallViewName(*answer.look));
		return {.okFields = answer.fields};
	}

	DevRefusal DevCommandHandler::devPackage(const DevCall& cmd) {
		const std::string def = param(cmd, "def");
		if (!PlacementSystem::isPartsDef(def)) {
			return refuse("package: '" + def + "' is not a parts def");
		}
		const DevPoint crateSpot = pointParam(cmd, "at");
		if (!crateSpot.point) {
			return refuse("package: " + crateSpot.error);
		}
		std::optional<world::WorldPoint> targetSpot;
		if (hasParam(cmd, "target")) {
			const DevPoint target = pointParam(cmd, "target");
			if (!target.point) {
				return refuse("package: " + target.error);
			}
			targetSpot = *target.point;
		}
		if (!targetSpot.has_value() && hasParam(cmd, "turn")) {
			return refuse("package: turn= is the target's turn, and there is no target=; a crate waiting to be placed is turned as it is placed");
		}
		const world::WorldPoint at = *crateSpot.point;
		const uint32_t		   turn = assets::turnQuantaFromDegrees(std::strtod(param(cmd, "turn", "0").c_str(), nullptr));
		if (const std::string refusal = putDownRefusal(m_ctx.navigation, at); !refusal.empty()) {
			return refuse("package: the crate at " + refusal);
		}
		// The target is held to the rules a target the player picks is, but for the explored rule, as for any dev verb.
		if (targetSpot.has_value()) {
			if (const std::optional<PlacementSystem::Refusal> refusal =
					m_ctx.placement->refusedAt(def, *targetSpot, turn, ecs::kInvalidEntity, PlacementSystem::PlacementRules::Dev)) {
				return refuse("package: the target is refused: " + refusal->label());
			}
		}
		const ecs::EntityID crate = m_ctx.placement->spawnEntity(def, at, 0);
		const glm::vec2 atMeters(devMetersFromLanding(at));
		if (targetSpot.has_value()) {
			ecs::package(*m_ctx.world, crate, ecs::Packaged{.targetPosition = targetSpot, .targetRotation = assets::turnRadiansFromQuanta(turn)});
			const glm::vec2 targetLanding(devMetersFromLanding(*targetSpot));
			LOG_INFO(Game, "[DevAPI] package: '%s' at (%.1f, %.1f), target (%.1f, %.1f)", def.c_str(), atMeters.x, atMeters.y, targetLanding.x, targetLanding.y);
		} else {
			ecs::package(*m_ctx.world, crate, ecs::Packaged{});
			LOG_INFO(Game, "[DevAPI] package: '%s' at (%.1f, %.1f), waiting to be placed", def.c_str(), atMeters.x, atMeters.y);
		}
		return {.okFields = ",\"entity\":" + std::to_string(static_cast<unsigned long long>(crate))};
	}

	void DevCommandHandler::serializePlacement(std::ostringstream& out) {
		const PlacementSystem& placement = *m_ctx.placement;
		out << "{\"state\":\"" << (placement.state() == PlacementState::Placing ? "placing" : "none") << "\"";
		if (placement.state() == PlacementState::Placing) {
			const world::WorldPoint ghost = placement.ghostPosition();
			out << ",\"def\":\"" << jsonEscape(placement.selectedDefName()) << "\"";
			if (ghost.isSomewhere()) {
				const glm::vec2 ghostLanding(devMetersFromLanding(ghost));
				out << ",\"x\":" << ghostLanding.x << ",\"y\":" << ghostLanding.y << ",\"point\":" << devPointJson(ghost);
			}
			out << ",\"turnDegrees\":" << degreesOfQuanta(placement.ghostTurnQuanta()) << ",\"valid\":" << (placement.ghostValid() ? "true" : "false");
			if (const std::string reason = placement.ghostRefusalLabel(); !reason.empty()) {
				out << ",\"reason\":\"" << jsonEscape(reason) << "\"";
			}
		}
		out << ",\"items\":[";
		bool first = true;
		for (auto [entity, location, rotation, appearance] : m_ctx.world->view<ecs::Location, ecs::Rotation, ecs::Appearance>()) {
			const glm::vec2 position(devMetersFromLanding(location.point));
			if (!PlacementSystem::isPartsDef(appearance.defName)) {
				continue;
			}
			out << (first ? "" : ",") << "{\"id\":" << static_cast<unsigned long long>(entity) << ",\"def\":\"" << jsonEscape(appearance.defName)
				<< "\",\"x\":" << position.x << ",\"y\":" << position.y << pointField(entity)
				<< ",\"turnDegrees\":" << degreesOfQuanta(assets::turnQuantaFromRadians(rotation.radians)) << useFields(*m_ctx.world, entity);
			if (ecs::isBed(*m_ctx.world, entity)) {
				const ecs::EntityID owner = ecs::ownerOf(*m_ctx.world, entity);
				out << ",\"owner\":" << (owner != ecs::kInvalidEntity ? std::to_string(static_cast<unsigned long long>(owner)) : "null")
					<< ",\"communal\":" << (ecs::isCommunal(*m_ctx.world, entity) ? "true" : "false");
			}
			const ecs::PlacedItemSystem*	   items = m_ctx.world->tryGetSystem<ecs::PlacedItemSystem>();
			const ecs::PlacedItemIndex::Entry* entry = items != nullptr ? items->items().find(entity) : nullptr;
			if (entry != nullptr && !entry->pending) {
				out << "," << useAreaFields(*entry);
			}
			out << "}";
			first = false;
		}
		out << "]}";
	}

	DevRefusal DevCommandHandler::devKill(const DevCall& cmd) {
		const ecs::EntityID id = parseEntity(param(cmd, "colonist"));
		if (const std::string refusal = killRefusal(*m_ctx.world, id); !refusal.empty()) {
			return refuse("kill: " + refusal);
		}
		if (selectionNames(m_ctx.selection->current(), id)) {
			m_ctx.selection->clearSelection();
		}
		std::string removed = "Entity";
		if (const auto* colonist = m_ctx.world->getComponent<ecs::Colonist>(id)) {
			removed = colonist->name;
		} else if (const auto* appearance = m_ctx.world->getComponent<ecs::Appearance>(id)) {
			removed = assets::AssetRegistry::Get().labelOf(appearance->defName);
		}
		ecs::destroyWorldEntity(*m_ctx.world, id);
		LOG_INFO(Game, "[DevAPI] kill: removed #%llu", static_cast<unsigned long long>(id));
		m_ctx.ui->pushNotification("Dev", removed + " removed", sitka::ToastSeverity::Info);
		return {};
	}

	DevRefusal DevCommandHandler::devWorkPriority(const DevCall& cmd) {
		if (m_ctx.entries == nullptr) {
			return refuse("work-priority: no work table");
		}
		const std::string refusal =
			setWorkPriorityNamed(*m_ctx.world, *m_ctx.entries, param(cmd, "colonist"), param(cmd, "row"), param(cmd, "set"));
		if (!refusal.empty()) {
			return refuse(refusal);
		}
		LOG_INFO(
			Game, "[DevAPI] work-priority: %s of %s is %s", param(cmd, "row").c_str(), param(cmd, "colonist").c_str(), param(cmd, "set").c_str()
		);
		return {};
	}

	DevRefusal DevCommandHandler::devLeaveColony(const DevCall& cmd) {
		const ecs::EntityID id = parseEntity(param(cmd, "colonist"));
		if (!m_ctx.world->isAlive(id) || !ecs::isColonyMember(*m_ctx.world, id)) {
			return refuse("leave-colony: #" + param(cmd, "colonist") + " is no colony member");
		}
		ecs::leaveColony(*m_ctx.world, id);
		LOG_INFO(Game, "[DevAPI] leave-colony: #%llu", static_cast<unsigned long long>(id));
		m_ctx.ui->pushNotification("Dev", "Left the colony", sitka::ToastSeverity::Info);
		return {};
	}

	DevRefusal DevCommandHandler::devEpisode(const DevCall& cmd) {
		const std::string	behavior = param(cmd, "behavior");
		const ecs::EntityID colonist = parseEntity(param(cmd, "colonist"));
		std::optional<ecs::EntityID> target;
		if (hasParam(cmd, "target")) {
			target = parseEntity(param(cmd, "target"));
		}
		const std::string who = "episode: #" + param(cmd, "colonist");
		switch (m_ctx.world->getSystem<ecs::AIDecisionSystem>().startEpisode(colonist, behavior, target)) {
			case ecs::AIDecisionSystem::EpisodeRefusal::None:
				break;
			case ecs::AIDecisionSystem::EpisodeRefusal::NotAMember:
				return refuse(who + " is no colony member with a mood");
			case ecs::AIDecisionSystem::EpisodeRefusal::NoLowMoodBehavior:
				return refuse("episode: no low-mood behavior is loaded");
			case ecs::AIDecisionSystem::EpisodeRefusal::NoSuchBehavior:
				return refuse("episode: \"" + behavior + "\" is no low-mood behavior #" + param(cmd, "colonist") + " has");
			case ecs::AIDecisionSystem::EpisodeRefusal::InEpisode:
				return refuse(who + " is in an episode");
			case ecs::AIDecisionSystem::EpisodeRefusal::Asleep:
				return refuse(who + " is asleep, and \"" + behavior + "\" would wake him");
			case ecs::AIDecisionSystem::EpisodeRefusal::TakesNoTarget:
				return refuse("episode: \"" + behavior + "\" takes no target");
			case ecs::AIDecisionSystem::EpisodeRefusal::NoTarget:
				return refuse(
					"episode: \"" + behavior + "\" finds " + (target.has_value() ? "no target #" + param(cmd, "target") : std::string("no target")) +
					" for #" + param(cmd, "colonist")
				);
		}
		LOG_INFO(Game, "[DevAPI] episode: #%llu %s", static_cast<unsigned long long>(colonist), behavior.c_str());
		return {};
	}

	DevRefusal DevCommandHandler::devOrder(const DevCall& cmd) {
		const ecs::EntityID id = parseEntity(param(cmd, "colonist"));
		const std::string	name = param(cmd, "order");
		const auto*			position = m_ctx.world->isAlive(id) ? m_ctx.world->getComponent<ecs::Location>(id) : nullptr;
		if (position == nullptr) {
			return refuse("order: no entity #" + param(cmd, "colonist"));
		}
		const assets::EntryHandle<assets::OrderEntry> order = m_ctx.entries != nullptr ? m_ctx.entries->findOrder(name) : assets::EntryHandle<assets::OrderEntry>{};
		if (!order.valid()) {
			return refuse("order: no order named \"" + name + "\"");
		}
		world::WorldPoint at = position->point;
		if (hasParam(cmd, "at")) {
			const DevPoint point = pointParam(cmd, "at");
			if (!point.point) {
				return refuse("order: " + point.error);
			}
			at = *point.point;
		}
		ecs::ChainTarget target;
		target.identity = ecs::PointPlace{};
		target.position = at;
		target.goal = target.position;
		switch (m_ctx.world->getSystem<ecs::AIDecisionSystem>().issueOrder(id, order, target)) {
			case ecs::AIDecisionSystem::OrderRefusal::None:
				break;
			case ecs::AIDecisionSystem::OrderRefusal::NotAMember:
				return refuse("order: #" + param(cmd, "colonist") + " is no colony member");
			case ecs::AIDecisionSystem::OrderRefusal::UnderDirectControl:
				return refuse("order: #" + param(cmd, "colonist") + " is under direct control");
			case ecs::AIDecisionSystem::OrderRefusal::NoSuchOrder:
				return refuse("order: no order named \"" + name + "\"");
			case ecs::AIDecisionSystem::OrderRefusal::WrongTarget:
				return refuse("order: \"" + name + "\" is given on a thing; this verb gives orders on the ground");
			case ecs::AIDecisionSystem::OrderRefusal::InEpisode:
				return refuse("order: #" + param(cmd, "colonist") + " is in an episode");
		}
		const glm::vec2 atMeters(devMetersFromLanding(at));
		LOG_INFO(Game, "[DevAPI] order: #%llu %s at (%.1f, %.1f)", static_cast<unsigned long long>(id), name.c_str(), atMeters.x, atMeters.y);
		return {};
	}

	DevRefusal DevCommandHandler::devMark(const DevCall& cmd) {
		// How far from at= the nearest thing is looked for.
		constexpr float kMarkReachMeters = 2.0F;
		auto*			marks = m_ctx.world->tryGetSystem<ecs::MarkSystem>();
		if (marks == nullptr || m_ctx.entries == nullptr || m_ctx.placementIndex == nullptr || m_ctx.movers == nullptr) {
			return refuse("mark: no mark system");
		}
		const bool									 clearing = devFlag(param(cmd, "clear"));
		const std::string							 kindName = param(cmd, "kind");
		const assets::EntryHandle<assets::MarkEntry> kind = m_ctx.entries->findMark(kindName);
		if (!kind.valid() && !(clearing && kindName.empty())) {
			return refuse("mark: no mark kind named \"" + kindName + "\"");
		}
		ecs::MarkRegistry& registry = marks->registry();
		// The player's marks only: a region's are taken off by reshaping or removing the region.
		if (clearing && !hasParam(cmd, "at") && !hasParam(cmd, "box")) {
			const std::size_t count = registry.unmarkAll();
			return {.okFields = ",\"count\":" + std::to_string(count)};
		}

		// The things in reach that a mark of the kind takes, as the order tools find them, wherever they are: the verb marks
		// what no colonist has seen too.
		const world_sim::OrderWorld from{
			.placement = *m_ctx.placementIndex,
			.spawned = marks->spawnedHarvestables(),
			.world = *m_ctx.world,
			.movers = *m_ctx.movers,
			.entries = *m_ctx.entries,
			.registry = assets::AssetRegistry::Get(),
			.marks = registry,
		};
		std::vector<world_sim::OrderThing> things;
		const auto						   gather = [&](const world_sim::OrderBox& box) {
			  for (world_sim::OrderThing& thing : world_sim::orderThingsIn(from, box)) {
				  if (!kind.valid() || thing.kind == kind) {
					  things.push_back(thing);
				  }
			  }
		};
		if (hasParam(cmd, "box")) {
			const DevPoints corners = pointsParam(cmd, "box");
			if (!corners.error.empty() || corners.points.size() != 2) {
				return refuse("mark: box takes two corners, x0,y0;x1,y1" + (corners.error.empty() ? "" : ": " + corners.error));
			}
			gather(world_sim::OrderBox::between(world::Frame::at(devLandingPoint()), corners.points[0], corners.points[1]));
		} else {
			const DevPoint at = pointParam(cmd, "at");
			if (!at.point) {
				return refuse("mark: " + at.error);
			}
			gather(world_sim::OrderBox::round(*at.point, kMarkReachMeters));
			const auto nearest = std::ranges::min_element(things, {}, [&](const world_sim::OrderThing& thing) {
				return world::distanceMeters(*at.point, thing.point);
			});
			if (nearest == things.end() || world::distanceMeters(*at.point, nearest->point) > kMarkReachMeters) {
				return refuse("mark: nothing a mark of \"" + kindName + "\" takes within 2 m");
			}
			things = {*nearest};
		}
		const std::size_t count = world_sim::applyOrder(
			*m_ctx.world,
			registry,
			{.change = clearing ? world_sim::OrderChange::Unmark : world_sim::OrderChange::Mark, .things = std::move(things)},
			simulationSeconds(*m_ctx.world)
		);
		LOG_INFO(Game, "[DevAPI] mark: %s %zu thing(s) %s", clearing ? "cleared" : "marked", count, kindName.c_str());
		return {.okFields = ",\"count\":" + std::to_string(count)};
	}

	DevRefusal DevCommandHandler::devComplete(const DevCall& cmd) {
		const ecs::EntityID id = parseEntity(param(cmd, "id"));
		if (const std::string refusal =
				standingOnBlueprintRefusal(*m_ctx.world, assets::AssetRegistry::Get(), m_ctx.drawing->world(), id);
			!refusal.empty()) {
			return refuse("complete: " + refusal);
		}
		if (!m_ctx.world->isAlive(id) || !m_ctx.world->getSystem<ecs::ConstructionSystem>().forceCompleteBlueprint(id)) {
			return refuse("complete: #" + param(cmd, "id") + " is no foundation, wall, door, or window waiting to be built");
		}
		LOG_INFO(Game, "[DevAPI] complete: built blueprint #%llu", static_cast<unsigned long long>(id));
		m_ctx.ui->pushNotification("Dev", "Blueprint built", sitka::ToastSeverity::Info);
		return {};
	}

	DevRefusal DevCommandHandler::devWork(const DevCall& cmd) {
		const ecs::EntityID id = parseEntity(param(cmd, "id"));
		const auto*			structure = m_ctx.world->isAlive(id) ? m_ctx.world->getComponent<ecs::Structure>(id) : nullptr;
		auto*				blueprint = structure != nullptr ? m_ctx.world->getComponent<ecs::StructureBlueprint>(id) : nullptr;
		if (blueprint == nullptr || structure->kind != ecs::StructureKind::Wall) {
			return refuse("work: #" + param(cmd, "id") + " is no wall");
		}
		const float done = std::strtof(param(cmd, "done").c_str(), nullptr);
		if (done >= 1.0F) {
			return refuse("work: done=" + param(cmd, "done") + " is all of its work, and it is to be under 1 (complete builds a blueprint)");
		}
		// Work comes off a built wall only under a demolition order, given here as its info panel gives it. A
		// blueprint takes the same order with down=1.
		const bool built = blueprint->phase == ecs::StructureBlueprint::BuildPhase::Complete;
		// Before the order, which would cancel a blueprint with no work in it.
		blueprint->workDone = done * blueprint->workTotal;
		if (built || devFlag(param(cmd, "down"))) {
			if (!blueprint->demolishing && !m_ctx.drawing->demolishWall(structure->graphId).given) {
				return refuse("work: no demolition order could be given on #" + param(cmd, "id"));
			}
			blueprint->teardownBegun = blueprint->teardownBegun || built;
		}
		LOG_INFO(Game, "[DevAPI] work: wall #%llu at %.2f of its work", static_cast<unsigned long long>(id), static_cast<double>(done));
		return {};
	}

	DevRefusal DevCommandHandler::devFoundation(const DevCall& cmd) {
		const std::vector<world::WorldPoint> pts = pointsParam(cmd, "pts").points;
		// The WHOLE footprint must sit on buildable land (vertices, edges, AND interior).
		// A footprint that spans water between on-land corners, or clips a water hole,
		// refuses the whole placement (stamp nothing), matching the real build tool's gate.
		if (DevRefusal refusal = refuse(foundationGroundRefusal(m_ctx.navigation, pts)); !refusal.message.empty()) {
			return refusal;
		}
		// As the tools do, the verb places only a material the registry holds: a floor draws from its material's pattern.
		const std::string material = param(cmd, "material", "Wood");
		if (const std::string refusal = foundationMaterialRefusal(material); !refusal.empty()) {
			return refuse("foundation: " + refusal);
		}

		const bool built = devFlag(param(cmd, "built", "0"));
		// Free build completes a blueprint before anything is cleared for it, as built=1 does.
		const bool skipsClearing = built || m_ctx.world->getSystem<ecs::ConstructionSystem>().freeBuild();
		if (const std::string refusal = standingThingRefusal(*m_ctx.world, assets::AssetRegistry::Get(), pts, skipsClearing);
			!refusal.empty()) {
			return refuse("foundation: " + refusal);
		}

		auto& constructionWorld = m_ctx.drawing->world();
		// The rules the verb keeps with the tools: nothing too close to a pole, and nothing new flush against a part a
		// removal is taking off.
		// The corners are read in a frame at the first, rounded to the millimetre lattice construction stores.
		const world::Frame frame = world::Frame::at(pts.empty() ? devLandingPoint() : pts.front());
		geometry::Ring	   ring;
		for (const world::WorldPoint point : pts) {
			ring.push_back(frame.millimeters(point));
		}
		geometry::ensureCounterClockwise(ring);
		const construction::ConstructionValidator validator(assets::ConstructionRegistry::Get().constraints(), constructionWorld, frame);
		if (const construction::ValidationResult pole = validator.checkClearOfPole(ring); !pole.ok()) {
			return refuse("foundation: " + construction::validationReason(pole.code));
		}
		if (const construction::ValidationResult clear = validator.checkClearOfRemovals(ring, construction::kInvalidFoundation);
			!clear.ok()) {
			return refuse("foundation: " + construction::validationReason(clear.code));
		}
		const geometry::Ring fitted = constructionWorld.fitted(frame, ring);
		if (const std::string refusal = m_ctx.drawing->foundations().overlapRefusal(frame, fitted); !refusal.empty()) {
			return refuse("foundation: " + refusal);
		}
		const auto commit = constructionWorld.commitFoundation(frame, fitted, material);
		if (!commit.ok()) {
			return refuse("foundation: commit rejected (status " + std::to_string(static_cast<int>(commit.status)) + ")");
		}

		const ecs::EntityID entity = m_ctx.drawing->foundations().spawnBlueprintEntity(commit.id);
		if (entity == ecs::kInvalidEntity) {
			return refuse("foundation: spawn failed for #" + std::to_string(commit.id));
		}

		if (built) {
			// Route through the SAME instant-completion path free-build uses.
			m_ctx.world->getSystem<ecs::ConstructionSystem>().forceCompleteBlueprint(entity);
		}
		LOG_INFO(
			Game,
			"[DevAPI] foundation #%llu spawned (%zu pts, %s, built=%d, entity %u)",
			static_cast<unsigned long long>(commit.id),
			pts.size(),
			material.c_str(),
			built ? 1 : 0,
			static_cast<uint32_t>(entity)
		);
		m_ctx.ui->pushNotification("Dev", built ? "Built foundation placed" : "Foundation blueprint placed", sitka::ToastSeverity::Info);
		return {};
	}

	DevRefusal DevCommandHandler::devField(const DevCall& cmd) {
		const std::vector<world::WorldPoint> points = pointsParam(cmd, "pts").points;
		const world::Frame					 frame = world::Frame::at(points.front());
		const double						 rows = std::strtod(param(cmd, "rows", "0").c_str(), nullptr);
		const fields::FieldStore::Added		 added = fields::makeField(
			*m_ctx.world,
			m_ctx.simulation->fields(),
			m_ctx.simulation->drawnAreas(),
			frame,
			frame.millimeters(points),
			static_cast<std::int32_t>(std::lround(rows * fields::kMillidegreesPerDegree))
		);
		if (!added.refusal.empty()) {
			return refuse("field: " + added.refusal);
		}
		const fields::Field& field = *m_ctx.simulation->fields().get(added.id);
		LOG_INFO(Game, "[DevAPI] field #%llu made (%zu pts)", static_cast<unsigned long long>(field.id), field.ring.size());
		return {.okFields = ",\"id\":" + std::to_string(field.id) + ",\"entity\":" + std::to_string(field.entity)};
	}

	DevRefusal DevCommandHandler::devFieldCrop(const DevCall& cmd) {
		const fields::FieldId id = std::strtoull(param(cmd, "id").c_str(), nullptr, 10);
		const std::string	  plant = param(cmd, "crop");
		const std::uint32_t	  crop = assets::AssetRegistry::Get().getDefNameId(plant);
		if (!plant.empty() && !ecs::seedOf(crop).has_value()) {
			return refuse("field-crop: '" + plant + "' has no <cultivation>");
		}
		if (const std::string refusal = m_ctx.simulation->fields().setCrop(id, crop); !refusal.empty()) {
			return refuse("field-crop: " + refusal);
		}
		return {};
	}

	DevRefusal DevCommandHandler::devFieldRemove(const DevCall& cmd) {
		const fields::FieldId id = std::strtoull(param(cmd, "id").c_str(), nullptr, 10);
		if (const std::string refusal = fields::removeField(*m_ctx.world, m_ctx.simulation->fields(), id); !refusal.empty()) {
			return refuse("field-remove: " + refusal);
		}
		return {};
	}

	DevRefusal DevCommandHandler::devTill(const DevCall& cmd) {
		const std::string	 id = param(cmd, "id");
		fields::FieldStore&	 store = m_ctx.simulation->fields();
		const fields::Field* field = store.get(std::strtoull(id.c_str(), nullptr, 10));
		if (field == nullptr) {
			return refuse("till: no field #" + id);
		}
		if (!m_ctx.world->getSystem<ecs::ConstructionSystem>().isClear(field->entity)) {
			return refuse("till: field #" + id + " isn't clear, or hasn't been looked over yet");
		}
		const Tilled tilled =
			till(*field, m_ctx.simulation->workedGround(), store.config().strips, std::strtod(param(cmd, "area").c_str(), nullptr));
		return {.okFields = ",\"area\":" + jsonNumber(tilled.squareMeters) + ",\"corners\":" + std::to_string(tilled.corners)};
	}

	DevRefusal DevCommandHandler::devSow(const DevCall& cmd) {
		const std::string	 id = param(cmd, "id");
		fields::FieldStore&	 store = m_ctx.simulation->fields();
		const fields::Field* field = store.get(std::strtoull(id.c_str(), nullptr, 10));
		if (field == nullptr) {
			return refuse("sow: no field #" + id);
		}
		if (!ecs::seedOf(field->crop).has_value()) {
			return refuse("sow: field #" + id + " has no crop");
		}
		if (!m_ctx.world->getSystem<ecs::ConstructionSystem>().isClear(field->entity)) {
			return refuse("sow: field #" + id + " isn't clear, or hasn't been looked over yet");
		}
		const auto number = [&cmd](const char* name) {
			return hasParam(cmd, name) ? std::strtod(param(cmd, name).c_str(), nullptr) : 0.0;
		};
		const fields::Growth growth{.degreeDays = number("degreeDays"), .daysSinceRipe = number("daysSinceRipe")};
		if (growth.daysSinceRipe > 0.0 &&
			!fields::isRipe(*assets::AssetRegistry::Get().getDefinitionById(field->crop)->cultivation, growth.degreeDays)) {
			return refuse("sow: it isn't ripe at that degreeDays, so it has no daysSinceRipe");
		}
		auto&	   crops = m_ctx.world->getSystem<ecs::CropSystem>();
		const Sown sown = sow(*field, m_ctx.simulation->workedGround(), crops, store.config().strips, number("area"));
		if (sown.planting == fields::kInvalidPlanting) {
			return refuse("sow: no ground was sown: field #" + id + " has none tilled, or the area is 0");
		}
		if (hasParam(cmd, "degreeDays") || hasParam(cmd, "daysSinceRipe")) {
			crops.setGrowth(sown.planting, growth);
		}
		return {.okFields = ",\"area\":" + jsonNumber(sown.squareMeters) + ",\"planting\":" + std::to_string(sown.planting)};
	}

	DevRefusal DevCommandHandler::devFoundationModify(const DevCall& cmd) {
		const auto target = static_cast<construction::FoundationId>(std::strtoull(param(cmd, "id").c_str(), nullptr, 10));
		const bool subtract = devFlag(param(cmd, "subtract"));
		// The SAME validate + apply path the Modify tool's commit takes.
		const FoundationTarget::ModifyOutcome outcome =
			m_ctx.drawing->foundations().applyModify(target, pointsParam(cmd, "pts").points, subtract);
		if (!outcome.ok) {
			return refuse("foundation-modify: " + outcome.reason + " (foundation #" + std::to_string(target) + ")");
		}
		LOG_INFO(
			Game,
			"[DevAPI] foundation-modify: #%llu %s ok (extension %llu, %.1f m^2)",
			static_cast<unsigned long long>(target),
			subtract ? "cut" : "addition",
			static_cast<unsigned long long>(outcome.extension),
			static_cast<double>(outcome.areaSquareMeters)
		);
		return {
			.okFields = std::string(",\"subtract\":") + (subtract ? "true" : "false") + ",\"target\":" + std::to_string(outcome.target) +
						",\"extension\":" + std::to_string(outcome.extension) + ",\"removal\":" + std::to_string(outcome.removal) +
						",\"entity\":" + std::to_string(outcome.entity) + ",\"area\":" + jsonNumber(static_cast<double>(outcome.areaSquareMeters))
		};
	}

	app::DevResponse DevCommandHandler::devGround(const DevCall& cmd) {
		// Shore farther than this from a point is not looked for: toWaterM is then null.
		constexpr double kShoreSearchMeters = 32.0;
		const auto		reject = [](const std::string& message) {
			 LOG_WARNING(Game, "[DevAPI] ground: %s", message.c_str());
			 return badRequest("ground: " + message);
		};
		const auto flag = [](bool value) { return value ? "true" : "false"; };

		if (m_ctx.navigation == nullptr || m_ctx.ground == nullptr) {
			return reject("no nav system or ground is wired");
		}
		const DevPoints worldPoints = pointsParam(cmd, "pts");
		if (!worldPoints.error.empty()) {
			return reject(worldPoints.error);
		}
		if (worldPoints.points.empty()) {
			return reject("pts needs at least one 'x,y' pair");
		}

		std::ostringstream out;
		out << std::setprecision(std::numeric_limits<float>::max_digits10) << "{\"points\":[";
		bool first = true;
		for (const world::WorldPoint worldPoint : worldPoints.points) {
			const glm::vec2 landing(devMetersFromLanding(worldPoint));
			out << (first ? "" : ",") << "{\"x\":" << landing.x << ",\"y\":" << landing.y << ",\"point\":" << devPointJson(worldPoint)
				<< ",\"onMesh\":" << flag(m_ctx.navigation->isOnMesh(worldPoint))
				<< ",\"valid\":" << flag(m_ctx.navigation->isValidPosition(worldPoint)) << ",\"buildable\":"
				<< flag(m_ctx.navigation->isPointBuildableOnceCleared(worldPoint)) << ",\"buildableNow\":"
				<< flag(m_ctx.navigation->isAreaBuildableNow(std::vector<world::WorldPoint>{worldPoint}));
			first = false;
			const auto chunk = m_ctx.ground->groundAt(worldPoint.place(), world::globe::GroundScope::All);
			if (chunk == nullptr) {
				out << ",\"chunk\":false}";
				continue;
			}
			const auto	 surface = chunk->answers.surfaceAt(worldPoint.place());
			const double toWaterMeters = chunk->answers.metersToWater(worldPoint.place(), kShoreSearchMeters);
			out << ",\"chunk\":true,\"surface\":\"" << (surface ? world::surfaceToString(*surface) : "none")
				<< "\",\"inWater\":" << flag(chunk->answers.isInsideWater(worldPoint.place())) << ",\"toWaterM\":";
			if (std::isfinite(toWaterMeters)) {
				out << toWaterMeters;
			} else {
				out << "null";
			}
			out << "}";
		}
		out << "],\"meshTriangles\":" << m_ctx.navigation->navMesh().liveTriangleCount() << "}";
		return app::DevResponse{.body = out.str()};
	}

	app::DevResponse DevCommandHandler::devPixel(const DevCall& cmd) {
		const bool byPixel = hasParam(cmd, "x") && hasParam(cmd, "y");
		if (hasParam(cmd, "x") != hasParam(cmd, "y") || byPixel == hasParam(cmd, "at")) {
			return badRequest("pixel: give at=<coordinate>, or x= and y= in the window's logical pixels");
		}
		int width = 0;
		int height = 0;
		cedar::Primitives::getLogicalViewport(width, height);
		DevPoint place;
		if (byPixel) {
			const float x = std::strtof(param(cmd, "x").c_str(), nullptr);
			const float y = std::strtof(param(cmd, "y").c_str(), nullptr);
			if (x < 0.0F || y < 0.0F || x > static_cast<float>(width) || y > static_cast<float>(height)) {
				return badRequest("pixel: that pixel is outside the window, " + std::to_string(width) + " by " + std::to_string(height));
			}
			place.point = m_ctx.camera->screenToWorld(x, y, width, height, m_ctx.pixelsPerMeter);
		} else {
			place = pointParam(cmd, "at");
			if (!place.point) {
				return badRequest("pixel: " + place.error);
			}
		}
		const std::string json = cameraPixelJson(*m_ctx.camera, *place.point, m_ctx.pixelsPerMeter, width, height);
		return json.empty() ? badRequest("pixel: that place is too far from the camera to have a pixel") : app::DevResponse{.body = json};
	}

	app::DevResponse DevCommandHandler::devFlora(const DevCall& cmd) {
		// Far past any crown (the largest planned is 4.9 m across), so every tree whose
		// crown reaches into the rect is gathered for the cover.
		constexpr double kCrownReachMeters = 10.0;
		// How far from near= the nearest-of-age query looks.
		constexpr double kNearSearchMeters = 200.0;

		// The placed statics in the box round an area and so far past it, with the outlines of the chunks placement holds data for.
		std::vector<geometry::Ring>						  loaded;
		std::vector<assets::PlacementExecutor::PlacedHit> entities;
		const auto gather = [&](world::WorldPoint middle, const world::PointRing& area, double past) {
			glm::dvec2 low(0.0);
			glm::dvec2 high(0.0);
			for (const world::WorldPoint& corner : area) {
				const glm::dvec2 at = world::offsetExact(middle, corner);
				low = glm::min(low, at);
				high = glm::max(high, at);
			}
			low -= past;
			high += past;
			const world::PointRing corners{middle + low, middle + glm::dvec2(high.x, low.y), middle + high, middle + glm::dvec2(low.x, high.y)};
			const world::CornerBox box = world::boxRound(corners);
			for (const world::ChunkCoordinate& coord : world::WorldGrid::active().chunksCovering(corners)) {
				if (m_ctx.placementIndex->getChunkIndex(coord) == nullptr) {
					continue;
				}
				loaded.push_back(millimetersFrom(middle, world::WorldGrid::active().outline(coord)));
				const std::vector<assets::PlacementExecutor::PlacedHit> hits = m_ctx.placementIndex->placedIn(coord, box.low, glm::vec2(box.size));
				entities.insert(entities.end(), hits.begin(), hits.end());
			}
		};

		auto&											 registry = assets::AssetRegistry::Get();
		std::unordered_map<std::string, assets::FloraDefTraits> traits;
		const auto describeDefs = [&] {
			for (const assets::PlacementExecutor::PlacedHit& hit : entities) {
				const assets::PlacedEntity* placed = hit.entity;
				if (!placed->isTallOccluder || traits.contains(placed->defName)) {
					continue;
				}
				assets::FloraDefTraits defTraits;
				if (const auto* def = registry.getDefinition(placed->defName); def != nullptr && assets::isTreeDef(*def)) {
					defTraits.isTree = true;
					defTraits.woodPerTree = assets::woodPerTree(*def);
					for (const assets::AgeClass& age : def->ageClasses) {
						defTraits.ageClassNames.push_back(age.name);
					}
				}
				traits.emplace(placed->defName, defTraits);
			}
		};

		if (hasParam(cmd, "age") || hasParam(cmd, "near")) {
			const std::string age = param(cmd, "age");
			if (age.empty() || !hasParam(cmd, "near")) {
				return badRequest("flora: age=<name> and near=<coordinate> go together");
			}
			const DevPoint nearPoint = pointParam(cmd, "near");
			if (!nearPoint.point) {
				return badRequest("flora: " + nearPoint.error);
			}
			const glm::vec2 nearMeters(devMetersFromLanding(*nearPoint.point));
			const std::string defName = param(cmd, "def");
			gather(*nearPoint.point, {*nearPoint.point}, kNearSearchMeters);
			describeDefs();
			const std::vector<assets::FloraTreeSighting> trees =
				assets::nearestTreesOfAge(*nearPoint.point, age, defName, assets::kFloraNearestMax, entities, traits);

			std::ostringstream json;
			json << std::fixed << std::setprecision(2) << "{\"age\":\"" << jsonEscape(age) << "\",\"near\":[" << nearMeters.x << "," << nearMeters.y
				 << "],\"def\":\"" << jsonEscape(defName) << "\",\"searchHalfSizeM\":" << kNearSearchMeters << ",\"trees\":[";
			for (size_t i = 0; i < trees.size(); ++i) {
				const assets::FloraTreeSighting& t = trees[i];
				const glm::vec2					 at(devMetersFromLanding(t.point));
				// x and y round-trip exactly, so near the landing a position read back names the same tree; far off the point does.
				json << (i == 0 ? "" : ",") << "{\"def\":\"" << jsonEscape(t.defName) << "\",\"x\":" << std::defaultfloat
					 << std::setprecision(std::numeric_limits<float>::max_digits10) << at.x << ",\"y\":" << at.y
					 << std::fixed << std::setprecision(2) << ",\"ageClass\":\"" << jsonEscape(t.ageClass) << "\",\"variant\":" << t.variant
					 << ",\"distance\":" << t.distance << ",\"point\":" << devPointJson(t.point) << "}";
			}
			json << "]}";
			return {.body = json.str()};
		}

		DevRect			  rect;
		world::WorldPoint middle;
		if (hasParam(cmd, "rect")) {
			rect = parseDevRect(param(cmd, "rect"), entityLocations(*m_ctx.world));
			if (rect.corners.empty()) {
				return badRequest("flora: " + rect.error);
			}
			middle = world::lerp(rect.corners[0], rect.corners[2], 0.5);
		} else {
			int width = 0;
			int height = 0;
			cedar::Primitives::getLogicalViewport(width, height);
			const world::VisibleGround visible = m_ctx.camera->visibleGround(width, height, m_ctx.pixelsPerMeter);
			middle = m_ctx.camera->center();
			rect.corners.assign(visible.corners.begin(), visible.corners.end());
			const glm::dvec2 center = devMetersFromLanding(middle);
			const glm::dvec2 half = glm::abs(world::offsetExact(middle, visible.corners[2]));
			rect.low = center - half;
			rect.high = center + half;
		}
		const glm::dvec2 sides = rect.high - rect.low;
		if (sides.x <= 0.0 || sides.y <= 0.0 || sides.x > assets::kFloraMaxSpanMeters || sides.y > assets::kFloraMaxSpanMeters) {
			return badRequest("flora: rect sides must be above 0 and at most 500 m");
		}

		gather(middle, rect.corners, kCrownReachMeters);
		describeDefs();
		const assets::FloraMeasurement m =
			assets::measureFlora(middle, millimetersFrom(middle, rect.corners), loaded, entities, traits, [&registry](const assets::PlacedEntity& tree) {
				const assets::AssetSilhouette* sil = registry.getSilhouette(tree.templateId);
				return sil != nullptr && sil->valid ? &sil->rings : nullptr;
			});

		std::ostringstream json;
		json << std::fixed << std::setprecision(2) << "{\"rect\":[" << rect.low.x << "," << rect.low.y << "," << rect.high.x << ","
			 << rect.high.y << "],\"middle\":" << devPointJson(middle) << ",\"rectAreaM2\":" << m.areaM2 << ",\"measuredAreaM2\":" << m.measuredAreaM2
			 << ",\"trees\":" << m.treeCount
			 << ",\"treesPer1000m2\":" << m.treesPerThousandM2 << ",\"canopyCover\":" << std::setprecision(4) << m.canopyCover
			 << std::setprecision(2) << ",\"woodPer1000m2\":" << m.woodPerThousandM2 << ",\"defs\":[";
		for (size_t i = 0; i < m.defs.size(); ++i) {
			const assets::FloraDefMeasure& d = m.defs[i];
			json << (i == 0 ? "" : ",") << "{\"def\":\"" << jsonEscape(d.defName) << "\",\"count\":" << d.count
				 << ",\"per1000m2\":" << d.perThousandM2 << ",\"woodPerTree\":" << d.woodPerTree
				 << ",\"woodPer1000m2\":" << d.woodPerThousandM2 << ",\"ageClasses\":[";
			for (size_t k = 0; k < d.ageClasses.size(); ++k) {
				const assets::FloraAgeMeasure& a = d.ageClasses[k];
				json << (k == 0 ? "" : ",") << "{\"name\":\"" << jsonEscape(a.name) << "\",\"count\":" << a.count
					 << ",\"per1000m2\":" << a.perThousandM2 << "}";
			}
			json << "]}";
		}
		json << "],\"otherTallOccluders\":[";
		for (size_t i = 0; i < m.otherTallOccluders.size(); ++i) {
			const assets::FloraDefMeasure& d = m.otherTallOccluders[i];
			json << (i == 0 ? "" : ",") << "{\"def\":\"" << jsonEscape(d.defName) << "\",\"count\":" << d.count
				 << ",\"per1000m2\":" << d.perThousandM2 << "}";
		}
		json << "]}";
		return {.body = json.str()};
	}

	DevRefusal DevCommandHandler::devWalls(const DevCall& cmd) {
		std::vector<world::WorldPoint> pts = pointsParam(cmd, "pts").points;
		const std::string material = param(cmd, "material", "Wood");
		const std::string thickness = param(cmd, "thickness", "Standard");
		// strtoull, not strtoul: FoundationId is 64-bit, and unsigned long is only 32-bit on Windows.
		const auto host = static_cast<construction::FoundationId>(std::strtoull(param(cmd, "host", "0").c_str(), nullptr, 10));
		const assets::ThicknessPreset* preset = assets::ConstructionRegistry::Get().getThicknessPreset(material, thickness);
		if (preset == nullptr) {
			return refuse("walls: material '" + material + "' has no wall thickness '" + thickness + "'");
		}

		pts = flushWithHost(m_ctx.drawing->world(), std::move(pts), preset->halfThicknessMm, host);

		const bool built = devFlag(param(cmd, "built", "1"));
		if (devFlag(param(cmd, "close", "1")) && pts.size() >= 3) {
			pts.push_back(pts.front()); // close the loop so the chain encloses
		}

		// The WHOLE chain must lie on buildable land, every point of every segment. A segment
		// that bridges water or a ford between two on-land points refuses the whole placement (stamp
		// nothing). Checked AFTER the close-loop append so the closing segment (last->first) is
		// validated too.
		if (DevRefusal refusal = refuse(wallChainGroundRefusal(m_ctx.navigation, pts)); !refusal.message.empty()) {
			return refusal;
		}

		if (const std::string refusal = wallHostRefusal(m_ctx.drawing->world(), pts, *preset, host); !refusal.empty()) {
			return refuse("walls: " + refusal);
		}
		// Free build completes a blueprint before anything is cleared for it, as built=1 does.
		const bool skipsClearing = built || m_ctx.world->getSystem<ecs::ConstructionSystem>().freeBuild() || !hostClearsItsGround(*m_ctx.world, host);
		if (const std::string refusal =
				standingOnWallsRefusal(*m_ctx.world, assets::AssetRegistry::Get(), pts, preset->halfThicknessMm, skipsClearing);
			!refusal.empty()) {
			return refuse("walls: " + refusal);
		}
		if (const auto* placed = m_ctx.world->tryGetSystem<ecs::PlacedItemSystem>()) {
			if (const std::string refusal = wallItemsRefusal(placed->items(), m_ctx.drawing->world(), pts, preset->halfThicknessMm); !refusal.empty()) {
				return refuse("walls: " + refusal);
			}
		}

		const DrawingSystem::DevWallCommit outcome = m_ctx.drawing->devCommitWalls(pts, material, thickness, host, built);
		const int						   n = outcome.committed;
		LOG_INFO(
			Game,
			"[DevAPI] walls: committed %d segment(s), skipped %d on an opening (%s/%s, built=%d, host=%llu)",
			n,
			outcome.skippedOnOpening,
			material.c_str(),
			thickness.c_str(),
			built ? 1 : 0,
			static_cast<unsigned long long>(host)
		);
		if (n == 0) {
			return refuse(
				"walls: no wall segment was committed (every span was rejected, for example one that duplicates an existing wall; " +
				std::to_string(outcome.skippedOnOpening) + " ended on a door or window, " + std::to_string(outcome.skippedOnRemoval) +
				" were on a part being removed or split a wall being demolished)"
			);
		}
		m_ctx.ui->pushNotification("Dev", std::to_string(n) + (built ? " built wall(s)" : " wall blueprint(s)"), sitka::ToastSeverity::Info);
		return {
			.okFields = ",\"committed\":" + std::to_string(n) + ",\"skippedOnOpening\":" + std::to_string(outcome.skippedOnOpening) +
						",\"skippedOnRemoval\":" + std::to_string(outcome.skippedOnRemoval)
		};
	}

	DevRefusal DevCommandHandler::devTestBase(const DevCall& cmd) {
		constexpr long kBuildingsPerColonist = 4;
		const DevPoint point = pointParam(cmd, "at");
		if (!point.point) {
			return refuse("test-base: " + point.error);
		}
		const long buildingsAsked = std::strtol(param(cmd, "buildings", "12").c_str(), nullptr, 10);
		const long colonistsAsked = hasParam(cmd, "colonists") ? std::strtol(param(cmd, "colonists").c_str(), nullptr, 10)
															   : std::max(1L, buildingsAsked / kBuildingsPerColonist);

		const ecs::NavigationSystem* navigation = m_ctx.navigation;
		const auto					 groundRefusal = [navigation](const TestBaseBuilding& building) {
			   std::vector<world::WorldPoint> footprint;
			   for (const cedar::Vec2 corner : building.footprint) {
				   footprint.push_back(building.frame.point(glm::vec2(corner)));
			   }
			   return foundationGroundRefusal(navigation, footprint);
		};
		const TestBaseResult result = buildTestBase(*m_ctx.drawing, *m_ctx.world, *point.point, static_cast<int>(buildingsAsked), groundRefusal);
		if (const std::string failure = testBaseFailure(result); !failure.empty()) {
			return refuse(failure);
		}

		std::vector<Arrival>		   walkers;
		std::vector<world::WorldPoint> rooms; // each walker's
		for (const TestBaseBuilding& building : result.buildings) {
			if (std::ssize(walkers) >= colonistsAsked) {
				break;
			}
			const world::WorldPoint doorstepOutside = building.frame.point(glm::vec2(building.doorstepOutside));
			if (!putDownRefusal(navigation, doorstepOutside).empty()) {
				continue;
			}
			walkers.push_back({.point = doorstepOutside, .name = "Walker " + std::to_string(walkers.size() + 1)});
			rooms.push_back(building.frame.point(glm::vec2(building.doorstepInside)));
		}
		const std::vector<ecs::EntityID> spawned = m_ctx.spawnColonists(walkers);
		auto&							 ai = m_ctx.world->getSystem<ecs::AIDecisionSystem>();
		for (size_t walker = 0; walker < spawned.size(); ++walker) {
			if (!ai.issuePlayerMoveOrder(spawned[walker], rooms[walker]).has_value()) {
				LOG_WARNING(Game, "[DevAPI] test-base: walker %zu has no way into its room", walker + 1);
			}
		}

		LOG_INFO(
			Game,
			"[DevAPI] test-base: %zu building(s), %zu wall(s), %zu door(s), %zu colonist(s)",
			result.buildings.size(),
			result.walls.size(),
			result.doors.size(),
			spawned.size()
		);
		m_ctx.ui->pushNotification("Dev", "Test base of " + std::to_string(result.buildings.size()) + " building(s)", sitka::ToastSeverity::Info);
		return {.okFields = testBaseJson(result, static_cast<int>(spawned.size()))};
	}

	DevRefusal DevCommandHandler::devDoor(const DevCall& cmd) {
		const std::string refusal = setDoorNamed(m_ctx.drawing->world(), param(cmd, "id"), param(cmd, "set"));
		if (!refusal.empty()) {
			return refuse(refusal);
		}
		LOG_INFO(Game, "[DevAPI] door #%s is %s", param(cmd, "id").c_str(), param(cmd, "set").c_str());
		return {};
	}

	DevRefusal DevCommandHandler::devOpening(const DevCall& cmd) {
		const std::string type = param(cmd, "type", "Door");
		const auto&		  registry = assets::ConstructionRegistry::Get();
		const auto*		  typeDef = registry.getOpeningType(type);
		if (typeDef == nullptr) {
			return refuse("opening: unknown type '" + type + "'");
		}
		const std::string thickness = param(cmd, "thickness", registry.defaultOpeningThickness());
		if (registry.getOpeningThickness(thickness) == nullptr) {
			return refuse(
				"opening: " + construction::validationReason(construction::ValidationCode::OpeningThicknessInvalid) + " '" + thickness + "'"
			);
		}

		auto& constructionWorld = m_ctx.drawing->world();

		// Resolve the target segment + centerline t: seg= names it directly (t defaults to
		// center), pt= snaps to the nearest wall (t from the snap).
		construction::SegmentId segment = construction::kInvalidSegment;
		float							t = 0.5F;
		if (hasParam(cmd, "seg")) {
			segment = static_cast<construction::SegmentId>(std::strtoull(param(cmd, "seg").c_str(), nullptr, 10));
		} else if (hasParam(cmd, "pt")) {
			const DevPoint point = pointParam(cmd, "pt");
			if (!point.point) {
				return refuse("opening: " + point.error);
			}
			// The opening tool's catch at the camera's zoom, as the tool snaps, in a frame at the point.
			const float pixelsPerMeter = m_ctx.camera != nullptr ? m_ctx.pixelsPerMeter * m_ctx.camera->zoom() : assets::kSnapTuningPixelsPerMeter;
			const assets::SnappingConfig snapping = assets::snappingAtScale(registry.snapping(), pixelsPerMeter);
			const world::Frame			 frame = world::Frame::at(*point.point);
			const auto os = construction::snapOpening(constructionWorld, frame, snapping, frame.meters(*point.point), typeDef->widthMeters);
			if (!os.valid) {
				return refuse("opening: no wall near pt that can hold a " + type);
			}
			segment = os.segment;
			t = os.t;
		} else {
			return refuse("opening: needs seg=<id> or pt=x,y");
		}

		// Explicit t= overrides the resolved parameter.
		if (hasParam(cmd, "t")) {
			t = std::strtof(param(cmd, "t").c_str(), nullptr);
		}

		// The opening tool's own gate: a thickness the wall can take, end margins from the
		// trimmed band ends, segment length, overlap with the segment's other openings. Judged in the wall's structure's
		// frame.
		const construction::StructureGroup*		  host = constructionWorld.structureOfWall(segment);
		const construction::ConstructionValidator validator(
			registry.constraints(), constructionWorld, host != nullptr ? host->frame : world::Frame{}
		);
		const construction::ValidationResult	  validation =
			validator.validateNewOpening(segment, t, typeDef->name, typeDef->material, thickness);
		if (!validation.ok()) {
			return refuse(
				"opening: " + construction::validationReason(validation.code) + " (segment #" + std::to_string(segment) + ", t=" +
				std::to_string(t) + ")"
			);
		}

		const bool built = devFlag(param(cmd, "built", "1"));

		const construction::OpeningId id = m_ctx.drawing->devCommitOpening(segment, t, type, thickness, built);
		if (id == construction::kInvalidOpening) {
			return refuse(
				"opening: commit rejected (segment #" + std::to_string(segment) + ", type " + type +
				"; a wall being demolished takes no opening)"
			);
		}

		LOG_INFO(
			Game,
			"[DevAPI] opening #%llu spawned (%s, %s, on segment #%llu at t=%.2f, built=%d)",
			static_cast<unsigned long long>(id),
			type.c_str(),
			thickness.c_str(),
			static_cast<unsigned long long>(segment),
			static_cast<double>(t),
			built ? 1 : 0
		);
		m_ctx.ui->pushNotification("Dev", built ? "Built opening placed" : "Opening blueprint placed", sitka::ToastSeverity::Info);
		return {};
	}

	DevRefusal DevCommandHandler::devCraft(const DevCall& cmd) {
		const std::string recipeName = param(cmd, "recipe", "Recipe_AxePrimitive");
		const auto		  quantity = static_cast<uint32_t>(std::strtoul(param(cmd, "n", "1").c_str(), nullptr, 10));

		const assets::RecipeDef* recipe = assets::RecipeRegistry::Get().getRecipe(recipeName);
		if (recipe == nullptr) {
			return refuse("craft: unknown recipe '" + recipeName + "'");
		}
		if (recipe->isStationless()) {
			return refuse("craft: " + recipeName + " is made at no station; place it from the Production menu");
		}

		uint32_t onlyMaterial = 0;
		if (const std::string madeOf = param(cmd, "madeOf"); !madeOf.empty()) {
			const assets::RecipeInput* choice = recipe->choice();
			onlyMaterial = assets::AssetRegistry::Get().getDefNameId(madeOf);
			if (choice == nullptr || !choice->takes(onlyMaterial)) {
				return refuse("craft: " + recipeName + " offers no choice of '" + madeOf + "'");
			}
		}

		// The nearest installed station of the kind the recipe names, whether or not it has room to stand: a blocked
		// station keeps its orders, and the blocked-station checks queue at one.
		const DevPoint point = pointParam(cmd, "at");
		if (!point.point) {
			return refuse("craft: " + point.error);
		}
		ecs::EntityID station = ecs::kInvalidEntity;
		double		  stationDistance = 0.0;
		for (auto [entity, workQueue, location, appearance] : m_ctx.world->view<ecs::WorkQueue, ecs::Location, ecs::Appearance>()) {
			if (appearance.defName != recipe->stationDefName || !ecs::isWorkingStation(*m_ctx.world, entity)) {
				continue;
			}
			const double distance = world::distanceMeters(*point.point, location.point);
			if (station == ecs::kInvalidEntity || distance < stationDistance) {
				station = entity;
				stationDistance = distance;
			}
		}
		if (station == ecs::kInvalidEntity) {
			return refuse("craft: " + recipeName + " is made at a " + recipe->stationDefName + ", and no " + recipe->stationDefName + " is installed");
		}

		m_ctx.world->getComponent<ecs::WorkQueue>(station)->addJob(recipeName, quantity, onlyMaterial);
		LOG_INFO(
			Game, "[DevAPI] craft: queued %u x %s at station #%llu", quantity, recipeName.c_str(), static_cast<unsigned long long>(station)
		);
		m_ctx.ui->pushNotification("Dev", "Queued " + std::to_string(quantity) + " " + recipeName, sitka::ToastSeverity::Info);
		return {};
	}

	app::DevResponse DevCommandHandler::devStorage(const DevCall& cmd) {
		const auto reject = [this](const std::string& message) {
			LOG_WARNING(Game, "[DevAPI] storage: %s", message.c_str());
			m_ctx.ui->pushNotification("Dev", "Storage: " + message, sitka::ToastSeverity::Warning);
			return badRequest("storage: " + message);
		};
		const DevPoint point = pointParam(cmd, "at");
		if (!point.point) {
			return reject(point.error);
		}
		const ecs::EntityID id = nearestStorageEntity(*point.point);
		if (id == ecs::kInvalidEntity) {
			return reject("no storage entity near the point");
		}
		auto* storageConfig = m_ctx.world->getComponent<ecs::StorageConfiguration>(id);
		if (storageConfig == nullptr) {
			return reject("entity #" + std::to_string(id) + " has no StorageConfiguration");
		}

		const std::string	 defName = param(cmd, "item", "*");
		const std::string	 categoryStr = param(cmd, "category");
		assets::ItemCategory category = assets::ItemCategory::RawMaterial;
		if (!categoryStr.empty()) {
			const auto named =
				std::ranges::find_if(assets::kItemCategoryNames, [&](const char* name) { return equalsIgnoreCase(categoryStr, name); });
			if (named == assets::kItemCategoryNames.end()) {
				return reject("unknown category '" + categoryStr + "' (" + assets::itemCategoryNameList() + ")");
			}
			category = *assets::itemCategoryFromName(*named);
		}
		// A named item's rule is in the item's own category, or it never matches it.
		if (defName != "*") {
			const auto* def = assets::AssetRegistry::Get().getDefinition(defName);
			if (def == nullptr) {
				return reject("unknown item '" + defName + "'");
			}
			if (!categoryStr.empty() && category != def->category) {
				return reject("item '" + defName + "' is not in category " + categoryStr);
			}
			category = def->category;
		}
		// The storage dialog's test for the items it offers: a rule names only a category the definition holds.
		if (const std::string refusal = storageHoldsRefusal(storageDefinition(id), defName, category); !refusal.empty()) {
			return reject(refusal);
		}

		if (const std::string takes = param(cmd, "takes"); !takes.empty()) {
			const bool taken = devFlag(takes);
			if (defName == "*") {
				taken ? storageConfig->takeCategory(category) : storageConfig->refuseCategory(category);
			} else {
				taken ? storageConfig->takeItem(defName, category) : storageConfig->refuseItem(defName, category);
			}
			ecs::storageChanged(*m_ctx.world);
			return app::DevResponse{.body = R"({"status":"ok","verb":"storage"})"};
		}

		ecs::StoragePriority priority = ecs::StoragePriority::Medium;
		const std::string	 priorityStr = param(cmd, "priority", "Medium");
		if (equalsIgnoreCase(priorityStr, "Low")) {
			priority = ecs::StoragePriority::Low;
		} else if (equalsIgnoreCase(priorityStr, "Medium")) {
			priority = ecs::StoragePriority::Medium;
		} else if (equalsIgnoreCase(priorityStr, "High")) {
			priority = ecs::StoragePriority::High;
		} else if (equalsIgnoreCase(priorityStr, "Critical")) {
			priority = ecs::StoragePriority::Critical;
		} else {
			return reject("unknown priority '" + priorityStr + "' (Low, Medium, High, Critical)");
		}

		const auto minAmount = static_cast<uint32_t>(std::strtol(param(cmd, "min", "0").c_str(), nullptr, 10));
		const auto maxAmount = static_cast<uint32_t>(std::strtol(param(cmd, "max", "0").c_str(), nullptr, 10));

		ecs::StorageRule rule;
		rule.defName = defName;
		rule.category = category;
		rule.priority = priority;
		rule.minAmount = minAmount;
		rule.maxAmount = maxAmount;
		const size_t replaced = storageConfig->setRule(std::move(rule));
		ecs::storageChanged(*m_ctx.world);

		LOG_INFO(
			Game,
			"[DevAPI] storage: set rule on #%llu (item=%s, category=%u, priority=%s, min=%u, max=%u, replaced=%zu)",
			static_cast<unsigned long long>(id),
			defName.c_str(),
			static_cast<unsigned>(category),
			priorityStr.c_str(),
			minAmount,
			maxAmount,
			replaced
		);
		m_ctx.ui->pushNotification("Dev", "Set storage rule: " + defName, sitka::ToastSeverity::Info);
		return app::DevResponse{.body = "{\"status\":\"ok\",\"verb\":\"storage\",\"replaced\":" + std::to_string(replaced) + "}"};
	}

	app::DevResponse DevCommandHandler::devThought(const DevCall& cmd) {
		const auto reject = [](const std::string& message) {
			LOG_WARNING(Game, "[DevAPI] thought: %s", message.c_str());
			return badRequest("thought: " + message);
		};
		ecs::ThoughtSystem&		 thoughtSystem = m_ctx.world->getSystem<ecs::ThoughtSystem>();
		const ecs::ThoughtTypes& types = thoughtSystem.types();

		const ecs::EntityID colonist = parseEntity(param(cmd, "colonist"));
		if (m_ctx.world->getComponent<ecs::Colonist>(colonist) == nullptr) {
			return reject("no colonist #" + param(cmd, "colonist"));
		}
		const std::optional<ecs::ThoughtEventTypeId> type = types.findType(param(cmd, "type"));
		if (!type.has_value()) {
			return reject("no thought type '" + param(cmd, "type") + "'");
		}
		ecs::ThoughtSubject subject = ecs::ThoughtSubject::aboutNothing();
		if (hasParam(cmd, "subject")) {
			const ecs::EntityID entity = parseEntity(param(cmd, "subject"));
			if (!m_ctx.world->isAlive(entity)) {
				return reject("no entity #" + param(cmd, "subject"));
			}
			subject = m_ctx.world->getComponent<ecs::Colonist>(entity) != nullptr ? ecs::ThoughtSubject::aboutColonist(entity)
																				  : ecs::ThoughtSubject::aboutEntity(entity);
		}

		const ecs::ThoughtHandle handle = thoughtSystem.create({.colonist = colonist, .eventType = *type, .subject = subject});
		std::ostringstream		 out;
		out << "{\"status\":\"ok\",\"verb\":\"thought\",\"created\":" << (handle.colonist != ecs::kInvalidEntity ? "true" : "false");
		if (handle.colonist != ecs::kInvalidEntity) {
			const ecs::Thoughts& thoughts = *m_ctx.world->getComponent<ecs::Thoughts>(colonist);
			const ecs::Thought&	 thought = *ecs::findThought(thoughts, handle.thought);
			const std::string	 line = ecs::renderThoughtLine(types, thoughts, thought);
			out << ",\"thought\":" << thought.id << ",\"feeling\":\"" << jsonEscape(types.feeling(thought.feeling).name) << "\",\"line\":";
			if (line.empty()) {
				out << "null";
			} else {
				out << "\"" << jsonEscape(line) << "\"";
			}
		}
		out << "}";
		LOG_INFO(Game, "[DevAPI] thought: '%s' on #%llu", param(cmd, "type").c_str(), static_cast<unsigned long long>(colonist));
		return app::DevResponse{.body = out.str()};
	}

	DevPoint DevCommandHandler::pointParam(const DevCall& cmd, const std::string& key) const {
		if (!hasParam(cmd, key)) {
			return {.point = devLandingPoint()};
		}
		DevPoint point = parseDevPoint(param(cmd, key), entityLocations(*m_ctx.world));
		if (!point.point) {
			point.error = key + ": " + point.error;
		}
		return point;
	}

	DevPoints DevCommandHandler::pointsParam(const DevCall& cmd, const std::string& key) const {
		DevPoints points = parseDevPoints(param(cmd, key), entityLocations(*m_ctx.world));
		if (!points.error.empty()) {
			points.error = key + ": " + points.error;
		}
		return points;
	}

	std::string DevCommandHandler::pointField(ecs::EntityID entity) const {
		const auto* location = m_ctx.world->getComponent<ecs::Location>(entity);
		return location != nullptr ? ",\"point\":" + devPointJson(location->point) : std::string{};
	}

	cedar::Vec2 DevCommandHandler::spreadOffset(long i, long n, float radius) {
		if (radius <= 0.0F || n <= 1) {
			return {0.0F, 0.0F};
		}
		const float t = (static_cast<float>(i) + 0.5F) / static_cast<float>(n);
		const float r = radius * std::sqrt(t);
		const float angle = static_cast<float>(i) * 2.399963229F; // golden angle (radians)
		return {r * std::cos(angle), r * std::sin(angle)};
	}

	// ===================================================================== STATE READBACK

	void DevCommandHandler::serializeThoughts(std::ostringstream& out, const ecs::Thoughts& thoughts) {
		constexpr std::size_t	 kRecentThoughts = 5;
		const ecs::ThoughtTypes& types = m_ctx.world->getSystem<ecs::ThoughtSystem>().types();
		const double			 now = m_ctx.world->getSystem<ecs::TimeSystem>().simulationSeconds();
		const auto				 header = [&](const ecs::Thought& thought) {
			  out << "{\"id\":" << thought.id << ",\"type\":\"" << jsonEscape(types.type(thought.eventType).name) << "\",\"feeling\":\""
				  << jsonEscape(types.feeling(thought.feeling).name) << "\"";
		};

		const auto merged = std::ranges::count_if(thoughts.record, [](const ecs::Thought& thought) { return thought.merged; });
		out << ",\"thoughts\":{\"recorded\":" << thoughts.record.size() << ",\"merged\":" << merged << ",\"held\":[";
		bool first = true;
		ecs::forEachHeldThought(thoughts, [&](const ecs::Thought& thought) {
			out << (first ? "" : ",");
			first = false;
			header(thought);
			out << ",\"mood\":" << ecs::heldMoodAmount(thought) << ",\"left\":";
			if (thought.moodEffect->lasts == ecs::MoodEffectLasts::WhileCauseHolds) {
				out << "\"while\"";
			} else {
				out << (thought.expiresAt - now) / ecs::kSimulationSecondsPerGameHour;
			}
			out << ",\"count\":" << thought.count << "}";
		});
		out << "],\"recent\":[";
		const std::size_t shown = std::min(kRecentThoughts, thoughts.record.size());
		for (std::size_t index = 0; index < shown; ++index) {
			const ecs::Thought& thought = thoughts.record[thoughts.record.size() - 1 - index];
			out << (index > 0 ? "," : "");
			header(thought);
			const std::string line = ecs::renderThoughtLine(types, thoughts, thought);
			out << ",\"line\":";
			if (line.empty()) {
				out << "null";
			} else {
				out << "\"" << jsonEscape(line) << "\"";
			}
			out << ",\"arrivedAt\":" << thought.arrivedAt << "}";
		}
		out << "]}";
	}

	void DevCommandHandler::serializeEpisodes(std::ostringstream& out, ecs::EntityID colonist) {
		const auto* episode = m_ctx.world->getComponent<ecs::LowMoodEpisode>(colonist);
		out << ",\"episode\":";
		if (episode != nullptr && m_ctx.entries != nullptr && episode->behavior.index < m_ctx.entries->behaviors.size()) {
			out << "{\"behavior\":\"" << jsonEscape(m_ctx.entries->behaviors[episode->behavior.index].id) << "\",\"target\":";
			if (episode->target.entity() != ecs::kInvalidEntity) {
				out << "{\"entity\":" << static_cast<unsigned long long>(episode->target.entity()) << "}";
			} else if (episode->target.resolved()) {
				const glm::vec2 at(devMetersFromLanding(episode->target.position));
				out << "{\"at\":[" << at.x << "," << at.y << "]}";
			} else {
				out << "null";
			}
			out << ",\"actBegun\":" << (episode->actStartedAt.has_value() ? "true" : "false") << "," << episodeBurstsJson(*episode) << "}";
		} else {
			out << "null";
		}
		out << ",\"affinities\":[";
		bool first = true;
		for (const ecs::AIDecisionSystem::AffinityReading& reading : m_ctx.world->getSystem<ecs::AIDecisionSystem>().affinitiesOf(colonist)) {
			out << (first ? "" : ",") << "{\"behavior\":\"" << jsonEscape(*reading.behavior) << "\",\"affinity\":" << reading.affinity
				<< ",\"baseline\":" << reading.baseline << ",\"tendency\":"
				<< (reading.tendency != nullptr ? "\"" + jsonEscape(*reading.tendency) + "\"" : std::string("null"))
				<< ",\"recentPicks\":" << reading.recentPicks << "}";
			first = false;
		}
		out << "],\"lastRoll\":[";
		first = true;
		for (const ecs::AIDecisionSystem::RollWeight& weighed : m_ctx.world->getSystem<ecs::AIDecisionSystem>().lastRollOf(colonist)) {
			out << (first ? "" : ",") << "{\"behavior\":\"" << jsonEscape(*weighed.behavior) << "\",\"weight\":" << weighed.weight << "}";
			first = false;
		}
		out << "]";
	}

	namespace {
		const char* taskStateName(ecs::TaskState state) {
			switch (state) {
				case ecs::TaskState::Pending:
					return "Pending";
				case ecs::TaskState::Moving:
					return "Moving";
				case ecs::TaskState::Arrived:
					return "Arrived";
			}
			return "Unknown";
		}

		const char* navStateName(ecs::NavState state) {
			switch (state) {
				case ecs::NavState::Traveling:
					return "Traveling";
				case ecs::NavState::SearchingLKP:
					return "SearchingLKP";
				case ecs::NavState::LookingForWayIn:
					return "LookingForWayIn";
				case ecs::NavState::CantFindWayTo:
					return "CantFindWayTo";
				case ecs::NavState::AwaitingMesh:
					return "AwaitingMesh";
				case ecs::NavState::AwaitingRoute:
					return "AwaitingRoute";
			}
			return "Unknown";
		}
	} // namespace

	void DevCommandHandler::serializeMovement(std::ostringstream& out, ecs::EntityID colonist, world::WorldPoint position) {
		out << movementField(*m_ctx.world, colonist);
		if (const auto* route = m_ctx.world->getComponent<ecs::NavPath>(colonist)) {
			out << ",\"route\":{\"valid\":" << (route->valid ? "true" : "false") << ",\"waypoints\":" << route->waypoints.size()
				<< ",\"current\":" << route->current << ",\"builtNavVersion\":" << route->builtNavVersion << ",\"points\":[";
			for (std::size_t index = 0; index < route->waypoints.size(); ++index) {
				const glm::vec2 waypoint(devMetersFromLanding(route->waypoints[index]));
				out << (index > 0 ? "," : "") << "[" << waypoint.x << "," << waypoint.y << "]";
			}
			out << "]";
			if (!route->done()) {
				const glm::vec2 next(devMetersFromLanding(route->waypoints[route->current]));
				out << ",\"next\":[" << next.x << "," << next.y << "]";
				if (m_ctx.navigation != nullptr) {
					const glm::vec2 sightStop(
						devMetersFromLanding(m_ctx.navigation->stepWithinSight(colonist, position, route->waypoints[route->current])));
					out << ",\"sightStop\":[" << sightStop.x << "," << sightStop.y << "]";
				}
			}
			out << "}";
		}
		if (const auto* task = m_ctx.world->getComponent<ecs::Task>(colonist)) {
			out << ",\"nav\":{\"taskState\":\"" << taskStateName(task->state) << "\",\"state\":\"" << navStateName(task->navState)
				<< "\",\"routeTicket\":" << task->routeTicket
				<< ",\"awaitingSnap\":" << (task->awaitingSnap ? "true" : "false");
			if (m_ctx.navigation != nullptr) {
				out << ",\"snapHolds\":" << (m_ctx.navigation->snapHolds(colonist) ? "true" : "false");
			}
			out << "}";
		}
	}

	void DevCommandHandler::serializeColonists(std::ostringstream& out) {
		const auto& time = m_ctx.world->getSystem<ecs::TimeSystem>();
		out << "{";
		if (m_ctx.navigation != nullptr) {
			out << "\"navGeneration\":" << m_ctx.navigation->generation() << ",";
		}
		out << "\"colonists\":[";
		bool first = true;
		for (auto [entity, colonist, location, needs, mood] : m_ctx.world->view<ecs::Colonist, ecs::Location, ecs::NeedsComponent, ecs::Mood>()) {
			const glm::vec2 standing(devMetersFromLanding(location.point));
			out << (first ? "" : ",");
			first = false;
			out << "{\"id\":" << static_cast<unsigned long long>(entity) << ",\"name\":\"" << jsonEscape(colonist.name) << "\""
				<< ",\"member\":" << (ecs::isColonyMember(*m_ctx.world, entity) ? "true" : "false") << ",\"x\":" << standing.x << ",\"y\":" << standing.y << pointField(entity);
			// The sun where he stands, which his is_night condition reads.
			out << ",\"isNight\":"
				<< (ecs::isNight(ecs::dayPhaseOf(time.sunAt(location.point), ecs::kCivilTwilightElevationRadians)) ? "true" : "false") << ",\"traits\":[";
			if (const auto* traits = m_ctx.world->getComponent<ecs::Traits>(entity)) {
				for (size_t i = 0; i < traits->ids.size(); ++i) {
					out << (i > 0 ? "," : "") << "\"" << jsonEscape(traits->ids[i]) << "\"";
				}
			}
			out << "],\"needs\":{";
			for (size_t slot = 0; slot < needs.all().size(); ++slot) {
				out << (slot > 0 ? "," : "") << "\"" << jsonEscape(needs.nameOf(slot)) << "\":" << needs.at(slot).value;
			}
			out << "},\"mood\":{\"value\":" << mood.value << ",\"target\":" << mood.target << ",\"band\":\""
				<< jsonEscape(assets::MoodConfig::Get().bands()[mood.band].name) << "\",\"cause\":";
			switch (mood.cause.kind) {
				case ecs::MoodCauseKind::None:
					out << "null";
					break;
				case ecs::MoodCauseKind::Need:
					out << "{\"need\":\"" << jsonEscape(needs.nameOf(mood.cause.needSlot)) << "\"}";
					break;
				case ecs::MoodCauseKind::Thought:
					out << "{\"thought\":" << mood.cause.thought << "}";
					break;
			}
			out << "}";
			serializeEpisodes(out, entity);
			if (const auto* attributes = m_ctx.world->getComponent<ecs::Attributes>(entity)) {
				out << ",\"attributes\":{";
				for (size_t i = 0; i < ecs::kAttributeFields.size(); ++i) {
					const ecs::AttributeField& field = ecs::kAttributeFields[i];
					out << (i > 0 ? "," : "") << "\"" << field.id << "\":" << attributes->*(field.value);
				}
				out << "}";
			}
			if (const auto* body = m_ctx.world->getComponent<ecs::Body>(entity)) {
				out << ",\"body\":{";
				for (const ecs::BodyField& field : ecs::kBodyFields) {
					out << "\"" << field.id << "\":" << body->*(field.value) << ",";
				}
				out << "\"skin\":" << static_cast<int>(body->skin) << ",\"hairColor\":" << static_cast<int>(body->hairColor);
				const assets::AssetDefinition* human = assets::AssetRegistry::Get().getDefinition(std::string(ecs::kHumanDefinition));
				if (human != nullptr && human->figure != nullptr) {
					const assets::BodyParameters person = ecs::bodyParameters(*body, *human->figure);
					out << ",\"skinHex\":\"" << assets::formatRgbHexColor(person.skin) << "\",\"hairColorHex\":\"" << assets::formatRgbHexColor(person.hairColor) << "\",\"hairStyle\":\""
						<< jsonEscape(person.hairStyle) << "\",\"beard\":\"" << assets::kBeardNames[static_cast<size_t>(person.beard)] << "\"";
				}
				out << "}";
			}
			if (const auto* inventory = m_ctx.world->getComponent<ecs::Inventory>(entity)) {
				out << ",\"worn\":" << wornJson(*m_ctx.world, *inventory) << ",\"changing\":" << clothesChangeJson(*m_ctx.world, entity);
			}
			// The stance PostureSystem settled for him at the last tick.
			if (const auto* posture = m_ctx.world->getComponent<ecs::Posture>(entity)) {
				out << ",\"posture\":" << (posture->name.empty() ? std::string("null") : "\"" + jsonEscape(posture->name) + "\"")
					<< ",\"postureForced\":" << (posture->forced.has_value() ? "true" : "false");
			}
			if (const auto* thoughts = m_ctx.world->getComponent<ecs::Thoughts>(entity)) {
				serializeThoughts(out, *thoughts);
			}
			if (const auto* action = m_ctx.world->getComponent<ecs::Action>(entity)) {
				out << ",\"action\":\"" << ecs::actionName(*action) << "\"";
			}
			// Where he last slept, ate, and worked, and which of them, or none, he idles about.
			if (const auto* memory = m_ctx.world->getComponent<ecs::Memory>(entity)) {
				const ecs::LastPlaces& last = memory->lastPlaces;
				const auto			   metersJson = [](const std::optional<world::WorldPoint>& place) {
					return devMetersJson(place.value_or(world::WorldPoint{}));
				};
				out << ",\"lastPlaces\":{\"slept\":" << metersJson(last.slept) << ",\"ate\":" << metersJson(last.ate)
					<< ",\"worked\":" << metersJson(last.worked) << "},\"idlesAbout\":";
				if (last.idle.has_value()) {
					const std::optional<assets::CandidateSource>& source = last.idle->drawnFrom;
					out << "{\"at\":" << devMetersJson(last.idle->position) << ",\"drawn\":"
						<< (source == assets::CandidateSource::PlaceSlept	 ? "\"slept\""
							: source == assets::CandidateSource::PlaceAte	 ? "\"ate\""
							: source == assets::CandidateSource::PlaceWorked ? "\"worked\""
																			 : "null")
						<< "}";
				} else {
					out << "null";
				}
			}
			// The urgent needs he knows no source of, whatever he is doing.
			const auto* trace = m_ctx.world->getComponent<ecs::DecisionTrace>(entity);
			if (trace != nullptr) {
				out << ",\"needsWithNoSource\":[";
				const char* separator = "";
				for (std::size_t slot = 0; slot < needs.all().size(); ++slot) {
					if ((trace->needsWithNoSource & ecs::slotBit(slot)) != 0) {
						out << separator << "\"" << jsonEscape(needs.nameOf(slot)) << "\"";
						separator = ",";
					}
				}
				out << "]";
			}
			// Where his task sends him and what it works on there (a stand point beside its target, or the target itself),
			// and a running chain by its chain id and the step it is on, the outermost chain's.
			if (const auto* task = m_ctx.world->getComponent<ecs::Task>(entity); task != nullptr && task->isActive()) {
				const std::string reason = m_ctx.entries != nullptr ? ecs::taskReason(*m_ctx.entries, *task) : task->reason;
				out << ",\"task\":{\"reason\":\"" << jsonEscape(reason) << "\",\"standPoint\":" << devMetersJson(task->targetPosition)
					<< ",\"workTarget\":" << devMetersJson(task->workTarget());
				if (task->chain.active() && m_ctx.entries != nullptr &&
					task->chain.frames[0].chain.index < m_ctx.entries->chains.size()) {
					out << ",\"chain\":\"" << jsonEscape(m_ctx.entries->chains[task->chain.frames[0].chain.index].id)
						<< "\",\"step\":" << static_cast<int>(task->chain.frames[0].step);
				}
				out << "}";
			}
			serializeMovement(out, entity, location.point);
			if (const auto* inv = m_ctx.world->getComponent<ecs::Inventory>(entity)) {
				// Aggregate hands + backpack so each defName appears once (no duplicate keys).
				std::vector<ecs::ItemStack> carried = inv->items;
				if (inv->leftHand.has_value()) {
					carried.push_back(*inv->leftHand);
				}
				// Two-handed items mirror in both hands; don't double-count.
				if (inv->rightHand.has_value() && !(inv->leftHand.has_value() && inv->leftHand->defName == inv->rightHand->defName &&
													ecs::itemIsTwoHand(assets::AssetRegistry::Get(), inv->leftHand->defName))) {
					carried.push_back(*inv->rightHand);
				}
				out << ",\"inventory\":" << totalsJson(carried);

				// Hands and belt, broken out explicitly so the carry surfaces (armful vs belted tool)
				// are visible -- the aggregate above folds hands into the same map as the backpack, so
				// it can't tell a held axe from a stowed one. A two-hand armful mirrors both hands; show
				// the single logical stack.
				auto handJson = [&](const std::optional<ecs::ItemStack>& hand) {
					if (hand.has_value()) {
						out << "{\"" << jsonEscape(hand->defName) << "\":" << hand->quantity << "}";
					} else {
						out << "null";
					}
				};
				out << ",\"hands\":{\"left\":";
				handJson(inv->leftHand);
				out << ",\"right\":";
				handJson(inv->rightHand);
				out << "},\"belt\":[";
				bool firstBelt = true;
				for (const auto& slot : inv->belt) {
					if (slot.has_value()) {
						out << (firstBelt ? "" : ",") << "\"" << jsonEscape(slot->defName) << "\"";
						firstBelt = false;
					}
				}
				out << "]";

				out << ",\"cargoKg\":" << ecs::carriedCargoMassKg(*inv, assets::AssetRegistry::Get())
					<< ",\"carryCapacityKg\":" << inv->carryCapacityKg;
			}
			out << "}";
		}
		out << "]}";
	}

	void DevCommandHandler::serializeConstruction(std::ostringstream& out) {
		// Emit a StructureBlueprint's required/delivered material maps + progress (shared by the
		// foundation and wall serializers, which carry the same material bookkeeping).
		auto emitMaterialProgress = [](std::ostringstream& os, const ecs::StructureBlueprint& bp) {
			os << ",\"required\":{";
			bool firstReq = true;
			for (const auto& [defName, qty] : bp.required) {
				os << (firstReq ? "" : ",") << "\"" << jsonEscape(defName) << "\":" << qty;
				firstReq = false;
			}
			os << "},\"delivered\":{";
			bool firstDel = true;
			for (const auto& [defName, qty] : bp.delivered) {
				os << (firstDel ? "" : ",") << "\"" << jsonEscape(defName) << "\":" << qty;
				firstDel = false;
			}
			os << "},\"progress\":" << bp.progress() << ",\"workDone\":" << bp.workDone << ",\"workTotal\":" << bp.workTotal
			   << ",\"teardownBegun\":" << (bp.teardownBegun ? "true" : "false");
		};

		// The phase a blueprint is in, as the foundation and opening entries name it.
		const auto phaseName = [](ecs::StructureBlueprint::BuildPhase phase) {
			switch (phase) {
				case ecs::StructureBlueprint::BuildPhase::Clearing: return "Clearing";
				case ecs::StructureBlueprint::BuildPhase::AwaitingMaterials: return "AwaitingMaterials";
				case ecs::StructureBlueprint::BuildPhase::UnderConstruction: return "UnderConstruction";
				case ecs::StructureBlueprint::BuildPhase::Complete: return "Complete";
			}
			return "Clearing";
		};

		// What an entity's blueprint adds to a foundation's or opening's entry: its phase and material progress.
		const BlueprintFragment blueprintFragment = [&](ecs::EntityID entity) {
			std::ostringstream fragment;
			if (const auto* bp = m_ctx.world->getComponent<ecs::StructureBlueprint>(entity)) {
				fragment << ",\"phase\":\"" << phaseName(bp->phase) << "\",\"demolishing\":" << (bp->demolishing ? "true" : "false");
				emitMaterialProgress(fragment, *bp);
			}
			return fragment.str();
		};

		const auto& cworld = m_ctx.drawing->world();
		out << "{\"foundations\":[";
		bool first = true;
		for (const auto& foundation : cworld.foundations()) {
			out << (first ? "" : ",");
			first = false;
			out << "{\"id\":" << static_cast<unsigned long long>(foundation.id) << ",\"material\":\"" << jsonEscape(foundation.material)
				<< "\",\"state\":\"" << (foundation.state == construction::FoundationState::Built ? "Built" : "Blueprint")
				<< "\",\"entity\":" << static_cast<unsigned long long>(foundation.entity) << ",\"area\":" << cworld.areaSquareMeters(foundation.id);

			out << ",\"corners\":" << cornersJson(foundation.ring) << ",\"holes\":" << holesJson(foundation.holes)
				<< ",\"pendingRemoval\":" << cworld.pendingRemovalOf(foundation.id)
				<< ",\"floorBearingDegrees\":" << construction::floorBearingDegrees(foundation.floorDirection);

			// Include material progress from the ECS mirror entity's StructureBlueprint
			if (foundation.entity != ecs::kInvalidEntity) {
				out << blueprintFragment(foundation.entity);
			}

			out << "}";
		}

		// Wall segments with build state, material, endpoints (mm -> meters), and material progress
		out << "],\"walls\":[";
		bool firstWall = true;
		for (const auto& seg : cworld.segments()) {
			out << (firstWall ? "" : ",");
			firstWall = false;

			const auto* v0 = cworld.getVertex(seg.v0);
			const auto* v1 = cworld.getVertex(seg.v1);
			out << "{\"id\":" << static_cast<unsigned long long>(seg.id) << ",\"material\":\"" << jsonEscape(seg.material) << "\",\"state\":\""
				<< (seg.state == construction::FoundationState::Built ? "Built" : "Blueprint") << "\",\"entity\":"
				<< static_cast<unsigned long long>(seg.entity);
			if (v0 != nullptr) {
				const glm::dvec2 start = devMetersFromLanding(v0->point);
				out << ",\"x0\":" << start.x << ",\"y0\":" << start.y;
			}
			if (v1 != nullptr) {
				const glm::dvec2 end = devMetersFromLanding(v1->point);
				out << ",\"x1\":" << end.x << ",\"y1\":" << end.y;
			}

			// Material progress from ECS mirror entity's StructureBlueprint
			if (seg.entity != ecs::kInvalidEntity) {
				if (const auto* bp = m_ctx.world->getComponent<ecs::StructureBlueprint>(seg.entity)) {
					out << ",\"demolishing\":" << (bp->demolishing ? "true" : "false");
					emitMaterialProgress(out, *bp);
				}
			}

			out << "}";
		}

		// Openings: the wall each is on, where along it, that point in meters from the landing, its build state and, with an entity, its phase and progress.
		out << "],\"openings\":" << openingsJson(cworld, blueprintFragment) << ",\"removals\":" << removalsJson(cworld, blueprintFragment)
			<< ",\"fields\":" << fieldsJson(
				   m_ctx.simulation->fields(),
				   m_ctx.world->getSystem<ecs::StripSystem>(),
				   m_ctx.world->getSystem<ecs::CropSystem>(),
				   m_ctx.simulation->workedGround()
			   )
			<< "}";
	}

	void DevCommandHandler::serializeStations(std::ostringstream& out) {
		out << "{\"stations\":[";
		bool first = true;
		for (auto [entity, workQueue, location] : m_ctx.world->view<ecs::WorkQueue, ecs::Location>()) {
			const glm::vec2 meters(devMetersFromLanding(location.point));
			if (!ecs::isInstalledStation(*m_ctx.world, entity)) {
				continue;
			}
			out << (first ? "" : ",");
			first = false;
			out << "{\"id\":" << static_cast<unsigned long long>(entity) << ",\"x\":" << meters.x << ",\"y\":" << meters.y << pointField(entity)
				<< ",\"turnDegrees\":" << turnDegreesOf(*m_ctx.world, entity) << useFields(*m_ctx.world, entity);

			out << ",\"jobs\":[";
			bool firstJob = true;
			for (const auto& job : workQueue.jobs) {
				out << (firstJob ? "" : ",") << "{\"recipe\":\"" << jsonEscape(job.recipeDefName) << "\",\"completed\":" << job.completed
					<< ",\"quantity\":" << job.quantity << ",\"workDone\":" << job.workDone << ",\"onlyMaterial\":\""
					<< jsonEscape(assets::AssetRegistry::Get().getDefName(job.onlyMaterial)) << "\",\"material\":\""
					<< jsonEscape(assets::AssetRegistry::Get().getDefName(job.material())) << "\"}";
				firstJob = false;
			}
			out << "]";

			// Material store: what the station physically holds for the queued recipe.
			if (const auto* inv = m_ctx.world->getComponent<ecs::Inventory>(entity)) {
				out << ",\"store\":" << totalsJson(inv->items);
			}
			out << "}";
		}
		out << "]}";
	}

	void DevCommandHandler::serializeStorage(std::ostringstream& out) {
		out << "{\"storages\":[";
		bool first = true;
		for (auto [entity, storageConfig, location, inventory] : m_ctx.world->view<ecs::StorageConfiguration, ecs::Location, ecs::Inventory>()) {
			const glm::vec2 meters(devMetersFromLanding(location.point));
			out << (first ? "" : ",");
			first = false;

			// Attempt to look up the defName from an Appearance or Structure component;
			// fall back to empty string if neither is present.
			std::string defName;
			if (const auto* appearance = m_ctx.world->getComponent<ecs::Appearance>(entity)) {
				defName = appearance->defName;
			}

			out << "{\"id\":" << static_cast<unsigned long long>(entity) << ",\"defName\":\"" << jsonEscape(defName) << "\",\"x\":"
				<< meters.x << ",\"y\":" << meters.y << pointField(entity) << ",\"turnDegrees\":" << turnDegreesOf(*m_ctx.world, entity) << useFields(*m_ctx.world, entity);

			// Inventory contents (backpack only; storage containers don't use hand slots)
			out << ",\"inventory\":" << totalsJson(inventory.items) << ",\"slots\":" << inventory.getSlotCount() << ",\"maxSlots\":" << inventory.maxCapacity;

			// Storage rules
			const auto writeRules = [&out](const std::vector<ecs::StorageRule>& rules) {
				bool firstRule = true;
				for (const ecs::StorageRule& rule : rules) {
					out << (firstRule ? "" : ",");
					firstRule = false;
					out << "{\"item\":\"" << jsonEscape(rule.defName) << "\",\"category\":\"" << assets::itemCategoryName(rule.category)
						<< "\",\"priority\":\"" << ecs::storagePriorityToString(rule.priority) << "\",\"min\":" << rule.minAmount
						<< ",\"max\":" << rule.maxAmount << "}";
				}
			};
			out << ",\"rules\":[";
			writeRules(storageConfig.rules);
			// The values kept for categories and items that aren't taken; none of these takes anything.
			out << "],\"untakenCategories\":[";
			writeRules(storageConfig.untakenCategories);
			out << "],\"refused\":[";
			bool firstRefused = true;
			for (const ecs::RefusedItem& refused : storageConfig.refusedItems) {
				out << (firstRefused ? "" : ",") << "\"" << jsonEscape(refused.defName) << "\"";
				firstRefused = false;
			}
			out << "]}";
		}
		out << "]}";
	}

	void DevCommandHandler::serializeMarks(std::ostringstream& out) {
		out << "{\"marks\":[";
		const auto* marks = m_ctx.world->tryGetSystem<ecs::MarkSystem>();
		bool		first = true;
		for (const auto& [target, mark] : marks != nullptr ? marks->registry().all() : std::map<ecs::MarkTarget, ecs::Mark>{}) {
			const std::string kind =
				m_ctx.entries != nullptr && mark.kind.valid() ? m_ctx.entries->marks[mark.kind.index].id : std::string();
			// A creature's mark is where the creature stands now, and names it by its key, and by its entity while it has one.
			world::WorldPoint at = mark.position;
			std::string		  creature;
			if (const ecs::AnimalKey* marked = mark.creature()) {
				creature = ",\"animal\":{\"chunk\":\"" + world::chunkText(marked->chunk) + "\",\"group\":" + std::to_string(marked->group) +
						   ",\"number\":" + std::to_string(marked->number) + "}";
				if (const ecs::EntityID entity = m_ctx.world->liveAnimals().find(*marked); entity != ecs::kInvalidEntity) {
					at = ecs::placeOf(*m_ctx.world, entity);
					creature += ",\"entity\":" + std::to_string(static_cast<unsigned long long>(entity));
				}
			}
			const glm::dvec2 meters = devMetersFromLanding(at);
			out << (first ? "" : ",") << "{\"kind\":\"" << jsonEscape(kind) << "\",\"def\":\""
				<< jsonEscape(assets::AssetRegistry::Get().getDefName(mark.defNameId)) << "\"" << creature << ",\"x\":" << meters.x
				<< ",\"y\":" << meters.y << ",\"at\":" << devPointJson(at) << ",\"placedAt\":" << mark.placedAt << ",\"state\":\""
				<< ecs::markWaitName(mark.wait) << "\",\"goal\":" << mark.goalId << ",\"player\":" << (mark.byPlayer ? "true" : "false")
				<< ",\"regions\":[";
			for (std::size_t index = 0; index < mark.regions.size(); ++index) {
				out << (index > 0 ? "," : "") << static_cast<unsigned long long>(mark.regions[index]);
			}
			out << "]}";
			first = false;
		}
		// How many waits and gone checks the mark system has read so far: two reads with nothing changed between show the same.
		const ecs::MarkSystem::Reads reads = marks != nullptr ? marks->reads() : ecs::MarkSystem::Reads{};
		out << "],\"reads\":{\"waits\":" << reads.waits << ",\"goneChecks\":" << reads.goneChecks << "}}";
	}

	void DevCommandHandler::serializeAnimals(std::ostringstream& out) {
		out << "{\"animals\":[";
		bool first = true;
		for (auto [entity, animal, location, appearance, task] :
			 m_ctx.world->view<ecs::WildAnimal, ecs::Location, ecs::Appearance, ecs::Task>()) {
			const glm::vec2 standing(devMetersFromLanding(location.point));
			const auto*		movement = m_ctx.world->getComponent<ecs::MovementTarget>(entity);
			out << (first ? "" : ",") << "{\"id\":" << static_cast<unsigned long long>(entity) << ",\"def\":\"" << jsonEscape(appearance.defName)
				<< "\",\"x\":" << standing.x << ",\"y\":" << standing.y << pointField(entity) << ",\"task\":\"" << jsonEscape(task.reason)
				<< "\",\"walking\":" << (movement != nullptr && movement->active ? "true" : "false") << "}";
			first = false;
		}
		out << "]}";
	}

	void DevCommandHandler::serializeTime(std::ostringstream& out) {
		const auto&					   timeSystem = m_ctx.world->getSystem<ecs::TimeSystem>();
		const worldgen::ClockReading   reading = timeSystem.clockReading();
		const ecs::ClockTime		   clock = timeSystem.clockTime();
		const auto					   finiteOrNull = [](double value) { return std::isfinite(value) ? std::format("{}", value) : std::string("null"); };
		out << std::setprecision(std::numeric_limits<double>::max_digits10) << "{\"day\":" << reading.dayNumber << ",\"clock\":\""
			<< std::format("{:02}:{:02}", clock.minuteOfDay / 60, clock.minuteOfDay % 60) << "\",\"secondsSinceMidnight\":"
			<< reading.secondsSinceMidnight << ",\"solarDaySeconds\":" << finiteOrNull(timeSystem.solarDaySeconds())
			<< ",\"yearSeconds\":" << timeSystem.yearSeconds() << ",\"simulationSeconds\":" << timeSystem.simulationSeconds()
			<< ",\"speed\":" << static_cast<int>(timeSystem.speed()) << ",\"paused\":" << (timeSystem.isPaused() ? "true" : "false")
			<< ",\"clockRate\":" << ecs::kClockRate;
		if (m_ctx.ticks != nullptr) {
			// Play against real time over the last second, which falls behind the speed chosen on a machine that can't keep up.
			out << ",\"timesNormalReached\":" << m_ctx.ticks->timesNormalReached();
		}
		if (m_ctx.nightShade != nullptr) {
			// The night shade's opacity as last drawn: 0 by day.
			out << ",\"light\":{\"alpha\":" << m_ctx.nightShade->lastAlpha() << "}";
		}
		if (m_ctx.camera != nullptr) {
			// The sun at the centre of the view, which the day dial shows, and the air there.
			const world::WorldPoint		  centre = m_ctx.camera->center();
			const glm::vec2				  centreMeters(devMetersFromLanding(centre));
			const worldgen::LatLon		  place = timeSystem.latLonAt(centre);
			const worldgen::SunState	  sun = timeSystem.sunAt(centre);
			const worldgen::SeasonState	  sunlight = worldgen::seasonAt(timeSystem.planetOrbit(), timeSystem.planetTime(), place);
			constexpr double			  kDegreesPerRadian = 180.0 / std::numbers::pi;
			out << ",\"view\":{\"x\":" << centreMeters.x << ",\"y\":" << centreMeters.y << ",\"latDeg\":" << place.latDeg << ",\"lonDeg\":" << place.lonDeg
				<< ",\"phase\":\"" << ecs::dayPhaseName(ecs::dayPhaseOf(sun, ecs::kCivilTwilightElevationRadians))
				<< "\",\"sunElevationDeg\":" << sun.elevationRadians * kDegreesPerRadian
				<< ",\"sunAzimuthDeg\":" << sun.azimuthRadians * kDegreesPerRadian << ",\"daylightFraction\":" << sun.daylightFraction
				<< ",\"sunlightPhaseRadians\":" << sunlight.phaseRadians << ",\"sunlightSwingFraction\":" << sunlight.swingFraction
				<< ",\"hasSeasonalSwing\":" << (sunlight.hasSeasonalSwing ? "true" : "false")
				<< ",\"dailyMeanTemperatureC\":" << m_ctx.world->getSystem<ecs::WeatherSystem>().dailyMeanTemperature(centre) << "}";
		}
		out << "}";
	}

	void DevCommandHandler::serializeLanding(std::ostringstream& out) {
		if (m_ctx.landing == nullptr) {
			out << "null";
			return;
		}
		const worldgen::globe::Landing&		  landing = *m_ctx.landing;
		const worldgen::globe::WatersideDrop& drop = landing.drop;
		const worldgen::LatLon				  origin = worldgen::globe::latLonOf(landing.origin);
		const glm::dvec2					  fromOrigin = world::offsetExact(landing.origin, drop.place);
		// Full double precision: the view is the check that a landing has not moved.
		out << std::setprecision(std::numeric_limits<double>::max_digits10) << "{\"landingLatDeg\":" << origin.latDeg
			<< ",\"landingLonDeg\":" << origin.lonDeg;

		const bool	river = landing.feature == worldgen::FreshWaterFeature::River;
		const bool	lake = landing.feature == worldgen::FreshWaterFeature::Lake;
		const char* feature = river ? "river" : (lake ? "lake" : "none");
		out << ",\"feature\":\"" << feature << "\",\"spawnXMeters\":" << fromOrigin.x << ",\"spawnYMeters\":" << fromOrigin.y
			<< ",\"featureDistanceMeters\":";
		if (river || lake) {
			out << drop.waterDistanceMeters;
		} else {
			out << "null";
		}

		const worldgen::TileId tile = landing.tile;
		if (!m_ctx.planet || !m_ctx.planet->grid || tile == worldgen::kInvalidTile) {
			// No planet available (test/fallback session): return coords only.
			out << ",\"biome\":null,\"waterClass\":null,\"riverInTile\":null}";
			return;
		}

		const worldgen::GeneratedWorld& planet = *m_ctx.planet;
		const bool haveBiome = (planet.validFields & static_cast<uint32_t>(worldgen::WorldField::Biome)) != 0;
		if (haveBiome && tile < planet.data.biome.size()) {
			const worldgen::Biome b = static_cast<worldgen::Biome>(planet.data.biome[tile]);
			out << ",\"biome\":\"" << worldgen::biomeToString(b) << "\"";
		} else {
			out << ",\"biome\":null";
		}

		// The verified class the landing resolution found, not the tile flags.
		out << ",\"waterClass\":\"" << worldgen::waterClassToString(landing.assessment.water) << "\"";
		const bool haveFlags = (planet.validFields & static_cast<uint32_t>(worldgen::WorldField::Flags)) != 0;
		if (haveFlags && tile < planet.data.flags.size()) {
			const bool riverInTile = (planet.data.flags[tile] & worldgen::kFlagRiver) != 0;
			out << ",\"riverInTile\":" << (riverInTile ? "true" : "false");
		} else {
			out << ",\"riverInTile\":null";
		}

		out << "}";
	}

	std::string DevCommandHandler::visibilityJson(std::optional<glm::dvec2> point) {
		const ecs::PlayerVisibilitySystem& visibility = m_ctx.world->getSystem<ecs::PlayerVisibilitySystem>();
		const vision::globe::SeenArea&	   seen		  = visibility.seenArea();
		std::ostringstream				   out;
		out << "{\"revealed\":" << (visibility.revealed() ? "true" : "false") << ",\"seenSquareMeters\":" << std::fixed
			<< std::setprecision(1) << seen.record().squareMeters() << ",\"ringsRegistered\":" << seen.ringsRegistered()
			<< ",\"openLegs\":" << seen.pending().openLegs << ",\"shapesWaiting\":" << seen.pending().shapesWaiting
			<< ",\"piecesWaiting\":" << seen.pending().piecesWaiting << ",\"shapesDropped\":" << seen.shapesDropped() << ",\"shapesSkipped\":" << seen.shapesSkipped()
			<< ",\"sweepsBuilt\":" << seen.sweepsBuilt() << ",\"sweepsWaiting\":" << seen.sweepsWaiting() << ",\"sweepsDropped\":" << seen.sweepPointsDropped()
			<< ",\"epoch\":" << seen.epoch();
		std::int64_t greatestRangeChangeMm = 0;
		for (auto [entity, colonist] : m_ctx.world->view<ecs::Colonist>()) {
			if (const vision::globe::SightFeed* feed = visibility.feedOf(entity)) {
				greatestRangeChangeMm = std::max(greatestRangeChangeMm, feed->greatestRangeChangeMm());
			}
		}
		out << ",\"greatestRangeChangeMm\":" << greatestRangeChangeMm;
		if (point.has_value()) {
			const world::WorldPoint asked = devPointFromLanding(*point);
			out << ",\"x\":" << point->x << ",\"y\":" << point->y << ",\"seen\":" << (visibility.isSeen(asked) ? "true" : "false")
			    << ",\"visible\":" << (visibility.isVisible(asked) ? "true" : "false");
		}
		out << "}";
		return out.str();
	}

	void DevCommandHandler::serializeThoughtTypes(std::ostringstream& out) {
		const ecs::ThoughtTypes& types = m_ctx.world->getSystem<ecs::ThoughtSystem>().types();
		out << "{\"types\":[";
		for (std::size_t index = 0; index < types.typeCount(); ++index) {
			const ecs::ThoughtType& type = types.type(static_cast<ecs::ThoughtEventTypeId>(index));
			out << (index > 0 ? "," : "") << "{\"name\":\"" << jsonEscape(type.name) << "\",\"label\":\"" << jsonEscape(ecs::thoughtTypeLabel(type)) << "\"}";
		}
		out << "]}";
	}

	void DevCommandHandler::serializeSummary(std::ostringstream& out) {
		size_t colonists = 0;
		for (auto colonistRow : m_ctx.world->view<ecs::ColonyMember>()) {
			(void)colonistRow;
			++colonists;
		}
		out << "{\"colonists\":" << colonists << ",\"foundations\":" << m_ctx.drawing->world().foundations().size()
			<< ",\"chunks\":" << m_ctx.ground->loader().madeCount()
			<< ",\"heldChunks\":" << thingHeldChunkCount(*m_ctx.ground) << "}";
	}

} // namespace world_sim
