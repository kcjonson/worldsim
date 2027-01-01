#include "OrderReplay.h"

#include "scenes/game/world/GameSimulation.h"
#include "scenes/game/world/construction/DoorSettingNames.h"
#include "scenes/game/world/construction/DrawingSystem.h"
#include "scenes/game/world/placement/PlacementSystem.h"

#include <assets/AssetRegistry.h>
#include <assets/TurnQuanta.h>
#include <construction/ConstructionWorld.h>
#include <ecs/ChunkHolding.h>
#include <ecs/FieldSeed.h>
#include <ecs/MarkRegistry.h>
#include <ecs/StorageChanges.h>
#include <ecs/UniqueItems.h>
#include <ecs/WorkPriorities.h>
#include <ecs/World.h>
#include <ecs/components/Appearance.h>
#include <ecs/components/Colonist.h>
#include <ecs/components/Location.h>
#include <ecs/components/Packaged.h>
#include <ecs/components/StorageConfiguration.h>
#include <ecs/components/WorkQueue.h>
#include <ecs/systems/AIDecisionSystem.h>
#include <ecs/systems/MarkSystem.h>
#include <ecs/systems/PlacedItemSystem.h>
#include <ecs/systems/TimeSystem.h>
#include <fields/FieldEntity.h>
#include <fields/FieldStore.h>
#include <world/coordinates/Frame.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <iterator>
#include <optional>
#include <span>
#include <string_view>
#include <utility>

namespace world_sim {

	namespace {

		constexpr const char* kNoThing = "nothing of its kind is there";
		constexpr const char* kNoColonist = "there is no such colonist";
		constexpr const char* kUnreadable = "its values can't be read";
		/// How far off a corner may be: floors that merged were each rounded again.
		constexpr double kSameCornerMeters = 0.01;

		/// One order given to one game. Each verb answers why it couldn't be given, or nothing.
		class Giving {
		  public:
			Giving(const RecordedLine& line, const OrderReplay::Args& to)
				: line(line),
				  to(to),
				  world(to.simulation.entities()) {}

			std::string give() {
				using Verb = std::string (Giving::*)();
				static constexpr std::array<std::pair<std::string_view, Verb>, 26> kVerbs = {{
					{"speed", &Giving::speed},
					{"mark", &Giving::mark},
					{"unmark", &Giving::unmark},
					{"craft", &Giving::craft},
					{"uncraft", &Giving::uncraft},
					{"store", &Giving::store},
					{"priority", &Giving::priority},
					{"owner", &Giving::owner},
					{"communal", &Giving::communal},
					{"control", &Giving::control},
					{"release", &Giving::release},
					{"move", &Giving::move},
					{"place", &Giving::place},
					{"pack", &Giving::pack},
					{"take_apart", &Giving::takeApart},
					{"cancel_take_apart", &Giving::cancelTakeApart},
					{"foundation", &Giving::foundation},
					{"wall", &Giving::wall},
					{"opening", &Giving::opening},
					{"door", &Giving::door},
					{"demolish", &Giving::demolish},
					{"field", &Giving::field},
					{"field_rows", &Giving::fieldRows},
					{"field_crop", &Giving::fieldCrop},
					{"field_name", &Giving::fieldName},
					{"field_remove", &Giving::fieldRemove},
				}};
				const auto verb = std::ranges::find(kVerbs, std::string_view(line.verb), [](const auto& known) { return known.first; });
				return verb != kVerbs.end() ? (this->*verb->second)() : "there is no way to give it";
			}

		  private:
			[[nodiscard]] std::string text(std::string_view name) const { return std::string(line.value(name)); }

			[[nodiscard]] std::optional<ecs::EntityID> colonist() {
				const auto place = readNumber(line.value("colonist"));
				if (!place) {
					return std::nullopt;
				}
				std::vector<ecs::EntityID> crew;
				world.visitEach<ecs::Colonist>([&crew](ecs::EntityID entity, const ecs::Colonist& /*person*/) {
					crew.push_back(entity);
					return true;
				});
				std::ranges::sort(crew);
				const auto index = static_cast<std::size_t>(*place);
				return index < crew.size() ? std::optional(crew[index]) : std::nullopt;
			}

			/// The nearest of its kind to where it stood, since what a colonist made may have come to rest elsewhere this time.
			[[nodiscard]] std::optional<ecs::EntityID> thing() {
				const auto at = readPoint(line.value("at"));
				if (!at) {
					return std::nullopt;
				}
				std::optional<ecs::EntityID> nearest;
				double						 nearestMeters = 0.0;
				world.visitEach<ecs::Appearance>([&](ecs::EntityID entity, const ecs::Appearance& appearance) {
					const auto* location = world.getComponent<ecs::Location>(entity);
					if (appearance.defName != line.value("thing") || location == nullptr) {
						return true;
					}
					const double meters = world::distanceMeters(location->point, *at);
					if (!nearest || meters < nearestMeters || (meters == nearestMeters && entity < *nearest)) {
						nearest = entity;
						nearestMeters = meters;
					}
					return true;
				});
				return nearest;
			}

			[[nodiscard]] static std::optional<std::pair<world::WorldPoint, world::WorldPoint>> twoPoints(std::string_view value) {
				const std::vector<std::string_view> parts = splitValue(value, ';');
				const auto							first = !parts.empty() ? readPoint(parts[0]) : std::nullopt;
				const auto							second = parts.size() == 2 ? readPoint(parts[1]) : std::nullopt;
				return first && second ? std::optional(std::pair(*first, *second)) : std::nullopt;
			}
			[[nodiscard]] static bool same(const world::WorldPoint& one, const world::WorldPoint& other) {
				return world::distanceMeters(one, other) < kSameCornerMeters;
			}

			[[nodiscard]] static bool hasSide(const world::PointRing& ring, const std::pair<world::WorldPoint, world::WorldPoint>& side) {
				for (std::size_t corner = 0; corner < ring.size(); ++corner) {
					if (same(ring[corner], side.first) && same(ring[(corner + 1) % ring.size()], side.second)) {
						return true;
					}
				}
				return false;
			}

			/// By two corners in a row, which no neighbour has in the same order: it goes round the other way.
			[[nodiscard]] std::optional<construction::FoundationId> floor(std::string_view value) {
				const auto corners = twoPoints(value);
				if (!corners) {
					return std::nullopt;
				}
				for (const construction::Foundation& floor : to.drawing.world().foundations()) {
					if (hasSide(floor.ring, *corners)) {
						return floor.id;
					}
				}
				return std::nullopt;
			}
			[[nodiscard]] std::optional<fields::FieldId> fieldNamed(std::string_view value) {
				const auto corners = twoPoints(value);
				if (!corners) {
					return std::nullopt;
				}
				for (const fields::Field& field : to.simulation.fields().all()) {
					if (hasSide(field.outline, *corners)) {
						return field.id;
					}
				}
				return std::nullopt;
			}
			[[nodiscard]] std::optional<construction::SegmentId> wallBetween(std::string_view value) {
				const auto							   ends = twoPoints(value);
				const construction::ConstructionWorld& built = to.drawing.world();
				if (!ends) {
					return std::nullopt;
				}
				for (const construction::WallSegment& wall : built.segments()) {
					if (same(built.getVertex(wall.v0)->point, ends->first) && same(built.getVertex(wall.v1)->point, ends->second)) {
						return wall.id;
					}
				}
				return std::nullopt;
			}

			[[nodiscard]] double now() { return world.getSystem<ecs::TimeSystem>().simulationSeconds(); }

			std::string speed() {
				const auto speed = readNumber(line.value("to"));
				if (!speed) {
					return kUnreadable;
				}
				world.getSystem<ecs::TimeSystem>().setSpeed(static_cast<ecs::GameSpeed>(static_cast<int>(*speed)));
				return {};
			}

			std::string mark() {
				const auto			kind = to.entries.findMark(line.value("kind"));
				const auto			at = readPoint(line.value("at"));
				const std::uint32_t defNameId = assets::AssetRegistry::Get().getDefNameId(text("thing"));
				ecs::MarkRegistry&	marks = world.getSystem<ecs::MarkSystem>().registry();
				if (!kind.valid() || !at) {
					return kUnreadable;
				}
				if (line.value("on") != "creature") {
					marks.mark(kind, defNameId, *at, now());
					return {};
				}
				const auto creature = readAnimal(line.value("animal"));
				if (!creature) {
					return kUnreadable;
				}
				const auto* location = world.getComponent<ecs::Location>(world.liveAnimals().find(*creature));
				if (location == nullptr) {
					return kNoThing;
				}
				marks.markCreature(kind, *creature, defNameId, location->point, now());
				return {};
			}
			std::string unmark() {
				const auto at = readPoint(line.value("at"));
				if (!at) {
					return kUnreadable;
				}
				ecs::MarkRegistry& marks = world.getSystem<ecs::MarkSystem>().registry();
				if (line.value("on") == "creature") {
					const auto creature = readAnimal(line.value("animal"));
					if (!creature) {
						return kUnreadable;
					}
					return marks.unmark(*creature) ? std::string() : "it has no mark";
				}
				const ecs::PlaceKey place = ecs::placeKey(*at, assets::AssetRegistry::Get().getDefNameId(text("thing")));
				return marks.unmark(place) ? std::string() : "it has no mark";
			}

			[[nodiscard]] std::uint32_t onlyMaterial() const {
				return line.value("only").empty() ? 0 : assets::AssetRegistry::Get().getDefNameId(text("only"));
			}
			[[nodiscard]] ecs::WorkQueue* queue() {
				const auto station = thing();
				return station ? world.getComponent<ecs::WorkQueue>(*station) : nullptr;
			}
			std::string craft() {
				ecs::WorkQueue* jobs = queue();
				const auto		count = readNumber(line.value("count"));
				if (jobs == nullptr) {
					return kNoThing;
				}
				if (!count) {
					return kUnreadable;
				}
				jobs->addJob(text("recipe"), static_cast<std::uint32_t>(*count), onlyMaterial());
				return {};
			}
			std::string uncraft() {
				ecs::WorkQueue* jobs = queue();
				return jobs != nullptr && jobs->removeJob(text("recipe"), onlyMaterial()) ? std::string() : "no such job is queued";
			}

			[[nodiscard]] static std::optional<std::vector<ecs::StorageRule>> storageRules(std::string_view value) {
				std::vector<ecs::StorageRule> rules;
				for (const std::string_view rule : splitValue(value, ';')) {
					const std::vector<std::string_view> parts = splitValue(rule, ':');
					std::array<double, 4>				numbers{};
					for (std::size_t part = 0; part < numbers.size(); ++part) {
						const auto number = parts.size() == numbers.size() + 1 ? readNumber(parts[part + 1]) : std::nullopt;
						if (!number) {
							return std::nullopt;
						}
						numbers[part] = *number;
					}
					rules.push_back(
						{.defName = std::string(parts[0]),
						 .category = static_cast<assets::ItemCategory>(static_cast<int>(numbers[0])),
						 .priority = static_cast<ecs::StoragePriority>(static_cast<int>(numbers[1])),
						 .minAmount = static_cast<std::uint32_t>(numbers[2]),
						 .maxAmount = static_cast<std::uint32_t>(numbers[3])}
					);
				}
				return rules;
			}
			[[nodiscard]] static std::optional<std::vector<ecs::RefusedItem>> refusedItems(std::string_view value) {
				std::vector<ecs::RefusedItem> refused;
				for (const std::string_view item : splitValue(value, ';')) {
					const std::vector<std::string_view> parts = splitValue(item, ':');
					const auto							category = parts.size() == 2 ? readNumber(parts[1]) : std::nullopt;
					if (!category) {
						return std::nullopt;
					}
					refused.push_back(
						{.defName = std::string(parts[0]), .category = static_cast<assets::ItemCategory>(static_cast<int>(*category))}
					);
				}
				return refused;
			}
			std::string store() {
				const auto container = thing();
				auto*	   storage = container ? world.getComponent<ecs::StorageConfiguration>(*container) : nullptr;
				if (storage == nullptr) {
					return kNoThing;
				}
				auto rules = storageRules(line.value("rules"));
				auto refused = refusedItems(line.value("refused"));
				auto untaken = storageRules(line.value("untaken"));
				if (!rules || !refused || !untaken) {
					return kUnreadable;
				}
				storage->rules = std::move(*rules);
				storage->refusedItems = std::move(*refused);
				storage->untakenCategories = std::move(*untaken);
				ecs::storageChanged(world);
				return {};
			}

			std::string priority() {
				const std::span<const assets::WorkRow> rows = to.entries.workRows;
				ecs::EntityID						   column = ecs::kEveryone;
				if (line.value("colonist") != "everyone") {
					const auto person = colonist();
					if (!person) {
						return kNoColonist;
					}
					column = *person;
				}
				for (std::uint32_t row = 0; row < rows.size(); ++row) {
					if (ecs::workPriorityOf(world, column, {row}).setHere) {
						ecs::clearWorkPriority(world, rows, column, {row});
					}
				}
				for (const std::string_view set : splitValue(line.value("rows"), ';')) {
					const std::size_t	   colon = set.rfind(':');
					const auto			   row = to.entries.findWorkRow(set.substr(0, colon));
					const std::string_view value = colon != std::string_view::npos ? set.substr(colon + 1) : std::string_view();
					const auto			   number = readNumber(value);
					if (!row.valid() || (!number && value != "off")) {
						return kUnreadable;
					}
					ecs::setWorkPriority(
						world,
						rows,
						column,
						row,
						number ? ecs::WorkPrioritySetting{.value = static_cast<int>(*number)} : ecs::kWorkForbidden
					);
				}
				return {};
			}

			std::string owner() {
				const auto owned = thing();
				if (!owned) {
					return kNoThing;
				}
				ecs::EntityID person = ecs::kInvalidEntity;
				if (line.value("colonist") != "none") {
					const auto named = colonist();
					if (!named) {
						return kNoColonist;
					}
					person = *named;
				}
				ecs::giveTo(world, *owned, person);
				return {};
			}
			std::string communal() {
				const auto bed = thing();
				if (!bed) {
					return kNoThing;
				}
				ecs::setCommunal(world, *bed);
				return {};
			}

			std::string control() {
				const auto person = colonist();
				if (!person) {
					return kNoColonist;
				}
				return world.getSystem<ecs::AIDecisionSystem>().enterControl(*person) == ecs::AIDecisionSystem::OrderRefusal::None
						   ? std::string()
						   : "he can't be controlled now";
			}
			std::string release() {
				const auto person = colonist();
				if (!person) {
					return kNoColonist;
				}
				world.getSystem<ecs::AIDecisionSystem>().releaseControl(*person);
				return {};
			}
			std::string move() {
				const auto person = colonist();
				const auto goal = readPoint(line.value("to"));
				if (!person) {
					return kNoColonist;
				}
				if (!goal) {
					return kUnreadable;
				}
				return world.getSystem<ecs::AIDecisionSystem>().issuePlayerMoveOrder(*person, *goal) ? std::string()
																									 : "there is no way there";
			}

			std::string place() {
				const auto at = readPoint(line.value("at"));
				const auto rotation = readNumber(line.value("rotation"));
				if (!at || !rotation) {
					return kUnreadable;
				}
				const std::string	defName = text("thing");
				const std::uint32_t turn = assets::turnQuantaFromRadians(static_cast<float>(*rotation));
				const ecs::EntityID item = to.placement.spawnEntity(defName, *at, turn);
				if (PlacementSystem::isPartsDef(defName)) {
					world.getSystem<ecs::PlacedItemSystem>().items().setInstalled(
						item, defName, *at, assets::turnRadiansFromQuanta(turn), assets::AssetRegistry::Get()
					);
				}
				return {};
			}
			std::string pack() {
				const auto item = thing();
				if (!item) {
					return kNoThing;
				}
				ecs::Packaged packaged{.targetPosition = readPoint(line.value("to"))};
				if (const auto rotation = readNumber(line.value("rotation"))) {
					packaged.targetRotation = static_cast<float>(*rotation);
				}
				if (auto* held = world.getComponent<ecs::Packaged>(*item)) {
					packaged.beingCarried = held->beingCarried;
					*held = packaged;
				} else {
					ecs::package(world, *item, packaged);
				}
				return {};
			}

			std::string takeApart() {
				const auto item = thing();
				if (!item) {
					return kNoThing;
				}
				return to.simulation.takeApart(*item) ? std::string() : "it can't be taken apart";
			}
			std::string cancelTakeApart() {
				const auto item = thing();
				if (!item) {
					return kNoThing;
				}
				return to.simulation.cancelTakeApart(*item) ? std::string() : "there is no order to take back, or its work has begun";
			}

			std::string foundation() {
				const auto origin = readPoint(line.value("origin"));
				const auto outline = readRing(line.value("ring"));
				if (!origin || !outline) {
					return kUnreadable;
				}
				const world::Frame frame = world::Frame::at(*origin);
				if (std::string overlap = to.drawing.foundations().overlapRefusal(frame, *outline); !overlap.empty()) {
					return overlap;
				}
				const construction::CommitResult result = to.drawing.world().commitFoundation(frame, *outline, text("material"));
				if (!result.ok()) {
					return "the ground is taken, or its shape is refused";
				}
				to.drawing.foundations().spawnBlueprintEntity(result.id);
				return {};
			}
			std::string wall() {
				const auto origin = readPoint(line.value("origin"));
				const auto ends = readRing(line.value("ends"));
				if (!origin || !ends) {
					return kUnreadable;
				}
				const auto host = floor(line.value("floor"));
				if (!host && !line.value("floor").empty()) {
					return "its floor isn't there";
				}
				const auto done = to.drawing.devCommitWalls(
					world::Frame::at(*origin), *ends, text("material"), text("thickness"), host.value_or(construction::kInvalidFoundation), false
				);
				return done.committed > 0 ? std::string() : "something is in its way";
			}
			std::string opening() {
				const auto on = wallBetween(line.value("wall"));
				const auto along = readNumber(line.value("along"));
				if (!on || !along) {
					return "its wall isn't there";
				}
				const construction::OpeningId made =
					to.drawing.devCommitOpening(*on, static_cast<float>(*along), text("type"), text("thickness"), false);
				return made != construction::kInvalidOpening ? std::string() : "the wall doesn't take it";
			}

			[[nodiscard]] construction::OpeningId openingAt(construction::SegmentId wall) const {
				const double along = readNumber(line.value("along")).value_or(0.0);
				for (const construction::Opening& opening : to.drawing.world().openings()) {
					if (opening.segment == wall && std::abs(static_cast<double>(opening.t) - along) < 1e-3) {
						return opening.id;
					}
				}
				return construction::kInvalidOpening;
			}

			std::string door() {
				const auto on = wallBetween(line.value("wall"));
				const auto setting = doorSettingNamed(line.value("set"));
				if (!setting) {
					return kUnreadable;
				}
				return on && to.drawing.world().setDoorSetting(openingAt(*on), *setting) ? std::string() : "it isn't there";
			}

			std::string demolish() {
				DrawingSystem::DemolitionOrder order;
				if (const auto building = floor(line.value("building"))) {
					order = to.drawing.demolishBuilding(*building);
				} else if (const auto alone = floor(line.value("foundation"))) {
					order = to.drawing.demolishFoundation(*alone);
				} else if (const auto wall = wallBetween(line.value("wall"))) {
					order = to.drawing.demolishWall(*wall);
				} else if (const auto host = wallBetween(line.value("opening"))) {
					order = to.drawing.demolishOpening(openingAt(*host));
				}
				if (order.cancelledRemovalOrder != ecs::kInvalidEntity) {
					to.simulation.removeLater(order.cancelledRemovalOrder);
				}
				return order.given ? std::string() : "it isn't there";
			}

			std::string field() {
				const auto origin = readPoint(line.value("origin"));
				const auto ring = readRing(line.value("ring"));
				const auto rows = readNumber(line.value("rows"));
				if (!origin || !ring || !rows) {
					return kUnreadable;
				}
				return fields::makeField(
						   world,
						   to.simulation.fields(),
						   to.simulation.drawnAreas(),
						   world::Frame::at(*origin),
						   *ring,
						   static_cast<std::int32_t>(*rows)
				).refusal;
			}
			std::string fieldRows() {
				const auto rows = readNumber(line.value("rows"));
				if (!rows) {
					return kUnreadable;
				}
				return to.simulation.fields().setRows(fieldNamed(line.value("field")).value_or(fields::kInvalidField), static_cast<std::int32_t>(*rows));
			}
			std::string fieldCrop() {
				const std::string	plant = text("crop");
				const std::uint32_t crop = assets::AssetRegistry::Get().getDefNameId(plant);
				if (!plant.empty() && !ecs::seedOf(crop).has_value()) {
					return "nobody can grow that";
				}
				return to.simulation.fields().setCrop(fieldNamed(line.value("field")).value_or(fields::kInvalidField), crop);
			}
			std::string fieldName() {
				return to.simulation.fields().rename(fieldNamed(line.value("field")).value_or(fields::kInvalidField), text("name"));
			}
			std::string fieldRemove() {
				return fields::removeField(world, to.simulation.fields(), fieldNamed(line.value("field")).value_or(fields::kInvalidField));
			}

			const RecordedLine&		 line;
			const OrderReplay::Args& to;
			ecs::World&				 world;
		};

	} // namespace

	void OrderReplay::giveUntil(double seconds) {
		for (; next < with.orders.size() && with.orders[next].seconds <= seconds; ++next) {
			const RecordedOrder& order = with.orders[next];
			if (std::string why = Giving(order.line, with).give(); !why.empty()) {
				std::string text = textOf(order);
				text.pop_back(); // its line end
				refused.push_back(std::move(text) + ": " + why);
			}
		}
	}

} // namespace world_sim
