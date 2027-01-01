#include "PlayerState.h"

#include "scenes/game/world/construction/DoorSettingNames.h"

#include <assets/AssetRegistry.h>
#include <ecs/ColonyClothing.h>
#include <ecs/TakeApart.h>
#include <ecs/WorkPriorities.h>
#include <ecs/World.h>
#include <ecs/components/Appearance.h>
#include <ecs/components/Colonist.h>
#include <ecs/components/Communal.h>
#include <ecs/components/Location.h>
#include <ecs/components/Packaged.h>
#include <ecs/components/PlayerControlled.h>
#include <ecs/components/ResourceStack.h>
#include <ecs/components/Structure.h>
#include <ecs/components/StructureBlueprint.h>
#include <ecs/components/Task.h>
#include <ecs/components/Transform.h>
#include <ecs/components/UniqueItem.h>
#include <ecs/components/WildAnimal.h>
#include <ecs/components/WorkQueue.h>
#include <ecs/systems/MarkSystem.h>
#include <outfits/ColonyOutfits.h>

#include <algorithm>
#include <cstddef>
#include <iterator>

namespace world_sim {

	namespace {

		using Values = std::vector<std::pair<std::string, std::string>>;

		template <typename Key, typename Value>
		const Value* heldIn(const std::map<Key, Value>& table, const Key& key) {
			const auto found = table.find(key);
			return found != table.end() ? &found->second : nullptr;
		}

		std::vector<ecs::WorkPriorities::SetRow> prioritiesOf(const ecs::World& world, ecs::EntityID column) {
			const auto* priorities = world.getComponent<ecs::WorkPriorities>(column);
			return priorities != nullptr ? priorities->setRows : std::vector<ecs::WorkPriorities::SetRow>{};
		}

		bool sameRows(const std::vector<ecs::WorkPriorities::SetRow>& some, const std::vector<ecs::WorkPriorities::SetRow>& others) {
			return std::ranges::equal(some, others, [](const auto& one, const auto& other) {
				return one.row == other.row && one.setting == other.setting;
			});
		}

		bool sameRules(const std::vector<ecs::StorageRule>& some, const std::vector<ecs::StorageRule>& others) {
			return std::ranges::equal(some, others, [](const ecs::StorageRule& one, const ecs::StorageRule& other) {
				return one.defName == other.defName && one.category == other.category && one.priority == other.priority &&
					   one.minAmount == other.minAmount && one.maxAmount == other.maxAmount;
			});
		}

		bool sameStorage(const ecs::StorageConfiguration& one, const ecs::StorageConfiguration& other) {
			return sameRules(one.rules, other.rules) && sameRules(one.untakenCategories, other.untakenCategories) &&
				   one.refusedItems == other.refusedItems;
		}

		std::string itemValue(const std::string& defName, assets::ItemCategory category) {
			return defName + ':' + std::to_string(static_cast<int>(category));
		}

		std::string rulesValue(const std::vector<ecs::StorageRule>& rules) {
			std::string text;
			for (const ecs::StorageRule& rule : rules) {
				text += (text.empty() ? "" : ";") + itemValue(rule.defName, rule.category) + ':' +
						std::to_string(static_cast<int>(rule.priority)) + ':' + std::to_string(rule.minAmount) + ':' +
						std::to_string(rule.maxAmount);
			}
			return text;
		}

		/// Writes the orders of one gap between two updates.
		class Difference {
		  public:
			Difference(const PlayerState& before, const PlayerState& after, const assets::EntryLibrary& entries)
				: before(before),
				  after(after),
				  entries(entries) {}

			std::vector<RecordedLine> lines() {
				time();
				fieldsRemoved(); // first, since what is drawn next may lie there
				construction();
				things();
				fieldsMadeAndChanged();
				marks();
				stations();
				storageRules();
				owners();
				priorities();
				control();
				if (after.outfitsRevision != before.outfitsRevision) {
					unrecorded("outfits");
				}
				return std::move(written);
			}

		  private:
			void write(const char* verb, Values values) { written.push_back({.verb = verb, .values = std::move(values)}); }
			void unrecorded(const char* what) { write(kUnrecordedVerb, {{"what", what}}); }

			[[nodiscard]] std::string colonist(ecs::EntityID id) const {
				const auto found = after.colonists.find(id);
				return found != after.colonists.end() ? std::to_string(std::distance(after.colonists.begin(), found)) : "none";
			}
			/// As it stood before this gap, which is as the replay finds it, unless it came in it.
			[[nodiscard]] Values thing(ecs::EntityID id) const {
				const PlayerState::Thing* held = heldIn(before.things, id);
				held = held != nullptr ? held : heldIn(after.things, id);
				return held != nullptr ? Values{{"thing", held->defName}, {"at", pointValue(held->position)}} : Values{{"thing", ""}};
			}
			[[nodiscard]] static std::string corners(const world::PointRing& ring) {
				return ring.size() > 1 ? pointValue(ring[0]) + ';' + pointValue(ring[1]) : std::string();
			}
			[[nodiscard]] static std::string ends(const PlayerState::Wall& wall) {
				return pointValue(wall.from) + ';' + pointValue(wall.to);
			}

			void time() {
				if (after.speed != before.speed) {
					write("speed", {{"to", std::to_string(static_cast<int>(after.speed))}});
				}
			}

			[[nodiscard]] static bool isExtension(const PlayerState::Floor& floor) {
				return floor.extensionOf != construction::kInvalidFoundation;
			}
			/// A wall another's end lands on is gone, and its pieces are new.
			[[nodiscard]] static bool isPieceOf(const PlayerState::Wall& piece, const PlayerState::Wall& whole) {
				return piece.line == whole.line && piece.host == whole.host && (piece.from != whole.from || piece.to != whole.to);
			}

			// What is drawn is written in millimetres beside its frame's origin: places alone would give a corner back a
			// millimetre off.
			void construction() {
				plansCanceled(); // first, since what is drawn next may stand there
				for (const auto& [id, floor] : after.floors) {
					const PlayerState::Floor* held = heldIn(before.floors, id);
					if (held == nullptr && !isExtension(floor)) {
						write("foundation", {{"origin", pointValue(floor.origin)}, {"ring", ringValue(floor.ringMillimeters)}, {"material", floor.material}});
					} else if (held == nullptr || held->ring != floor.ring || held->holes != floor.holes ||
							   (floor.removalPending && !held->removalPending)) {
						unrecorded("foundation modified");
					} else if (held->removalPending && !floor.removalPending && !floor.orderedDown) {
						unrecorded("floor removal cancelled");
					}
				}
				for (const auto& [id, wall] : after.walls) {
					const bool cutFromAnother =
						std::ranges::any_of(before.walls, [&wall](const auto& held) { return isPieceOf(wall, held.second); });
					if (!before.walls.contains(id) && !cutFromAnother) {
						const PlayerState::Floor* host = heldIn(after.floors, wall.host);
						write(
							"wall",
							{{"origin", pointValue(wall.origin)},
							 {"ends", ringValue(wall.endsMillimeters)},
							 {"material", wall.material},
							 {"thickness", wall.thickness},
							 {"floor", host != nullptr ? corners(host->ring) : ""}}
						);
					}
				}
				for (const auto& [id, opening] : after.openings) {
					const PlayerState::Wall* wall = heldIn(after.walls, opening.wall);
					if (!before.openings.contains(id) && wall != nullptr) {
						write(
							"opening",
							{{"wall", ends(*wall)},
							 {"along", numberValue(static_cast<double>(opening.along))},
							 {"type", opening.type},
							 {"thickness", opening.thickness}}
						);
					}
					const PlayerState::Opening* held = heldIn(before.openings, id);
					if (wall != nullptr && opening.setting != (held != nullptr ? held->setting : construction::DoorSetting::Ordinary)) {
						write(
							"door",
							{{"wall", ends(*wall)},
							 {"along", numberValue(static_cast<double>(opening.along))},
							 {"set", std::string(doorSettingName(opening.setting))}}
						);
					}
				}
				demolitions();
			}

			template <typename Piece> [[nodiscard]] static bool orderedNow(const Piece* held, const Piece& piece) {
				return piece.orderedDown && (held == nullptr || !held->orderedDown);
			}
			/// Ordered down in this gap: a plan nobody has worked on is gone for it, and anything else is marked.
			[[nodiscard]] bool floorTaken(construction::FoundationId id) const {
				const PlayerState::Floor* held = heldIn(before.floors, id);
				const PlayerState::Floor* now = heldIn(after.floors, id);
				return now != nullptr ? orderedNow(held, *now) : held != nullptr;
			}
			/// Its extension goes with a floor.
			[[nodiscard]] bool takenWithFloor(construction::FoundationId host) const {
				const PlayerState::Floor* held = heldIn(before.floors, host);
				return floorTaken(host) || (held != nullptr && floorTaken(held->extensionOf));
			}
			[[nodiscard]] bool isCanceled(construction::SegmentId id, const PlayerState::Wall& held) const {
				return !after.walls.contains(id) && std::ranges::none_of(after.walls, [&](const auto& wall) {
					return !before.walls.contains(wall.first) && isPieceOf(wall.second, held);
				});
			}
			[[nodiscard]] bool wallTaken(construction::SegmentId id) const {
				const PlayerState::Wall* held = heldIn(before.walls, id);
				const PlayerState::Wall* now = heldIn(after.walls, id);
				return now != nullptr ? orderedNow(held, *now) : held != nullptr && isCanceled(id, *held);
			}
			void demolishFloor(construction::FoundationId id, const PlayerState::Floor& floor) {
				const auto standsOnIt = [&](const auto& wall) {
					const PlayerState::Floor* host = heldIn(before.floors, wall.second.host);
					return wall.second.host == id || (host != nullptr && host->extensionOf == id);
				};
				const bool hasWalls = std::ranges::any_of(before.walls, standsOnIt) || std::ranges::any_of(after.walls, standsOnIt);
				write("demolish", {{hasWalls ? "building" : "foundation", corners(floor.ring)}});
			}
			void demolishOpening(const PlayerState::Wall& wall, const PlayerState::Opening& opening) {
				write("demolish", {{"opening", ends(wall)}, {"along", numberValue(static_cast<double>(opening.along))}});
			}

			/// Told as it all stood before, which is as the replay finds it.
			void plansCanceled() {
				for (const auto& [id, floor] : before.floors) {
					if (!after.floors.contains(id) && !floorTaken(floor.extensionOf)) {
						demolishFloor(id, floor);
					}
				}
				for (const auto& [id, wall] : before.walls) {
					if (isCanceled(id, wall) && !takenWithFloor(wall.host)) {
						write("demolish", {{"wall", ends(wall)}});
					}
				}
				for (const auto& [id, opening] : before.openings) {
					const PlayerState::Wall* wall = heldIn(before.walls, opening.wall);
					if (!after.openings.contains(id) && wall != nullptr && !wallTaken(opening.wall) && !takenWithFloor(wall->host)) {
						demolishOpening(*wall, opening);
					}
				}
			}

			void demolitions() {
				const auto withdrawn = [](const auto* held, const auto& piece) {
					return held != nullptr && held->orderedDown && !piece.orderedDown;
				};
				bool anyWithdrawn = false;
				for (const auto& [id, floor] : after.floors) {
					const PlayerState::Floor* held = heldIn(before.floors, id);
					anyWithdrawn |= withdrawn(held, floor);
					if (orderedNow(held, floor) && !isExtension(floor)) {
						demolishFloor(id, floor);
					}
				}
				for (const auto& [id, wall] : after.walls) {
					const PlayerState::Wall* held = heldIn(before.walls, id);
					anyWithdrawn |= withdrawn(held, wall);
					if (held != nullptr && orderedNow(held, wall) && !takenWithFloor(wall.host)) {
						write("demolish", {{"wall", ends(wall)}});
					}
				}
				for (const auto& [id, opening] : after.openings) {
					const PlayerState::Opening* held = heldIn(before.openings, id);
					anyWithdrawn |= withdrawn(held, opening);
					const PlayerState::Wall* wall = heldIn(after.walls, opening.wall);
					if (held != nullptr && wall != nullptr && orderedNow(held, opening) && !takenWithFloor(wall->host) &&
						!wallTaken(opening.wall)) {
						demolishOpening(*wall, opening);
					}
				}
				if (anyWithdrawn) {
					unrecorded("demolition withdrawn");
				}
			}

			void things() {
				thingsGone(); // first, since what is placed next may stand there
				for (const auto& [id, thingNow] : after.things) {
					const PlayerState::Thing* held = heldIn(before.things, id);
					if (held == nullptr) {
						if (thingNow.packaged) {
							unrecorded("crate");
						} else {
							Values values = thing(id);
							values.emplace_back("rotation", numberValue(static_cast<double>(thingNow.rotation)));
							write("place", std::move(values));
						}
						continue;
					}
					// The order takes back the spot a crate waited for.
					const bool orderedApartNow = thingNow.orderedApart && !held->orderedApart;
					const bool boundElsewhere = held->installAt != thingNow.installAt || held->installRotation != thingNow.installRotation;
					if (thingNow.packaged && (!held->packaged || (boundElsewhere && !orderedApartNow))) {
						Values values = thing(id);
						if (thingNow.installAt) {
							values.emplace_back("to", pointValue(*thingNow.installAt));
						}
						if (thingNow.installRotation) {
							values.emplace_back("rotation", numberValue(static_cast<double>(*thingNow.installRotation)));
						}
						write("pack", std::move(values));
					} else if (held->packaged && !thingNow.packaged) {
						unrecorded("crate opened");
					}
					if (orderedApartNow) {
						write("take_apart", thing(id));
					} else if (held->orderedApart && !thingNow.orderedApart) {
						write("cancel_take_apart", thing(id));
					}
				}
			}
			/// Only what is made of nothing goes as the player orders it taken apart; the rest wait for a colonist. A site goes
			/// as its order is taken off, which tells of it.
			void thingsGone() {
				bool anyOther = false;
				for (const auto& [id, held] : before.things) {
					const assets::AssetDefinition* definition = assets::AssetRegistry::Get().getDefinition(held.defName);
					if (after.things.contains(id) || (definition != nullptr && definition->isSite())) {
						continue;
					}
					if (ecs::isMadeOfNothing(held.defName)) {
						write("take_apart", thing(id));
					} else {
						anyOther = true;
					}
				}
				if (anyOther) {
					unrecorded("thing gone");
				}
			}
			[[nodiscard]] bool isGone(ecs::EntityID id) const { return before.things.contains(id) && !after.things.contains(id); }

			void fieldsRemoved() {
				for (const auto& [id, held] : before.drawnFields) {
					if (!after.drawnFields.contains(id)) {
						write("field_remove", {{"field", corners(held.outline)}});
					}
				}
			}
			void fieldsMadeAndChanged() {
				for (const auto& [id, field] : after.drawnFields) {
					const fields::Field* held = heldIn(before.drawnFields, id);
					const Values		 which{{"field", corners(field.outline)}};
					if (held == nullptr) {
						write(
							"field",
							{{"origin", pointValue(field.frame.origin())},
							 {"ring", ringValue(field.ring)},
							 {"rows", std::to_string(field.rowMillidegrees)}}
						);
					} else if (held->rowMillidegrees != field.rowMillidegrees) {
						Values values = which;
						values.emplace_back("rows", std::to_string(field.rowMillidegrees));
						write("field_rows", std::move(values));
					}
					if (field.crop != (held != nullptr ? held->crop : 0U)) {
						Values values = which;
						values.emplace_back("crop", assets::AssetRegistry::Get().getDefName(field.crop)); // empty for none
						write("field_crop", std::move(values));
					}
					if (field.name != (held != nullptr ? held->name : fields::nameGiven(id))) {
						Values values = which;
						values.emplace_back("name", field.name);
						write("field_name", std::move(values));
					}
				}
			}

			void mark(const char* verb, const PlayerState::PlayersMark& mark) {
				Values values{
					{"kind", entries.marks[mark.kind.index].id},
					{"on", mark.creature ? "creature" : "thing"},
					{"thing", mark.defName},
					{"at", pointValue(mark.position)}
				};
				if (mark.creature) {
					values.emplace_back("animal", animalValue(*mark.creature));
				}
				write(verb, std::move(values));
			}
			void marks() {
				for (const auto& [target, held] : before.marks) {
					if (!after.marks.contains(target)) {
						mark("unmark", held);
					}
				}
				std::vector<const PlayerState::PlayersMark*> placed;
				for (const auto& [target, now] : after.marks) {
					const PlayerState::PlayersMark* held = heldIn(before.marks, target);
					if (held == nullptr || held->kind != now.kind) {
						placed.push_back(&now);
					}
				}
				// An area marks many at once, and goals are numbered in the order they were made.
				std::ranges::sort(placed, {}, &PlayerState::PlayersMark::goalId);
				for (const PlayerState::PlayersMark* one : placed) {
					mark("mark", *one);
				}
			}

			void stations() {
				static const PlayerState::Queue kNothing;
				for (const auto& [station, queue] : after.queues) {
					const PlayerState::Queue* earlier = heldIn(before.queues, station);
					const PlayerState::Queue& held = earlier != nullptr ? *earlier : kNothing;
					const auto				  job = [&](const char* verb, const PlayerState::Job& what, std::uint32_t count) {
						   Values values = thing(station);
						   values.emplace_back("recipe", what.recipe);
						   values.emplace_back(
							   "only", what.onlyMaterial != 0 ? assets::AssetRegistry::Get().getDefName(what.onlyMaterial) : std::string()
						   );
						   values.emplace_back("count", std::to_string(count));
						   write(verb, std::move(values));
					};
					const auto leftOf = [](const PlayerState::Queue& jobs, const PlayerState::Job& what) {
						const auto same = std::ranges::find_if(jobs, [&what](const PlayerState::Job& one) {
							return one.recipe == what.recipe && one.onlyMaterial == what.onlyMaterial;
						});
						return same != jobs.end() ? same->left : 0U;
					};
					// Taken off, and what is still wanted of it put on again.
					for (const PlayerState::Job& was : held) {
						if (leftOf(queue, was) < was.left) {
							job("uncraft", was, was.left);
						}
					}
					for (const PlayerState::Job& now : queue) {
						const std::uint32_t had = leftOf(held, now);
						if (now.left != had) {
							job("craft", now, now.left > had ? now.left - had : now.left);
						}
					}
				}
			}

			void storageRules() {
				for (const auto& [container, storage] : after.storage) {
					const ecs::StorageConfiguration* held = heldIn(before.storage, container);
					if (held == nullptr || sameStorage(*held, storage)) {
						continue; // a new one starts with its definition's
					}
					std::string refused;
					for (const ecs::RefusedItem& item : storage.refusedItems) {
						refused += (refused.empty() ? "" : ";") + itemValue(item.defName, item.category);
					}
					Values values = thing(container);
					values.emplace_back("rules", rulesValue(storage.rules));
					values.emplace_back("refused", refused);
					values.emplace_back("untaken", rulesValue(storage.untakenCategories));
					write("store", std::move(values));
				}
			}

			void owner(ecs::EntityID id, const std::string& whose) {
				// A garment or a tool lies in a pile or is held, so nothing here says which one it is.
				if (!before.things.contains(id) && !after.things.contains(id)) {
					unrecorded("owner of an item");
					return;
				}
				Values values = thing(id);
				values.emplace_back("colonist", whose);
				write("owner", std::move(values));
			}
			void owners() {
				for (const ecs::EntityID bed : after.communal) {
					if (!before.communal.contains(bed)) {
						write("communal", thing(bed));
					}
				}
				for (const auto& [id, now] : after.owners) {
					const ecs::Owner* held = heldIn(before.owners, id);
					if (held == nullptr || !(*held == now)) {
						owner(id, colonist(now.colonist));
					}
				}
				for (const auto& [id, held] : before.owners) {
					if (!after.owners.contains(id) && !after.communal.contains(id) && !isGone(id)) {
						owner(id, "none");
					}
				}
			}

			void column(const std::string& whose, const std::vector<ecs::WorkPriorities::SetRow>& rows) {
				std::string text;
				for (const auto& [row, setting] : rows) {
					text += (text.empty() ? "" : ";") + entries.workRows[row.index].id + ':' +
							(setting.forbidden ? std::string("off") : std::to_string(setting.value));
				}
				write("priority", {{"colonist", whose}, {"rows", text}});
			}
			void priorities() {
				// Everyone's column is written to each colonist's, so each says what it holds after it.
				const bool everyone = !sameRows(before.everyonesPriorities, after.everyonesPriorities);
				if (everyone) {
					column("everyone", after.everyonesPriorities);
				}
				for (const auto& [id, person] : after.colonists) {
					const PlayerState::Colonist* held = heldIn(before.colonists, id);
					if (held != nullptr && (everyone || !sameRows(held->priorities, person.priorities))) {
						column(colonist(id), person.priorities);
					}
				}
			}

			void control() {
				for (const auto& [id, person] : after.colonists) {
					const PlayerState::Colonist* held = heldIn(before.colonists, id);
					if (held == nullptr) {
						unrecorded("colonist");
						continue;
					}
					if (held->controlled != person.controlled) {
						write(person.controlled ? "control" : "release", {{"colonist", colonist(id)}});
					}
					if (person.controlled && person.walksTo && (!held->controlled || held->walksTo != person.walksTo)) {
						write("move", {{"colonist", colonist(id)}, {"to", pointValue(*person.walksTo)}});
					}
				}
			}

			const PlayerState&			before;
			const PlayerState&			after;
			const assets::EntryLibrary& entries;
			std::vector<RecordedLine>	written;
		};

	} // namespace

	PlayerState
	playerStateOf(const ecs::World& world, const construction::ConstructionWorld& construction, const fields::FieldStore& fields) {
		PlayerState					 state;
		const assets::AssetRegistry& registry = assets::AssetRegistry::Get();
		state.speed = world.getSystem<ecs::TimeSystem>().speed();

		for (const auto& [target, mark] : world.getSystem<ecs::MarkSystem>().registry().all()) {
			if (mark.byPlayer) {
				world::WorldPoint position = mark.position;
				const ecs::AnimalKey* creature = mark.creature();
				if (creature != nullptr) {
					const auto* location = world.getComponent<ecs::Location>(world.liveAnimals().find(*creature));
					position = location != nullptr ? location->point : position;
				}
				state.marks.emplace(
					target,
					PlayerState::PlayersMark{
						.kind = mark.kind,
						.defName = registry.getDefName(mark.defNameId),
						.position = position,
						.creature = creature != nullptr ? std::optional(*creature) : std::nullopt,
						.goalId = mark.goalId
					}
				);
			}
		}

		world.visitEach<ecs::WorkQueue>([&](ecs::EntityID station, const ecs::WorkQueue& queue) {
			PlayerState::Queue& jobs = state.queues[station];
			for (const ecs::CraftingJob& job : queue.jobs) {
				if (!job.isComplete()) {
					jobs.push_back({.recipe = job.recipeDefName, .onlyMaterial = job.onlyMaterial, .left = job.remaining()});
				}
			}
			return true;
		});
		world.visitEach<ecs::StorageConfiguration>([&](ecs::EntityID container, const ecs::StorageConfiguration& storage) {
			state.storage.emplace(container, storage);
			return true;
		});
		world.visitEach<ecs::Owner>([&](ecs::EntityID thing, const ecs::Owner& owner) {
			state.owners.emplace(thing, owner);
			return true;
		});
		world.visitEach<ecs::Communal>([&](ecs::EntityID bed, const ecs::Communal& /*tag*/) {
			state.communal.insert(bed);
			return true;
		});

		world.visitEach<ecs::Appearance>([&](ecs::EntityID entity, const ecs::Appearance& appearance) {
			const auto* location = world.getComponent<ecs::Location>(entity);
			const auto* rotation = world.getComponent<ecs::Rotation>(entity);
			if (location == nullptr || rotation == nullptr || world.hasComponent<ecs::Colonist>(entity) ||
				world.hasComponent<ecs::WildAnimal>(entity) || world.hasComponent<ecs::Structure>(entity) ||
				world.hasComponent<ecs::ResourceStack>(entity) || world.hasComponent<ecs::UniqueItem>(entity)) {
				return true;
			}
			const auto* packaged = world.getComponent<ecs::Packaged>(entity);
			state.things.emplace(
				entity,
				PlayerState::Thing{
					.defName = appearance.defName,
					.position = location->point,
					.rotation = rotation->radians,
					.packaged = packaged != nullptr,
					.installAt = packaged != nullptr ? packaged->targetPosition : std::nullopt,
					.installRotation = packaged != nullptr ? packaged->targetRotation : std::nullopt,
					.orderedApart = ecs::isOrderedApart(world, entity),
				}
			);
			return true;
		});

		world.visitEach<ecs::Colonist>([&](ecs::EntityID colonist, const ecs::Colonist& /*person*/) {
			const auto* task = world.getComponent<ecs::Task>(colonist);
			state.colonists.emplace(
				colonist,
				PlayerState::Colonist{
					.priorities = prioritiesOf(world, colonist),
					.controlled = world.hasComponent<ecs::PlayerControlled>(colonist),
					.walksTo =
						task != nullptr && task->state == ecs::TaskState::Moving ? std::optional(task->targetPosition) : std::nullopt,
				}
			);
			return true;
		});
		// The Everyone column is on an entity of its own.
		world.visitEach<ecs::WorkPriorities>([&](ecs::EntityID holder, const ecs::WorkPriorities& priorities) {
			if (!world.hasComponent<ecs::Colonist>(holder)) {
				state.everyonesPriorities = priorities.setRows;
			}
			return true;
		});

		const auto orderedDown = [&world](ecs::EntityID entity) {
			const auto* blueprint = world.getComponent<ecs::StructureBlueprint>(entity);
			return blueprint != nullptr && blueprint->demolishing;
		};
		for (const construction::Foundation& floor : construction.foundations()) {
			state.floors.emplace(
				floor.id,
				PlayerState::Floor{
					.ring = floor.ring,
					.ringMillimeters = floor.ringMillimeters,
					.origin = construction.structureFrame(floor.structure).origin(),
					.holes = floor.holes,
					.material = floor.material,
					.extensionOf = floor.mergeTarget,
					.orderedDown = orderedDown(floor.entity),
					.removalPending = construction.pendingRemovalOf(floor.id) != construction::kInvalidRemoval,
				}
			);
		}
		for (const construction::WallSegment& wall : construction.segments()) {
			state.walls.emplace(
				wall.id,
				PlayerState::Wall{
					.from = construction.getVertex(wall.v0)->point,
					.to = construction.getVertex(wall.v1)->point,
					.endsMillimeters = {construction.getVertex(wall.v0)->millimeters, construction.getVertex(wall.v1)->millimeters},
					.origin = construction.structureFrame(construction.getVertex(wall.v0)->structure).origin(),
					.material = wall.material,
					.thickness = wall.thicknessPreset,
					.host = wall.hostFoundation,
					.orderedDown = orderedDown(wall.entity),
					.line = {wall.lineStart, wall.lineEnd},
				}
			);
		}
		for (const construction::Opening& opening : construction.openings()) {
			state.openings.emplace(
				opening.id,
				PlayerState::Opening{
					.wall = opening.segment,
					.along = opening.t,
					.type = opening.type,
					.thickness = opening.thicknessPreset,
					.orderedDown = orderedDown(opening.entity),
					.setting = opening.setting,
				}
			);
		}
		for (const fields::Field& field : fields.all()) {
			state.drawnFields.emplace(field.id, field);
		}
		const outfits::ColonyOutfits* outfits = ecs::colonyOutfits(world);
		state.outfitsRevision = outfits != nullptr ? outfits->revision() : 0;
		return state;
	}

	std::vector<RecordedLine> ordersBetween(const PlayerState& before, const PlayerState& after, const assets::EntryLibrary& entries) {
		return Difference(before, after, entries).lines();
	}

} // namespace world_sim
