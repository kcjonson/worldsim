// Foundation footprint clearing, end to end: ConstructionSystem scans the real footprint and placement index and the site
// marks what stands on it (MarkRegistry, its region's marks), AIDecisionSystem picks the marked work, ActionSystem cuts and
// removes the thing from the index. Movement is skipped: a colonist arrives the moment it takes a task.

#include "AIDecisionSystem.h"
#include "ActionSystem.h"
#include "BuildGoalSystem.h"
#include "ChainWiring.test.h"
#include "ConstructionSystem.h"
#include "CropSystem.h"
#include "DoorSystem.h"
#include "MarkSystem.h"
#include "NavigationSystem.h"
#include "PlacedNothing.test.h"
#include "ShippedPriorityConfig.test.h"
#include "StorageGoalSystem.h"
#include "StripSystem.h"
#include "TimeSystem.h"
#include <construction/BuildableGround.h>
#include <construction/ConstructionPoints.test.h>
#include <construction/CourtyardFloor.test.h>

#include "../ColonyMembership.h"
#include "../FieldSeed.test.h"
#include "../GoalTaskRegistry.h"
#include "../GroundOffSites.h"
#include "../InventoryMass.h"
#include "../ShippedConfig.test.h"
#include "../UniqueItems.h"
#include "../WorkPriorities.h"
#include "../WorkRowStats.h"
#include "../World.h"
#include "../WorldSource.h"
#include "../components/Action.h"
#include "../components/AgentRadius.h"
#include "../components/Appearance.h"
#include "../components/ClothesChange.h"
#include "../components/DecisionTrace.h"
#include "../components/Inventory.h"
#include "../components/Location.h"
#include "../components/Memory.h"
#include "../components/Movement.h"
#include "../components/Needs.h"
#include "../components/Packaged.h"
#include "../components/ResourceStack.h"
#include "../components/SourceReachMemo.h"
#include "../components/StorageConfiguration.h"
#include "../components/Structure.h"
#include "../components/StructureBlueprint.h"
#include "../components/Task.h"
#include "../components/Transform.h"

#include <ecs/EntityPosition.h>
#include <assets/AssetRegistry.h>
#include <assets/ConstructionRegistry.h>
#include <assets/PartsAsset.h>
#include <assets/PriorityConfig.h>
#include <assets/RecipeRegistry.h>
#include <assets/placement/PlacementExecutor.h>
#include <assets/placement/SpatialIndex.h>
#include <construction/ConstructionWorld.h>
#include <core/Vec2i64.h>
#include <fields/FieldEntity.h>
#include <fields/FieldStore.h>
#include <fields/FieldTestSupport.h>
#include <fields/Plantings.h>
#include <fields/RowAxes.h>
#include <fields/StripCutter.h>
#include <fields/WorkedGround.h>
#include <polygon/Region.h>
#include <predicates/Predicates.h>
#include <test-support/RepoRoot.h>
#include <ticks/Tick.h>
#include <world/chunk/ChunkCoordinate.h>
#include <world/coordinates/WorldGrid.h>
#include <world/coordinates/WorldPointTestSupport.h>
#include <world/globe/MadeUpGround.h>

#include "../ItemCounts.test.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <functional>
#include <iterator>
#include <map>
#include <memory>
#include <numbers>
#include <optional>
#include <random>
#include <set>
#include <string>
#include <tuple>
#include <utility>
#include <vector>
#include <ecs/TestPlanetClock.test.h>
#include <ecs/LandingPoints.test.h>
#include <ecs/PlaceRounding.test.h>

using ecs::test::fromLanding;
using ecs::test::kLanding;
using ecs::test::kPlaceRoundingMeters;

namespace ecs::test {

	namespace {
		constexpr const char* kTree = "Flora_ClearTestTree";
		constexpr const char* kBush = "Flora_ClearTestBush";
		constexpr const char* kGrass = "Groundcover_ClearTestGrass";
		constexpr const char* kRock = "Rock_ClearTestRock";
		constexpr const char* kDigSite = "Misc_ClearTestDigSite";

		/// Updates from one look at the sites to the next.
		constexpr int kPoll = static_cast<int>(ConstructionSystem::kPassUpdates);

		/// An 8 m square with its south-east quarter notched out: the floor is x 0-8 by y 0-4 and x 0-4 by y 4-8.
		geometry::Ring lShapedRing() {
			return {{0, 0}, {8000, 0}, {8000, 4000}, {4000, 4000}, {4000, 8000}, {0, 8000}};
		}

		bool onRing(const geometry::Ring& ring, glm::vec2 p) {
			return geometry::pointInPolygon(geometry::quantize({p.x, p.y}), ring) != geometry::PointInPolygon::Outside;
		}

		void registerGrass() {
			assets::AssetDefinition grass;
			grass.defName = kGrass;
			grass.label = "Clear Test Grass";
			grass.role = assets::AssetRole::Groundcover;
			assets::AssetRegistry::Get().registerTestDefinition(std::move(grass));
		}

		class FootprintClearingTest : public ::testing::Test {
		  protected:
			void SetUp() override {
				GoalTaskRegistry::Get().clear();
				ASSERT_TRUE(loadShippedPriorityConfig());
				auto& registry = assets::AssetRegistry::Get();
				registry.clearDefinitions();

				// Wood as the game has it: a two-hand armful, 2.5 kg a unit, so 14 fill the arms.
				assets::AssetDefinition wood;
				wood.defName = "Wood";
				wood.label = "Wood";
				wood.handsRequired = 2;
				wood.category = assets::ItemCategory::RawMaterial;
				wood.itemProperties = assets::ItemProperties{};
				wood.itemProperties->stackSize = 40;
				wood.itemProperties->massKg = 2.5F;
				registry.registerTestDefinition(std::move(wood));

				assets::AssetDefinition tree;
				tree.defName = kTree;
				tree.label = "Clear Test Tree";
				assets::HarvestableCapability cap;
				cap.yieldDefName = "Wood";
				cap.amountMin = 20; // more than one armful, as an oak's 20-30
				cap.amountMax = 20;
				cap.durability = 10.0F;
				cap.destructive = true;
				cap.orderKind = "chop";
				tree.capabilities.harvestable = cap;
				registry.registerTestDefinition(std::move(tree));

				// A berry bush: one-hand yield, regrows rather than falling, and slower to strip than
				// the tree is to fell, so a tree clear finishes while a bush clear is still underway.
				// Edible like the real berry, so a colonist holding some counts as carrying food.
				assets::AssetDefinition berry;
				berry.defName = "Berry";
				berry.label = "Berry";
				berry.handsRequired = 1;
				berry.capabilities.carryable = assets::CarryableCapability{1};
				berry.itemProperties = assets::ItemProperties{};
				berry.itemProperties->stackSize = 200;
				berry.itemProperties->massKg = 0.15F;
				berry.itemProperties->edible = assets::EdibleCapability{0.3F, 50.0F, true};
				registry.registerTestDefinition(std::move(berry));

				// Something to carry that nobody eats.
				assets::AssetDefinition pebble;
				pebble.defName = "Pebble";
				pebble.label = "Pebble";
				pebble.handsRequired = 1;
				pebble.capabilities.carryable = assets::CarryableCapability{1};
				pebble.itemProperties = assets::ItemProperties{};
				pebble.itemProperties->stackSize = 200;
				pebble.itemProperties->massKg = 0.15F;
				registry.registerTestDefinition(std::move(pebble));

				assets::AssetDefinition bush;
				bush.defName = kBush;
				bush.label = "Clear Test Bush";
				assets::HarvestableCapability bushCap;
				bushCap.yieldDefName = "Berry";
				bushCap.amountMin = 3;
				bushCap.amountMax = 3;
				bushCap.durability = 30.0F;
				bushCap.destructive = false;
				bushCap.regrowthTime = 60.0F;
				bushCap.orderKind = "harvest";
				bush.capabilities.harvestable = bushCap;
				registry.registerTestDefinition(std::move(bush));

				world = std::make_unique<World>();
				marks = &world->registerSystem<MarkSystem>();
				marks->setPlacementData(&executor);
				world->registerSystem<AIDecisionSystem>(registry, assets::RecipeRegistry::Get());
				world->registerSystem<TimeSystem>(testPlanetClock());
				auto& action = world->registerSystem<ActionSystem>(ecs::testing::shippedActions());
				action.setTakeSourceCallback(
					[this](const std::string& defName, world::WorldPoint at, ActionSystem::SourceTake take, float seconds) {
						return takeWorldSource(executor, *world, pendingRemoval, defName, at, take, seconds);
					}
				);
				action.setDropResourceCallback(countedDrops([this](const std::string& /*defName*/, world::WorldPoint /*at*/, uint32_t /*qty*/, world::WorldPoint) {
					++piles;
				}));
				construction = &world->registerSystem<ConstructionSystem>();
				construction->setConstructionWorld(&topology);
				construction->setPlacementData(&executor, &land.keeper());

				// An 8 m square foundation blueprint, CCW in integer mm.
				geometry::Ring					   ring{{0, 0}, {8000, 0}, {8000, 8000}, {0, 8000}};
				const construction::CommitResult foundation = topology.commitFoundation(construction::test::landingFrame(), std::move(ring), "wood");
				EXPECT_TRUE(foundation.ok());
				site = world->createEntity();
				ecs::setPosition(*world, site, fromLanding(4.0F, 4.0F));
				world->addComponent<Structure>(site, Structure{StructureKind::Foundation, foundation.id});
				StructureBlueprint bp;
				bp.phase = StructureBlueprint::BuildPhase::Clearing;
				bp.required = {{"Wood", 10}};
				bp.workTotal = 50.0F;
				world->addComponent<StructureBlueprint>(site, std::move(bp));

				// The marked cut and the build are the shipped work entries'.
				chains = ecs::testing::WiredChains::of(
					ecs::testing::shippedEntries(), ecs::testing::shippedActions(), &ecs::testing::shippedThoughtTypes(), ecs::testing::shippedVocabulary()
				);
				ASSERT_TRUE(chains.errors.empty()) << ::testing::PrintToString(chains.errors);
				ecs::testing::wireChains(*world, ecs::testing::shippedEntries(), chains);
			}

			void TearDown() override {
				world.reset();
				GoalTaskRegistry::Get().clear();
				assets::AssetRegistry::Get().clearDefinitions();
				assets::ConstructionRegistry::Get().clear();
			}

			/// A thing that stands on the ground, and the chunk it is on.
			struct Placed {
				world::ChunkCoordinate chunk;
				assets::PlacedEntity   thing;
			};
			static Placed placed(const char* defName, glm::vec2 position, float rotation = 0.0F) {
				const world::WorldPoint at = kLanding + position;
				return {.chunk = at.chunk(), .thing = {.defName = defName, .offset = assets::ChunkOffset::of(at), .rotation = rotation}};
			}

			/// Plant trees (and berry bushes) in the placement index, as world generation would.
			void plantTrees(const std::vector<glm::vec2>& at, const std::vector<glm::vec2>& bushes = {}) {
				std::vector<Placed> things;
				for (const glm::vec2& pos : at) {
					things.push_back(placed(kTree, pos));
				}
				for (const glm::vec2& pos : bushes) {
					things.push_back(placed(kBush, pos));
				}
				placeAroundTheSite(things);
			}

			/// Give the test tree a trunk (a 0.4 m square collider), and register a rock with the same collider that is
			/// not harvestable.
			void giveTreesTrunks() {
				auto&					registry = assets::AssetRegistry::Get();
				assets::AssetDefinition trunked = *registry.getDefinition(kTree);
				trunked.setCollisionAllClasses({.type = assets::CollisionShapeType::Rect, .halfExtentsMeters = {0.2F, 0.2F}});
				registry.registerTestDefinition(std::move(trunked));
				assets::AssetDefinition rock;
				rock.defName = kRock;
				rock.label = "Clear Test Rock";
				rock.setCollisionAllClasses({.type = assets::CollisionShapeType::Rect, .halfExtentsMeters = {0.2F, 0.2F}});
				registry.registerTestDefinition(std::move(rock));
			}

			/// Place the ground within `reach` metres of `at`, on whichever chunks it is, with `things` standing on it and
			/// nothing else, as the game does once a chunk's ground is made.
			void placeAroundTheSite(const std::vector<Placed>& things, glm::vec2 at = {4.0F, 4.0F}, float reach = 30.0F) {
				placeAround(kLanding + at, things, reach);
			}
			void placeAround(world::WorldPoint at, const std::vector<Placed>& things, float reach) {
				std::vector<world::ChunkCoordinate> around;
				world::WorldGrid::active().chunksNear(at, reach, around);
				world::globe::GroundKeeper& ground = land.keeper();
				land.stand(at.place(), reach * 2.0F);
				std::size_t stood = 0;
				for (const world::ChunkCoordinate& coord : around) {
					assets::AsyncChunkPlacementResult result{};
					result.coord = coord;
					for (const Placed& placed : things) {
						if (placed.chunk == coord) {
							result.spatialIndex.insert(placed.thing);
							++stood;
						}
					}
					executor.storeChunkResult(std::move(result));
					ASSERT_TRUE(ground.markPlaced(coord, ground.version(coord)));
				}
				ASSERT_EQ(stood, things.size()) << "a thing off the ground this places";
			}

			void placeBareChunk(glm::vec2 at) { placeAroundTheSite({}, at); }

			EntityID createColonist(glm::vec2 position, const std::vector<glm::vec2>& knownTrees) {
				auto entity = world->createEntity();
				ecs::setPosition(*world, entity, kLanding + position);
				world->addComponent<Velocity>(entity, Velocity{{0.0F, 0.0F}});
				world->addComponent<MovementTarget>(entity, MovementTarget{fromLanding(0.0F, 0.0F), 2.0F, false});
				world->addComponent<NeedsComponent>(entity, ecs::testing::shippedNeeds());
				world->addComponent<Inventory>(entity, Inventory::createForColonist());
				world->addComponent<Task>(entity, Task{});
				world->addComponent<Action>(entity, Action{});
				world->addComponent<DecisionTrace>(entity, DecisionTrace{});
				world->addComponent<SourceReachMemo>(entity, SourceReachMemo{});
				joinColony(*world, entity);
				Memory memory;
				for (const glm::vec2& pos : knownTrees) {
					remember(memory, pos);
				}
				world->addComponent<Memory>(entity, std::move(memory));
				return entity;
			}

			/// A site to be dug at `at`, under the player's order; the site.
			EntityID digSiteAt(glm::vec2 at) {
				auto&					registry = assets::AssetRegistry::Get();
				assets::AssetDefinition dug;
				dug.defName = kDigSite;
				dug.capabilities.harvestable =
					assets::HarvestableCapability{.durability = 10.0F, .destructive = true, .orderKind = "dig", .becomes = "Misc_ClearTestHole"};
				registry.registerTestDefinition(std::move(dug));
				const EntityID entity = world->createEntity();
				ecs::setPosition(*world, entity, kLanding + at);
				world->addComponent<Appearance>(entity, Appearance{kDigSite});
				marks->registry().mark(ecs::testing::shippedEntries().findMark("dig"), registry.getDefNameId(kDigSite), kLanding + at, 0.0);
				return entity;
			}

			void expectPlayersOrder(glm::vec2 at) const {
				const Mark* mark = marks->registry().find(keyOf(at, kDigSite));
				ASSERT_NE(mark, nullptr);
				EXPECT_EQ(mark->owner(), MarkOwner::Player);
				EXPECT_TRUE(mark->regions.empty());
			}

			static void remember(Memory& memory, glm::vec2 pos, const char* defName = kTree) {
				auto&		   registry = assets::AssetRegistry::Get();
				const uint32_t id = registry.getDefNameId(defName);
				memory.rememberWorldEntity(kLanding + pos, id, registry.getCapabilityMask(id));
			}

			bool stands(glm::vec2 pos, const char* defName = kTree) const {
				const world::ChunkCoordinate chunk = (kLanding + glm::vec2(pos.x, pos.y)).chunk();
				const auto*					 index = executor.getChunkIndex(chunk);
				return index != nullptr && index->hasNearby((kLanding + pos).metersFromMiddle(), 0.1F, defName);
			}

			/// Run frames, arriving each colonist at its task target at once (unless `held`, who stays
			/// on the way), until `done` holds. Taken spawned entities are destroyed after each update,
			/// as the game drains them.
			template <typename Done> bool runUntil(Done done, int maxFrames = 3000, EntityID held = kInvalidEntity) {
				for (int frame = 0; frame < maxFrames; ++frame) {
					world->update(0.016F);
					for (EntityID taken : pendingRemoval) {
						world->destroyEntity(taken);
					}
					pendingRemoval.clear();
					for (auto [entity, task, location] : world->view<Task, Location>()) {
						const auto* load = world->getComponent<Inventory>(entity);
						const bool	loaded =
							entity == heldOnceLoaded && (load->getQuantity("Pebble") > 0 || load->carryingPackagedEntity.has_value());
						if (task.state == TaskState::Moving && entity != held && !loaded) {
							ecs::setPosition(*world, entity, task.targetPosition);
							task.state = TaskState::Arrived;
						}
					}
					if (done()) {
						return true;
					}
				}
				return false;
			}

			/// A loose pile of `quantity` lying at `at`.
			EntityID pileAt(glm::vec2 at, const char* defName = "Berry", uint32_t quantity = 7) {
				const EntityID pile = world->createEntity();
				ecs::setPosition(*world, pile, kLanding + at);
				world->addComponent<Appearance>(pile, Appearance{defName, 1.0F, {1.0F, 1.0F, 1.0F, 1.0F}});
				makeLoosePile(*world, pile, assets::AssetRegistry::Get().getDefNameId(defName), kLanding + at, quantity);
				return pile;
			}

			/// From here, what a colonist sets down lies as a pile where he does, seen by everyone, and what the construction
			/// system moves is noted in `jumped`.
			void layDrops() {
				const DropResourceCallback lay = [this](Goods goods, world::WorldPoint at, world::WorldPoint) {
					const glm::vec2	  spot = world::offset(kLanding, at);
					const std::string defName = goods.defName();
					laid.push_back({.at = spot, .quantity = goods.quantity()});
					const EntityID pile = world->createEntity();
					ecs::setPosition(*world, pile, at);
					world->addComponent<Appearance>(pile, Appearance{defName, 1.0F, {1.0F, 1.0F, 1.0F, 1.0F}});
					makeLoosePile(*world, pile, at, std::move(goods));
					for (auto [entity, memory] : world->view<Memory>()) {
						remember(memory, spot, defName.c_str());
					}
				};
				world->getSystem<ActionSystem>().setDropResourceCallback(lay);
				world->getSystem<ActionSystem>().setLayGearByCallback([this, lay](Goods goods, world::WorldPoint at, world::WorldPoint fallback) {
					lay(std::move(goods), at, fallback);
					laid.back().close = true;
				});
				world->getSystem<AIDecisionSystem>().setDropResourceCallback(lay);
				world->getSystem<ActionSystem>().setRemoveEntityByIdCallback([this](EntityID pile) { pendingRemoval.push_back(pile); });
				construction->setDropResourceCallback(countedDrops([this](const std::string&, world::WorldPoint at, uint32_t, world::WorldPoint) {
					jumped.push_back(world::offset(kLanding, at));
				}));
			}
			struct Laid {
				glm::vec2 at;
				uint32_t  quantity = 0;
				bool	  close = false; // laid as near him as it fits
			};
			/// Who stays on the way (runUntil's `held`) once he holds a Pebble or a crate.
			EntityID			   heldOnceLoaded = kInvalidEntity;
			std::vector<Laid>	   laid;
			std::vector<glm::vec2> jumped;

			/// A crate lying at `at`, to be installed at `target` once placed.
			EntityID crateAt(glm::vec2 at, std::optional<glm::vec2> target = std::nullopt) {
				assets::AssetDefinition shelf;
				shelf.defName = kShelf;
				shelf.label = "Shelf";
				assets::AssetRegistry::Get().registerTestDefinition(std::move(shelf));
				const EntityID crate = world->createEntity();
				ecs::setPosition(*world, crate, kLanding + at);
				world->addComponent<Appearance>(crate, Appearance{kShelf});
				world->addComponent<Packaged>(crate, Packaged{.targetPosition = test::pointFromLanding(target)});
				return crate;
			}
			/// From here a crate given a spot is set up there, each thing covers its ground, and what is carried is set down.
			void startPlacing() {
				world->registerSystem<BuildGoalSystem>();
				placeBareChunk({4.0F, 4.0F});
				layDrops();
				layCrates();
				construction->setThingGround([this](EntityID thing) {
					return world->hasComponent<Packaged>(thing) ? GroundBox{.center = {0.0F, -0.375F}, .half = {0.5F, 0.375F}} : GroundBox{};
				});
			}
			/// A shelf in its crate at `at`, 1.2 m by 0.6 m once it is set up at `target`.
			EntityID furnitureAt(glm::vec2 at, std::optional<glm::vec2> target = std::nullopt) {
				const EntityID			crate = crateAt(at, target);
				assets::AssetDefinition shelf;
				shelf.defName = kShelf;
				shelf.label = "Shelf";
				shelf.assetType = assets::AssetType::Parts;
				shelf.capabilities.craftable = assets::CraftableCapability{}; // a thing with no capability is never remembered
				shelf.parts = std::make_shared<const assets::PartsAsset>(assets::PartsAsset{.bodyTopMeters = 0.8F});
				shelf.partsColliders.push_back(
					{.type = assets::CollisionShapeType::Polygon, .pointsMeters = {{-0.6F, -0.3F}, {0.6F, -0.3F}, {0.6F, 0.3F}, {-0.6F, 0.3F}}}
				);
				assets::AssetRegistry::Get().registerTestDefinition(std::move(shelf));
				return crate;
			}
			/// That shelf set up at `at`.
			EntityID installedAt(glm::vec2 at) {
				const EntityID shelf = furnitureAt(at);
				ecs::install(*world, shelf, kLanding + at, 0.0F);
				return shelf;
			}
			[[nodiscard]] bool knowsCrate(EntityID colonist, EntityID crate) const {
				const PlaceKey place = placeKey(world->getComponent<ecs::Location>(crate)->point, assets::AssetRegistry::Get().getDefNameId(kShelf));
				return world->getComponent<Memory>(colonist)->knowsCrate(crate, place);
			}
			[[nodiscard]] bool isSetUp(EntityID crate) const { return !world->hasComponent<Packaged>(crate); }
			/// Whether `crate`, lying where it does, covers ground a shelf at `spot` does.
			[[nodiscard]] bool liesOn(EntityID crate, glm::vec2 spot) const {
				const auto* packaged = world->getComponent<Packaged>(crate);
				return packaged != nullptr && !packaged->beingCarried &&
					   groundBoxesMeet(spot, {.half = {0.6F, 0.3F}}, whereLies(crate), {.center = {0.0F, -0.375F}, .half = {0.5F, 0.375F}}, -0.01F);
			}
			[[nodiscard]] static GoalStatus placementStatus(EntityID crate) {
				const GoalTask* goal = GoalTaskRegistry::Get().getGoalByDestination(crate);
				return goal != nullptr ? goal->status : GoalStatus::NoSource;
			}

			/// He has seen `crate` where it lies.
			void sees(EntityID colonist, EntityID crate) {
				world->getComponent<Memory>(colonist)->rememberCrate(
					crate, placeKey(world->getComponent<ecs::Location>(crate)->point, assets::AssetRegistry::Get().getDefNameId(kShelf))
				);
			}
			static constexpr const char* kShelf = "Shelf_ClearTest";

			/// From here a colonist sets a crate down where he stands, but off the sites the game's rule keeps it off, and what
			/// the construction system moves is noted in `jumped`.
			void layCrates() {
				topology.setEntity(world->getComponent<Structure>(site)->graphId, site);
				const auto offSites = [this](world::WorldPoint at) {
					std::vector<FootprintBounds> sites = sitesToKeepOff(at, constructionSiteFootprints(topology), sitesBeingCleared(*world, topology));
					sites = sitesToKeepOff(at, std::move(sites), partsBeingCleared(*world, topology));
					return anyFootprintContains(sites, at) ? GroundOffSites(sites, topology, 0.5F, true).nearest(at, nullptr).value_or(at) : at;
				};
				world->getSystem<ActionSystem>().setSetDownSpotCallback(offSites);
				world->getSystem<AIDecisionSystem>().setSetDownSpotCallback(offSites);
				construction->setPackagedSetDownCallback([this](world::WorldPoint at) {
					jumped.push_back(world::offset(kLanding, at));
					return at;
				});
			}

			[[nodiscard]] glm::vec2 whereLies(EntityID thing) const {
				return world::offset(kLanding, world->getComponent<ecs::Location>(thing)->point);
			}

			/// Other work for him: a bush the player has marked, off the site.
			void giveOtherWork(EntityID colonist, glm::vec2 bush = {-4.0F, -4.0F}) {
				remember(*world->getComponent<Memory>(colonist), bush, kBush);
				marks->registry().mark(
					ecs::testing::shippedEntries().findMark("harvest"), assets::AssetRegistry::Get().getDefNameId(kBush), kLanding + bush, 0.0
				);
			}

			[[nodiscard]] bool holdsCrate(EntityID colonist, EntityID crate) const {
				return world->getComponent<Inventory>(colonist)->carryingPackagedEntity == static_cast<uint64_t>(crate);
			}

			void deliverEverything() {
				auto& blueprint = *world->getComponent<StructureBlueprint>(site);
				blueprint.delivered = blueprint.required;
			}

			[[nodiscard]] bool building() { return phase() == StructureBlueprint::BuildPhase::UnderConstruction; }

			/// He runs the shipped carrying off of a marked thing.
			bool carryingOff(EntityID colonist) {
				return ecs::testing::isRunning(ecs::testing::shippedEntries(), *world->getComponent<Task>(colonist), "carry_off");
			}

			bool carryingCrateOff(EntityID colonist) {
				return ecs::testing::isRunning(ecs::testing::shippedEntries(), *world->getComponent<Task>(colonist), "carry_off_crate");
			}

			/// Give the site a footprint of another shape, CCW in integer mm, in place of the 8 m square.
			void reshapeSite(geometry::Ring ring) {
				auto& structure = *world->getComponent<Structure>(site);
				EXPECT_TRUE(topology.removeFoundation(structure.graphId));
				const construction::CommitResult foundation = topology.commitFoundation(construction::test::landingFrame(), std::move(ring), "wood");
				ASSERT_TRUE(foundation.ok());
				structure.graphId = foundation.id;
			}

			/// A built door in a wall south of the site, its doorway's middle at kDoorAt.
			struct BuiltDoor {
				EntityID				entity = kInvalidEntity;
				construction::OpeningId id = construction::kInvalidOpening;
			};
			BuiltDoor builtDoor() {
				EXPECT_TRUE(assets::ConstructionRegistry::Get().load((test_support::repoRoot() / "assets" / "config" / "construction").string()));
				const auto wall = topology.commitSegment(
					construction::test::landingFrame(), {0, -2000}, {8000, -2000}, "Wood", "Standard", construction::kInvalidFoundation, topology.version()
				);
				EXPECT_TRUE(wall.ok());
				EXPECT_TRUE(topology.setSegmentState(wall.createdSegments.front(), construction::FoundationState::Built));
				BuiltDoor door{.entity = world->createEntity(), .id = topology.addOpening(wall.createdSegments.front(), 0.5F, "Door", "Wood", "Regular")};
				EXPECT_TRUE(topology.setOpeningState(door.id, construction::FoundationState::Built));
				topology.setOpeningEntity(door.id, door.entity);
				ecs::setPosition(*world, door.entity, kLanding + kDoorAt);
				world->addComponent<Structure>(door.entity, Structure{StructureKind::Opening, door.id});
				world->addComponent<StructureBlueprint>(door.entity, StructureBlueprint{.phase = StructureBlueprint::BuildPhase::Complete});
				world->registerSystem<DoorSystem>().setConstructionWorld(&topology);
				return door;
			}
			static constexpr glm::vec2 kDoorAt{4.0F, -2.0F};

			/// The site made a 12 m square floor round a 4 m courtyard.
			void openACourtyard() {
				reshapeSite(construction::test::kCourtyardOutline);
				ASSERT_EQ(
					topology.reshapeFoundation(
						world->getComponent<Structure>(site)->graphId,
						construction::test::landingFrame(),
						geometry::RegionPolygon{construction::test::kCourtyardOutline, {construction::test::kCourtyardOpen}}
					),
					construction::CommitStatus::Ok
				);
			}

			/// A built 10 m floor from x 20 m, and an order to take up its corner from x 27 to 30 m and y 0 to 4 m.
			EntityID orderPartRemoved() {
				const world::Frame				 frame = construction::test::landingFrame();
				if (cutFloor == construction::kInvalidFoundation) {
					cutFloor = topology.commitFoundation(frame, {{20000, 0}, {30000, 0}, {30000, 10000}, {20000, 10000}}, "wood").id;
					EXPECT_TRUE(topology.setState(cutFloor, construction::FoundationState::Built));
				}
				const construction::RemovalCommitResult removal = construction::test::commitRemoval(
					topology, cutFloor,
					construction::test::points(kPart),
					construction::test::points({{20000, 0}, {27000, 0}, {27000, 4000}, {30000, 4000}, {30000, 10000}, {20000, 10000}})
				);
				EXPECT_TRUE(removal.ok());
				const EntityID order = world->createEntity();
				ecs::setPosition(*world, order, fromLanding(28.5F, 2.0F));
				world->addComponent<Structure>(order, Structure{StructureKind::FloorRemoval, removal.id});
				EXPECT_TRUE(topology.setRemovalEntity(removal.id, order));
				StructureBlueprint blueprint;
				blueprint.phase = StructureBlueprint::BuildPhase::Complete;
				blueprint.workTotal = 5.0F;
				blueprint.workDone = 5.0F;
				blueprint.demolishing = true;
				world->addComponent<StructureBlueprint>(order, std::move(blueprint));
				const auto takenUp = [this](EntityID gone) {
					topology.removeRemoval(world->getComponent<Structure>(gone)->graphId);
					pendingRemoval.push_back(gone);
				};
				construction->setStructureDeconstructedCallback(takenUp);
				world->getSystem<ActionSystem>().setStructureDeconstructedCallback(takenUp);
				return order;
			}
			construction::FoundationId		   cutFloor = construction::kInvalidFoundation;
			static inline const geometry::Ring kPart{{27000, 0}, {30000, 0}, {30000, 4000}, {27000, 4000}};

			/// A pile on a floor part ordered away, whose order this is, one like it on the site with its materials in, and a
			/// colonist who knows both and may not do the work of `offRow`.
			EntityID pilesOnAPartAndASite(const char* offRow) {
				layDrops();
				placeAroundTheSite({}, {14.0F, 4.0F});
				const EntityID order = orderPartRemoved();
				deliverEverything();
				const EntityID				colonist = createColonist({14.0F, 4.0F}, {});
				const assets::EntryLibrary& library = ecs::testing::shippedEntries();
				setWorkPriority(*world, library.workRows, colonist, library.findWorkRow(offRow), WorkPrioritySetting{.forbidden = true});
				for (const glm::vec2 at : {glm::vec2{29.0F, 2.0F}, glm::vec2{5.0F, 4.0F}}) {
					pileAt(at);
					remember(*world->getComponent<Memory>(colonist), at, "Berry");
				}
				return order;
			}

			/// The part's floor is open to be taken up.
			static bool openToWork(EntityID order) {
				const GoalTask* goal = GoalTaskRegistry::Get().getGoalByDestination(order);
				return goal != nullptr && goal->status == GoalStatus::Available;
			}

			StructureBlueprint::BuildPhase phase() { return world->getComponent<StructureBlueprint>(site)->phase; }

			/// He runs the shipped marked cut.
			bool clearing(EntityID colonist) {
				return ecs::testing::isRunning(ecs::testing::shippedEntries(), *world->getComponent<Task>(colonist), "cut_marked");
			}

			[[nodiscard]] static PlaceKey keyOf(glm::vec2 at, const char* defName = kTree) {
				return placeKey(kLanding + at, assets::AssetRegistry::Get().getDefNameId(defName));
			}

			/// The site's mark on the thing at `at`, or none.
			[[nodiscard]] const Mark* siteMark(glm::vec2 at, const char* defName = kTree) const {
				const Mark* mark = marks->registry().find(keyOf(at, defName));
				return mark != nullptr && std::ranges::find(mark->regions, site) != mark->regions.end() ? mark : nullptr;
			}

			[[nodiscard]] static bool isSiteMarkGoal(const GoalTask* goal) {
				return goal != nullptr && goal->type == GoalType::Marked && goal->parentGoalId.has_value();
			}

			/// The site's marks' goals standing now.
			[[nodiscard]] static std::size_t siteMarkGoals() {
				return static_cast<std::size_t>(
					std::ranges::count_if(GoalTaskRegistry::Get().getGoalsOfType(GoalType::Marked), isSiteMarkGoal)
				);
			}

			/// The options of his last decision that stand for one of the site's marks.
			std::vector<const EvaluatedOption*> clearOptions(EntityID colonist) {
				std::vector<const EvaluatedOption*> found;
				for (const EvaluatedOption& option : world->getComponent<DecisionTrace>(colonist)->options) {
					if (option.chainGoalId != 0 && isSiteMarkGoal(GoalTaskRegistry::Get().getGoal(option.chainGoalId))) {
						found.push_back(&option);
					}
				}
				return found;
			}

			/// The rows of his last decision that stand for a clear, as the task list words them, sorted.
			std::vector<std::string> clearRows(EntityID colonist) {
				std::vector<std::string> rows;
				for (const EvaluatedOption* option : clearOptions(colonist)) {
					rows.push_back(describeOption(*world, *option));
				}
				std::ranges::sort(rows);
				return rows;
			}

			/// The ground the construction system asks whether it is placed: made where a test places it.
			world::globe::test_support::MadeUpGround land{world::WorldGrid::active().planet()};
			/// The shipped chains, wired into the decision and the actions; kept past the world.
			ecs::testing::WiredChains			   chains;
			std::unique_ptr<World>				   world;
			ConstructionSystem*					   construction = nullptr;
			MarkSystem*								   marks = nullptr;
			construction::ConstructionWorld		   topology;
			assets::PlacementExecutor			   executor{assets::AssetRegistry::Get()};
			EntityID							   site = kInvalidEntity;
			std::vector<EntityID>				   pendingRemoval;
			int									   piles = 0;
		};
	} // namespace

	// Felling the first tree fills the colonist's arms (14 of its 20 Wood, the rest drops). The second
	// clear must still be offered and still fell the tree, or the site never leaves Clearing.
	TEST_F(FootprintClearingTest, ColonistWithFullArmsClearsTheWholeFootprint) {
		const std::vector<glm::vec2> trees{{2.0F, 2.0F}, {6.0F, 6.0F}};
		plantTrees(trees);
		auto colonist = createColonist({1.0F, 1.0F}, trees);

		ASSERT_TRUE(runUntil([&] { return !stands(trees[0]) || !stands(trees[1]); })) << "the first clear fells a tree";
		ASSERT_EQ(ecs::cargoUnitsThatFit(*world->getComponent<Inventory>(colonist), assets::AssetRegistry::Get(), "Wood"), 0U)
			<< "precondition: the first fell filled his arms";

		EXPECT_TRUE(runUntil([&] { return phase() == StructureBlueprint::BuildPhase::AwaitingMaterials; }))
			<< "the second tree is felled with full arms and the site leaves Clearing";
		EXPECT_FALSE(stands(trees[0]));
		EXPECT_FALSE(stands(trees[1]));
		EXPECT_EQ(piles, 2) << "each fell drops what didn't fit as one pile";
	}

	// The whole site lifecycle, end to end: a tree in the footprint is cleared, two materials (Wood
	// from a tree outside, Berry from a bush) are cut and each cut carries itself to the site, and the
	// colonist then builds it.
	TEST_F(FootprintClearingTest, SiteIsClearedSuppliedWithTwoMaterialsAndBuilt) {
		auto& blueprint = *world->getComponent<StructureBlueprint>(site);
		blueprint.required = {{"Wood", 10}, {"Berry", 3}};
		const glm::vec2 blocker{2.0F, 2.0F};
		const glm::vec2 tree{12.0F, 12.0F};
		const glm::vec2 bush{12.0F, 2.0F};
		plantTrees({blocker, tree}, {bush});
		const EntityID colonist = createColonist({1.0F, 1.0F}, {blocker, tree});
		remember(*world->getComponent<Memory>(colonist), bush, kBush);

		ASSERT_TRUE(runUntil([&] { return phase() == StructureBlueprint::BuildPhase::AwaitingMaterials; })) << "the footprint is cleared";
		EXPECT_FALSE(stands(blocker));
		ASSERT_TRUE(runUntil([&] { return phase() == StructureBlueprint::BuildPhase::Complete; }, 20000)) << "supplied and built";
		EXPECT_TRUE(blueprint.materialsComplete());
	}

	// A tree standing just outside the footprint with its trunk over the edge is on the site: it is cleared before the
	// site leaves Clearing, so nothing built on the foundation, a wall along that edge included, stands in it. The trunk
	// is its collider as the nav mesh cuts it, a 0.4 m square padded to 0.5 m, turned as the tree is. One whose padded
	// trunk, pad and all, stops 2 cm short of the edge is left, though a disc round its farthest corner would reach over it, and the
	// site marks exactly the trees the gate waits on.
	TEST_F(FootprintClearingTest, ATrunkOverTheEdgeIsClearedAndOneClearOfItIsLeft) {
		giveTreesTrunks();
		const glm::vec2 overTheEdge{8.1F, 4.0F};
		const glm::vec2 clearOfTheEdge{8.27F, 2.0F};
		const glm::vec2 turnedOverIt{8.3F, 6.0F}; // square on, 5 cm clear; turned 45 degrees, its corner is over
		const glm::vec2 padOverIt{8.23F, 7.2F};	  // the collider 3 cm clear, its pad 2 cm over
		placeAroundTheSite(
			{placed(kTree, overTheEdge), placed(kTree, clearOfTheEdge), placed(kTree, turnedOverIt, 0.785398F), placed(kTree, padOverIt)}
		);
		createColonist({9.0F, 3.0F}, {overTheEdge, clearOfTheEdge, turnedOverIt, padOverIt});

		ASSERT_TRUE(runUntil([&] { return siteMarkGoals() > 0; }));
		EXPECT_NE(siteMark(overTheEdge), nullptr);
		EXPECT_NE(siteMark(turnedOverIt), nullptr);
		EXPECT_NE(siteMark(padOverIt), nullptr) << "the mesh holds the pad, so it is on the site";
		EXPECT_EQ(siteMark(clearOfTheEdge), nullptr) << "the site marks no tree the gate does not wait on";

		EXPECT_TRUE(runUntil([&] { return phase() == StructureBlueprint::BuildPhase::AwaitingMaterials; }))
			<< "the trunks over the edge are cleared";
		EXPECT_FALSE(stands(overTheEdge));
		EXPECT_FALSE(stands(turnedOverIt));
		EXPECT_FALSE(stands(padOverIt));
		EXPECT_TRUE(stands(clearOfTheEdge)) << "a trunk clear of the edge is not the site's";
	}

	// The same along an edge at 45 degrees, a diamond footprint: a trunk 0.2 m off the edge reaches over it (the padded
	// square's half-diagonal is 0.354 m), one 0.4 m off does not.
	TEST_F(FootprintClearingTest, ATrunkOverAnEdgeAtAnAngleIsClearedAndOneClearOfItIsLeft) {
		giveTreesTrunks();
		reshapeSite({{4000, 0}, {8000, 4000}, {4000, 8000}, {0, 4000}});
		const glm::vec2 onTheEdge{6.0F, 2.0F};
		const glm::vec2 outward{0.70710678F, -0.70710678F};
		const glm::vec2 overTheEdge = onTheEdge + outward * 0.2F;
		const glm::vec2 clearOfTheEdge = onTheEdge - glm::vec2{0.70710678F, 0.70710678F} + outward * 0.4F;
		placeAroundTheSite({placed(kTree, overTheEdge), placed(kTree, clearOfTheEdge)});
		createColonist({9.0F, 3.0F}, {overTheEdge, clearOfTheEdge});

		EXPECT_TRUE(runUntil([&] { return phase() == StructureBlueprint::BuildPhase::AwaitingMaterials; }));
		EXPECT_FALSE(stands(overTheEdge));
		EXPECT_TRUE(stands(clearOfTheEdge));
	}

	// A tree in the courtyard of the floor to be is not on the site and stays; one there with its trunk over the edge goes.
	TEST_F(FootprintClearingTest, ATreeInTheCourtyardStaysAndATrunkOverItsEdgeIsCleared) {
		giveTreesTrunks();
		openACourtyard();
		const glm::vec2 inTheCourtyard{6.0F, 6.0F};
		const glm::vec2 clearOfItsEdge{4.27F, 7.0F};
		const glm::vec2 overItsEdge{4.1F, 5.0F};
		placeAroundTheSite({placed(kTree, inTheCourtyard), placed(kTree, clearOfItsEdge), placed(kTree, overItsEdge)});
		createColonist({9.0F, 3.0F}, {inTheCourtyard, clearOfItsEdge, overItsEdge});

		ASSERT_TRUE(runUntil([&] { return siteMarkGoals() > 0; }));
		EXPECT_NE(siteMark(overItsEdge), nullptr);
		EXPECT_EQ(siteMark(clearOfItsEdge), nullptr);
		EXPECT_EQ(siteMark(inTheCourtyard), nullptr);
		EXPECT_TRUE(runUntil([&] { return phase() == StructureBlueprint::BuildPhase::AwaitingMaterials; }));
		EXPECT_FALSE(stands(overItsEdge));
		EXPECT_TRUE(stands(clearOfItsEdge));
		EXPECT_TRUE(stands(inTheCourtyard));
	}

	// Something on the site that is not harvestable is no clear work and does not hold the site, but goes as building
	// starts when its body reaches over the edge; one clear of the edge stays.
	TEST_F(FootprintClearingTest, ARockOverTheEdgeGoesAsBuildingStartsAndOneClearOfItStays) {
		giveTreesTrunks();
		world->getComponent<StructureBlueprint>(site)->required.clear();
		const glm::vec2 overTheEdge{8.1F, 4.0F};
		const glm::vec2 clearOfTheEdge{8.27F, 2.0F};
		placeAroundTheSite({placed(kRock, overTheEdge), placed(kRock, clearOfTheEdge)});

		ASSERT_TRUE(runUntil([&] { return phase() == StructureBlueprint::BuildPhase::UnderConstruction; }));
		EXPECT_FALSE(stands(overTheEdge, kRock));
		EXPECT_TRUE(stands(clearOfTheEdge, kRock));
	}

	// A thing on the site that goes some other way (a craft Harvest fells it) takes its mark with it at the next scan, and
	// the site's other marks are served as before.
	TEST_F(FootprintClearingTest, AMarkOnAThingRemovedElsewhereGoesAndTheRestAreServed) {
		const std::vector<glm::vec2> trees{{2.0F, 2.0F}, {6.0F, 6.0F}};
		plantTrees(trees);
		auto colonist = createColonist({1.0F, 1.0F}, {});

		ASSERT_TRUE(runUntil([&] { return siteMarkGoals() == 2U; })) << "precondition: the site marks both trees";

		// The first tree goes some other way; the colonist only ever learns about the second.
		executor.removeEntity((kLanding + glm::vec2(trees[0].x, trees[0].y)).chunk(), kLanding + trees[0], kTree);
		remember(*world->getComponent<Memory>(colonist), trees[1]);

		EXPECT_TRUE(runUntil([&] { return siteMark(trees[0]) == nullptr; }, 120)) << "the next scan lets the gone tree's mark go";
		EXPECT_TRUE(runUntil([&] { return phase() == StructureBlueprint::BuildPhase::AwaitingMaterials; }))
			<< "the remaining tree's mark is served";
		EXPECT_FALSE(stands(trees[1]));
	}

	// A site's mark is on the point its scan found the thing at, the one the index stored, and the thing's removal names
	// that point: the same place key wherever in its 0.1 m cell the thing stands.
	TEST_F(FootprintClearingTest, ASitesMarkAndItsThingsRemovalShareAPlaceKey) {
		const glm::vec2 tree{2.0437F, 2.9629F};
		plantTrees({tree});
		createColonist({1.0F, 1.0F}, {});
		ASSERT_TRUE(runUntil([&] { return siteMarkGoals() == 1U; })) << "precondition: the site marks the tree";
		const auto marked =
			std::ranges::find_if(marks->registry().all(), [](const auto& entry) { return entry.second.owner() == MarkOwner::Region; });
		ASSERT_NE(marked, marks->registry().all().end());

		const assets::RemovalCursor cursor = executor.followRemovals();
		// Taken at a place beside where it stands, where the ground has one inside removeEntity's 1 mm match: the log names
		// the point it was stored at.
		constexpr double		kMatchMeters = 0.00095;
		const world::WorldPoint stands = kLanding + tree;
		world::WorldPoint		beside = stands;
		for (const glm::dvec2 step : {glm::dvec2{0.0008, 0.0}, glm::dvec2{-0.0008, 0.0}, glm::dvec2{0.0, 0.0008}, glm::dvec2{0.0, -0.0008}}) {
			if (const world::WorldPoint stepped = stands + step; stepped != stands && world::distanceMeters(stands, stepped) < kMatchMeters) {
				beside = stepped;
			}
		}
		ASSERT_TRUE(executor.removeEntity(stands.chunk(), beside, kTree));
		std::vector<MarkTarget> removed;
		executor.readRemovals(cursor, [&](const assets::PlacementExecutor::RemovedEntity& entry) {
			removed.emplace_back(placeKey(entry.point, assets::AssetRegistry::Get().getDefNameId(entry.defName)));
		});
		EXPECT_EQ(removed, std::vector<MarkTarget>{marked->first});
	}

	// The first tree in the index is one the colonist has never seen. A tree he does know, in the same footprint, must
	// not hide behind it: he clears that one (discovery gating still holds for the first).
	TEST_F(FootprintClearingTest, AKnownMarkIsClearedWhileAnUnknownOneStands) {
		const std::vector<glm::vec2> trees{{2.0F, 2.0F}, {6.0F, 6.0F}};
		plantTrees(trees);
		createColonist({1.0F, 1.0F}, {trees[1]});

		EXPECT_TRUE(runUntil([&] { return !stands(trees[1]); })) << "the known tree is cleared";
		EXPECT_TRUE(stands(trees[0])) << "the unknown tree is left for when someone sees it";
		EXPECT_EQ(phase(), StructureBlueprint::BuildPhase::Clearing);
	}

	// A spawned tree's body is read turned and scaled as the nav mesh reads it: 0.45 m outside the edge, square on and
	// at scale 1 its padded trunk stops 0.2 m short, but turned 45 degrees at scale 1.5 its corner reaches over, so it
	// holds the site and the site marks it; the plain one beside it does not.
	TEST_F(FootprintClearingTest, ASpawnedTrunkTurnedAndScaledOverTheEdgeHoldsTheSite) {
		giveTreesTrunks();
		auto&					registry = assets::AssetRegistry::Get();
		assets::AssetDefinition grown = *registry.getDefinition(kTree);
		grown.placement.scale.max = 1.5F; // a tree may stand that large, so the search for what reaches a site looks that far
		registry.registerTestDefinition(std::move(grown));
		placeAroundTheSite({});
		const auto spawnTree = [&](glm::vec2 at, float radians, float scale) {
			const EntityID tree = world->createEntity();
			ecs::setPosition(*world, tree, kLanding + at);
			Appearance appearance{kTree};
			appearance.scale = scale;
			world->addComponent<Appearance>(tree, std::move(appearance));
			world->addComponent<Rotation>(tree, Rotation{radians});
		};
		const glm::vec2 turnedAndScaled{8.45F, 4.0F};
		const glm::vec2 plain{8.45F, 6.0F};
		spawnTree(turnedAndScaled, 0.785398F, 1.5F);
		spawnTree(plain, 0.0F, 1.0F);

		ASSERT_TRUE(runUntil([&] { return siteMarkGoals() > 0; })) << "the turned, scaled trunk holds the site";
		EXPECT_NE(siteMark(turnedAndScaled), nullptr);
		EXPECT_EQ(siteMark(plain), nullptr);
		EXPECT_EQ(phase(), StructureBlueprint::BuildPhase::Clearing);
	}

	// A runtime-spawned bush (an ECS entity, not in the placement index) is marked like placed flora and holds the site in
	// Clearing until his cut takes it, through the same take-source the game wires.
	TEST_F(FootprintClearingTest, ASpawnedBushIsMarkedAndClearedLikePlacedFlora) {
		const glm::vec2 at{6.0F, 6.0F};
		placeBareChunk(at);
		const EntityID	bush = world->createEntity();
		ecs::setPosition(*world, bush, kLanding + at);
		world->addComponent<Appearance>(bush, Appearance{kBush});
		auto colonist = createColonist({1.0F, 1.0F}, {});
		remember(*world->getComponent<Memory>(colonist), at, kBush);
		addItem(*world->getComponent<Inventory>(colonist), "Berry", 5); // fed: he takes the bush only to clear it

		ASSERT_TRUE(runUntil([&] { return siteMark(at, kBush) != nullptr; }))
			<< "the spawned bush blocks the footprint and the site marks it";
		EXPECT_EQ(phase(), StructureBlueprint::BuildPhase::Clearing);

		EXPECT_TRUE(runUntil([&] { return phase() == StructureBlueprint::BuildPhase::AwaitingMaterials; }))
			<< "his clear takes the spawned bush and the site moves on";
		EXPECT_FALSE(world->isAlive(bush));
	}

	TEST_F(FootprintClearingTest, ASiteUnderAFoundationStaysWithThePlayersOrder) {
		const glm::vec2 at{6.0F, 6.0F};
		placeBareChunk(at);
		const EntityID dug = digSiteAt(at);

		ASSERT_TRUE(runUntil([&] { return phase() == StructureBlueprint::BuildPhase::AwaitingMaterials; }));
		EXPECT_EQ(siteMarkGoals(), 0U);
		expectPlayersOrder(at);
		EXPECT_TRUE(world->isAlive(dug));
	}

	// A crate, a pile, and a mover of a harvestable kind are no spawned harvestables (ecs::isSpawnedThing): nothing cuts
	// them, so the site leaves Clearing with them there. The crate is marked to be carried off; a mover walks.
	TEST_F(FootprintClearingTest, ACrateAPileAndAMoverOfAHarvestableKindAreNeverCut) {
		placeBareChunk({4.0F, 4.0F});
		const auto bushAt = [&](glm::vec2 at) {
			const EntityID thing = world->createEntity();
			ecs::setPosition(*world, thing, kLanding + at);
			world->addComponent<Appearance>(thing, Appearance{kBush});
			return thing;
		};
		const glm::vec2 crateAt{2.0F, 6.0F};
		const glm::vec2 pileAt{3.0F, 3.0F};
		const glm::vec2 moverAt{5.0F, 5.0F};
		world->addComponent<Packaged>(bushAt(crateAt), Packaged{});
		world->addComponent<ResourceStack>(bushAt(pileAt), ResourceStack{2});
		world->addComponent<AgentRadius>(bushAt(moverAt), AgentRadius{});

		EXPECT_TRUE(runUntil([&] { return phase() == StructureBlueprint::BuildPhase::AwaitingMaterials; }, 300));
		EXPECT_EQ(siteMarkGoals(), 1U);
		ASSERT_NE(siteMark(crateAt, kBush), nullptr);
		EXPECT_EQ(siteMark(crateAt, kBush)->kind, ecs::testing::shippedEntries().findMark("carry_off"));
		EXPECT_EQ(siteMark(pileAt, kBush), nullptr);
		EXPECT_EQ(siteMark(moverAt, kBush), nullptr);
	}

	// A material Harvest (not a clear) carries its own Wood to the site: he sets out on no fetch at any point, and with the
	// tree down and its Wood in his hands the site never waits on a source. The Wood lands on the manifest.
	TEST_F(FootprintClearingTest, MaterialHarvestCarriesItsYieldToTheSite) {
		const glm::vec2 tree{12.0F, 12.0F}; // outside the footprint: the site is clear from the start
		plantTrees({tree});
		const EntityID colonist = createColonist({11.0F, 11.0F}, {tree});

		bool								 fetched = false;
		bool								 waited = false;
		assets::EntryHandle<assets::WorkRow> cutRow;
		const bool							 built = runUntil([&] {
			const ChainProgress& chain = world->getComponent<Task>(colonist)->chain;
			if (chain.active() && chain.goal.expectedYield != 0) {
				cutRow = chain.row;
			}
			fetched = fetched || (chain.active() && chain.goal.item != 0 && chain.goal.expectedYield == 0 && !chain.goal.carried);
			const auto hauls = GoalTaskRegistry::Get().getGoalsOfType(GoalType::Haul);
			waited = waited || std::ranges::any_of(hauls, [](const GoalTask* haul) { return haul->status == GoalStatus::NoSource; });
			return world->getComponent<StructureBlueprint>(site)->materialsComplete();
		});
		EXPECT_TRUE(built) << "the felled Wood reaches the site";
		EXPECT_FALSE(fetched) << "the cut is its own deposit leg";
		EXPECT_FALSE(waited);
		ASSERT_TRUE(cutRow.valid());
		EXPECT_EQ(ecs::testing::shippedEntries().workRows[cutRow.index].id, "fell_trees") << "by what he cuts, whatever it is for";
	}

	// A goal for a mark brings no item, so what its cut yields is read for the row.
	TEST_F(FootprintClearingTest, AMarkedBushThatYieldsFoodIsForaging) {
		auto&					registry = assets::AssetRegistry::Get();
		assets::AssetDefinition berry = *registry.getDefinition("Berry");
		berry.category = assets::ItemCategory::Food;
		registry.registerTestDefinition(std::move(berry));
		const assets::EntryLibrary& entries = ecs::testing::shippedEntries();
		const glm::vec2				bush{12.0F, 12.0F};
		plantTrees({{14.0F, 12.0F}}, {bush});
		const EntityID colonist = createColonist({11.0F, 11.0F}, {});
		remember(*world->getComponent<Memory>(colonist), bush, kBush);
		marks->registry().mark(entries.findMark("harvest"), registry.getDefNameId(kBush), kLanding + bush, 0.0);

		std::string row;
		ASSERT_TRUE(runUntil([&] {
			for (const EvaluatedOption& option : world->getComponent<DecisionTrace>(colonist)->options) {
				if (option.chainGoalId != 0 && option.row.valid()) {
					row = entries.workRows[option.row.index].id;
				}
			}
			return !row.empty();
		}));
		EXPECT_EQ(row, "foraging");
	}

	// Two colonists clear different things in one footprint. The tree falls while the other
	// colonist is still on his way to the bush; that must not end his clear (same task, same goal).
	// Reaching the bush only after the tree fell, the harvest he starts on that clear removes the bush
	// rather than leaving it to regrow, and the site leaves Clearing.
	TEST_F(FootprintClearingTest, FirstClearToFinishDoesNotResetAnother) {
		const glm::vec2 tree{2.0F, 2.0F};
		const glm::vec2 bush{6.0F, 6.0F};
		plantTrees({tree}, {bush});
		createColonist({1.0F, 1.0F}, {tree});
		auto stripper = createColonist({30.0F, 30.0F}, {});
		remember(*world->getComponent<Memory>(stripper), bush, kBush);
		addItem(*world->getComponent<Inventory>(stripper), "Berry", 5); // fed: he strips the bush only to clear it

		ASSERT_TRUE(runUntil([&] { return !stands(tree); }, 3000, stripper)) << "precondition: the tree is felled first";
		auto* task = world->getComponent<Task>(stripper);
		const auto clearing = [&] {
			return ecs::testing::isRunning(ecs::testing::shippedEntries(), *task, "cut_marked");
		};
		ASSERT_TRUE(clearing()) << "precondition: he is on his way to the bush";
		const uint64_t goalId = task->chain.goal.goalId;

		bool kept = true;
		runUntil(
			[&] {
				kept = kept && clearing() && task->chain.goal.goalId == goalId;
				return false;
			},
			60,
			stripper
		);
		EXPECT_TRUE(kept) << "the tree falling must not reset his clear";

		ecs::setPosition(*world, stripper, task->targetPosition);
		task->state = TaskState::Arrived;
		bool harvested = false;
		bool sameClear = true;
		ASSERT_TRUE(runUntil([&] {
			const bool harvesting = ecs::testing::isPerforming(*world->getComponent<Action>(stripper), "harvest");
			sameClear = sameClear && (harvested || harvesting || task->chain.goal.goalId == goalId);
			harvested = harvested || harvesting;
			return harvested && !harvesting;
		})) << "he harvests the bush";
		EXPECT_TRUE(sameClear) << "on the clear he set out on";
		EXPECT_FALSE(stands(bush, kBush)) << "that harvest removed the bush";

		EXPECT_TRUE(runUntil([&] { return phase() == StructureBlueprint::BuildPhase::AwaitingMaterials; })) << "both are cleared";
		EXPECT_FALSE(stands(tree));
	}

	// A footprint over a chunk whose flora isn't placed yet is not known to be clear: the site waits in
	// Clearing, and moves on once the chunk is placed and holds nothing.
	TEST_F(FootprintClearingTest, SiteOverAnUnplacedChunkWaitsInClearing) {
		EXPECT_FALSE(runUntil([&] { return phase() != StructureBlueprint::BuildPhase::Clearing; }, 300))
			<< "nothing placed under the footprint yet";
		placeBareChunk({4.0F, 4.0F});
		EXPECT_TRUE(runUntil([&] { return phase() == StructureBlueprint::BuildPhase::AwaitingMaterials; }, 300));
	}

	// The same for a site across the border of two chunks.
	TEST_F(FootprintClearingTest, SiteAcrossTwoChunksClearsOnceBothArePlaced) {
		std::int64_t west = 0;
		while (fromLanding(static_cast<double>(west - 2), 8.0).chunk() == fromLanding(static_cast<double>(west + 2), 8.0).chunk()) {
			ASSERT_GT(west -= 2, -1000) << "no border to the west";
		}
		const std::int64_t middle = west * 1000;
		reshapeSite({{middle - 4000, 4000}, {middle + 4000, 4000}, {middle + 4000, 12000}, {middle - 4000, 12000}});
		EXPECT_FALSE(runUntil([&] { return phase() != StructureBlueprint::BuildPhase::Clearing; }, 300));
		placeBareChunk({static_cast<float>(west), 8.0F});
		EXPECT_TRUE(runUntil([&] { return phase() == StructureBlueprint::BuildPhase::AwaitingMaterials; }, 300));
	}

	// A site waiting for its materials keeps its ground clear: a tree that turns up on it is marked at the next scan and
	// holds the material goals, without the site going back to Clearing. The site enters construction once it is cut.
	TEST_F(FootprintClearingTest, AThingArrivingWhileAwaitingMaterialsIsMarkedAndHoldsTheMaterials) {
		placeBareChunk({4.0F, 4.0F});
		ASSERT_TRUE(runUntil([&] { return phase() == StructureBlueprint::BuildPhase::AwaitingMaterials; }, 300));
		const uint64_t umbrella = GoalTaskRegistry::Get().getGoalByDestination(site)->id;
		const auto	   materialStatuses = [&] {
			std::vector<GoalStatus> statuses;
			for (const GoalTask* child : GoalTaskRegistry::Get().getChildGoals(umbrella)) {
				if (child->type != GoalType::Marked) {
					statuses.push_back(child->status);
				}
			}
			return statuses;
		};
		ASSERT_EQ(materialStatuses(), std::vector<GoalStatus>{GoalStatus::NoSource}) << "precondition: the Wood is wanted";

		const glm::vec2 late{3.0F, 3.0F};
		plantTrees({late}); // the chunk's flora, placed late
		ASSERT_TRUE(runUntil([&] { return siteMark(late) != nullptr; }, 60)) << "marked at the next scan";
		EXPECT_EQ(phase(), StructureBlueprint::BuildPhase::AwaitingMaterials) << "not back to Clearing";
		EXPECT_EQ(materialStatuses(), std::vector<GoalStatus>{GoalStatus::Blocked}) << "the materials wait while it stands";

		world->getComponent<StructureBlueprint>(site)->delivered = {{"Wood", 10}};
		runUntil([] { return false; }, 120);
		EXPECT_EQ(phase(), StructureBlueprint::BuildPhase::AwaitingMaterials) << "never entered UnderConstruction over the tree";

		createColonist({1.0F, 1.0F}, {late});
		EXPECT_TRUE(runUntil([&] { return phase() == StructureBlueprint::BuildPhase::UnderConstruction; })) << "cut, and building starts";
		EXPECT_FALSE(stands(late));
		EXPECT_EQ(marks->registry().regionMarkCount(site), 0U);
	}

	// A plant spawned on a site waiting for its materials is marked like placed flora, and the materials wait on it.
	TEST_F(FootprintClearingTest, APlantSpawnedWhileAwaitingMaterialsIsMarked) {
		placeBareChunk({4.0F, 4.0F});
		ASSERT_TRUE(runUntil([&] { return phase() == StructureBlueprint::BuildPhase::AwaitingMaterials; }, 300));

		const glm::vec2 at{5.0F, 5.0F};
		const EntityID	bush = world->createEntity();
		ecs::setPosition(*world, bush, kLanding + at);
		world->addComponent<Appearance>(bush, Appearance{kBush});
		ASSERT_TRUE(runUntil([&] { return siteMark(at, kBush) != nullptr; }, 60)) << "marked at the next scan";
		EXPECT_EQ(siteMark(at, kBush)->kind, ecs::testing::shippedEntries().findMark("harvest")) << "the kind its harvestable names";

		auto colonist = createColonist({1.0F, 1.0F}, {});
		remember(*world->getComponent<Memory>(colonist), at, kBush);
		addItem(*world->getComponent<Inventory>(colonist), "Berry", 5); // fed: he takes the bush only to clear it
		EXPECT_TRUE(runUntil([&] { return !world->isAlive(bush); })) << "cleared";
		EXPECT_EQ(phase(), StructureBlueprint::BuildPhase::AwaitingMaterials);
	}

	// The site owns its marks: each is a mark of the site's region, its goal a child of the site's root, so the work falls
	// under the build's row (Clear site, worded as the build root's) and takes no mark bonus. The player can neither
	// take one off nor clear them all; marking one himself adds his own and leaves the site's.
	TEST_F(FootprintClearingTest, TheSiteOwnsItsMarksAndTheirWorkIsTheBuildsRow) {
		const glm::vec2 tree{2.0F, 2.0F};
		plantTrees({tree});
		const EntityID colonist = createColonist({1.0F, 1.0F}, {tree});

		ASSERT_TRUE(runUntil([&] { return clearing(colonist); }, 60, colonist));
		const Mark* mark = siteMark(tree);
		ASSERT_NE(mark, nullptr);
		EXPECT_EQ(mark->owner(), MarkOwner::Region);
		EXPECT_FALSE(mark->byPlayer);
		const GoalTask* goal = GoalTaskRegistry::Get().getGoal(mark->goalId);
		ASSERT_NE(goal, nullptr);
		EXPECT_EQ(goal->parentGoalId, std::optional<uint64_t>(GoalTaskRegistry::Get().getGoalByDestination(site)->id))
			<< "under the site's root";
		ASSERT_TRUE(goal->marked.has_value() && goal->marked->region.has_value());

		const std::vector<const EvaluatedOption*> options = clearOptions(colonist);
		ASSERT_EQ(options.size(), 1U);
		const auto clearSite = ecs::testing::shippedEntries().findWorkRow("clear_site");
		ASSERT_TRUE(clearSite.valid());
		EXPECT_EQ(options.front()->row, clearSite) << "the build's row, not the kind of cut's";
		EXPECT_EQ(world->getComponent<Task>(colonist)->chain.row, clearSite) << "his task keeps the row it was picked under";
		EXPECT_EQ(options.front()->markBonus, 0) << "a region's mark takes no bonus";
		EXPECT_EQ(describeOption(*world, *options.front()), "Clearing Clear Test Tree from build site");

		MarkRegistry& registry = marks->registry();
		EXPECT_FALSE(registry.unmark(keyOf(tree))) << "the player has no mark there to take off";
		EXPECT_EQ(registry.unmarkAll(), 0U);
		EXPECT_NE(siteMark(tree), nullptr) << "the site's mark stands";
		registry.mark(
			ecs::testing::shippedEntries().findMark("chop"), assets::AssetRegistry::Get().getDefNameId(kTree), kLanding + tree, 0.0
		);
		ASSERT_NE(siteMark(tree), nullptr);
		EXPECT_TRUE(siteMark(tree)->byPlayer);
		EXPECT_EQ(siteMark(tree)->goalId, goal->id) << "his mark joins the site's, which keeps its goal";
		*world->getComponent<Task>(colonist) = Task{};
		world->getComponent<DecisionTrace>(colonist)->options.clear();
		ASSERT_TRUE(runUntil([&] { return !clearOptions(colonist).empty(); }, 10, colonist));
		EXPECT_EQ(clearOptions(colonist).front()->markBonus, 0) << "his mark on the site's takes no bonus either";
		EXPECT_TRUE(registry.unmark(keyOf(tree)));
		ASSERT_NE(siteMark(tree), nullptr) << "taking his own off leaves the site's";
		EXPECT_FALSE(siteMark(tree)->byPlayer);
	}

	// What a clear can't carry lies where the tree stood, on the site, until somebody carries it.
	TEST_F(FootprintClearingTest, AClearsSurplusDropsWhereItWasCut) {
		std::vector<glm::vec2> drops;
		world->getSystem<ActionSystem>().setDropResourceCallback(countedDrops([&](const std::string&, world::WorldPoint at, uint32_t, world::WorldPoint) {
			drops.push_back(world::offset(kLanding, at));
		}));
		const std::vector<glm::vec2> trees{{2.0F, 2.0F}};
		plantTrees(trees);
		createColonist({1.0F, 1.0F}, trees);

		ASSERT_TRUE(runUntil([&] { return !stands(trees[0]); })) << "the tree is felled";
		ASSERT_EQ(drops.size(), 1U) << "six of the twenty wood do not fit the arms";
		EXPECT_LE(glm::distance(drops.front(), trees[0]), kPlaceRoundingMeters) << "dropped at (" << drops.front().x << ", " << drops.front().y << ")";
	}

	// A loose pile the build has no use for is carried off by a colonist: nothing moves by itself, and building waits for it.
	TEST_F(FootprintClearingTest, APileOnTheFootprintIsCarriedOffBeforeBuildingStarts) {
		layDrops();
		placeBareChunk({4.0F, 4.0F});
		const EntityID pile = pileAt({5.0F, 4.0F});
		deliverEverything();

		EXPECT_FALSE(runUntil([&] { return building(); }, 300)) << "nobody has carried it off";
		EXPECT_EQ(phase(), StructureBlueprint::BuildPhase::AwaitingMaterials);
		EXPECT_TRUE(world->isAlive(pile));

		const EntityID colonist = createColonist({1.0F, 1.0F}, {});
		remember(*world->getComponent<Memory>(colonist), {5.0F, 4.0F}, "Berry");
		ASSERT_TRUE(runUntil([&] { return carryingOff(colonist); }));
		EXPECT_EQ(world->getComponent<Task>(colonist)->reason, "Clearing Berry from build site");
		ASSERT_TRUE(runUntil([&] { return building(); }));
		EXPECT_FALSE(world->isAlive(pile));
		EXPECT_TRUE(jumped.empty());
		ASSERT_EQ(laid.size(), 1U);
		EXPECT_EQ(laid.front().quantity, 7U) << "one armful, one trip";
		EXPECT_TRUE(laid.front().close);
		EXPECT_GT(laid.front().at.x, 8.0F) << "out past the nearest edge";
		EXPECT_LT(laid.front().at.x, 9.0F);
	}

	// Somebody carrying a load off sees it to the edge, though its mark goes the moment the pile is off the ground.
	TEST_F(FootprintClearingTest, ALoadIsCarriedToTheEdgeThoughItsMarkIsGone) {
		layDrops();
		placeBareChunk({4.0F, 4.0F});
		pileAt({5.0F, 4.0F}, "Pebble");
		const EntityID colonist = createColonist({1.0F, 1.0F}, {});
		heldOnceLoaded = colonist;
		remember(*world->getComponent<Memory>(colonist), {5.0F, 4.0F}, "Pebble");
		ASSERT_TRUE(runUntil([&] { return world->getComponent<Inventory>(colonist)->getQuantity("Pebble") == 7U; }));

		runUntil([] { return false; }, 200);
		EXPECT_EQ(siteMark({5.0F, 4.0F}, "Pebble"), nullptr);
		EXPECT_TRUE(laid.empty());
		heldOnceLoaded = kInvalidEntity;
		ASSERT_TRUE(runUntil([&] { return !laid.empty(); }, 300));
		EXPECT_GT(laid.front().at.x, 8.0F);
		EXPECT_EQ(world->getComponent<Inventory>(colonist)->getQuantity("Pebble"), 0U);
	}

	// With the site cancelled under him he puts the load down.
	TEST_F(FootprintClearingTest, ALoadIsSetDownWhenItsSiteIsCancelled) {
		layDrops();
		placeBareChunk({4.0F, 4.0F});
		pileAt({5.0F, 4.0F}, "Pebble");
		const EntityID colonist = createColonist({1.0F, 1.0F}, {});
		heldOnceLoaded = colonist;
		remember(*world->getComponent<Memory>(colonist), {5.0F, 4.0F}, "Pebble");
		ASSERT_TRUE(runUntil([&] { return world->getComponent<Inventory>(colonist)->getQuantity("Pebble") == 7U; }));
		construction->letGoOf(site);
		world->destroyEntity(site);

		EXPECT_TRUE(runUntil([&] { return !laid.empty(); }, 600));
		EXPECT_EQ(world->getComponent<Inventory>(colonist)->getQuantity("Pebble"), 0U);
	}

	// What the build still needs is left for its deliveries; what is over once it has enough is carried off.
	TEST_F(FootprintClearingTest, APileTheBuildNeedsIsDeliveredAndTheRestCarriedOff) {
		layDrops();
		placeBareChunk({4.0F, 4.0F});
		pileAt({5.0F, 4.0F});
		world->getComponent<StructureBlueprint>(site)->required = {{"Berry", 4}};
		const EntityID colonist = createColonist({1.0F, 1.0F}, {});
		remember(*world->getComponent<Memory>(colonist), {5.0F, 4.0F}, "Berry");

		ASSERT_TRUE(runUntil([&] {
			EXPECT_TRUE(world->getComponent<StructureBlueprint>(site)->remaining("Berry") == 0 || siteMarkGoals() == 0U);
			return world->getComponent<StructureBlueprint>(site)->materialsComplete();
		}));
		ASSERT_TRUE(runUntil([&] { return building(); }));
		ASSERT_EQ(laid.size(), 1U);
		EXPECT_EQ(laid.front().quantity, 3U);
		EXPECT_FALSE(onRing({{0, 0}, {8000, 0}, {8000, 8000}, {0, 8000}}, laid.front().at));
	}

	// A pile put down on the site while it waits is carried off as the first was.
	TEST_F(FootprintClearingTest, APileDroppedOnAWaitingSiteIsCarriedOff) {
		layDrops();
		placeBareChunk({4.0F, 4.0F});
		const EntityID colonist = createColonist({1.0F, 1.0F}, {});
		ASSERT_TRUE(runUntil([&] { return phase() == StructureBlueprint::BuildPhase::AwaitingMaterials; }, 300));
		pileAt({5.0F, 4.0F});
		remember(*world->getComponent<Memory>(colonist), {5.0F, 4.0F}, "Berry");
		deliverEverything();

		ASSERT_TRUE(runUntil([&] { return building(); }));
		ASSERT_EQ(laid.size(), 1U);
		EXPECT_GT(laid.front().at.x, 8.0F);
	}

	// Beside another site the nearest edge leads onto it, so the pile goes past the nearest that leads off both.
	TEST_F(FootprintClearingTest, APileBetweenTwoSitesIsCarriedOffBoth) {
		layDrops();
		placeBareChunk({4.0F, 4.0F});
		ASSERT_TRUE(topology.commitFoundation(construction::test::landingFrame(), {{8000, 0}, {16000, 0}, {16000, 8000}, {8000, 8000}}, "wood").ok());
		pileAt({7.0F, 3.0F});
		const EntityID colonist = createColonist({1.0F, 1.0F}, {});
		remember(*world->getComponent<Memory>(colonist), {7.0F, 3.0F}, "Berry");
		deliverEverything();

		ASSERT_TRUE(runUntil([&] { return building(); }));
		ASSERT_EQ(laid.size(), 1U);
		EXPECT_LT(laid.front().at.y, 0.0F) << "3 m to the near side, not onto the site beside it";
	}

	// A pile waits as a tree does, and its mark says why: unseen, no way to it, or nobody let to clear sites.
	TEST_F(FootprintClearingTest, APileNobodyCanCarryOffHoldsTheSiteAndSaysWhy) {
		layDrops();
		placeBareChunk({4.0F, 4.0F});
		const glm::vec2 at{5.0F, 4.0F};
		pileAt(at);
		deliverEverything();
		const EntityID colonist = createColonist({1.0F, 1.0F}, {});
		const auto	   waits = [&](MarkWait wait) {
			return runUntil([&] {
				const Mark* mark = siteMark(at, "Berry");
				return mark != nullptr && mark->wait == wait;
			}, 300);
		};
		EXPECT_TRUE(waits(MarkWait::Unseen));

		const assets::EntryLibrary& library = ecs::testing::shippedEntries();
		setWorkPriority(*world, library.workRows, colonist, library.findWorkRow("clear_site"), WorkPrioritySetting{.forbidden = true});
		remember(*world->getComponent<Memory>(colonist), at, "Berry");
		EXPECT_FALSE(runUntil([&] { return building(); }, 300));
		EXPECT_FALSE(carryingOff(colonist));

		setWorkPriority(*world, library.workRows, colonist, library.findWorkRow("clear_site"), workPriorityAt(5));
		EXPECT_TRUE(runUntil([&] { return building(); }));
		EXPECT_EQ(laid.size(), 1U);
	}

	// With no ground to set it down on, a thing's spot is looked for once, and again only when the structures or the mesh
	// changed; the mesh made round a colonist gives it one.
	TEST_F(FootprintClearingTest, GroundToSetAThingDownOnIsLookedForAgainOnlyOnceSomethingChanged) {
		layDrops();
		placeBareChunk({4.0F, 4.0F});
		land.stand(kLanding.place(), 300.0);
		placeEveryChunk(land.keeper());
		placeNothingElsewhere(executor);
		auto& navigation = world->registerSystem<NavigationSystem>();
		navigation.setGround(&land.keeper());
		navigation.setPlacementData(&executor);
		navigation.setConstructionWorld(&topology);
		const glm::vec2 at{5.0F, 4.0F};
		pileAt(at, "Pebble");
		deliverEverything();
		layCrates();
		// One who has seen the crate, and isn't let to carry it.
		const assets::EntryLibrary& library = ecs::testing::shippedEntries();
		const EntityID				watcher = createColonist({-3.0F, 3.0F}, {});
		setWorkPriority(*world, library.workRows, watcher, library.findWorkRow("clear_site"), WorkPrioritySetting{.forbidden = true});
		sees(watcher, crateAt({3.0F, 4.0F}));

		ASSERT_TRUE(runUntil([&] { return siteMark(at, "Pebble") != nullptr; }, 100));
		runUntil([] { return false; }, 300);
		ASSERT_FALSE(siteMark(at, "Pebble")->setDownAt.has_value()) << "nothing is meshed";
		EXPECT_EQ(construction->setDownSearches(), 2U) << "one for each thing";
		ASSERT_NE(siteMark({3.0F, 4.0F}, kShelf), nullptr);
		EXPECT_EQ(siteMark({3.0F, 4.0F}, kShelf)->wait, MarkWait::NoSpot);

		const auto beside =
			topology.commitFoundation(construction::test::landingFrame(), {{12000, 0}, {16000, 0}, {16000, 4000}, {12000, 4000}}, "wood");
		ASSERT_TRUE(beside.ok());
		runUntil([] { return false; }, 300);
		EXPECT_EQ(construction->setDownSearches(), 4U) << "the structures changed";

		// A cancelled site goes while the pass runs, after this one was judged.
		construction->setStructureDeconstructedCallback([&](EntityID gone) {
			topology.removeFoundation(world->getComponent<Structure>(gone)->graphId);
			world->destroyEntity(gone);
		});
		const EntityID cancelled = world->createEntity();
		ecs::setPosition(*world, cancelled, fromLanding(14.0F, 2.0F));
		world->addComponent<Structure>(cancelled, Structure{StructureKind::Foundation, beside.id});
		StructureBlueprint order;
		order.demolishing = true;
		world->addComponent<StructureBlueprint>(cancelled, std::move(order));
		runUntil([] { return false; }, 300);
		ASSERT_FALSE(world->isAlive(cancelled));
		EXPECT_EQ(construction->setDownSearches(), 6U) << "a site was cancelled";

		const EntityID colonist = createColonist({-3.0F, -3.0F}, {});
		world->addComponent<AgentRadius>(colonist, AgentRadius{});
		world->getComponent<Memory>(colonist)->sightRadius = 60.0F;
		EXPECT_TRUE(runUntil([&] {
			navigation.finishPendingBuilds();
			const Mark* mark = siteMark(at, "Pebble");
			return mark != nullptr && mark->setDownAt.has_value();
		}, 300)) << "the mesh changed";
		const std::uint64_t searches = construction->setDownSearches();
		runUntil([] { return false; }, 300);
		EXPECT_EQ(construction->setDownSearches(), searches);
	}

	// A thing's spot lies past a door in a wall along the site. Locked, the door has it carried elsewhere, and unlocked, there
	// again.
	TEST_F(FootprintClearingTest, ASpotToSetAThingDownOnGoesByTheLocksOfDoors) {
		ASSERT_TRUE(assets::ConstructionRegistry::Get().load((test_support::repoRoot() / "assets" / "config" / "construction").string()));
		const auto wall = topology.commitSegment(
			construction::test::landingFrame(), {-2000, -250}, {10000, -250}, "Wood", "Standard", construction::kInvalidFoundation, topology.version()
		);
		ASSERT_TRUE(wall.ok());
		ASSERT_EQ(wall.createdSegments.size(), 1U);
		ASSERT_TRUE(topology.setSegmentState(wall.createdSegments.front(), construction::FoundationState::Built));
		const construction::OpeningId door = topology.addOpening(wall.createdSegments.front(), 0.5F, "Door", "Wood", "Regular");
		ASSERT_NE(door, construction::kInvalidOpening);
		ASSERT_TRUE(topology.setOpeningState(door, construction::FoundationState::Built));

		layDrops();
		placeBareChunk({4.0F, 4.0F});
		land.stand(kLanding.place(), 300.0);
		placeEveryChunk(land.keeper());
		placeNothingElsewhere(executor);
		auto& navigation = world->registerSystem<NavigationSystem>();
		navigation.setGround(&land.keeper());
		navigation.setPlacementData(&executor);
		navigation.setConstructionWorld(&topology);
		const glm::vec2 at{4.0F, 1.0F};
		pileAt(at, "Pebble");
		deliverEverything();
		// Nobody carries it off.
		const EntityID colonist = createColonist({-3.0F, -3.0F}, {});
		world->addComponent<AgentRadius>(colonist, AgentRadius{});
		world->getComponent<Memory>(colonist)->sightRadius = 60.0F;
		const assets::EntryLibrary& library = ecs::testing::shippedEntries();
		setWorkPriority(*world, library.workRows, colonist, library.findWorkRow("clear_site"), WorkPrioritySetting{.forbidden = true});

		const auto isPastTheDoor = [&](bool expected) {
			return runUntil([&] {
				navigation.finishPendingBuilds();
				const Mark* mark = siteMark(at, "Pebble");
				return mark != nullptr && mark->setDownAt.has_value() &&
					   (glm::distance(world::offset(kLanding, *mark->setDownAt), {4.0F, -0.85F}) < 0.1F) == expected;
			}, 300);
		};
		ASSERT_TRUE(isPastTheDoor(true));
		const std::uint64_t version = topology.version();
		ASSERT_TRUE(topology.setDoorSetting(door, construction::DoorSetting::LockedClosed));
		EXPECT_TRUE(isPastTheDoor(false)) << "through a locked door";
		ASSERT_TRUE(topology.setDoorSetting(door, construction::DoorSetting::Ordinary));
		EXPECT_TRUE(isPastTheDoor(true)) << "kept from when it was locked";
		EXPECT_EQ(topology.version(), version) << "test setup: the walls changed";
	}

	class DoorwayClearingTest : public FootprintClearingTest, public ::testing::WithParamInterface<std::tuple<bool, construction::DoorSetting>> {};

	// What lies in a doorway is carried out of it before work beside him, whatever the door is set to: a pile and a crate alike.
	TEST_P(DoorwayClearingTest, WhatLiesInItIsCarriedOffFirst) {
		const auto [isCrate, setting] = GetParam();
		layDrops();
		layCrates();
		placeBareChunk({4.0F, 4.0F});
		const auto [entity, door] = builtDoor();
		if (setting != construction::DoorSetting::Ordinary) {
			ASSERT_TRUE(topology.setDoorSetting(door, setting));
		}
		const glm::vec2 beside{5.0F, 1.0F};
		const EntityID	other = pileAt(beside);
		const EntityID	thing = isCrate ? crateAt(kDoorAt) : pileAt(kDoorAt, "Pebble");
		deliverEverything();
		const EntityID colonist = createColonist({5.0F, 0.5F}, {});
		remember(*world->getComponent<Memory>(colonist), beside, "Berry");
		if (isCrate) {
			sees(colonist, thing);
		} else {
			remember(*world->getComponent<Memory>(colonist), kDoorAt, "Pebble");
		}
		const auto inTheDoorway = [&](glm::vec2 at) { return anyFootprintContains(builtDoorways(topology), kLanding + at); };
		ASSERT_TRUE(inTheDoorway(kDoorAt));
		const bool crate = isCrate;
		const auto isOut = [&] { return crate ? !holdsCrate(colonist, thing) && !inTheDoorway(whereLies(thing)) : !laid.empty(); };
		ASSERT_TRUE(runUntil([&] {
			EXPECT_TRUE(world->isAlive(other)) << "the site first";
			return isOut();
		}, 600));
		const glm::vec2 now = isCrate ? whereLies(thing) : laid.front().at;
		EXPECT_FALSE(inTheDoorway(now));
		EXPECT_LT(glm::distance(now, kDoorAt), 2.0F);
		EXPECT_TRUE(jumped.empty());
		EXPECT_TRUE(runUntil([&] { return building(); })) << "then the site";
		EXPECT_EQ(marks->registry().regionMarkCount(entity), 0U);
		EXPECT_EQ(siteMarkGoals(), 0U);
	}

	INSTANTIATE_TEST_SUITE_P(
		EachSetting,
		DoorwayClearingTest,
		::testing::Combine(
			::testing::Bool(),
			::testing::Values(construction::DoorSetting::Ordinary, construction::DoorSetting::AlwaysOpen, construction::DoorSetting::LockedClosed)
		)
	);

	// A pile whose point is beside the doorway is carried off while its ground reaches in, and left alone once it doesn't.
	TEST_F(FootprintClearingTest, ADoorwayIsClearedOfWhatReachesIntoIt) {
		layDrops();
		placeBareChunk({4.0F, 4.0F});
		const auto [entity, door] = builtDoor();
		float half = 0.4F;
		world->getSystem<DoorSystem>().setThingGround([&half](EntityID) { return GroundBox{.half = {half, half}}; });
		const glm::vec2 besideIt = kDoorAt + glm::vec2{0.0F, 0.4F};
		ASSERT_FALSE(anyFootprintContains(builtDoorways(topology), kLanding + besideIt));
		const EntityID pile = pileAt(besideIt, "Pebble");
		const auto	   marked = [&, owner = entity] { return marks->registry().regionMarkCount(owner) == 1U; };
		EXPECT_TRUE(runUntil(marked, 100));
		half = 0.1F;
		world->getComponent<ResourceStack>(pile)->quantity += 1;
		EXPECT_TRUE(runUntil([&] { return !marked(); }, 100));
		EXPECT_FALSE(runUntil(marked, 100));
		EXPECT_TRUE(world->isAlive(pile));
	}

	// What lies in an indoor doorway goes down on the floor beside it, though ground off the floor is not far.
	TEST_F(FootprintClearingTest, AnIndoorDoorwayIsClearedOntoTheFloorBesideIt) {
		layDrops();
		placeBareChunk({4.0F, 4.0F});
		const construction::CommitResult floor = topology.commitFoundation(
			construction::test::landingFrame(), {{0, -6000}, {8000, -6000}, {8000, -1000}, {0, -1000}}, "wood"
		);
		ASSERT_TRUE(floor.ok());
		ASSERT_TRUE(topology.setState(floor.id, construction::FoundationState::Built));
		builtDoor();
		pileAt(kDoorAt, "Pebble");
		const auto mark = [&] {
			return marks->registry().find(placeKey(kLanding + kDoorAt, assets::AssetRegistry::Get().getDefNameId("Pebble")));
		};
		ASSERT_TRUE(runUntil([&] { return mark() != nullptr && mark()->setDownAt.has_value(); }, 100));
		EXPECT_LT(glm::distance(world::offset(kLanding, *mark()->setDownAt), kDoorAt), 0.9F);
	}

	// A door ordered down, or gone, has nothing carried out of its doorway.
	TEST_F(FootprintClearingTest, ADoorwayIsNoLongerClearedOnceItsDoorComesDown) {
		layDrops();
		placeBareChunk({4.0F, 4.0F});
		const auto [entity, door] = builtDoor();
		const EntityID pile = pileAt(kDoorAt, "Pebble");
		const auto	   marked = [&, owner = entity] { return marks->registry().regionMarkCount(owner) == 1U; };
		ASSERT_TRUE(runUntil(marked, 100));
		const Mark* mark = marks->registry().find(placeKey(kLanding + kDoorAt, assets::AssetRegistry::Get().getDefNameId("Pebble")));
		ASSERT_NE(mark, nullptr);
		const GoalTask* goal = GoalTaskRegistry::Get().getGoal(mark->goalId);
		ASSERT_NE(goal, nullptr);
		EXPECT_FALSE(goal->parentGoalId.has_value());
		EXPECT_EQ(markedFor(*goal), MarkedFor::Doorway);

		world->getComponent<StructureBlueprint>(entity)->demolishing = true;
		EXPECT_TRUE(runUntil([&] { return !marked(); }, 100));
		world->getComponent<StructureBlueprint>(entity)->demolishing = false;
		ASSERT_TRUE(runUntil(marked, 100));
		ASSERT_TRUE(topology.removeOpening(door));
		EXPECT_TRUE(runUntil([&] { return !marked(); }, 100));
		EXPECT_TRUE(world->isAlive(pile));
		EXPECT_TRUE(marks->registry().empty());
	}

	// What lies on a part of a floor being taken up is carried off as Hauling before anybody works on it: nothing moves by
	// itself.
	TEST_F(FootprintClearingTest, APileOnAFloorPartIsCarriedOffBeforeItIsTakenUp) {
		layDrops();
		placeAroundTheSite({}, {28.0F, 4.0F});
		const EntityID	order = orderPartRemoved();
		const glm::vec2 at{29.0F, 2.0F};
		const EntityID	pile = pileAt(at);
		const EntityID	kept = pileAt({22.0F, 5.0F});
		const EntityID	colonist = createColonist({25.0F, 8.0F}, {});
		const assets::EntryLibrary& library = ecs::testing::shippedEntries();
		setWorkPriority(*world, library.workRows, colonist, library.findWorkRow("hauling"), WorkPrioritySetting{.forbidden = true});
		remember(*world->getComponent<Memory>(colonist), at, "Berry");

		EXPECT_FALSE(runUntil([&] { return openToWork(order); }, 300)) << "he may not haul";
		EXPECT_TRUE(world->isAlive(pile));
		EXPECT_EQ(siteMarkGoals(), 1U);
		EXPECT_EQ(marks->registry().regionMarkCount(order), 1U);

		setWorkPriority(*world, library.workRows, colonist, library.findWorkRow("hauling"), workPriorityAt(5));
		ASSERT_TRUE(runUntil([&] {
			EXPECT_FALSE(openToWork(order));
			return carryingOff(colonist);
		}));
		EXPECT_EQ(world->getComponent<Task>(colonist)->reason, "Carrying Berry off");
		ASSERT_TRUE(runUntil([&] {
			EXPECT_FALSE(world->isAlive(pile) && openToWork(order));
			return !world->isAlive(order);
		})) << "taken up once bare";
		EXPECT_TRUE(jumped.empty());
		ASSERT_EQ(laid.size(), 1U);
		EXPECT_FALSE(onRing(kPart, laid.front().at));
		EXPECT_FALSE(onRing({{20000, 0}, {30000, 0}, {30000, 10000}, {20000, 10000}}, laid.front().at)) << "off the floor that stays too";
		EXPECT_TRUE(world->isAlive(kept));
		EXPECT_EQ(siteMarkGoals(), 0U);
	}

	// A floor with no work to undo waits for its pile too, and one whose removal is called off halfway leaves the load on the
	// ground and nothing of the order behind.
	TEST_F(FootprintClearingTest, AFloorPartWithNoWorkWaitsForItsPileAndACancelLeavesNothing) {
		layDrops();
		placeAroundTheSite({}, {28.0F, 4.0F});
		const glm::vec2 at{29.0F, 2.0F};
		const EntityID	colonist = createColonist({25.0F, 8.0F}, {});
		const EntityID	order = orderPartRemoved();
		world->getComponent<StructureBlueprint>(order)->workDone = 0.0F;
		pileAt(at, "Pebble");
		EXPECT_FALSE(runUntil([&] { return !world->isAlive(order); }, 300));
		heldOnceLoaded = colonist;
		remember(*world->getComponent<Memory>(colonist), at, "Pebble");
		pileAt({28.0F, 1.0F}, "Pebble");
		ASSERT_TRUE(runUntil([&] { return world->getComponent<Inventory>(colonist)->getQuantity("Pebble") == 7U; }));
		ASSERT_TRUE(world->isAlive(order)) << "the other pile still lies there";

		ASSERT_TRUE(construction->withdrawDemolition(order));
		ASSERT_TRUE(topology.removeRemoval(world->getComponent<Structure>(order)->graphId));
		world->destroyEntity(order);
		ASSERT_TRUE(runUntil([&] { return !laid.empty(); }, 600));
		EXPECT_EQ(world->getComponent<Inventory>(colonist)->getQuantity("Pebble"), 0U);
		EXPECT_TRUE(marks->registry().empty());
		EXPECT_EQ(siteMarkGoals(), 0U);
		EXPECT_EQ(GoalTaskRegistry::Get().getGoalByDestination(order), nullptr);
		EXPECT_FALSE(carryingOff(colonist));

		const EntityID again = orderPartRemoved();
		world->getComponent<StructureBlueprint>(again)->workDone = 0.0F;
		world->getComponent<Memory>(colonist)->clear();
		EXPECT_FALSE(runUntil([&] { return !world->isAlive(again); }, 100)) << "a new order waits for it as the first did";
	}

	// The same thing on a build site and on a floor being taken up is two rows' work: one the player has switched off does not
	// keep the other's from being done.
	TEST_F(FootprintClearingTest, HaulingSwitchedOffHoldsAFloorPartAndNotABuildSite) {
		const EntityID order = pilesOnAPartAndASite("hauling");
		EXPECT_TRUE(runUntil([&] { return building(); }));
		EXPECT_EQ(marks->registry().regionMarkCount(order), 1U);
		EXPECT_FALSE(openToWork(order));
	}

	TEST_F(FootprintClearingTest, ClearSiteSwitchedOffHoldsABuildSiteAndNotAFloorPart) {
		const EntityID order = pilesOnAPartAndASite("clear_site");
		EXPECT_TRUE(runUntil([&] { return openToWork(order); }));
		EXPECT_EQ(marks->registry().regionMarkCount(site), 1U);
		EXPECT_FALSE(building());
	}

	TEST_F(FootprintClearingTest, ACrateOnAFloorPartIsCarriedOffBeforeItIsTakenUp) {
		layCrates();
		placeAroundTheSite({}, {28.0F, 4.0F});
		const EntityID				order = orderPartRemoved();
		const EntityID				crate = crateAt({28.0F, 1.0F});
		const EntityID				kept = crateAt({22.0F, 5.0F});
		const EntityID				colonist = createColonist({25.0F, 8.0F}, {});
		sees(colonist, crate);
		const assets::EntryLibrary& library = ecs::testing::shippedEntries();
		setWorkPriority(*world, library.workRows, colonist, library.findWorkRow("hauling"), WorkPrioritySetting{.forbidden = true});

		EXPECT_FALSE(runUntil([&] { return openToWork(order); }, 300)) << "he may not haul";
		EXPECT_EQ(world->getComponent<ecs::Location>(crate)->point, fromLanding(28.0F, 1.0F));

		setWorkPriority(*world, library.workRows, colonist, library.findWorkRow("hauling"), workPriorityAt(5));
		ASSERT_TRUE(runUntil([&] { return carryingCrateOff(colonist); }));
		EXPECT_EQ(world->getComponent<Task>(colonist)->reason, "Carrying Shelf off");
		ASSERT_TRUE(runUntil([&] {
			EXPECT_FALSE(openToWork(order) && (onRing(kPart, whereLies(crate)) || holdsCrate(colonist, crate)));
			return !world->isAlive(order);
		})) << "taken up once bare";
		EXPECT_FALSE(onRing({{20000, 0}, {30000, 0}, {30000, 10000}, {20000, 10000}}, whereLies(crate)));
		EXPECT_EQ(world->getComponent<ecs::Location>(kept)->point, fromLanding(22.0F, 5.0F));
		EXPECT_TRUE(jumped.empty());
		EXPECT_EQ(siteMarkGoals(), 0U);
	}

	// A crate ordered taken apart is not carried off the part: that would only end in a refused lift. With the order taken
	// back it is carried off as any is.
	TEST_F(FootprintClearingTest, ACrateOrderedApartIsNotCarriedOffAFloorPart) {
		layCrates();
		placeAroundTheSite({}, {25.0F, 4.0F});
		orderPartRemoved();
		const EntityID crate = crateAt({28.0F, 1.0F});
		auto&		   order = world->addComponent<StructureBlueprint>(crate, StructureBlueprint{.phase = StructureBlueprint::BuildPhase::Complete});
		order.workTotal = 5.0F;
		order.workDone = 5.0F;
		order.demolishing = true;
		const EntityID				colonist = createColonist({25.0F, 8.0F}, {});
		const assets::EntryLibrary& library = ecs::testing::shippedEntries();
		setWorkPriority(*world, library.workRows, colonist, library.findWorkRow("deconstruct"), WorkPrioritySetting{.forbidden = true});
		sees(colonist, crate);

		EXPECT_FALSE(runUntil([&] { return carryingCrateOff(colonist); }, 300));
		EXPECT_NE(marks->registry().find(keyOf({28.0F, 1.0F}, kShelf)), nullptr) << "the part still waits for it";
		world->removeComponent<StructureBlueprint>(crate);
		EXPECT_TRUE(runUntil([&] { return carryingCrateOff(colonist); }));
	}

	// A removal called off while a crate is on its way off the part: he puts it down where he is, and nothing of the order is
	// left.
	TEST_F(FootprintClearingTest, ACrateIsSetDownWhenItsFloorsRemovalIsCancelled) {
		world->registerSystem<BuildGoalSystem>();
		layCrates();
		placeAroundTheSite({placed(kBush, {28.0F, -4.0F})}, {28.0F, 4.0F});
		const EntityID order = orderPartRemoved();
		const EntityID crate = crateAt({28.0F, 1.0F});
		const EntityID colonist = createColonist({25.0F, 8.0F}, {});
		sees(colonist, crate);
		heldOnceLoaded = colonist;
		ASSERT_TRUE(runUntil([&] { return holdsCrate(colonist, crate); }));
		ecs::setPosition(*world, colonist, fromLanding(28.0F, 2.5F));

		ASSERT_TRUE(construction->withdrawDemolition(order));
		ASSERT_TRUE(topology.removeRemoval(world->getComponent<Structure>(order)->graphId));
		world->destroyEntity(order);
		giveOtherWork(colonist, {28.0F, -4.0F});
		ASSERT_TRUE(runUntil([&] { return !holdsCrate(colonist, crate); }, 600));
		EXPECT_LT(glm::distance(whereLies(crate), glm::vec2(28.0F, 2.5F)), 0.001F);
		EXPECT_FALSE(world->getComponent<Packaged>(crate)->beingCarried);
		EXPECT_EQ(marks->registry().regionMarkCount(order), 0U);
		EXPECT_EQ(marks->registry().find(keyOf({28.0F, 1.0F}, kShelf)), nullptr);
		EXPECT_EQ(marks->registry().find(keyOf(whereLies(crate), kShelf)), nullptr);
		EXPECT_EQ(siteMarkGoals(), 0U);
		EXPECT_EQ(GoalTaskRegistry::Get().getGoalByDestination(order), nullptr);
		EXPECT_FALSE(carryingCrateOff(colonist));

		heldOnceLoaded = kInvalidEntity;
		world->getComponent<Packaged>(crate)->targetPosition = fromLanding(18.0F, 5.0F);
		EXPECT_TRUE(runUntil([&] { return !world->hasComponent<Packaged>(crate); })) << "no claim is left on it";
	}

	// Let go of on a part still to be cleared, a crate lies there and is marked again.
	TEST_F(FootprintClearingTest, ACrateLetGoOfOnAFloorPartLiesThereAndIsMarkedAgain) {
		layCrates();
		placeAroundTheSite({placed(kBush, {28.0F, -4.0F})}, {28.0F, 4.0F});
		const EntityID order = orderPartRemoved();
		const EntityID crate = crateAt({28.0F, 1.0F});
		const EntityID colonist = createColonist({25.0F, 8.0F}, {});
		sees(colonist, crate);
		heldOnceLoaded = colonist;
		ASSERT_TRUE(runUntil([&] { return holdsCrate(colonist, crate); }));
		ecs::setPosition(*world, colonist, fromLanding(28.0F, 2.5F));
		const assets::EntryLibrary& library = ecs::testing::shippedEntries();
		giveOtherWork(colonist, {28.0F, -4.0F});
		setWorkPriority(*world, library.workRows, colonist, library.findWorkRow("hauling"), WorkPrioritySetting{.forbidden = true});
		ASSERT_TRUE(runUntil([&] { return !holdsCrate(colonist, crate); }, 600));
		EXPECT_LT(glm::distance(whereLies(crate), glm::vec2(28.0F, 2.5F)), 0.001F);
		EXPECT_TRUE(runUntil([&] { return marks->registry().regionMarkCount(order) == 1U && marks->registry().find(keyOf(whereLies(crate), kShelf)) != nullptr; }, 60));
		EXPECT_FALSE(openToWork(order));
	}

	// Two colonists and more than an armful: each trip takes what he can carry, and none of it is lost.
	TEST_F(FootprintClearingTest, ABigPileIsCarriedOffByTheArmful) {
		layDrops();
		placeBareChunk({4.0F, 4.0F});
		const glm::vec2 at{5.0F, 4.0F};
		pileAt(at, "Berry", 60);
		deliverEverything();
		for (const glm::vec2 from : {glm::vec2{1.0F, 1.0F}, glm::vec2{2.0F, 1.0F}}) {
			const EntityID colonist = createColonist(from, {});
			world->getComponent<Inventory>(colonist)->carryCapacityKg = 3.0F;
			remember(*world->getComponent<Memory>(colonist), at, "Berry");
		}

		ASSERT_TRUE(runUntil([&] { return building(); }));
		uint32_t total = 0;
		for (const Laid& load : laid) {
			EXPECT_LE(load.quantity, 20U);
			EXPECT_GT(load.quantity, 1U);
			total += load.quantity;
		}
		EXPECT_EQ(total, 60U);
		EXPECT_LE(laid.size(), 4U);
	}

	// A courtyard is shut in once its walls stand, so a pile beside it goes out past the outer edge; one lying in it is not
	// on the footprint.
	TEST_F(FootprintClearingTest, APileBesideACourtyardIsCarriedOutsideAndOneInItStays) {
		openACourtyard();
		layDrops();
		placeBareChunk({4.0F, 4.0F});
		const EntityID beside = pileAt({3.5F, 6.0F});
		const EntityID within = pileAt({6.0F, 6.0F});
		const EntityID colonist = createColonist({1.0F, 1.0F}, {});
		remember(*world->getComponent<Memory>(colonist), {3.5F, 6.0F}, "Berry");
		remember(*world->getComponent<Memory>(colonist), {6.0F, 6.0F}, "Berry");
		deliverEverything();

		ASSERT_TRUE(runUntil([&] { return building(); }));
		EXPECT_FALSE(world->isAlive(beside));
		EXPECT_TRUE(world->isAlive(within));
		ASSERT_EQ(laid.size(), 1U);
		EXPECT_FALSE(onRing(construction::test::kCourtyardOutline, laid.front().at));
	}

	// An item that is its own thing is the same one after it is carried off, and still its owner's, whoever carries it.
	TEST_F(FootprintClearingTest, AUniqueItemOnTheFootprintIsCarriedOffAsItself) {
		assets::AssetDefinition coat;
		coat.defName = "Coat";
		coat.label = "Coat";
		coat.capabilities.carryable = assets::CarryableCapability{1};
		coat.itemProperties = assets::ItemProperties{};
		coat.itemProperties->stackSize = 1;
		assets::AssetRegistry::Get().registerTestDefinition(std::move(coat));
		followDestroyedHoldersAndOwners(*world);
		layDrops();
		placeBareChunk({4.0F, 4.0F});
		const EntityID pile = pileAt({5.0F, 4.0F}, "Coat", 1);
		const EntityID item = world->getComponent<ResourceStack>(pile)->uniqueItem;
		const EntityID owner = world->createEntity();
		setOwner(*world, item, owner);
		const EntityID colonist = createColonist({1.0F, 1.0F}, {});
		remember(*world->getComponent<Memory>(colonist), {5.0F, 4.0F}, "Coat");
		deliverEverything();

		ASSERT_TRUE(runUntil([&] { return building(); }));
		EXPECT_FALSE(world->isAlive(pile));
		ASSERT_EQ(laid.size(), 1U);
		EXPECT_GT(laid.front().at.x, 8.0F);
		ASSERT_TRUE(world->isAlive(item));
		EXPECT_EQ(ownerOf(*world, item), owner);
		runUntil([] { return false; }, 200);
		EXPECT_EQ(laid.size(), 1U) << "it is left where it was put";
	}

	// A foundation is built on bare ground. Grass is not harvestable, so it never holds the site; as building starts it is
	// gone from the footprint. A placed thing to carry is carried off first, and what grows outside is left alone.
	TEST_F(FootprintClearingTest, TheFootprintIsBareWhenBuildingStarts) {
		registerGrass();
		layDrops();
		const glm::vec2 tuft{3.0F, 3.0F};
		const glm::vec2 berry{5.0F, 4.0F};
		const glm::vec2 outside{9.0F, 3.0F};
		placeAroundTheSite({placed(kGrass, tuft), placed("Berry", berry), placed(kGrass, outside)});
		const EntityID colonist = createColonist({1.0F, 1.0F}, {});
		remember(*world->getComponent<Memory>(colonist), berry, "Berry");
		deliverEverything();

		ASSERT_TRUE(runUntil([&] { return building(); }));
		EXPECT_FALSE(stands(tuft, kGrass)) << "no grass is built over";
		EXPECT_FALSE(stands(berry, "Berry"));
		EXPECT_TRUE(stands(outside, kGrass)) << "grass beside the site still grows";
		EXPECT_TRUE(jumped.empty());
		ASSERT_EQ(laid.size(), 1U) << "the berry is set down, not lost";
		EXPECT_GT(laid.front().at.x, 8.0F) << "out past the nearest edge";
	}

	// Without it plants whose field is gone stand in the house built over them, or go while the site may still be cancelled.
	TEST_F(FootprintClearingTest, PlantsUnderAFoundationEndAsBuildingStarts) {
		fields::FieldStore	 store{fields::test::kRules};
		fields::WorkedGround worked;
		auto&				 crops = world->registerSystem<CropSystem>();
		crops.setFields(&store, &worked);
		crops.update(0.0F); // with nothing sown, every day so far has passed
		const fields::RowAxes					   rows{.frame = construction::test::landingFrame(), .origin = {}, .rowMillidegrees = 0};
		const std::vector<geometry::RegionPolygon> ground{{{{6000, 2000}, {12'000, 2000}, {12'000, 4000}, {6000, 4000}}, {}}};
		worked.join(rows, ground);
		const fields::PlantingId planting = crops.sow(world->createEntity(), defineCrop(), rows, ground);
		placeAroundTheSite({});

		runUntil([] { return false; }, 2 * kPoll);
		ASSERT_EQ(phase(), StructureBlueprint::BuildPhase::AwaitingMaterials);
		EXPECT_NEAR(worked.squareMetersSown(planting), 12.0, 0.01);
		deliverEverything();
		ASSERT_TRUE(runUntil([&] { return building(); }));
		crops.update(0.0F);
		EXPECT_NEAR(worked.squareMetersSown(planting), 8.0, 0.01) << "what stands outside it";
	}

	// A foundation the dev tools complete at once skips the clear and the start of building. Its ground
	// is bared all the same, the tree standing on it and what lies there included.
	TEST_F(FootprintClearingTest, AFoundationCompletedAtOnceIsBaredToo) {
		const glm::vec2 tree{2.0F, 2.0F};
		const glm::vec2 stone{4.0F, 7.0F};
		layDrops();
		placeAroundTheSite({placed(kTree, tree), placed("Berry", stone)});
		const EntityID pile = pileAt({5.0F, 4.0F});

		ASSERT_TRUE(construction->forceCompleteBlueprint(site));
		runUntil([] { return false; }, 60);
		EXPECT_FALSE(stands(tree));
		EXPECT_FALSE(stands(stone, "Berry"));
		EXPECT_FALSE(world->isAlive(pile));
		ASSERT_EQ(jumped.size(), 2U) << "nobody works a site completed at once, so what lay there is set beside it";
		for (const glm::vec2& at : jumped) {
			EXPECT_FALSE(onRing({{0, 0}, {8000, 0}, {8000, 8000}, {0, 8000}}, at)) << "at (" << at.x << ", " << at.y << ")";
		}
	}

	// The footprint is the foundation's ring, not its bounding box. A tree in an L's notch neither holds
	// the site in Clearing nor is felled; the one on the floor is.
	TEST_F(FootprintClearingTest, AnLShapedSiteClearsItsFloorAndLeavesItsNotch) {
		reshapeSite(lShapedRing());
		const glm::vec2 floor{3.0F, 6.5F};
		const glm::vec2 notch{6.0F, 6.0F};
		plantTrees({floor, notch});
		createColonist({1.0F, 1.0F}, {floor, notch});

		ASSERT_TRUE(runUntil([&] { return phase() == StructureBlueprint::BuildPhase::AwaitingMaterials; })) << "the notch's tree does not hold the site";
		EXPECT_FALSE(stands(floor));
		EXPECT_TRUE(stands(notch)) << "nothing is built in the notch, so its tree is left";
	}

	// Baring follows the ring too: grass, a placed stone to carry, and a loose pile on the floor go, the
	// same three in the notch stay, and what is carried off lands outside the ring.
	TEST_F(FootprintClearingTest, AnLShapedSiteIsBaredOnlyWhereItsFloorGoes) {
		registerGrass();
		reshapeSite(lShapedRing());
		layDrops();
		const glm::vec2 floorTuft{2.0F, 6.0F};
		const glm::vec2 notchTuft{6.0F, 6.0F};
		const glm::vec2 floorStone{6.0F, 3.0F};
		const glm::vec2 notchStone{7.0F, 5.0F};
		placeAroundTheSite({placed(kGrass, floorTuft), placed(kGrass, notchTuft), placed("Berry", floorStone), placed("Berry", notchStone)});
		const EntityID floorPile = pileAt({2.0F, 2.0F});
		const EntityID notchPile = pileAt({6.0F, 7.0F});
		const EntityID colonist = createColonist({1.0F, 1.0F}, {});
		for (const glm::vec2 at : {floorStone, notchStone, glm::vec2{2.0F, 2.0F}, glm::vec2{6.0F, 7.0F}}) {
			remember(*world->getComponent<Memory>(colonist), at, "Berry");
		}
		deliverEverything();

		ASSERT_TRUE(runUntil([&] { return building(); }));
		EXPECT_FALSE(stands(floorTuft, kGrass));
		EXPECT_TRUE(stands(notchTuft, kGrass)) << "grass in the notch still grows";
		EXPECT_FALSE(stands(floorStone, "Berry"));
		EXPECT_TRUE(stands(notchStone, "Berry")) << "a stone in the notch is not carried off";
		EXPECT_FALSE(world->isAlive(floorPile));
		EXPECT_TRUE(world->isAlive(notchPile)) << "a pile in the notch is not moved";
		EXPECT_TRUE(jumped.empty());
		ASSERT_EQ(laid.size(), 2U) << "the floor's stone and pile";
		for (const Laid& load : laid) {
			EXPECT_FALSE(onRing(lShapedRing(), load.at)) << "set down at (" << load.at.x << ", " << load.at.y << ")";
			EXPECT_LT(std::min(glm::distance(load.at, floorStone), glm::distance(load.at, glm::vec2{2.0F, 2.0F})), 2.7F)
				<< "beside the ring's nearest edge to what he carried, not across the site, at (" << load.at.x << ", " << load.at.y << ")";
		}
	}

	// A crate lying on the floor is carried off before building starts, and one the player has placed elsewhere is installed
	// there first, never carried off. One in the notch stays, and so does one to be installed on the footprint itself.
	TEST_F(FootprintClearingTest, ACrateOnTheFloorIsCarriedOffBeforeBuildingStarts) {
		world->registerSystem<BuildGoalSystem>();
		reshapeSite(lShapedRing());
		placeBareChunk({4.0F, 4.0F});
		layCrates();
		const glm::vec2 awayTarget{12.0F, 12.0F};
		const EntityID	waiting = crateAt({2.0F, 6.0F});
		const EntityID	inNotch = crateAt({6.0F, 6.0F});
		deliverEverything();

		EXPECT_FALSE(runUntil([&] { return building(); }, 300)) << "nobody has carried it off";
		EXPECT_EQ(world->getComponent<ecs::Location>(waiting)->point, fromLanding(2.0F, 6.0F));
		ASSERT_NE(siteMark({2.0F, 6.0F}, kShelf), nullptr);
		EXPECT_EQ(siteMarkGoals(), 1U);

		const EntityID bound = crateAt({2.0F, 3.0F}, awayTarget);
		const EntityID placedHere = crateAt({6.0F, 2.0F}, glm::vec2{6.0F, 2.0F});
		const EntityID colonist = createColonist({1.0F, 1.0F}, {});
		sees(colonist, waiting);
		sees(colonist, bound);
		ASSERT_TRUE(runUntil([&] { return carryingCrateOff(colonist); }));
		EXPECT_EQ(world->getComponent<Task>(colonist)->reason, "Clearing Shelf from build site");
		const auto&			library = ecs::testing::shippedEntries();
		const OpenWorkCount open = countOpenWork(*world, library);
		EXPECT_EQ(WorkStalls(*world, library, open).of(library.findWorkRow("clear_site"), colonist).stall, WorkStall::EveryoneBusy)
			<< "he could carry one";
		ASSERT_TRUE(runUntil([&] { return building(); }));
		for (const EntityID crate : {waiting, bound}) {
			EXPECT_FALSE(onRing(lShapedRing(), whereLies(crate))) << "at (" << whereLies(crate).x << ", " << whereLies(crate).y << ")";
			EXPECT_FALSE(holdsCrate(colonist, crate));
		}
		EXPECT_EQ(world->getComponent<ecs::Location>(inNotch)->point, fromLanding(6.0F, 6.0F));
		EXPECT_EQ(world->getComponent<ecs::Location>(placedHere)->point, fromLanding(6.0F, 2.0F));
		EXPECT_TRUE(jumped.empty()) << "nothing moves by itself";
		EXPECT_EQ(siteMarkGoals(), 0U);

		ASSERT_TRUE(runUntil([&] { return !world->hasComponent<Packaged>(bound); })) << "it is installed where the player placed it";
		EXPECT_EQ(world->getComponent<ecs::Location>(bound)->point, kLanding + awayTarget);
	}

	// A crate in his arms holds the site until it is down, and other work he could take waits until he has carried it off.
	TEST_F(FootprintClearingTest, ACrateIsCarriedToTheEdgeBeforeOtherWork) {
		plantTrees({}, {{-4.0F, -4.0F}});
		layCrates();
		const EntityID crate = crateAt({4.0F, 4.0F});
		deliverEverything();
		const EntityID colonist = createColonist({1.0F, 1.0F}, {});
		sees(colonist, crate);
		heldOnceLoaded = colonist;
		ASSERT_TRUE(runUntil([&] { return holdsCrate(colonist, crate); }));
		// Work he would sooner do.
		const assets::EntryLibrary& library = ecs::testing::shippedEntries();
		setWorkPriority(*world, library.workRows, colonist, library.findWorkRow("clear_site"), workPriorityAt(9));
		giveOtherWork(colonist);

		EXPECT_FALSE(runUntil([&] { return building() || !holdsCrate(colonist, crate); }, 600));
		EXPECT_NE(siteMark({4.0F, 4.0F}, kShelf), nullptr);
		heldOnceLoaded = kInvalidEntity;
		ASSERT_TRUE(runUntil([&] { return !holdsCrate(colonist, crate); }, 300));
		EXPECT_FALSE(onRing({{0, 0}, {8000, 0}, {8000, 8000}, {0, 8000}}, whereLies(crate)));
		EXPECT_TRUE(runUntil([&] { return building(); }, 300));
		EXPECT_TRUE(jumped.empty());
	}

	// Whatever makes him let go of a crate on the way, it lies where he stands, and the site has it carried off from there.
	TEST_F(FootprintClearingTest, ACrateHoldsTheSiteUntilItIsSetDownWhereverHeStops) {
		const assets::EntryLibrary& library = ecs::testing::shippedEntries();
		const auto					clearSite = library.findWorkRow("clear_site");
		const std::array<glm::vec2, 3> bushes{{{-4.0F, -4.0F}, {-4.0F, -6.0F}, {-4.0F, -8.0F}}};
		plantTrees({}, {bushes.begin(), bushes.end()});
		layCrates();
		const EntityID crate = crateAt({4.0F, 4.0F});
		deliverEverything();
		const EntityID colonist = createColonist({1.0F, 1.0F}, {});
		world->addComponent<Appearance>(colonist, Appearance{"Human"}); // his needs' chains
		Need&		energy = world->getComponent<NeedsComponent>(colonist)->get("energy");
		const float rested = energy.value;
		auto&		decisions = world->getSystem<AIDecisionSystem>();
		struct Stop {
			const char*			  why;
			std::function<void()> stop;
			std::function<void()> after;
		};
		const std::array<Stop, 3> stops{{
			{"his row is switched off",
			 [&] { setWorkPriority(*world, library.workRows, colonist, clearSite, WorkPrioritySetting{.forbidden = true}); },
			 [&] { setWorkPriority(*world, library.workRows, colonist, clearSite, workPriorityAt(5)); }},
			{"a critical need",
			 [&] { energy.value = 1.0F; },
			 [&] {
				 energy.value = rested;
				 decisions.enterControl(colonist); // wakes him
				 decisions.releaseControl(colonist);
			 }},
			{"a draft",
			 [&] {
				 ASSERT_EQ(decisions.enterControl(colonist), AIDecisionSystem::OrderRefusal::None);
				 runUntil([] { return false; }, 60);
				 setWorkPriority(*world, library.workRows, colonist, clearSite, WorkPrioritySetting{.forbidden = true});
				 decisions.releaseControl(colonist);
			 },
			 [&] { setWorkPriority(*world, library.workRows, colonist, clearSite, workPriorityAt(5)); }},
		}};
		glm::vec2 stoppedAt{4.0F, 4.0F};
		auto	  bush = bushes.begin();
		for (const Stop& each : stops) {
			SCOPED_TRACE(each.why);
			sees(colonist, crate);
			heldOnceLoaded = colonist;
			ASSERT_TRUE(runUntil([&] { return holdsCrate(colonist, crate); }));
			stoppedAt += glm::vec2{0.5F, 0.5F};
			ecs::setPosition(*world, colonist, kLanding + stoppedAt);
			giveOtherWork(colonist, *bush++);
			each.stop();
			ASSERT_TRUE(runUntil([&] { return !holdsCrate(colonist, crate); }, 600));
			EXPECT_LT(glm::distance(whereLies(crate), stoppedAt), 0.001F) << "at (" << whereLies(crate).x << ", " << whereLies(crate).y << ")";
			EXPECT_FALSE(world->getComponent<Packaged>(crate)->beingCarried);
			EXPECT_TRUE(runUntil([&] { return siteMark(stoppedAt, kShelf) != nullptr; }, 60));
			EXPECT_FALSE(building());
			each.after();
		}
		sees(colonist, crate);
		heldOnceLoaded = kInvalidEntity;
		EXPECT_TRUE(runUntil([&] { return building(); }));
		EXPECT_FALSE(onRing({{0, 0}, {8000, 0}, {8000, 8000}, {0, 8000}}, whereLies(crate)));
		EXPECT_TRUE(jumped.empty());
	}

	// A crate is carried off only by somebody who has seen it where it lies, and its mark says when nobody has, or when nobody
	// who has can get to it.
	TEST_F(FootprintClearingTest, ACrateNobodyHasSeenWaitsToBeSeen) {
		placeBareChunk({4.0F, 4.0F});
		layCrates();
		const EntityID crate = crateAt({5.0F, 4.0F});
		const EntityID colonist = createColonist({1.0F, 1.0F}, {});
		const auto&	   library = ecs::testing::shippedEntries();
		const auto	   wait = [&] {
			const Mark* mark = siteMark(whereLies(crate), kShelf);
			return mark != nullptr ? std::optional(mark->wait) : std::nullopt;
		};
		const auto stall = [&] {
			const OpenWorkCount open = countOpenWork(*world, library);
			return WorkStalls(*world, library, open).of(library.findWorkRow("clear_site"), colonist).stall;
		};
		EXPECT_FALSE(runUntil([&] { return carryingCrateOff(colonist); }, 300));
		EXPECT_EQ(wait(), MarkWait::Unseen);
		EXPECT_EQ(stall(), WorkStall::None) << "work nobody knows of is not open";

		const EntityID held = createColonist({1.0F, 2.0F}, {});
		setWorkPriority(*world, library.workRows, held, library.findWorkRow("clear_site"), WorkPrioritySetting{.forbidden = true});
		sees(held, crate);
		world->update(0.016F);
		EXPECT_EQ(wait(), MarkWait::None);
		EXPECT_FALSE(runUntil([&] { return carryingCrateOff(colonist); }, 300)) << "what another has seen he has not";
		EXPECT_EQ(stall(), WorkStall::Unseen);

		const PlaceKey way = verdictKeyOf(EntityKey{crate}, world->getComponent<ecs::Location>(crate)->point);
		world->getComponent<SourceReachMemo>(held)->recordVerdict(way, {}, 0);
		world->update(0.016F);
		EXPECT_EQ(wait(), MarkWait::Unreachable);

		sees(colonist, crate);
		ecs::setPosition(*world, crate, fromLanding(3.0F, 6.0F));
		EXPECT_FALSE(runUntil([&] { return carryingCrateOff(colonist); }, 300)) << "moved since he saw it";
		EXPECT_EQ(wait(), MarkWait::Unseen);
		sees(colonist, crate);
		EXPECT_TRUE(runUntil([&] { return carryingCrateOff(colonist); }, 300));
	}

	// With the site cancelled under him he puts the crate down, and nothing of the site's holds it: it can still be placed.
	TEST_F(FootprintClearingTest, ACrateIsSetDownWhenItsSiteIsCancelled) {
		world->registerSystem<BuildGoalSystem>();
		plantTrees({}, {{-4.0F, -4.0F}});
		layCrates();
		const EntityID crate = crateAt({5.0F, 4.0F});
		const EntityID colonist = createColonist({1.0F, 1.0F}, {});
		sees(colonist, crate);
		heldOnceLoaded = colonist;
		ASSERT_TRUE(runUntil([&] { return holdsCrate(colonist, crate); }));
		construction->letGoOf(site);
		world->destroyEntity(site);
		EXPECT_TRUE(marks->registry().empty());
		giveOtherWork(colonist);

		ASSERT_TRUE(runUntil([&] { return !holdsCrate(colonist, crate); }, 600));
		EXPECT_FALSE(world->getComponent<Packaged>(crate)->beingCarried);
		EXPECT_EQ(siteMarkGoals(), 0U);
		EXPECT_FALSE(carryingCrateOff(colonist));

		heldOnceLoaded = kInvalidEntity;
		world->getComponent<Packaged>(crate)->targetPosition = fromLanding(12.0F, 12.0F);
		EXPECT_TRUE(runUntil([&] { return !world->hasComponent<Packaged>(crate); })) << "no claim is left on it";
	}

	// Two pieces of furniture trade places: one is carried aside first, and neither is ever set up on the other's crate.
	TEST_F(FootprintClearingTest, TwoCratesEachBoundForTheOthersPlaceAreBothSetUp) {
		startPlacing();
		struct Swap {
			float		row = 0.0F;
			float		offMeters = 0.0F; // how far each crate lies from where the other goes
			std::size_t colonists = 1;
		};
		std::vector<EntityID> colonists;
		for (const Swap& swap : {Swap{.row = -10.0F}, Swap{.row = -16.0F, .offMeters = 0.4F}, Swap{.row = -22.0F, .colonists = 2}}) {
			SCOPED_TRACE(swap.row);
			const glm::vec2 left{15.0F, swap.row};
			const glm::vec2 right{20.0F, swap.row};
			const glm::vec2 off{swap.offMeters, 0.0F};
			const EntityID	first = furnitureAt(left + off, right);
			const EntityID	second = furnitureAt(right + off, left);
			world->update(0.016F);
			EXPECT_EQ(placementStatus(first), GoalStatus::Blocked) << "before anyone is offered it";
			EXPECT_EQ(placementStatus(second), GoalStatus::Blocked);
			while (colonists.size() < swap.colonists) {
				colonists.push_back(createColonist({12.0F, swap.row}, {}));
			}
			for (const EntityID colonist : colonists) {
				sees(colonist, first);
				sees(colonist, second);
			}
			bool setUpOnACrate = false;
			EXPECT_TRUE(runUntil([&] {
				setUpOnACrate = setUpOnACrate || (isSetUp(first) && liesOn(second, right)) || (isSetUp(second) && liesOn(first, left));
				return isSetUp(first) && isSetUp(second);
			}));
			EXPECT_FALSE(setUpOnACrate);
			EXPECT_EQ(world->getComponent<ecs::Location>(first)->point, kLanding + right);
			EXPECT_EQ(world->getComponent<ecs::Location>(second)->point, kLanding + left);
			runUntil([] { return false; }, 60);
			EXPECT_EQ(marks->registry().find(keyOf(left + off, kShelf)), nullptr);
			EXPECT_EQ(marks->registry().find(keyOf(right + off, kShelf)), nullptr);
		}
	}

	// Whoever knew where a piece stood knows its crate there, with nobody there to see it packed, so a swap out of sight is
	// carried out. Nobody else learns of either.
	TEST_F(FootprintClearingTest, KnownFurnitureTradesPlacesWithNobodySeeingItsCrates) {
		startPlacing();
		const glm::vec2 left{15.0F, -10.0F};
		const glm::vec2 right{20.0F, -10.0F};
		const EntityID	first = installedAt(left);
		const EntityID	second = installedAt(right);
		const EntityID	knower = createColonist({12.0F, -10.0F}, {});
		const EntityID	halfKnower = createColonist({12.0F, -12.0F}, {});
		const EntityID	stranger = createColonist({12.0F, -14.0F}, {});
		remember(*world->getComponent<Memory>(knower), left, kShelf);
		remember(*world->getComponent<Memory>(knower), right, kShelf);
		remember(*world->getComponent<Memory>(halfKnower), left, kShelf);

		ecs::package(*world, first, Packaged{.targetPosition = kLanding + right, .targetRotation = 0.0F});
		ecs::package(*world, second, Packaged{.targetPosition = kLanding + left, .targetRotation = 0.0F});
		EXPECT_TRUE(knowsCrate(knower, first) && knowsCrate(knower, second)) << "before time runs";
		EXPECT_TRUE(knowsCrate(halfKnower, first));
		EXPECT_FALSE(knowsCrate(halfKnower, second));
		EXPECT_TRUE(world->getComponent<Memory>(stranger)->knownCrates.empty());

		EXPECT_TRUE(runUntil([&] { return isSetUp(first) && isSetUp(second); }));
		EXPECT_EQ(world->getComponent<ecs::Location>(first)->point, kLanding + right);
		EXPECT_EQ(world->getComponent<ecs::Location>(second)->point, kLanding + left);
		EXPECT_TRUE(world->getComponent<Memory>(stranger)->knownCrates.empty());
	}

	// A crate lying just where it goes can still reach onto the spot beside it. Set up first it is out of the way, and carried
	// off first it comes back once; either way both pieces end set up.
	TEST_F(FootprintClearingTest, ACrateAtItsOwnSpotReachingOntoAnothersEndsWithBothSetUp) {
		startPlacing();
		const assets::EntryLibrary& library = ecs::testing::shippedEntries();
		const EntityID				colonist = createColonist({12.0F, -10.0F}, {});
		float						row = -10.0F;
		for (const char* const forbidden : {"hauling", "furniture_install"}) {
			SCOPED_TRACE(forbidden);
			const bool		isCarriedOff = std::string(forbidden) == "furniture_install";
			const glm::vec2 spot{15.0F, row};
			const glm::vec2 beside = spot + glm::vec2{0.0F, 0.65F};
			row -= 10.0F;
			const EntityID there = furnitureAt(beside, beside);
			const EntityID bound = furnitureAt({20.0F, spot.y}, spot);
			ASSERT_TRUE(liesOn(there, spot));
			sees(colonist, there);
			sees(colonist, bound);
			const auto workRow = library.findWorkRow(forbidden);
			setWorkPriority(*world, library.workRows, colonist, workRow, kWorkForbidden);
			world->update(0.016F);
			EXPECT_EQ(placementStatus(bound), GoalStatus::Blocked);
			EXPECT_EQ(placementStatus(there), GoalStatus::Available);

			int	 lifts = 0;
			bool wasHeld = false;
			bool setUpOnACrate = false;
			const auto watched = [&](const auto& done) {
				return runUntil([&] {
					const bool isHeld = holdsCrate(colonist, there);
					lifts += isHeld && !wasHeld ? 1 : 0;
					wasHeld = isHeld;
					setUpOnACrate = setUpOnACrate || (isSetUp(bound) && liesOn(there, spot));
					return done();
				});
			};
			if (isCarriedOff) {
				EXPECT_TRUE(watched([&] { return lifts == 1 && !wasHeld; }));
				EXPECT_FALSE(isSetUp(there));
				EXPECT_FALSE(liesOn(there, spot));
				setWorkPriority(*world, library.workRows, colonist, workRow, workPriorityAt(5));
			}
			EXPECT_TRUE(watched([&] { return isSetUp(there) && isSetUp(bound); }));
			EXPECT_EQ(lifts, isCarriedOff ? 2 : 0) << "off the spot, and back to its own";
			EXPECT_FALSE(setUpOnACrate);
			EXPECT_EQ(world->getComponent<ecs::Location>(there)->point, kLanding + beside);
			EXPECT_EQ(world->getComponent<ecs::Location>(bound)->point, kLanding + spot);
			setWorkPriority(*world, library.workRows, colonist, workRow, workPriorityAt(5));
		}
	}

	// Whatever lies on the spot is carried off first, whoever's it is: a crate that only reaches onto it, a pile, and
	// somebody's own coat. The placement keeps its goal meanwhile, and nothing is lost.
	TEST_F(FootprintClearingTest, APlacementWaitsForWhatLiesOnItsSpot) {
		assets::AssetDefinition coat;
		coat.defName = "Coat";
		coat.label = "Coat";
		coat.capabilities.carryable = assets::CarryableCapability{1};
		coat.itemProperties = assets::ItemProperties{};
		coat.itemProperties->stackSize = 1;
		assets::AssetRegistry::Get().registerTestDefinition(std::move(coat));
		followDestroyedHoldersAndOwners(*world);
		startPlacing();
		const glm::vec2 spot{15.0F, -10.0F};
		const glm::vec2 pebbles = spot + glm::vec2{0.2F, 0.1F};
		const glm::vec2 coatAt = spot + glm::vec2{-0.3F, 0.0F};
		const EntityID	waiting = furnitureAt(spot + glm::vec2{1.0F, 0.0F});
		const EntityID	clearOfIt = furnitureAt(spot + glm::vec2{-1.3F, 0.0F});
		const EntityID	bound = furnitureAt({20.0F, -10.0F}, spot);
		pileAt(pebbles, "Pebble", 7);
		const EntityID item = world->getComponent<ResourceStack>(pileAt(coatAt, "Coat", 1))->uniqueItem;
		const EntityID owner = world->createEntity();
		setOwner(*world, item, owner);

		world->update(0.016F);
		const GoalTask* goal = GoalTaskRegistry::Get().getGoalByDestination(bound);
		ASSERT_NE(goal, nullptr);
		const uint64_t goalId = goal->id;
		EXPECT_FALSE(runUntil([&] { return placementStatus(bound) != GoalStatus::Blocked; }, 200));
		EXPECT_EQ(GoalTaskRegistry::Get().getGoalByDestination(bound)->id, goalId);
		EXPECT_EQ(marks->registry().regionMarkCount(bound), 3U);

		const EntityID colonist = createColonist({12.0F, -10.0F}, {});
		for (const EntityID crate : {waiting, clearOfIt, bound}) {
			sees(colonist, crate);
		}
		remember(*world->getComponent<Memory>(colonist), pebbles, "Pebble");
		remember(*world->getComponent<Memory>(colonist), coatAt, "Coat");
		ASSERT_TRUE(runUntil([&] { return isSetUp(bound); }));
		EXPECT_FALSE(liesOn(waiting, spot));
		EXPECT_FALSE(isSetUp(waiting));
		EXPECT_LT(glm::distance(whereLies(clearOfIt), spot + glm::vec2(-1.3F, 0.0F)), 0.01F) << "off the spot, it is left";
		uint32_t pebblesLaid = 0;
		for (const Laid& each : laid) {
			EXPECT_GT(glm::distance(each.at, spot), 0.6F);
			pebblesLaid += each.quantity;
		}
		EXPECT_EQ(pebblesLaid, 8U) << "the seven and the coat";
		ASSERT_TRUE(world->isAlive(item));
		EXPECT_EQ(ownerOf(*world, item), owner);
	}

	// A crate's own spot is never cleared of it. Exactly there it is set up as it lies, and any way off it is lifted first.
	TEST_F(FootprintClearingTest, ACrateOnItsOwnSpotIsSetUp) {
		startPlacing();
		const EntityID colonist = createColonist({12.0F, -10.0F}, {});
		for (const float off : {0.0F, 0.4F, 0.8F}) {
			SCOPED_TRACE(off);
			const glm::vec2 spot{15.0F, -10.0F - off * 10.0F};
			const glm::vec2 from = spot + glm::vec2{off, 0.0F};
			const EntityID	crate = furnitureAt(from, spot);
			sees(colonist, crate);
			bool wasLifted = false;
			bool wasMarked = false;
			EXPECT_TRUE(runUntil([&] {
				wasLifted = wasLifted || holdsCrate(colonist, crate);
				wasMarked = wasMarked || marks->registry().find(keyOf(from, kShelf)) != nullptr;
				return isSetUp(crate);
			}));
			EXPECT_EQ(wasLifted, off > 0.0F);
			EXPECT_FALSE(wasMarked);
			EXPECT_EQ(world->getComponent<ecs::Location>(crate)->point, kLanding + spot);
		}
	}

	// Carrying off is hauling: with nobody to haul, a swap waits as it is, and goes on once somebody may.
	TEST_F(FootprintClearingTest, ASwapWaitsWhileNobodyMayHaul) {
		startPlacing();
		const glm::vec2				left{15.0F, -10.0F};
		const glm::vec2				right{20.0F, -10.0F};
		const EntityID				first = furnitureAt(left, right);
		const EntityID				second = furnitureAt(right, left);
		const EntityID				colonist = createColonist({12.0F, -10.0F}, {});
		const assets::EntryLibrary& library = ecs::testing::shippedEntries();
		const auto					hauling = library.findWorkRow("hauling");
		setWorkPriority(*world, library.workRows, colonist, hauling, WorkPrioritySetting{.forbidden = true});
		sees(colonist, first);
		sees(colonist, second);
		EXPECT_FALSE(runUntil(
			[&] { return isSetUp(first) || isSetUp(second) || holdsCrate(colonist, first) || holdsCrate(colonist, second); }, 600
		));
		setWorkPriority(*world, library.workRows, colonist, hauling, workPriorityAt(5));
		EXPECT_TRUE(runUntil([&] { return isSetUp(first) && isSetUp(second); }));
	}

	// Something put on the spot while he sets the crate up keeps it a crate, out of his hands, until that is gone.
	TEST_F(FootprintClearingTest, SomethingPutOnTheSpotDuringTheSetUpKeepsItACrate) {
		startPlacing();
		const glm::vec2 spot{15.0F, -10.0F};
		const EntityID	crate = furnitureAt({20.0F, -10.0F}, spot);
		const EntityID	colonist = createColonist({12.0F, -10.0F}, {});
		sees(colonist, crate);
		ASSERT_TRUE(runUntil([&] {
			return holdsCrate(colonist, crate) && world->getComponent<Action>(colonist)->isActive() &&
				   glm::distance(world::offset(kLanding, world->getComponent<ecs::Location>(colonist)->point), spot) < 0.5F;
		}));
		const EntityID pile = pileAt(spot, "Pebble");
		ASSERT_TRUE(runUntil([&] { return !holdsCrate(colonist, crate); }));
		ASSERT_FALSE(isSetUp(crate));
		EXPECT_FALSE(world->getComponent<Packaged>(crate)->beingCarried);
		EXPECT_EQ(placementStatus(crate), GoalStatus::Blocked);

		sees(colonist, crate);
		remember(*world->getComponent<Memory>(colonist), spot, "Pebble");
		EXPECT_TRUE(runUntil([&] { return isSetUp(crate); }));
		EXPECT_FALSE(world->isAlive(pile));
	}

	// What is carried off a spot indoors goes beside it, on the same floor; and a canceled placement lets its marks go.
	TEST_F(FootprintClearingTest, WhatIsCarriedOffAPlacementStaysOnItsFloorAndACanceledOneLetsGo) {
		startPlacing();
		const construction::CommitResult floor =
			topology.commitFoundation(construction::test::landingFrame(), {{20000, 0}, {30000, 0}, {30000, 10000}, {20000, 10000}}, "wood");
		ASSERT_TRUE(topology.setState(floor.id, construction::FoundationState::Built));
		const glm::vec2 spot{25.0F, 5.0F};
		pileAt(spot, "Pebble");
		const EntityID crate = furnitureAt({25.0F, -10.0F}, spot);
		world->update(0.016F);
		const Mark* mark = marks->registry().find(keyOf(spot, "Pebble"));
		ASSERT_NE(mark, nullptr);
		ASSERT_TRUE(mark->setDownAt.has_value());
		EXPECT_LT(glm::distance(world::offset(kLanding, *mark->setDownAt), spot), 3.0F);

		world->getComponent<Packaged>(crate)->targetPosition.reset();
		world->update(0.016F);
		EXPECT_EQ(marks->registry().find(keyOf(spot, "Pebble")), nullptr);
		EXPECT_EQ(GoalTaskRegistry::Get().getGoalByDestination(crate), nullptr);
	}

	// Where the only ground to be had for a crate is the spot it is in the way of, it isn't carried round for good: it waits
	// until there is other ground.
	TEST_F(FootprintClearingTest, ACrateThatWouldLandOnTheSpotAgainIsLeftUntilThereIsRoom) {
		startPlacing();
		const glm::vec2 spot{15.0F, -10.0F};
		const EntityID	inTheWay = furnitureAt(spot);
		const EntityID	bound = furnitureAt({20.0F, -10.0F}, spot);
		bool			isRoom = false;
		construction->setPackagedSetDownCallback([&](world::WorldPoint at) { return isRoom ? at : kLanding + spot; });
		const EntityID colonist = createColonist({12.0F, -10.0F}, {});
		sees(colonist, inTheWay);
		sees(colonist, bound);
		EXPECT_FALSE(runUntil([&] { return isSetUp(bound) || holdsCrate(colonist, inTheWay); }, 300));
		const Mark* mark = marks->registry().find(keyOf(spot, kShelf));
		ASSERT_NE(mark, nullptr);
		EXPECT_EQ(mark->wait, MarkWait::NoSpot);

		isRoom = true;
		EXPECT_TRUE(runUntil([&] { return isSetUp(bound); }));
		EXPECT_FALSE(liesOn(inTheWay, spot));
	}

	// A packaged storage container with goods in it, set down off a site completed at once, is listed where it now
	// lies in the storage container list.
	TEST_F(FootprintClearingTest, APackagedStorageContainerSetDownOffTheSiteIsListedWhereItNowLies) {
		reshapeSite(lShapedRing());
		placeBareChunk({4.0F, 4.0F});
		const glm::vec2 from{2.0F, 6.0F};
		const glm::vec2 to{12.0F, 12.0F};
		construction->setPackagedSetDownCallback([&](world::WorldPoint) { return kLanding + to; });
		assets::AssetDefinition containerDef;
		containerDef.defName = "StorageContainer_ClearTest";
		containerDef.label = containerDef.defName;
		containerDef.capabilities.storage = assets::StorageCapability{};
		assets::AssetRegistry::Get().registerTestDefinition(std::move(containerDef));
		const EntityID container = world->createEntity();
		ecs::setPosition(*world, container, kLanding + from);
		world->addComponent<Appearance>(container, Appearance{"StorageContainer_ClearTest"});
		Inventory goods = Inventory::createForStorage();
		addItem(goods, "Berry", 3);
		world->addComponent<Inventory>(container, std::move(goods));
		world->addComponent<StorageConfiguration>(container, StorageConfiguration{});
		world->addComponent<Packaged>(container, Packaged{});
		const EntityID colonist = createColonist({1.0F, 1.0F}, {});
		const uint32_t containerId = assets::AssetRegistry::Get().getDefNameId("StorageContainer_ClearTest");
		const auto	   storageMask = static_cast<uint16_t>(1U << static_cast<unsigned>(assets::CapabilityType::Storage));
		world->getComponent<Memory>(colonist)->rememberWorldEntity(kLanding + from, containerId, storageMask);
		world->getComponent<Memory>(colonist)->rememberWorldEntity(kLanding + to, containerId, storageMask);
		const auto listedAt = [&]() -> std::optional<world::WorldPoint> {
			uint64_t stamp = 0;
			for (const queries::KnownStorageContainer& known : world->getSystem<AIDecisionSystem>().storageContainers(stamp)) {
				if (known.storageContainer == container) {
					return known.position;
				}
			}
			return std::nullopt;
		};
		ASSERT_EQ(listedAt(), kLanding + from);

		ASSERT_TRUE(construction->forceCompleteBlueprint(site));
		runUntil([] { return false; }, 60);
		ASSERT_EQ(world->getComponent<ecs::Location>(container)->point, kLanding + to);
		EXPECT_EQ(listedAt(), kLanding + to);
	}

	// The site's marks rank by the whole trip, to the tree and on to the site, so the one by the site's middle goes before
	// one nearer the colonist at its corner.
	TEST_F(FootprintClearingTest, TheMarkNearestTheWholeTripIsClearedFirst) {
		const glm::vec2 corner{0.5F, 0.5F};
		const glm::vec2 middle{3.5F, 4.0F};
		plantTrees({corner, middle});
		createColonist({-6.0F, 1.0F}, {corner, middle});

		ASSERT_TRUE(runUntil([&] { return !stands(corner) || !stands(middle); }));
		EXPECT_FALSE(stands(middle)) << "the tree by the site's middle is cleared first";
		EXPECT_TRUE(stands(corner));
	}

	// The cut a site's mark asks for needs the tool its tree names: without it the colonist is offered no clear of it, and
	// no row stands for the clear; with it he clears the tree.
	TEST_F(FootprintClearingTest, AClearNeedsTheToolItsTreeNames) {
		auto&					registry = assets::AssetRegistry::Get();
		assets::AssetDefinition axe;
		axe.defName = "Axe_ClearTest";
		axe.label = "Axe";
		axe.toolType = "Axe";
		axe.category = assets::ItemCategory::Tool;
		axe.capabilities.carryable = assets::CarryableCapability{1};
		axe.itemProperties = assets::ItemProperties{};
		axe.itemProperties->stackSize = 1;
		registry.registerTestDefinition(std::move(axe));
		assets::AssetDefinition needsAnAxe = *registry.getDefinition(kTree);
		needsAnAxe.capabilities.harvestable->requiredToolType = "Axe";
		registry.registerTestDefinition(std::move(needsAnAxe));
		const glm::vec2 tree{2.0F, 2.0F};
		plantTrees({tree});
		const EntityID colonist = createColonist({1.0F, 1.0F}, {tree});

		runUntil([] { return false; }, 120);
		EXPECT_TRUE(stands(tree)) << "cut without an axe";
		const auto& options = world->getComponent<DecisionTrace>(colonist)->options;
		EXPECT_TRUE(std::ranges::none_of(options, [](const EvaluatedOption& option) {
			return option.chainGoalId != 0 && isSiteMarkGoal(GoalTaskRegistry::Get().getGoal(option.chainGoalId));
		})) << "a row stands for a clear he cannot make";

		addItem(*world, *world->getComponent<Inventory>(colonist), "Axe_ClearTest", 1);
		EXPECT_TRUE(runUntil([&] { return !stands(tree); })) << "the axe in his pack lets him clear it";
	}

	// The clear reads as the tree it cuts in the decision, the task, and the task list's action line, and the card as its
	// mark's kind's.
	TEST_F(FootprintClearingTest, AClearReadsAsTheTreeItCuts) {
		const glm::vec2 tree{2.0F, 2.0F};
		plantTrees({tree});
		const EntityID colonist = createColonist({1.0F, 1.0F}, {tree});

		ASSERT_TRUE(runUntil([&] { return world->getComponent<Action>(colonist)->isActive(); }));
		const Task& task = *world->getComponent<Task>(colonist);
		EXPECT_EQ(task.reason, "Clearing Clear Test Tree from build site");
		EXPECT_EQ(world->getComponent<Action>(colonist)->values->label, "Harvest");
		const std::string* card = world->getSystem<AIDecisionSystem>().workCardOf(task);
		ASSERT_NE(card, nullptr);
		EXPECT_EQ(*card, "Chopping") << "the card of the kind its tree is marked with";
	}

	// A tree another colonist clears ahead of the one offered is shown as its own Reserved row, naming him.
	TEST_F(FootprintClearingTest, ATreeAnotherClearsAheadOfTheOneOfferedIsShownReserved) {
		const glm::vec2 nearTree{2.0F, 2.0F};
		const glm::vec2 farTree{6.0F, 6.0F};
		plantTrees({nearTree, farTree});
		const EntityID first = createColonist({1.0F, 1.0F}, {nearTree});
		const EntityID second = createColonist({1.0F, 1.0F}, {nearTree, farTree});

		// Both decide in the update the site's marks are first offered, the first ahead of the second.
		ASSERT_TRUE(runUntil([&] { return clearing(first); }));
		EXPECT_EQ(
			clearRows(second),
			(std::vector<std::string>{"Clearing Clear Test Tree from build site", "Clearing Clear Test Tree from build site (reserved by another colonist)"})
		);
		EXPECT_TRUE(clearing(second));
		EXPECT_LE(world::distanceMeters(kLanding + farTree, world->getComponent<Task>(second)->chain.source.position), kPlaceRoundingMeters);
	}

	// The one tree he knows, held by another, reads as its mark's one row, Reserved, naming the holder.
	TEST_F(FootprintClearingTest, ATreeHeldByAnotherReadsAsItsMarkReserved) {
		const glm::vec2 tree{2.0F, 2.0F};
		plantTrees({tree});
		const EntityID first = createColonist({1.0F, 1.0F}, {tree});
		const EntityID second = createColonist({1.0F, 1.0F}, {tree});

		ASSERT_TRUE(runUntil([&] { return clearing(first); }, 3000, first));
		EXPECT_EQ(clearRows(second), (std::vector<std::string>{"Clearing Clear Test Tree from build site (reserved by another colonist)"}));
		EXPECT_FALSE(clearing(second));
	}

	// A clearer on his way to a tree the site's outline was cut back from lets the clear go: the next scan lets the tree's
	// mark go, and work that stops when withdrawn ends with its goal. A tree he does not know holds what is left of the site
	// in Clearing.
	TEST_F(FootprintClearingTest, AClearerLetsGoATreeTheSiteNoLongerStandsOn) {
		const glm::vec2 tree{6.0F, 4.0F};
		plantTrees({tree, {2.0F, 4.0F}});
		const EntityID colonist = createColonist({20.0F, 4.0F}, {tree});
		ASSERT_TRUE(runUntil([&] { return clearing(colonist); }, 60, colonist));

		reshapeSite({{0, 0}, {4000, 0}, {4000, 8000}, {0, 8000}});
		EXPECT_TRUE(runUntil([&] { return !clearing(colonist); }, 120, colonist)) << "kept walking to a tree off the site";
		EXPECT_EQ(siteMark(tree), nullptr);
		EXPECT_TRUE(stands(tree));
	}

	// A clearer on his way to a tree he comes to know is gone (cut by another, or seen gone) lets the clear go at once: a
	// walk to a thing he has forgotten ends, and nothing holds the clear.
	TEST_F(FootprintClearingTest, AClearerLetsGoATreeHeForgets) {
		const glm::vec2 tree{6.0F, 4.0F};
		plantTrees({tree, {2.0F, 4.0F}});
		const EntityID colonist = createColonist({20.0F, 4.0F}, {tree});
		ASSERT_TRUE(runUntil([&] { return clearing(colonist); }, 60, colonist));

		world->getComponent<Memory>(colonist)->forgetWorldEntity(kLanding + tree, assets::AssetRegistry::Get().getDefNameId(kTree));
		EXPECT_TRUE(runUntil([&] { return !clearing(colonist); }, 120, colonist)) << "kept walking to a tree he forgot";
	}

	// A site cancelled while he walks to its tree takes its marks with it, and he lets the clear go.
	TEST_F(FootprintClearingTest, AClearerLetsGoASiteCancelledOnHisWay) {
		const glm::vec2 tree{6.0F, 4.0F};
		plantTrees({tree});
		const EntityID colonist = createColonist({20.0F, 4.0F}, {tree});
		ASSERT_TRUE(runUntil([&] { return clearing(colonist); }, 60, colonist));

		construction->cancelBlueprint(site);
		EXPECT_TRUE(runUntil([&] { return !clearing(colonist); }, 120, colonist)) << "kept walking to a cancelled site";
		EXPECT_EQ(marks->registry().regionMarkCount(site), 0U);
		EXPECT_EQ(siteMark(tree), nullptr) << "the region going away drops its marks";
		EXPECT_EQ(siteMarkGoals(), 0U);
		EXPECT_TRUE(stands(tree));
	}

	// An order to demolish a site nothing was built on yet removes it (ConstructionSystem::decideDeconstruct, with no work
	// to undo), and with it its marks.
	TEST_F(FootprintClearingTest, AClearerLetsGoASiteOrderedDemolishedOnHisWay) {
		const glm::vec2 tree{6.0F, 4.0F};
		plantTrees({tree});
		const EntityID colonist = createColonist({20.0F, 4.0F}, {tree});
		ASSERT_TRUE(runUntil([&] { return clearing(colonist); }, 60, colonist));

		world->getComponent<StructureBlueprint>(site)->demolishing = true;
		EXPECT_TRUE(runUntil([&] { return !clearing(colonist); }, 120, colonist)) << "kept walking to a site ordered demolished";
		EXPECT_TRUE(marks->registry().empty());
		EXPECT_TRUE(GoalTaskRegistry::Get().getGoalsOfType(GoalType::Marked).empty());
		EXPECT_TRUE(stands(tree));
	}

	// A colonist carrying an armful of Wood to a storage container that still wants it finishes the delivery before he
	// takes up a clear of a site whose trees yield Wood, whatever the clear's rung: dropping the armful to cut more of
	// the same is the loop the two-hand guard stops.
	TEST_F(FootprintClearingTest, AWoodArmfulOnItsWayToStorageIsDeliveredBeforeAClear) {
		const glm::vec2 tree{2.0F, 2.0F};
		const glm::vec2 containerAt{20.0F, 4.0F};
		plantTrees({tree});
		const EntityID container = world->createEntity();
		ecs::setPosition(*world, container, kLanding + containerAt);
		world->addComponent<Inventory>(container, Inventory::createForStorage());
		StorageConfiguration config;
		config.setRule(StorageRule{.defName = "Wood", .category = assets::ItemCategory::RawMaterial, .priority = StoragePriority::Medium});
		world->addComponent<StorageConfiguration>(container, std::move(config));
		GoalTask stock;
		stock.type = GoalType::Haul;
		stock.owner = GoalOwner::StorageGoalSystem;
		stock.destinationEntity = container;
		stock.destinationPosition = kLanding + containerAt;
		stock.acceptedDefNameIds = {assets::AssetRegistry::Get().getDefNameId("Wood")};
		stock.status = GoalStatus::Available;
		GoalTaskRegistry::Get().createGoal(std::move(stock));
		const EntityID colonist = createColonist({10.0F, 4.0F}, {});
		ASSERT_GT(ecs::liftArmful(*world->getComponent<Inventory>(colonist), assets::AssetRegistry::Get(), "Wood", 10), 0U);
		const auto delivering = [&] {
			const Task& task = *world->getComponent<Task>(colonist);
			return task.chain.active() && task.chain.entryKind == ChainEntryKind::Work && task.chain.goal.carried;
		};
		ASSERT_TRUE(runUntil(delivering, 60, colonist)) << "precondition: he sets out with the armful";

		remember(*world->getComponent<Memory>(colonist), tree);
		ASSERT_TRUE(runUntil([&] { return siteMarkGoals() > 0; }, 60, colonist));
		bool kept = true;
		runUntil(
			[&] {
				kept = kept && delivering() && world->getComponent<Inventory>(colonist)->isHolding("Wood");
				return false;
			},
			60, colonist
		);
		EXPECT_TRUE(kept) << "dropped the armful for the clear";
		ASSERT_TRUE(runUntil([&] { return world->getComponent<Inventory>(container)->getQuantity("Wood") > 0; })) << "delivered";
		EXPECT_TRUE(stands(tree)) << "cleared before the delivery";
		EXPECT_TRUE(runUntil([&] { return !stands(tree); })) << "the clear follows the delivery";
	}

	// A long diagonal strip's bounding box is many times its area: only what stands on the strip is cleared.
	TEST_F(FootprintClearingTest, ADiagonalStripClearsOnlyTheStrip) {
		reshapeSite({{0, 0}, {2000, 0}, {22000, 20000}, {20000, 20000}});
		const glm::vec2 onStrip{11.0F, 10.0F};
		const glm::vec2 offStrip{5.0F, 15.0F};
		plantTrees({onStrip, offStrip});
		createColonist({1.0F, 1.0F}, {onStrip, offStrip});

		ASSERT_TRUE(runUntil([&] { return phase() == StructureBlueprint::BuildPhase::AwaitingMaterials; }));
		EXPECT_FALSE(stands(onStrip));
		EXPECT_TRUE(stands(offStrip)) << "inside the strip's bounding box but off the strip";
	}

	namespace {

		/// A field from x 12 to 24 m and y 0 to 10 m, beside a site with its materials in.
		class FieldClearingTest : public FootprintClearingTest {
		  protected:
			void SetUp() override {
				FootprintClearingTest::SetUp();
				construction->setFields(&store);
				followDestroyedHoldersAndOwners(*world);
				layDrops();
				deliverEverything();
				giveTreesTrunks();
				registerGrass();
			}

			EntityID drawField(geometry::Ring ring = {{12'000, 0}, {24'000, 0}, {24'000, 10'000}, {12'000, 10'000}}) {
				const fields::FieldStore::Added added = store.add(construction::test::landingFrame(), std::move(ring), 0);
				EXPECT_EQ(added.refusal, "");
				const EntityID entity = world->createEntity();
				ecs::setPosition(*world, entity, store.get(added.id)->outline.front());
				store.setEntity(added.id, entity);
				return entity;
			}

			/// Gives the field drawn last a crop and, far off, seed for any size of field.
			void giveCropAndSeed() {
				EXPECT_EQ(store.setCrop(store.all().back().id, defineCrop()), "");
				seedStoreAt(*world, kLanding + glm::vec2{0.0F, 300.0F}, 100'000);
			}

			void poll(EntityID held = kInvalidEntity) {
				runUntil([] { return false; }, kPoll + 1, held);
			}

			/// Updates of the construction system alone: every `kPoll`th polls the sites, and a round over the
			/// fields begins with the update after one.
			void step(int updates) {
				for (int update = 0; update < updates; ++update) {
					construction->update(0.0F);
				}
			}

			/// The mark `field` has on the thing at `at`, or none.
			[[nodiscard]] const Mark* fieldMark(EntityID field, glm::vec2 at, const char* defName = kTree) const {
				const Mark* mark = marks->registry().find(keyOf(at, defName));
				return mark != nullptr && std::ranges::find(mark->regions, field) != mark->regions.end() ? mark : nullptr;
			}

			EntityID storageAt(glm::vec2 at, assets::ItemCategory category = assets::ItemCategory::RawMaterial) {
				const EntityID container = world->createEntity();
				ecs::setPosition(*world, container, kLanding + at);
				Inventory held;
				held.maxCapacity = 1;
				world->addComponent<Inventory>(container, std::move(held));
				world->addComponent<StorageConfiguration>(container, StorageConfiguration::createAcceptAll({category}));
				return container;
			}

			/// A pack lying at `at`, which somebody may own; the item.
			EntityID packAt(glm::vec2 at) {
				assets::AssetDefinition pack;
				pack.defName = "Pack";
				pack.label = "Pack";
				pack.category = assets::ItemCategory::Tool;
				pack.capabilities.carryable = assets::CarryableCapability{1};
				pack.itemProperties = assets::ItemProperties{};
				pack.itemProperties->stackSize = 1;
				assets::AssetRegistry::Get().registerTestDefinition(std::move(pack));
				return world->getComponent<ResourceStack>(pileAt(at, "Pack", 1))->uniqueItem;
			}

			fields::FieldStore store{fields::test::kRules};
		};

		/// One field's clearing driven alone, so that its reads can be counted, and another begun anew can be set beside it.
		class KeptClearingTest : public FieldClearingTest {
		  protected:
			void SetUp() override {
				FieldClearingTest::SetUp();
				auto&					registry = assets::AssetRegistry::Get();
				assets::AssetDefinition table;
				table.defName = kTable;
				table.setCollisionAllClasses({.type = assets::CollisionShapeType::Rect, .halfExtentsMeters = {0.8F, 0.4F}});
				registry.registerTestDefinition(std::move(table));
				assets::AssetDefinition spot;
				spot.defName = kFlatSpot;
				spot.assetType = assets::AssetType::Parts;
				assets::PartsAsset parts;
				parts.useAreas.push_back({.name = {}, .polygons = {{.outer = {{-0.5F, -1.0F}, {0.5F, -1.0F}, {0.5F, 1.0F}, {-0.5F, 1.0F}}}}});
				spot.parts = std::make_shared<const assets::PartsAsset>(std::move(parts));
				registry.registerTestDefinition(std::move(spot));
				assets::AssetDefinition shelf;
				shelf.defName = kShelf;
				registry.registerTestDefinition(std::move(shelf));
				assets::AssetDefinition sapling = *registry.getDefinition(kTree);
				sapling.defName = kSapling;
				sapling.collisions = {assets::CollisionShape{}, registry.getDefinition(kTree)->collisions.front()};
				registry.registerTestDefinition(std::move(sapling));
				assets::AssetDefinition pebble = *registry.getDefinition("Pebble");
				pebble.category = assets::ItemCategory::RawMaterial;
				registry.registerTestDefinition(std::move(pebble));
				navigation = &world->registerSystem<NavigationSystem>();
				navigation->setConstructionWorld(&topology);
				navigation->setGround(&land.keeper());
				navigation->setPlacementData(&executor);
				wire(kept);
				field = follower();
				anew = follower();
			}

			struct Follower {
				EntityID entity = kInvalidEntity;
				uint64_t root = 0;
			};

			void wire(RegionClearing& clearing) {
				clearing.setConstructionWorld(&topology);
				clearing.setPlacementData(&executor, &land.keeper());
			}

			Follower follower() {
				Follower made{.entity = world->createEntity()};
				GoalTask goal;
				goal.type = GoalType::Field;
				goal.owner = GoalOwner::ConstructionGoalSystem;
				goal.destinationEntity = made.entity;
				goal.destinationPosition = kLanding;
				made.root = GoalTaskRegistry::Get().createGoal(std::move(goal));
				return made;
			}

			/// A round over the field, with `midway` called once its first tile is read. Each tile's revision must move with
			/// what is taken there and no other time.
			void round(RegionClearing& clearing, const Follower& who, const std::function<void()>& midway = nullptr) {
				clearing.beginFieldRound(*world);
				bool isWhole = false;
				for (bool isFirst = true; !isWhole; isFirst = false) {
					const auto					  held = clearing.groundTaken(who.entity);
					const std::vector<TileGround> before(held.begin(), held.end());
					isWhole = clearing.followField(*world, who.entity, outline, who.root);
					const auto after = clearing.groundTaken(who.entity);
					for (std::size_t tile = 0; tile < std::min(before.size(), after.size()); ++tile) {
						if (before[tile].corners == after[tile].corners) {
							EXPECT_EQ(after[tile].revision - before[tile].revision, after[tile].taken != before[tile].taken ? 1U : 0U) << tile;
						}
					}
					if (isFirst && midway) {
						midway();
					}
				}
			}

			/// What the game's other systems do between two updates of the clearing.
			void letSystemsSee() {
				navigation->finishPendingBuilds();
				marks->update(0.0F);
			}

			/// How often what is placed on a tile was read for a round after `change`, which must then find all that one begun
			/// anew does.
			std::uint64_t readsAfter(const std::function<void()>& change) {
				change();
				letSystemsSee();
				const std::uint64_t before = kept.placedReads();
				round(kept, field);
				expectAsAnew();
				return kept.placedReads() - before;
			}

			using Marked = std::map<MarkTarget, std::pair<uint32_t, EntityID>>;
			[[nodiscard]] Marked markedFor(EntityID owner) const {
				Marked marked;
				for (const auto& [target, mark] : marks->registry().all()) {
					if (std::ranges::find(mark.regions, owner) != mark.regions.end()) {
						marked.emplace(target, std::pair{mark.kind.index, mark.crate});
					}
				}
				return marked;
			}

			void expectAsAnew() {
				const Marked   marked = markedFor(field.entity);
				RegionClearing other;
				wire(other);
				round(other, anew);
				EXPECT_EQ(marked, markedFor(anew.entity));
				const auto tiles = kept.groundTaken(field.entity);
				const auto tilesAnew = other.groundTaken(anew.entity);
				ASSERT_EQ(tiles.size(), tilesAnew.size());
				for (std::size_t tile = 0; tile < tiles.size(); ++tile) {
					EXPECT_EQ(tiles[tile].known, tilesAnew[tile].known) << tile;
					EXPECT_TRUE(tiles[tile].taken == tilesAnew[tile].taken)
						<< "tile " << tile << ": " << tiles[tile].taken.size() << " and " << tilesAnew[tile].taken.size();
				}
				const FieldLeft left = kept.leftOn(field.entity);
				const FieldLeft leftAnew = other.leftOn(anew.entity);
				EXPECT_EQ(left.isKnown, leftAnew.isKnown);
				EXPECT_EQ(left.loose, leftAnew.loose);
				const auto counted = [](const FieldLeft& of) {
					std::map<uint32_t, uint32_t> counts;
					for (const FieldLeft::Kind& kind : of.standing) {
						counts.emplace(kind.defNameId, kind.count);
					}
					return counts;
				};
				EXPECT_EQ(counted(left), counted(leftAnew));
				other.drop(*world, anew.entity);
				// The other's marks moved the registry's version: matched once more, so that the next round can leave it out.
				round(kept, field);
			}

			/// The ground under the field is made again, and its things are still to be placed, though the index holds them.
			void makeGroundAgain() {
				std::vector<geometry::globe::Place> corners;
				std::ranges::transform(outline, std::back_inserter(corners), [](const world::WorldPoint& corner) { return corner.place(); });
				land.keeper().remake(corners);
				land.keeper().finish();
			}
			void markGroundPlaced() {
				world::globe::GroundKeeper& ground = land.keeper();
				for (const world::ChunkCoordinate& coord : ground.names(world::globe::GroundScope::Simulation)) {
					ASSERT_TRUE(ground.markPlaced(coord, ground.version(coord)));
				}
			}

			/// Have `change` alter what the chunk holds without a removal told of: it is taken out and put back.
			void changeChunk(world::ChunkCoordinate coord, const std::function<void(assets::SpatialIndex&)>& change) {
				assets::AsyncChunkPlacementResult result{};
				result.coord = coord;
				result.spatialIndex = executor.unloadChunk(coord);
				change(result.spatialIndex);
				executor.storeChunkResult(std::move(result));
			}
			void plant(const Placed& made) {
				changeChunk(made.chunk, [&made](assets::SpatialIndex& index) { index.insert(made.thing); });
			}

			bool fell(const Placed& standing) {
				return executor.removeEntity(standing.chunk, standing.thing.point(standing.chunk), standing.thing.defName);
			}

			EntityID standAt(const char* defName, glm::vec2 at) {
				const EntityID thing = world->createEntity();
				ecs::setPosition(*world, thing, kLanding + at);
				world->addComponent<Rotation>(thing, Rotation{0.0F});
				world->addComponent<Appearance>(thing, Appearance{defName});
				return thing;
			}

			static constexpr const char* kTable = "Table_ClearTest";
			static constexpr const char* kFlatSpot = "SleepingSpot_ClearTest"; // made of parts, and nothing walks into it
			static constexpr const char* kSapling = "Flora_ClearTestSapling"; // in the way from age class 1 on

			NavigationSystem* navigation = nullptr;
			RegionClearing	  kept;
			Follower		  field;
			Follower		  anew;
			world::PointRing  outline = construction::test::points({{12'000, 0}, {52'000, 0}, {52'000, 20'000}, {12'000, 20'000}});
		};

		/// A colony of its own, for a test that needs two.
		class FieldRun : public FieldClearingTest {
		  public:
			FieldRun() { SetUp(); }
			~FieldRun() override { TearDown(); }
			void TestBody() override {}

			/// The goal of every mark on two fields after two rounds, with a pile laid down during the first, and with
			/// the player drawing a third meanwhile or not.
			std::map<PlaceKey, uint64_t> goalsMade(bool isDrawing) {
				std::vector<Placed> things;
				for (float x = 13.0F; x < 60.0F; x += 3.0F) {
					things.push_back(placed(kTree, {x, 4.0F}));
					things.push_back(placed("Pebble", {x, 24.0F}));
				}
				placeAroundTheSite(things);
				(void)drawField({{12'000, 0}, {60'000, 0}, {60'000, 10'000}, {12'000, 10'000}});
				(void)drawField({{12'000, 20'000}, {60'000, 20'000}, {60'000, 30'000}, {12'000, 30'000}});
				for (int update = 0; update < 3 * kPoll; ++update) {
					step(1);
					if (update == kPoll + 1) {
						pileAt({55.0F, 25.0F}, "Pebble");
					}
					if (isDrawing) {
						(void)construction->wouldClear(store.all().front().outline);
					}
				}
				std::map<PlaceKey, uint64_t> goals;
				for (const auto& [target, mark] : marks->registry().all()) {
					goals.emplace(std::get<PlaceKey>(target), mark.goalId);
				}
				return goals;
			}
		};

	} // namespace

	// Without it a field fells the trees beside it, cuts its grass, or skips what is on it.
	TEST_F(FieldClearingTest, EachThingOnAFieldIsMarkedForItsOwnWorkAndNothingElseIs) {
		const glm::vec2 tree{14.0F, 2.0F};
		const glm::vec2 leaning{11.9F, 5.0F};
		const glm::vec2 bush{16.0F, 2.0F};
		const glm::vec2 stone{18.0F, 2.0F};
		const glm::vec2 grass{20.0F, 2.0F};
		placeAroundTheSite({placed(kTree, tree), placed(kTree, leaning), placed(kBush, bush), placed("Pebble", stone), placed(kGrass, grass)});
		const EntityID field = drawField();
		EXPECT_FALSE(construction->leftOn(field).isKnown) << "not looked over yet";
		const glm::vec2 crate{20.0F, 6.0F};
		// The work table lists what somebody has seen.
		const EntityID colonist = createColonist({1.0F, 1.0F}, {tree});
		remember(*world->getComponent<Memory>(colonist), bush, kBush);
		remember(*world->getComponent<Memory>(colonist), stone, "Pebble");
		sees(colonist, crateAt(crate));
		poll(colonist);

		const GoalTask* root = GoalTaskRegistry::Get().getGoalByDestination(field);
		ASSERT_NE(root, nullptr);
		EXPECT_EQ(root->type, GoalType::Field);
		const assets::EntryLibrary& library = ecs::testing::shippedEntries();
		const OpenWorkCount			open = countOpenWork(*world, library);
		struct Expected {
			glm::vec2	at;
			const char* defName;
			const char* kind;
			const char* row;
		};
		for (const Expected& each :
			 {Expected{tree, kTree, "chop", "fell_trees"},
			  Expected{bush, kBush, "harvest", "gather_plants"},
			  Expected{stone, "Pebble", "carry_off", "hauling"},
			  Expected{crate, kShelf, "carry_off", "hauling"}}) {
			const Mark* mark = fieldMark(field, each.at, each.defName);
			ASSERT_NE(mark, nullptr) << each.defName;
			EXPECT_EQ(mark->kind, library.findMark(each.kind)) << each.defName;
			const GoalTask* goal = GoalTaskRegistry::Get().getGoal(mark->goalId);
			ASSERT_NE(goal, nullptr) << each.defName;
			EXPECT_EQ(goal->parentGoalId, std::optional(root->id)) << each.defName;
			EXPECT_EQ(markBonusOf(*goal), 0) << each.defName;
			const auto work = std::ranges::find(open.work, mark->goalId, &OpenWork::goalId);
			ASSERT_NE(work, open.work.end()) << each.defName;
			EXPECT_EQ(library.workRows[work->row.index].id, each.row) << each.defName;
		}
		EXPECT_EQ(marks->registry().regionMarkCount(field), 4U) << "a tree leaning in from outside, or grass";

		const FieldLeft left = construction->leftOn(field);
		EXPECT_TRUE(left.isKnown);
		ASSERT_EQ(left.standing.size(), 2U);
		EXPECT_EQ(left.standing[0].count + left.standing[1].count, 2U);
		EXPECT_EQ(left.loose, 2U);
		const FieldLeft would = construction->wouldClear(store.all().front().outline);
		EXPECT_EQ(would.standing.size(), 2U);
		EXPECT_EQ(would.loose, 2U);
		EXPECT_EQ(marks->registry().regionMarkCount(field), 4U) << "asking marks nothing";
	}

	// The whole of it with the game's own work: without it a field's marks are never offered, or what is carried off lies on it still.
	TEST_F(FieldClearingTest, AColonistClearsAField) {
		const glm::vec2 tree{14.0F, 2.0F};
		const glm::vec2 bush{16.0F, 2.0F};
		const glm::vec2 stone{23.0F, 5.0F};
		placeAroundTheSite({placed(kTree, tree), placed(kBush, bush), placed("Pebble", stone)});
		const EntityID field = drawField();
		const EntityID colonist = createColonist({13.0F, 1.0F}, {tree});
		remember(*world->getComponent<Memory>(colonist), bush, kBush);
		remember(*world->getComponent<Memory>(colonist), stone, "Pebble");

		std::set<std::string> told;
		const auto			  isClear = [&] {
			   told.insert(world->getComponent<Task>(colonist)->reason);
			   return construction->isClear(field);
		};
		EXPECT_TRUE(runUntil(isClear, 20'000));
		EXPECT_FALSE(stands(tree));
		EXPECT_FALSE(stands(bush, kBush)) << "ripe or not, a plant goes";
		EXPECT_FALSE(stands(stone, "Pebble"));
		EXPECT_TRUE(told.contains("Clearing Clear Test Tree from field")) << ::testing::PrintToString(told);
		EXPECT_NE(GoalTaskRegistry::Get().getGoalByDestination(field), nullptr) << "its root stays as long as the field";
	}

	// Without it he walks past the near trees of a wide field to those in its middle.
	TEST_F(FieldClearingTest, TheNearestThingOnAWideFieldGoesFirst) {
		const EntityID	field = drawField({{12'000, 0}, {60'000, 0}, {60'000, 10'000}, {12'000, 10'000}});
		const glm::vec2 near{13.0F, 4.0F};
		const glm::vec2 middle = world::offset(kLanding, FootprintBounds{store.all().front().outline}.interiorPoint());
		plantTrees({near, middle});
		poll();
		step(2);
		ASSERT_NE(fieldMark(field, near), nullptr);
		ASSERT_NE(fieldMark(field, middle), nullptr);
		const EntityID colonist = createColonist({13.0F, 1.0F}, {near, middle});
		ASSERT_TRUE(runUntil([&] { return clearing(colonist); }, 200, colonist));
		EXPECT_EQ(world->getComponent<Task>(colonist)->chain.goal.goalId, fieldMark(field, near)->goalId);
	}

	// Without it a field counts as somewhere he may take the wood, and he carries off an armful he may bring nowhere.
	TEST_F(FieldClearingTest, WhoMayBringGoodsNowhereLeavesWhatHeCutsOnAField) {
		const glm::vec2 tree{14.0F, 2.0F};
		plantTrees({tree});
		(void)drawField();
		const EntityID				colonist = createColonist({13.0F, 1.0F}, {tree});
		const assets::EntryLibrary& library = ecs::testing::shippedEntries();
		for (const char* row : {"stock", "supply"}) {
			setWorkPriority(*world, library.workRows, colonist, library.findWorkRow(row), WorkPrioritySetting{.forbidden = true});
		}
		EXPECT_TRUE(runUntil([&] { return ecs::testing::isRunning(library, *world->getComponent<Task>(colonist), "cut_and_leave"); }, 200, colonist));
	}

	// Without it goods bound for storage, a pile's or a stone the world laid there, are first dragged off the field, or goods
	// nothing takes lie there for good.
	TEST_F(FieldClearingTest, GoodsStorageTakesAreLeftToHaulingAndCounted) {
		auto& registry = assets::AssetRegistry::Get();
		auto  pebble = *registry.getDefinition("Pebble");
		pebble.category = assets::ItemCategory::RawMaterial;
		registry.registerTestDefinition(std::move(pebble));
		const glm::vec2 stone{14.0F, 5.0F};
		placeAroundTheSite({placed("Pebble", stone)});
		const EntityID	field = drawField();
		const glm::vec2 lying{18.0F, 5.0F};
		auto			wood = *registry.getDefinition("Wood");
		wood.capabilities.carryable = assets::CarryableCapability{1};
		registry.registerTestDefinition(std::move(wood));
		pileAt(lying, "Wood", 5);
		const auto isMarked = [&] {
			poll();
			EXPECT_EQ(construction->leftOn(field).loose, 2U) << "they lie there either way";
			const bool isPileMarked = fieldMark(field, lying, "Wood") != nullptr;
			EXPECT_EQ(fieldMark(field, stone, "Pebble") != nullptr, isPileMarked) << "the stone as the pile";
			return isPileMarked;
		};
		EXPECT_TRUE(isMarked()) << "no storage";
		const EntityID container = storageAt({30.0F, 5.0F});
		EXPECT_FALSE(isMarked());
		auto& held = *world->getComponent<Inventory>(container);
		addItem(held, "Wood", 40);
		EXPECT_TRUE(isMarked()) << "full";
		held.items.clear();
		EXPECT_FALSE(isMarked()) << "emptied";
		ecs::setPosition(*world, container, fromLanding(80.0F, 5.0F));
		EXPECT_TRUE(isMarked()) << "farther than anybody goes only to stock it";
		world->getComponent<StorageConfiguration>(container)->rules.front().minAmount = 10;
		EXPECT_FALSE(isMarked()) << "short of its minimum";
		ecs::setPosition(*world, container, fromLanding(2100.0F, 5.0F));
		EXPECT_TRUE(isMarked()) << "farther than anybody hauls";
	}

	// Without it goods that only a container across the water takes lie on the field for good, and hold all of it up.
	TEST_F(FieldClearingTest, GoodsWhoseStorageNobodyCanWalkToAreCarriedOff) {
		auto& registry = assets::AssetRegistry::Get();
		auto  pebble = *registry.getDefinition("Pebble");
		pebble.category = assets::ItemCategory::RawMaterial;
		registry.registerTestDefinition(std::move(pebble));
		// An island 8 m across, in water 6 m wide on each side.
		const glm::dvec2 island{36.0, 5.0};
		const auto		 lake = [&](glm::dvec2 northShore, double alongMeters, double acrossMeters) {
			  const world::WorldPoint shore = kLanding + (island + northShore);
			  const glm::dvec2		  east = world::offsetExact(shore, shore + glm::dvec2{50.0, 0.0});
			  land.addLake({
				  .shore = shore.place(),
				  .heading = std::atan2(east.y, east.x),
				  .shoreMeters = alongMeters,
				  .acrossMeters = acrossMeters,
			  });
		};
		lake({0.0, 10.0}, 20.0, 6.0);
		lake({0.0, -4.0}, 20.0, 6.0);
		lake({-7.0, 10.0}, 6.0, 20.0);
		lake({7.0, 10.0}, 6.0, 20.0);
		placeBareChunk({4.0F, 4.0F});
		land.stand(kLanding.place(), 300.0);
		placeEveryChunk(land.keeper());
		placeNothingElsewhere(executor);
		auto& navigation = world->registerSystem<NavigationSystem>();
		navigation.setGround(&land.keeper());
		navigation.setPlacementData(&executor);
		navigation.setConstructionWorld(&topology);
		const EntityID	field = drawField();
		const glm::vec2 lying{18.0F, 5.0F};
		pileAt(lying, "Pebble");
		const EntityID container = storageAt(glm::vec2(island));
		const EntityID colonist = createColonist({10.0F, 5.0F}, {});
		world->addComponent<AgentRadius>(colonist, AgentRadius{});
		world->getComponent<Memory>(colonist)->sightRadius = 60.0F;
		const assets::EntryLibrary& library = ecs::testing::shippedEntries();
		// He may stock, which nothing here asks of him, and may not carry the pile off.
		setWorkPriority(*world, library.workRows, colonist, library.findWorkRow("hauling"), WorkPrioritySetting{.forbidden = true});
		setWorkPriority(*world, library.workRows, colonist, library.findWorkRow("stock"), workPriorityOn());
		const auto becomesMarked = [&](bool expected) {
			return runUntil(
				[&] {
					navigation.finishPendingBuilds();
					return (fieldMark(field, lying, "Pebble") != nullptr) == expected && construction->leftOn(field).loose == 1;
				},
				300, colonist
			);
		};
		const auto groundAt = [&](glm::vec2 at) { return navigation.componentAt(kLanding + at); };
		ASSERT_TRUE(runUntil(
			[&] {
				navigation.finishPendingBuilds();
				return groundAt(lying) != geometry::nav::kNoComponent && groundAt(glm::vec2(island)) != geometry::nav::kNoComponent;
			},
			300, colonist
		));
		ASSERT_NE(groundAt(lying), groundAt(glm::vec2(island))) << "test setup: there is a way to the island";
		EXPECT_TRUE(becomesMarked(true));
		ecs::setPosition(*world, container, fromLanding(18.0F, 16.0F));
		EXPECT_TRUE(becomesMarked(false)) << "on his side of the water it is hauling's";
	}

	// Without it goods that a container takes, and that the player lets nobody put there, lie on the field for good.
	TEST_F(FieldClearingTest, GoodsNobodyMayStockAreCarriedOff) {
		auto& registry = assets::AssetRegistry::Get();
		auto  pebble = *registry.getDefinition("Pebble");
		pebble.category = assets::ItemCategory::RawMaterial;
		registry.registerTestDefinition(std::move(pebble));
		placeBareChunk({4.0F, 4.0F});
		const EntityID				  field = drawField();
		const std::array<EntityID, 2> colonists{world->createEntity(), world->createEntity()};
		std::ranges::for_each(colonists, [this](EntityID colonist) { joinColony(*world, colonist); });
		const glm::vec2 shared{18.0F, 5.0F};
		const glm::vec2 owned{20.0F, 5.0F};
		pileAt(shared, "Pebble");
		setOwner(*world, packAt(owned), colonists.front());
		(void)storageAt({30.0F, 4.0F});
		(void)storageAt({30.0F, 7.0F}, assets::ItemCategory::Tool);
		const assets::EntryLibrary& library = ecs::testing::shippedEntries();
		const auto					set = [&](EntityID colonist, const char* row, const WorkPrioritySetting& setting) {
			 setWorkPriority(*world, library.workRows, colonist, library.findWorkRow(row), setting);
		};
		const auto expectMarked = [&](bool isShared, bool isOwned) {
			poll();
			EXPECT_EQ(construction->leftOn(field).loose, 2U);
			EXPECT_EQ(fieldMark(field, shared, "Pebble") != nullptr, isShared);
			EXPECT_EQ(fieldMark(field, owned, "Pack") != nullptr, isOwned);
		};
		expectMarked(false, false);
		set(colonists[0], "stock", kWorkForbidden);
		expectMarked(false, false); // the other still may
		set(colonists[1], "stock", kWorkForbidden);
		expectMarked(true, true);
		set(colonists[1], "stock_materials", workPriorityOn());
		expectMarked(false, true);
	}

	// Without it a field taken away goes on being cleared until the next poll, or takes the player's own marks with it.
	TEST_F(FieldClearingTest, RemovingAFieldEndsItsClearingAtOnce) {
		const glm::vec2 tree{14.0F, 2.0F};
		const glm::vec2 chosen{20.0F, 8.0F};
		plantTrees({tree, chosen});
		const EntityID field = drawField();
		const EntityID colonist = createColonist({13.0F, 1.0F}, {tree});
		marks->registry().mark(
			ecs::testing::shippedEntries().findMark("chop"), assets::AssetRegistry::Get().getDefNameId(kTree), kLanding + chosen, 0.0
		);
		ASSERT_TRUE(runUntil([&] { return clearing(colonist) && world->getComponent<Action>(colonist)->isActive(); }));
		ASSERT_NE(fieldMark(field, tree), nullptr);
		ASSERT_NE(fieldMark(field, chosen), nullptr);

		EXPECT_EQ(fields::removeField(*world, store, store.all().front().id), "");
		EXPECT_EQ(marks->registry().find(keyOf(tree)), nullptr);
		EXPECT_EQ(GoalTaskRegistry::Get().getGoalByDestination(field), nullptr);
		ASSERT_NE(marks->registry().find(keyOf(chosen)), nullptr) << "the player's own";
		EXPECT_EQ(marks->registry().find(keyOf(chosen))->owner(), MarkOwner::Player);
		runUntil([] { return false; }, 5, colonist);
		EXPECT_FALSE(clearing(colonist));
		EXPECT_TRUE(stands(tree));
	}

	// Without it, whichever of the two lets go first takes the work off a tree the other still wants gone.
	TEST_F(FieldClearingTest, ATreeOnAFieldAndOverASitesEdgeIsOnePieceOfWork) {
		const glm::vec2 tree{8.1F, 4.0F};
		plantTrees({tree});
		const EntityID field = drawField({{8'000, 0}, {20'000, 0}, {20'000, 10'000}, {8'000, 10'000}});
		poll();
		ASSERT_NE(siteMark(tree), nullptr);
		ASSERT_NE(fieldMark(field, tree), nullptr);
		const uint64_t goal = siteMark(tree)->goalId;
		EXPECT_EQ(GoalTaskRegistry::Get().goalCount(GoalType::Marked), 1U);
		world->destroyEntity(site);
		construction->letGoOf(site);
		ASSERT_NE(fieldMark(field, tree), nullptr);
		EXPECT_EQ(fieldMark(field, tree)->goalId, goal);
		EXPECT_EQ(markedFor(*GoalTaskRegistry::Get().getGoal(goal)), MarkedFor::Field);
	}

	// Without it a field is cleared once, and overgrown or littered after.
	TEST_F(FieldClearingTest, AClearFieldIsKeptClear) {
		placeBareChunk({4.0F, 4.0F});
		const EntityID field = drawField();
		poll();
		EXPECT_TRUE(construction->leftOn(field).isKnown);
		EXPECT_EQ(marks->registry().regionMarkCount(field), 0U);
		const EntityID grown = world->createEntity();
		ecs::setPosition(*world, grown, fromLanding(15.0F, 5.0F));
		world->addComponent<Appearance>(grown, Appearance{kBush, 1.0F, {1.0F, 1.0F, 1.0F, 1.0F}});
		pileAt({20.0F, 5.0F}, "Pebble");
		poll();
		EXPECT_NE(fieldMark(field, {15.0F, 5.0F}, kBush), nullptr);
		EXPECT_NE(fieldMark(field, {20.0F, 5.0F}, "Pebble"), nullptr);
	}

	// Without it the panel calls a field clear that nobody has looked at.
	TEST_F(FieldClearingTest, AFieldOverAnUnplacedChunkIsNotKnownClear) {
		const EntityID field = drawField();
		poll();
		EXPECT_FALSE(construction->leftOn(field).isKnown);
		plantTrees({{14.0F, 2.0F}});
		poll();
		EXPECT_TRUE(construction->leftOn(field).isKnown);
		EXPECT_NE(fieldMark(field, {14.0F, 2.0F}), nullptr);
	}

	// Without it a door built on an older field stands open: what holds it is the field's to clear, with no doorway's haste.
	TEST_F(FieldClearingTest, WhatLiesInADoorwayOnAFieldIsTheDoorways) {
		placeBareChunk({4.0F, 4.0F});
		const EntityID field = drawField({{0, -8'000}, {8'000, -8'000}, {8'000, -500}, {0, -500}});
		const EntityID door = builtDoor().entity;
		ASSERT_LT(field, door);
		const glm::vec2 crate = kDoorAt + glm::vec2{0.2F, 0.0F};
		pileAt(kDoorAt, "Pebble");
		crateAt(crate);
		const auto areMarkedFor = [&](MarkedFor purpose) {
			return runUntil([&] {
				return std::ranges::all_of(std::array{std::pair{kDoorAt, "Pebble"}, std::pair{crate, kShelf}}, [&](const auto& each) {
					const Mark* mark = marks->registry().find(keyOf(each.first, each.second));
					return mark != nullptr && markedFor(*GoalTaskRegistry::Get().getGoal(mark->goalId)) == purpose;
				});
			}, 100);
		};
		EXPECT_TRUE(areMarkedFor(MarkedFor::Doorway));
		step(1);
		EXPECT_EQ(construction->leftOn(field).loose, 2U) << "they lie on it all the same";
		EXPECT_EQ(marks->registry().regionMarkCount(field), 0U);
		EXPECT_TRUE(areMarkedFor(MarkedFor::Doorway));
		world->getComponent<StructureBlueprint>(door)->demolishing = true;
		EXPECT_TRUE(areMarkedFor(MarkedFor::Field)) << "no doorway to clear any more";
	}

	// Without it somebody's own thing is asked about as shared goods: left lying for storage that won't take it, or dragged off
	// the field when storage would.
	TEST_F(FieldClearingTest, SomebodysOwnThingWaitsForStorageThatTakesIt) {
		placeBareChunk({4.0F, 4.0F});
		const EntityID	field = drawField();
		const glm::vec2 lying{18.0F, 5.0F};
		setOwner(*world, packAt(lying), world->createEntity());
		const auto isMarked = [&] {
			poll();
			EXPECT_EQ(construction->leftOn(field).loose, 1U);
			return fieldMark(field, lying, "Pack") != nullptr;
		};
		EXPECT_TRUE(isMarked()) << "no storage";
		const EntityID container = storageAt({30.0F, 5.0F}, assets::ItemCategory::Tool);
		EXPECT_FALSE(isMarked());
		ecs::setPosition(*world, container, fromLanding(80.0F, 5.0F));
		EXPECT_TRUE(isMarked()) << "too far to be put away in";
		ecs::setPosition(*world, container, fromLanding(30.0F, 5.0F));
		setOwner(*world, container, world->createEntity());
		EXPECT_TRUE(isMarked()) << "another's container";
	}

	// Without it what a site has carried off is set down on a field drawn since, or every spot is looked for again when a field
	// gets a name.
	TEST_F(FieldClearingTest, AFieldDrawnOverASpotMovesItAndANameMovesNone) {
		placeBareChunk({4.0F, 4.0F});
		const glm::vec2 stone{7.5F, 4.0F};
		pileAt(stone, "Pebble");
		poll();
		ASSERT_NE(siteMark(stone, "Pebble"), nullptr);
		const std::optional<world::WorldPoint> before = siteMark(stone, "Pebble")->setDownAt;
		ASSERT_TRUE(before.has_value());
		(void)drawField({{8'000, 0}, {20'000, 0}, {20'000, 10'000}, {8'000, 10'000}});
		const FootprintBounds ground{store.all().front().outline};
		ASSERT_TRUE(ground.contains(*before));
		poll();
		const std::optional<world::WorldPoint> after = siteMark(stone, "Pebble")->setDownAt;
		ASSERT_TRUE(after.has_value());
		EXPECT_FALSE(ground.contains(*after));

		poll();
		const std::uint64_t searches = construction->setDownSearches();
		EXPECT_EQ(store.rename(store.all().front().id, "South field"), "");
		poll();
		EXPECT_EQ(construction->setDownSearches(), searches);
	}

	// Without it a wide field is read in one update, a thing on the line between two tiles is missed or counted twice, or the
	// panel tells the count of half a field.
	TEST_F(FieldClearingTest, AWideFieldIsReadATileAnUpdate) {
		std::vector<Placed> trees;
		for (const glm::vec2 at : {glm::vec2{13.0F, 1.0F}, {31.999F, 5.0F}, {32.0F, 6.0F}, {32.001F, 7.0F}, {40.0F, 20.0F}, {52.0F, 19.999F}, {71.0F, 29.0F}}) {
			trees.push_back(placed(kTree, at));
		}
		placeAroundTheSite(trees, {40.0F, 15.0F});
		const EntityID field = drawField({{12'000, 0}, {72'000, 0}, {72'000, 30'000}, {12'000, 30'000}});
		step(kPoll);
		EXPECT_EQ(marks->registry().regionMarkCount(field), 0U) << "never in the update the sites are polled in";
		step(1);
		EXPECT_GE(marks->registry().regionMarkCount(field), 1U);
		EXPECT_LE(marks->registry().regionMarkCount(field), 4U) << "one tile of six";
		step(4);
		EXPECT_FALSE(construction->leftOn(field).isKnown);
		step(1);
		EXPECT_EQ(marks->registry().regionMarkCount(field), trees.size());
		const FieldLeft left = construction->leftOn(field);
		EXPECT_TRUE(left.isKnown);
		ASSERT_EQ(left.standing.size(), 1U);
		EXPECT_EQ(left.standing.front().count, trees.size());
	}

	// Without it a large field takes three times as long to get round, or one update has two of the dear tiles.
	TEST_F(FieldClearingTest, ThreeTilesAnUpdateAreLookedOverButNoneAfterADearOne) {
		if (construction::tooCloseToPole(kLanding)) {
			GTEST_SKIP() << "nobody draws a field this near a pole, and north turns along it, so it has other tiles";
		}
		const std::array<glm::vec2, 4> trees{{{22.0F, 5.0F}, {42.0F, 5.0F}, {62.0F, 5.0F}, {82.0F, 5.0F}}}; // one on each tile
		std::vector<Placed>			   standing;
		for (const glm::vec2 at : trees) {
			standing.push_back(placed(kTree, at));
		}
		placeAroundTheSite(standing, {52.0F, 5.0F}, 45.0F);
		const EntityID field = drawField({{12'000, 0}, {92'000, 0}, {92'000, 10'000}, {12'000, 10'000}});
		// With the marks let go, a tile's tree is marked again once the tile is looked over.
		const auto markedAfterOneMore = [&] {
			step(1);
			std::vector<bool> marked;
			std::ranges::transform(trees, std::back_inserter(marked), [&](glm::vec2 at) { return fieldMark(field, at) != nullptr; });
			return marked;
		};
		using Marked = std::vector<bool>;
		step(kPoll + 4); // each is read for the first time
		step(kPoll - 4);
		marks->registry().dropRegion(field);
		EXPECT_EQ(markedAfterOneMore(), Marked({true, true, true, false}));
		EXPECT_EQ(markedAfterOneMore(), Marked({true, true, true, true}));

		step(kPoll - 2);
		ASSERT_TRUE(executor.removeEntity((kLanding + trees[1]).chunk(), kLanding + trees[1], kTree));
		marks->registry().dropRegion(field);
		EXPECT_EQ(markedAfterOneMore(), Marked({true, false, false, false})) << "the second was read";
		EXPECT_EQ(markedAfterOneMore(), Marked({true, false, true, true}));

		pileAt({24.0F, 5.0F}, "Pebble");
		step(kPoll - 2);
		marks->registry().dropRegion(field);
		EXPECT_EQ(markedAfterOneMore(), Marked({true, false, false, false})) << "ground was looked for to set the stones down on";
	}

	// Without it a thing gone since its field's round began is marked where it was, or one that came to a tile already read
	// is never found.
	TEST_F(FieldClearingTest, WhatComesAndGoesDuringARoundIsMarkedWhereItLies) {
		if (construction::tooCloseToPole(kLanding)) {
			GTEST_SKIP() << "nobody draws a field this near a pole, and north turns along it, so it has other tiles";
		}
		const glm::vec2 near{14.0F, 2.0F};
		const glm::vec2 far{60.0F, 5.0F};
		placeAroundTheSite({placed(kTree, near), placed(kTree, far)});
		const EntityID	field = drawField({{12'000, 0}, {72'000, 0}, {72'000, 20'000}, {12'000, 20'000}});
		const glm::vec2 before{62.0F, 5.0F};
		const glm::vec2 after{16.0F, 5.0F};
		const EntityID	pile = pileAt(before, "Pebble");
		step(kPoll + 1);
		ASSERT_NE(fieldMark(field, near), nullptr);
		for (const glm::vec2 felled : {near, far}) {
			ASSERT_TRUE(executor.removeEntity((kLanding + felled).chunk(), kLanding + felled, kTree));
		}
		ecs::setPosition(*world, pile, kLanding + after);
		step(2);
		EXPECT_EQ(fieldMark(field, far), nullptr);
		EXPECT_EQ(fieldMark(field, before, "Pebble"), nullptr);
		step(kPoll);
		EXPECT_EQ(fieldMark(field, near), nullptr) << "felled once its tile was read";
		EXPECT_NE(fieldMark(field, after, "Pebble"), nullptr);
		EXPECT_EQ(marks->registry().regionMarkCount(field), 1U);
		EXPECT_TRUE(construction->leftOn(field).standing.empty());
	}

	// Without it a field counts as looked over while half of it isn't placed yet, or what stands on the other half waits.
	TEST_F(FieldClearingTest, AFieldOnTwoChunksIsKnownOnceBothArePlaced) {
		if (construction::tooCloseToPole(kLanding)) {
			GTEST_SKIP() << "nobody draws a field this near a pole, and north turns along it, so it has other tiles";
		}
		std::int64_t west = 0;
		while (fromLanding(static_cast<double>(west - 2), 8.0).chunk() == fromLanding(static_cast<double>(west + 2), 8.0).chunk()) {
			ASSERT_GT(west -= 2, -1000) << "no border to the west";
		}
		const std::int64_t middle = west * 1000;
		const auto		   border = static_cast<float>(west);
		const glm::vec2	   east{border + 6.0F, 8.0F};
		const glm::vec2	   beyond{border - 6.0F, 8.0F};
		placeAroundTheSite({placed(kTree, east)}, {border + 45.0F, 8.0F});
		ASSERT_EQ(executor.getChunkIndex((kLanding + beyond).chunk()), nullptr);
		const EntityID field = drawField({{middle - 15'000, 0}, {middle + 15'000, 0}, {middle + 15'000, 16'000}, {middle - 15'000, 16'000}});
		step(kPoll + 2);
		EXPECT_NE(fieldMark(field, east), nullptr);
		EXPECT_FALSE(construction->leftOn(field).isKnown);
		placeAroundTheSite({placed(kTree, beyond)}, {border - 45.0F, 8.0F});
		step(kPoll);
		EXPECT_NE(fieldMark(field, beyond), nullptr);
		EXPECT_TRUE(construction->leftOn(field).isKnown);
	}

	// Without it the mark two crates share on two tiles is let go and made again each round, its goal with it.
	TEST_F(FieldClearingTest, TwoCratesOnATileLineAreClearedInTurn) {
		if (construction::tooCloseToPole(kLanding)) {
			GTEST_SKIP() << "nobody draws a field this near a pole, and north turns along it, so it has other tiles";
		}
		placeBareChunk({32.0F, 4.0F});
		// The tile line is put where no edge of a key's 10 cm cell comes between the crates; where those are depends on the place.
		std::int64_t line = 32'000;
		const auto	 besideLine = [&](std::int64_t offset) { return glm::vec2{static_cast<float>(line + offset) / 1000.0F, 5.0F}; };
		while (keyOf(besideLine(-20), kShelf) != keyOf(besideLine(20), kShelf)) {
			ASSERT_LT(line += 10, 32'200);
		}
		const glm::vec2 west = besideLine(-20);
		const glm::vec2 east = besideLine(20);
		const EntityID	field = drawField({{line - 20'000, 0}, {line + 28'000, 0}, {line + 28'000, 10'000}, {line - 20'000, 10'000}});
		const EntityID first = crateAt(west);
		const EntityID second = crateAt(east);
		const auto	   goalOnThem = [&] { return GoalTaskRegistry::Get().getGoal(fieldMark(field, west, kShelf)->goalId); };
		step(kPoll + 1);
		ASSERT_NE(fieldMark(field, west, kShelf), nullptr);
		const uint64_t goalId = goalOnThem()->id;
		EXPECT_EQ(goalOnThem()->destinationEntity, first);
		for (int update = 0; update < 60; ++update) {
			step(1);
			ASSERT_NE(fieldMark(field, west, kShelf), nullptr) << update;
			ASSERT_EQ(goalOnThem()->id, goalId) << update;
		}
		EXPECT_EQ(construction->leftOn(field).loose, 2U);

		ecs::setPosition(*world, first, kLanding + glm::vec2{4.0F, -4.0F});
		step(kPoll + 2);
		ASSERT_NE(fieldMark(field, west, kShelf), nullptr);
		EXPECT_EQ(goalOnThem()->destinationEntity, second);
		ecs::setPosition(*world, second, kLanding + glm::vec2{4.0F, -4.0F});
		step(kPoll);
		EXPECT_EQ(marks->registry().regionMarkCount(field), 0U);
	}

	// Without it a round whose last tile comes just before a poll is followed by none until the poll after.
	TEST_F(FieldClearingTest, ARoundThatEndsJustBeforeAPollIsFollowedAtOnce) {
		if (construction::tooCloseToPole(kLanding)) {
			GTEST_SKIP() << "nobody draws a field this near a pole, and north turns along it, so it has other tiles";
		}
		const EntityID field = drawField({{12'000, 0}, {192'000, 0}, {192'000, 10'000}, {12'000, 10'000}});
		ASSERT_EQ(kPoll, 10) << "the field's nine tiles end just before the second poll";
		step(2 * kPoll - 2);
		const glm::vec2 lying{14.0F, 5.0F};
		pileAt(lying, "Pebble");
		step(2);
		EXPECT_EQ(fieldMark(field, lying, "Pebble"), nullptr);
		step(1);
		EXPECT_NE(fieldMark(field, lying, "Pebble"), nullptr);
	}

	// Without it many small fields are read in one update, or one taken away has the round skip those after it or stop.
	TEST_F(FieldClearingTest, ManyFieldsAreLookedOverOneByOneThoughOneGoes) {
		std::vector<glm::vec2>	  trees;
		std::vector<geometry::Ring> rings;
		for (std::int64_t west = 12'000; west < 72'000; west += 12'000) {
			trees.emplace_back(static_cast<float>(west) / 1000.0F + 5.0F, 5.0F);
			rings.push_back({{west, 0}, {west + 10'000, 0}, {west + 10'000, 10'000}, {west, 10'000}});
		}
		plantTrees(trees);
		std::vector<EntityID> fields;
		for (const geometry::Ring& ring : rings) {
			fields.push_back(drawField(ring));
		}
		step(kPoll);
		for (std::size_t index = 0; index < fields.size(); ++index) {
			if (index == 2) {
				EXPECT_EQ(fields::removeField(*world, store, store.all()[index].id), "");
				continue;
			}
			step(1);
			EXPECT_NE(fieldMark(fields[index], trees[index]), nullptr) << index;
			if (index + 1 < fields.size()) {
				EXPECT_EQ(fieldMark(fields[index + 1], trees[index + 1]), nullptr) << index;
			}
		}
		EXPECT_EQ(fieldMark(fields[2], trees[2]), nullptr);
	}

	// Without it colonists till under what leans in, through a boulder or a table, or round what is no longer there.
	TEST_F(FieldClearingTest, WhateverIsInTheWayOnAFieldTakesItsGround) {
		const glm::vec2 tree{14.0F, 2.0F};
		const glm::vec2 leaning{11.9F, 5.0F};
		const glm::vec2 beside{11.5F, 7.0F};
		const glm::vec2 boulder{16.0F, 2.0F};
		const glm::vec2 bush{18.0F, 2.0F};
		placeAroundTheSite(
			{placed(kTree, tree),
			 placed(kTree, leaning),
			 placed(kTree, beside),
			 placed(kRock, boulder),
			 placed(kBush, bush),
			 placed(kGrass, {20.0F, 2.0F})}
		);
		const glm::vec2			table{20.0F, 8.0F};
		assets::AssetDefinition furniture;
		furniture.defName = "Table";
		furniture.setCollisionAllClasses({.type = assets::CollisionShapeType::Rect, .halfExtentsMeters = {0.8F, 0.4F}});
		assets::AssetRegistry::Get().registerTestDefinition(std::move(furniture));
		const EntityID installed = world->createEntity();
		ecs::setPosition(*world, installed, kLanding + table);
		world->addComponent<Appearance>(installed, Appearance{"Table"});
		auto& navigation = world->registerSystem<NavigationSystem>();
		navigation.setConstructionWorld(&topology);
		navigation.setGround(&land.keeper());
		navigation.setPlacementData(&executor);
		const glm::vec2 pile{14.0F, 8.0F};
		const glm::vec2 crate{16.0F, 8.0F};
		const EntityID	lying = pileAt(pile, "Pebble");
		(void)crateAt(crate);
		world->getComponent<Packaged>(crateAt({18.0F, 8.0F}))->beingCarried = true;
		const EntityID field = drawField();
		EXPECT_TRUE(construction->groundTaken(field).empty()) << "not looked over yet";
		poll();

		const auto taken = [&](bool blocks) {
			std::vector<std::pair<int, int>> places; // in tenths of a metre
			for (const GroundTaken& each : construction->groundTaken(field).front().taken) {
				if (each.outline.empty() != blocks) {
					const glm::vec2 at = world::offset(kLanding, each.position) * 10.0F;
					places.emplace_back(static_cast<int>(std::lround(at.x)), static_cast<int>(std::lround(at.y)));
				}
			}
			std::ranges::sort(places);
			return places;
		};
		using Places = std::vector<std::pair<int, int>>;
		ASSERT_EQ(construction->groundTaken(field).size(), 1U);
		EXPECT_TRUE(construction->groundTaken(field).front().known);
		EXPECT_EQ(taken(true), Places({{119, 50}, {140, 20}, {160, 20}, {200, 80}}));
		EXPECT_EQ(taken(false), Places({{140, 80}, {160, 80}, {180, 20}}));

		const std::uint32_t revision = construction->groundTaken(field).front().revision;
		poll();
		EXPECT_EQ(construction->groundTaken(field).front().revision, revision) << "nothing came or went";
		world->destroyEntity(lying);
		poll();
		EXPECT_EQ(construction->groundTaken(field).front().revision, revision + 1);
		EXPECT_EQ(taken(false), Places({{160, 80}, {180, 20}}));
	}

	TEST_F(FieldClearingTest, ASiteOnAFieldStaysWithThePlayersOrderAndItsStripsGoRoundIt) {
		const glm::vec2 at{18.0F, 5.0F};
		placeBareChunk(at);
		const EntityID dug = digSiteAt(at);
		const EntityID field = drawField();
		poll();

		expectPlayersOrder(at);
		EXPECT_TRUE(world->isAlive(dug));
		ASSERT_EQ(construction->groundTaken(field).size(), 1U);
		const auto& taken = construction->groundTaken(field).front().taken;
		ASSERT_EQ(taken.size(), 1U);
		EXPECT_EQ(taken.front().position, kLanding + at);
	}

	// Without it strips are cut under what leans in or can't be cleared, or never open again once goods are gone, or a field is
	// tilled round a rock, or never at all for a tree beside it.
	TEST_F(FieldClearingTest, AFieldsStripsOpenRoundWhatIsInTheWay) {
		// A square rock reaches further along the rows where north turns: kept within the first half metre whichever way it lies.
		const glm::vec2 rock{12.15F, 2.5F};
		placeAroundTheSite({placed(kTree, {11.9F, 4.5F}), placed(kRock, rock)});
		const EntityID		 lying = pileAt({12.2F, 7.5F}, "Pebble");
		const EntityID		 field = drawField();
		giveCropAndSeed();
		fields::WorkedGround worked;
		auto&				 strips = world->registerSystem<StripSystem>();
		strips.setFields(&store, &worked);
		strips.setGroundTaken([this](EntityID of) { return construction->groundTaken(of); });
		strips.setIsClear([this](EntityID of) { return construction->isClear(of); });
		strips.setStripsCutPerUpdate(100);
		const auto startsAt = [&](std::int32_t band) {
			const OpenStrip* strip = strips.find({.field = field, .rowMillidegrees = 0, .band = band, .segment = 0});
			return strip != nullptr ? ecs::metersApart(strip->firstEnd, fromLanding(12.0F, static_cast<float>(band) + 0.5F)) : -1.0F;
		};
		EXPECT_EQ(startsAt(0), -1.0F);
		poll();
		EXPECT_EQ(strips.openStrips(field).size(), 20U);
		constexpr float kRounding = 0.05F;
		EXPECT_NEAR(startsAt(0), 0.0F, kRounding);
		EXPECT_NEAR(startsAt(2), 0.5F, kRounding) << "the rock";
		EXPECT_NEAR(startsAt(4), 0.5F, kRounding) << "the tree that leans in";
		EXPECT_NEAR(startsAt(7), 0.5F, kRounding) << "the pile";
		world->destroyEntity(lying);
		poll();
		EXPECT_NEAR(startsAt(7), 0.0F, kRounding);
		EXPECT_NEAR(startsAt(2), 0.5F, kRounding);

		const FieldLeft left = construction->leftOn(field);
		ASSERT_EQ(left.standing.size(), 1U) << "the rock, and not the tree that leans in";
		EXPECT_EQ(left.standing.front().defNameId, assets::AssetRegistry::Get().getDefNameId(kRock));
		EXPECT_EQ(marks->registry().regionMarkCount(field), 0U) << "nobody can clear it";
		const FieldLeft would = construction->wouldClear(store.all().front().outline);
		ASSERT_EQ(would.standing.size(), 1U) << "the player is told as he draws it";
		EXPECT_EQ(would.standing.front().defNameId, left.standing.front().defNameId);
		EXPECT_EQ(GoalTaskRegistry::Get().goalCount(GoalType::Till), 0U);
		ASSERT_TRUE(executor.removeEntity((kLanding + rock).chunk(), kLanding + rock, kRock));
		poll();
		EXPECT_NEAR(startsAt(2), 0.0F, kRounding);
		EXPECT_NEAR(startsAt(4), 0.5F, kRounding);

		const GoalTask* root = GoalTaskRegistry::Get().getGoalByDestination(field);
		ASSERT_NE(root, nullptr);
		EXPECT_EQ(GoalTaskRegistry::Get().goalCount(GoalType::Till), 1U);
		ASSERT_EQ(fields::removeField(*world, store, store.all().front().id), "");
		EXPECT_EQ(GoalTaskRegistry::Get().goalCount(GoalType::Till), 0U) << "at once, with the field";
	}

	// Without it colonists till between the trees, or a new field before anybody has looked what stands on it.
	TEST_F(FieldClearingTest, NoStripIsOfferedUntilTheWholeFieldIsClear) {
		const glm::vec2 tree{22.0F, 8.0F};
		plantTrees({tree});
		const EntityID field = drawField();
		giveCropAndSeed();
		fields::WorkedGround worked;
		auto&				 strips = world->registerSystem<StripSystem>();
		strips.setFields(&store, &worked);
		strips.setGroundTaken([this](EntityID of) { return construction->groundTaken(of); });
		strips.setIsClear([this](EntityID of) { return construction->isClear(of); });
		strips.setStripsCutPerUpdate(100);
		const auto isOffered = [&] {
			EXPECT_EQ(GoalTaskRegistry::Get().goalCount(GoalType::Till) == 1U, strips.mayBeginStrip(field));
			return strips.mayBeginStrip(field);
		};
		strips.update(0.0F);
		EXPECT_FALSE(construction->isClear(field)) << "not looked over yet";
		EXPECT_FALSE(isOffered());

		poll();
		ASSERT_TRUE(construction->leftOn(field).isKnown);
		const fields::StripKey key{.field = field, .rowMillidegrees = 0, .band = 0, .segment = 0};
		ASSERT_NE(strips.find(key), nullptr) << "far from the tree";
		EXPECT_FALSE(isOffered());
		const EntityID worker = world->createEntity();
		EXPECT_FALSE(strips.beginStretch(worker, key, strips.find(key)->firstEnd));

		ASSERT_TRUE(executor.removeEntity((kLanding + tree).chunk(), kLanding + tree, kTree));
		poll();
		EXPECT_TRUE(isOffered());
		EXPECT_TRUE(strips.beginStretch(worker, key, strips.find(key)->firstEnd));
	}

	// Without it nobody gathers the seed of the crop picked, or they go on with the last one's.
	TEST_F(FieldClearingTest, AFieldHasAGoalForItsCropsSeed) {
		placeAroundTheSite({});
		const EntityID field = drawField();
		const auto	   id = store.all().front().id;
		const auto	   goalsAfter = [&](uint32_t picked) {
			EXPECT_EQ(store.setCrop(id, picked), "");
			poll();
			poll();
			return GoalTaskRegistry::Get().getGoalsOfType(GoalType::Seed);
		};
		EXPECT_TRUE(goalsAfter(0).empty());
		const uint32_t crop = defineCrop();
		auto&		   registry = assets::AssetRegistry::Get();
		auto		   goals = goalsAfter(crop);
		ASSERT_EQ(goals.size(), 1U);
		const GoalTask* root = GoalTaskRegistry::Get().getGoalByDestination(field);
		ASSERT_NE(root, nullptr);
		EXPECT_EQ(goals.front()->parentGoalId, root->id);
		EXPECT_EQ(goals.front()->yieldDefNameId, registry.getDefNameId(kSeed));
		const uint64_t first = goals.front()->id;
		goals = goalsAfter(crop);
		ASSERT_EQ(goals.size(), 1U);
		EXPECT_EQ(goals.front()->id, first);

		assets::AssetDefinition other = *registry.getDefinition(kCrop);
		other.defName = "Test_OtherCrop";
		other.cultivation->seed.itemDefName = "Berry";
		registry.registerTestDefinition(std::move(other));
		goals = goalsAfter(registry.getDefNameId("Test_OtherCrop"));
		ASSERT_EQ(goals.size(), 1U);
		EXPECT_EQ(goals.front()->yieldDefNameId, registry.getDefNameId("Berry"));
		EXPECT_TRUE(goalsAfter(0).empty());
		EXPECT_EQ(goalsAfter(crop).size(), 1U);
		ASSERT_EQ(fields::removeField(*world, store, id), "");
		EXPECT_EQ(GoalTaskRegistry::Get().goalCount(GoalType::Seed), 0U) << "at once, with the field";
	}

	// With the game's own two cuts: without it the one for a container's minimum brings a field's seed in, or what is cut for
	// the container is left lying.
	TEST_F(FieldClearingTest, ACutForAMinimumAndACutForAFieldServeTheirOwnGoalsAlone) {
		world->registerSystem<StorageGoalSystem>();
		const uint32_t		   crop = defineCrop();
		std::vector<glm::vec2> wild;
		std::vector<Placed>	   plants;
		for (int plant = 0; plant < 6; ++plant) {
			wild.emplace_back(2.0F * static_cast<float>(plant), -4.0F);
			plants.push_back(placed(kCrop, wild.back()));
		}
		placeAroundTheSite(plants);
		drawField({{12'000, 0}, {16'000, 0}, {16'000, 5000}, {12'000, 5000}});
		ASSERT_EQ(store.setCrop(store.all().front().id, crop), "");
		fields::WorkedGround worked;
		auto&				 strips = world->registerSystem<StripSystem>();
		strips.setFields(&store, &worked);
		strips.setGroundTaken([this](EntityID of) { return construction->groundTaken(of); });
		const EntityID container = storageAt({20.0F, -4.0F}, assets::ItemCategory::Food);
		world->getComponent<StorageConfiguration>(container)->setRule(
			StorageRule{.defName = kSeed, .category = assets::ItemCategory::Food, .priority = StoragePriority::Medium, .minAmount = 20}
		);
		const EntityID colonist = createColonist({0.0F, -3.0F}, {});
		for (const glm::vec2 plant : wild) {
			remember(*world->getComponent<Memory>(colonist), plant, kCrop);
		}

		const auto&								   library = ecs::testing::shippedEntries();
		std::set<std::pair<std::string, GoalType>> served;
		runUntil([&] {
			for (const EvaluatedOption& option : world->getComponent<DecisionTrace>(colonist)->options) {
				const GoalTask* goal = GoalTaskRegistry::Get().getGoal(option.chainGoalId);
				for (const char* chain : {"cut_and_carry_in", "cut_and_leave"}) {
					if (goal != nullptr && option.chain.valid() && option.chain == library.findChain(chain)) {
						served.emplace(chain, goal->type);
					}
				}
			}
			return false;
		});
		EXPECT_EQ(
			served, (std::set<std::pair<std::string, GoalType>>{{"cut_and_carry_in", GoalType::Harvest}, {"cut_and_leave", GoalType::Seed}})
		);
	}

	// The whole of it with the game's own work: without it seed is cut for ever, or what was gathered before there was anywhere to
	// put it is never brought in, and the field never tilled.
	TEST_F(FieldClearingTest, SeedGatheredBeforeThereIsStorageStartsTheTillingOnceThereIs) {
		world->registerSystem<StorageGoalSystem>();
		const uint32_t		   crop = defineCrop();
		std::vector<glm::vec2> wild;
		std::vector<Placed>	   plants;
		for (int plant = 0; plant < 6; ++plant) { // three units each
			wild.emplace_back(2.0F * static_cast<float>(plant), -4.0F);
			plants.push_back(placed(kCrop, wild.back()));
		}
		placeAroundTheSite(plants);
		const EntityID field = drawField({{12'000, 0}, {16'000, 0}, {16'000, 5000}, {12'000, 5000}}); // wants ten
		ASSERT_EQ(store.setCrop(store.all().front().id, crop), "");
		fields::WorkedGround worked;
		auto&				 strips = world->registerSystem<StripSystem>();
		strips.setFields(&store, &worked);
		strips.setGroundTaken([this](EntityID of) { return construction->groundTaken(of); });
		const EntityID colonist = createColonist({0.0F, -3.0F}, {});
		for (const glm::vec2 plant : wild) {
			remember(*world->getComponent<Memory>(colonist), plant, kCrop);
		}
		const auto gathered = [this] {
			uint32_t units = 0;
			for (const Laid& each : laid) {
				units += each.quantity;
			}
			return units;
		};
		ASSERT_TRUE(runUntil([&] { return gathered() >= 10; }, 20'000));
		runUntil([] { return false; }, 3000);
		EXPECT_EQ(gathered(), 12U) << "two plants are left standing";
		EXPECT_FALSE(strips.openStrips(field).empty());
		EXPECT_EQ(GoalTaskRegistry::Get().goalCount(GoalType::Till), 0U);

		storageAt({20.0F, -4.0F}, assets::ItemCategory::Food);
		EXPECT_TRUE(runUntil([] { return GoalTaskRegistry::Get().goalCount(GoalType::Till) == 1; }, 20'000));
	}

	// Without it a colonist works over what was laid down since the last round, is sent to it over and over, or its ground is
	// never tilled once it is gone.
	TEST_F(FieldClearingTest, WhatIsFoundInTheWayStaysClosedUntilItIsGone) {
		const glm::vec2 ahead{14.2F, 0.5F};
		const glm::vec2 beside{14.2F, 1.5F};
		const glm::vec2 beyond{14.7F, 0.5F};
		placeAroundTheSite({placed(kGrass, ahead), placed(kGrass, beside), placed(kGrass, beyond)});
		const EntityID		 field = drawField();
		fields::WorkedGround worked;
		auto&				 strips = world->registerSystem<StripSystem>();
		strips.setFields(&store, &worked);
		strips.setGroundTaken([this](EntityID of) { return construction->groundTaken(of); });
		strips.setTakenNow([this](EntityID of, const world::PointRing& about) { return construction->takenNow(of, about); });
		strips.setTurnUnder([this](const world::PointRing& about, const auto& isWorked) { construction->turnUnder(about, isWorked); });
		strips.setStripsCutPerUpdate(100);
		poll();
		const fields::StripKey key{.field = field, .rowMillidegrees = 0, .band = 0, .segment = 0};
		const auto			   squareMeters = [&] {
			const OpenStrip* strip = strips.find(key);
			return strip != nullptr ? strip->squareMeters : 0.0F;
		};
		const auto stepStrips = [&strips] {
			for (int update = 0; update < 3; ++update) {
				strips.update(0.0F);
			}
		};
		constexpr float kRounding = 0.05F;
		ASSERT_NEAR(squareMeters(), 10.0F, kRounding);
		const EntityID worker = world->createEntity();
		ASSERT_TRUE(world->addComponent<Task>(worker).claims.push(Claim::use(key)));
		ASSERT_TRUE(strips.beginStretch(worker, key, strips.find(key)->firstEnd));
		const fields::Stretch stretch = worked.stretches().front();

		EXPECT_TRUE(strips.enterHalfMetre(stretch, 4)); // from 14 m to 14.5
		EXPECT_FALSE(stands(ahead, kGrass));
		EXPECT_TRUE(stands(beside, kGrass)) << "on the next strip";
		EXPECT_TRUE(stands(beyond, kGrass)) << "he is not there yet";
		EntityID lying = pileAt({15.2F, 0.5F}, "Pebble");
		EXPECT_TRUE(strips.enterHalfMetre(stretch, 5));
		EXPECT_FALSE(strips.enterHalfMetre(stretch, 6));
		world->getComponent<Task>(worker)->claims.clear();
		stepStrips();
		EXPECT_NEAR(squareMeters(), 9.5F, kRounding) << "no round has come by";
		world->destroyEntity(lying);
		stepStrips();
		EXPECT_NEAR(squareMeters(), 10.0F, kRounding);

		lying = pileAt({15.2F, 0.5F}, "Pebble");
		EXPECT_FALSE(strips.enterHalfMetre(stretch, 6));
		poll();
		EXPECT_TRUE(strips.foundClosed().empty()) << "its tile tells of it now";
		EXPECT_NEAR(squareMeters(), 9.5F, kRounding);
		world->destroyEntity(lying);
		poll();
		EXPECT_NEAR(squareMeters(), 10.0F, kRounding);
	}

	// Without it work begins on ground nobody has looked at, or goes under a trunk that stands on the next tile.
	TEST_F(FieldClearingTest, ATileIsKnownOnceItIsReadWithItsChunksPlaced) {
		if (construction::tooCloseToPole(kLanding)) {
			GTEST_SKIP() << "nobody draws a field this near a pole, and north turns along it, so it has other tiles";
		}
		fields::WorkedGround worked;
		auto&				 strips = world->registerSystem<StripSystem>();
		strips.setFields(&store, &worked);
		strips.setGroundTaken([this](EntityID of) { return construction->groundTaken(of); });
		strips.setStripsCutPerUpdate(100);
		const auto stepBoth = [&](int updates) {
			for (int update = 0; update < updates; ++update) {
				step(1);
				strips.update(0.0F);
			}
		};
		const EntityID field = drawField({{12'000, 0}, {52'000, 0}, {52'000, 20'000}, {12'000, 20'000}});
		stepBoth(kPoll + 2);
		ASSERT_EQ(construction->groundTaken(field).size(), 2U);
		EXPECT_FALSE(construction->groundTaken(field)[0].known) << "its chunk isn't placed";
		placeAroundTheSite({placed(kTree, {32.1F, 5.0F})}, {32.0F, 10.0F});
		stepBoth(kPoll - 1);
		EXPECT_TRUE(construction->groundTaken(field)[0].known);
		EXPECT_FALSE(construction->groundTaken(field)[1].known) << "not read since";
		stepBoth(1);
		EXPECT_TRUE(construction->groundTaken(field)[1].known);
		for (const TileGround& tile : construction->groundTaken(field)) {
			EXPECT_EQ(tile.taken.size(), 1U) << "it stands on one and leans over the other";
		}
		EXPECT_EQ(strips.openStrips(field).size(), 80U) << "opened from tiles first seen unread";
	}

	// Without it what goes wrong past the first tile, or the first hundred strips, goes unseen: every other field here is small.
	TEST_F(FieldClearingTest, ALargeFieldAndALongThinOneAreOpenedClaimedAndTilledToTheEnd) {
		for (const glm::vec2 near : {glm::vec2{12.0F, 0.0F}, {112.0F, 0.0F}, {12.0F, 100.0F}, {112.0F, 100.0F}, {170.0F, 120.0F}}) {
			placeBareChunk(near);
		}
		fields::WorkedGround worked;
		auto&				 strips = world->registerSystem<StripSystem>();
		strips.setFields(&store, &worked);
		strips.setGroundTaken([this](EntityID of) { return construction->groundTaken(of); });
		strips.setStripsCutPerUpdate(100);
		const auto run = [this] { runUntil([] { return false; }, 150); };
		const std::vector<std::pair<geometry::Ring, double>> outlines{
			{{{12'000, 0}, {112'000, 0}, {112'000, 100'000}, {12'000, 100'000}}, 10'000.0},
			{{{12'000, 0}, {172'000, 120'000}, {170'200, 122'400}, {10'200, 2400}}, 600.0}, // 200 m by 3 m, askew
		};
		for (const auto& [outline, squareMeters] : outlines) {
			SCOPED_TRACE(squareMeters);
			const EntityID field = drawField(outline);
			giveCropAndSeed();
			run();
			const fields::Field&	  drawn = store.all().front();
			const fields::StripCutter cutter(drawn, worked, store.config().strips);
			double					  open = 0.0;
			for (const OpenStrip& strip : strips.openStrips(field)) {
				for (const geometry::RegionPolygon& piece : cutter.open(strip.key)) {
					open += geometry::regionAreaSquareMeters(piece);
				}
			}
			EXPECT_NEAR(open, squareMeters, squareMeters * 0.005) << "but for what is too small to work";

			ASSERT_FALSE(strips.openStrips(field).empty());
			const EntityID worker = world->createEntity();
			ASSERT_TRUE(world->addComponent<Task>(worker).claims.push(Claim::use(strips.openStrips(field).back().key)));
			std::vector<geometry::RegionPolygon> tilled;
			for (const OpenStrip& strip : strips.openStrips(field)) {
				std::ranges::move(cutter.open(strip.key), std::back_inserter(tilled));
				if (tilled.size() >= 50) {
					worked.join(fields::axesOf(drawn), std::exchange(tilled, {}));
				}
			}
			worked.join(fields::axesOf(drawn), tilled);
			run();
			EXPECT_TRUE(strips.openStrips(field).empty());
			EXPECT_EQ(GoalTaskRegistry::Get().goalCount(GoalType::Till), 1U) << "the last strip is still claimed";
			world->destroyEntity(worker);
			run();
			EXPECT_EQ(GoalTaskRegistry::Get().goalCount(GoalType::Till), 0U);
			ASSERT_EQ(fields::removeField(*world, store, drawn.id), "");
			worked = {};
		}
	}

	// Without it a tile goes on showing what is gone or not what came, or is read through when nothing placed there could have changed.
	TEST_F(KeptClearingTest, WhatIsPlacedOnATileIsReadAgainOnceItMayHaveChanged) {
		if (construction::tooCloseToPole(kLanding)) {
			GTEST_SKIP() << "nobody draws a field this near a pole, and north turns along it, so it has other tiles";
		}
		placeAroundTheSite(
			{placed(kTree, {20.0F, 5.0F}), placed(kTree, {32.1F, 5.0F}), placed("Pebble", {40.0F, 5.0F}), placed(kRock, {45.0F, 5.0F})},
			{32.0F, 10.0F}
		);
		EXPECT_EQ(readsAfter([] {}), 2U) << "never read";
		ASSERT_EQ(kept.groundTaken(field.entity).size(), 2U);
		EXPECT_EQ(readsAfter([] {}), 0U);

		EntityID lying = kInvalidEntity;
		EXPECT_EQ(readsAfter([&] { lying = pileAt({25.0F, 5.0F}, "Pebble"); }), 0U);
		EntityID container = kInvalidEntity;
		EXPECT_EQ(readsAfter([&] { container = storageAt({30.0F, -5.0F}); }), 0U);
		EXPECT_EQ(fieldMark(field.entity, {40.0F, 5.0F}, "Pebble"), nullptr) << "a stone left to hauling now";
		EXPECT_EQ(readsAfter([&] { world->destroyEntity(container); }), 0U);
		EXPECT_NE(fieldMark(field.entity, {40.0F, 5.0F}, "Pebble"), nullptr);
		EXPECT_EQ(readsAfter([&] { world->destroyEntity(lying); }), 0U);

		// A plant that is an entity grows in place, which nothing tells of.
		EntityID growing = kInvalidEntity;
		readsAfter([&] { growing = standAt(kSapling, {25.0F, 10.0F}); });
		const std::uint32_t small = kept.groundTaken(field.entity)[0].revision;
		readsAfter([&] { world->getComponent<Appearance>(growing)->traits.ageClass = 1; });
		EXPECT_EQ(kept.groundTaken(field.entity)[0].revision, small + 1);

		EXPECT_EQ(readsAfter([&] { standAt(kTable, {45.0F, 15.0F}); }), 2U) << "furniture has one version, wherever it stands";
		const Placed seedling = placed(kSapling, {25.0F, 15.0F});
		EXPECT_GE(readsAfter([&] { plant(seedling); }), 1U);
		EXPECT_GE(
			readsAfter([&] {
				changeChunk(seedling.chunk, [&seedling](assets::SpatialIndex& index) {
					ASSERT_TRUE(index.remove(seedling.thing.offset, kSapling));
					assets::PlacedEntity grown = seedling.thing;
					grown.traits.ageClass = 1;
					index.insert(grown);
				});
			}),
			1U
		);

		assets::AsyncChunkPlacementResult away{};
		away.coord = seedling.chunk;
		EXPECT_GE(readsAfter([&] { away.spatialIndex = executor.unloadChunk(away.coord); }), 1U);
		EXPECT_FALSE(kept.groundTaken(field.entity)[0].known);
		EXPECT_GE(readsAfter([&] { executor.storeChunkResult(std::move(away)); }), 1U);
		EXPECT_TRUE(kept.groundTaken(field.entity)[0].known);

		const std::uint64_t held = executor.getChunkIndex(seedling.chunk)->membershipVersion();
		EXPECT_EQ(readsAfter([&] { makeGroundAgain(); }), 2U);
		EXPECT_FALSE(kept.groundTaken(field.entity)[0].known);
		EXPECT_EQ(readsAfter([&] { markGroundPlaced(); }), 2U);
		EXPECT_TRUE(kept.groundTaken(field.entity)[0].known);
		EXPECT_EQ(executor.getChunkIndex(seedling.chunk)->membershipVersion(), held) << "the index was to stay as it was";

		EntityID spot = kInvalidEntity;
		EXPECT_EQ(readsAfter([&] { spot = standAt(kFlatSpot, {45.0F, 10.0F}); }), 2U);
		const std::size_t taken = kept.groundTaken(field.entity)[1].taken.size();
		EXPECT_EQ(readsAfter([&] { world->destroyEntity(spot); }), 2U);
		EXPECT_EQ(kept.groundTaken(field.entity)[1].taken.size(), taken - 1);
		EXPECT_EQ(readsAfter([&] { kept.setPlacementData(&executor, &land.keeper()); }), 2U) << "other ground, for all it knows";
		EXPECT_EQ(readsAfter([] {}), 0U);
	}

	// Without it one tree felled anywhere in a chunk has every tile of every field there read through, or one felled on a tile stays.
	TEST_F(KeptClearingTest, WhatIsRemovedFarFromATileHasItReadNoMore) {
		const Placed on = placed(kTree, {20.0F, 5.0F});
		const Placed beside = placed(kTree, {22.0F, 5.0F});
		const Placed grass = placed(kGrass, {21.0F, 5.0F});
		const Placed far = placed(kTree, {32.0F, -25.0F});
		const Placed alsoFar = placed(kRock, {30.0F, -25.0F});
		placeAroundTheSite({on, beside, grass, far, alsoFar, placed(kTree, {45.0F, 5.0F})}, {32.0F, 0.0F}, 45.0F);
		readsAfter([] {});
		EXPECT_EQ(readsAfter([&] { ASSERT_TRUE(fell(far)); }), 0U);
		EXPECT_EQ(readsAfter([&] { ASSERT_TRUE(fell(grass)); }), 0U);
		EXPECT_GE(readsAfter([&] { ASSERT_TRUE(fell(on)); }), 1U);
		EXPECT_EQ(fieldMark(field.entity, {20.0F, 5.0F}), nullptr);
		const auto farOneLast = [&] {
			ASSERT_TRUE(fell(beside));
			ASSERT_TRUE(fell(alsoFar));
		};
		EXPECT_GE(readsAfter(farOneLast), 1U);
		const auto toNoRemovalsVersion = [&] {
			plant(beside);
			ASSERT_TRUE(fell(beside));
			plant(far);
		};
		EXPECT_GE(readsAfter(toNoRemovalsVersion), 1U);
		EXPECT_EQ(readsAfter([&] { ASSERT_TRUE(fell(far)); }), 0U);

		kept.drop(*world, field.entity);
		ASSERT_TRUE(fell(placed(kTree, {45.0F, 5.0F})));
		letSystemsSee();
		EXPECT_EQ(executor.removalsHeld(), 0U) << "held for a field that is gone";

		// A body off a tile's corner counts there by its box in the field's frame, whose axes run east and south everywhere. Here
		// one of the planet's runs between them, so along that one it stands farther from the tile than any body reaches.
		assets::AssetDefinition wide = *assets::AssetRegistry::Get().getDefinition(kTree);
		wide.defName = "Flora_ClearTestWide";
		wide.placement.scale.min = 1.0F;
		wide.placement.scale.max = 1.0F;
		wide.setCollisionAllClasses({.type = assets::CollisionShapeType::Rect, .halfExtentsMeters = {1.0F, 1.0F}});
		const std::string kind = wide.defName;
		assets::AssetRegistry::Get().registerTestDefinition(std::move(wide));
		const world::WorldPoint middle = world::test::pointAt({"WhereAnAxisRunsBetween", 60.0, 49.1});
		const world::Frame		frame = world::Frame::at(middle);
		outline = frame.ring({{-20'000, -20'000}, {20'000, -20'000}, {20'000, 20'000}, {-20'000, 20'000}});
		std::vector<Placed> corners;
		for (const geometry::Vec2i64& off : {geometry::Vec2i64{-1400, -1400}, {1400, -1400}, {1400, 1400}, {-1400, 1400}}) {
			const world::WorldPoint at = frame.point(off);
			corners.push_back(
				{.chunk = at.chunk(),
				 .thing = {.defName = kind, .offset = assets::ChunkOffset::of(at), .rotation = std::numbers::pi_v<float> / 4.0F}}
			);
		}
		placeAround(middle, corners, 45.0F);
		readsAfter([] {});
		const auto tiles = kept.groundTaken(field.entity);
		ASSERT_EQ(tiles.size(), 4U);
		for (const TileGround& tile : tiles) {
			EXPECT_EQ(tile.taken.size(), 4U) << "each was to count on all four tiles";
		}
		for (const Placed& corner : corners) {
			EXPECT_GE(readsAfter([&] { ASSERT_TRUE(fell(corner)); }), 1U);
		}
		for (const TileGround& tile : kept.groundTaken(field.entity)) {
			EXPECT_TRUE(tile.taken.empty());
		}
	}

	// Without it some change nobody thought of leaves a tile as it was for good: a plant standing in the field, or ground never opened.
	TEST_F(KeptClearingTest, WhateverChangesAFieldIsClearedAsOneBegunAnew) {
		std::vector<Placed> standing;
		for (int index = 0; index < 20; ++index) {
			standing.push_back(placed(index % 2 == 0 ? kTree : kGrass, {12.5F + 2.0F * static_cast<float>(index), -25.0F}));
			standing.push_back(placed(index % 4 == 0 ? kBush : kSapling, {12.5F + 2.0F * static_cast<float>(index), 7.0F}));
		}
		placeAroundTheSite(standing, {32.0F, 0.0F}, 45.0F);
		std::vector<EntityID>					 plants;
		std::vector<EntityID>					 piles;
		std::vector<EntityID>					 crates;
		std::vector<EntityID>					 tables;
		std::vector<EntityID>					 containers;
		bool									 isToBePlaced = false;
		std::optional<world::ChunkCoordinate>	 away;
		assets::AsyncChunkPlacementResult		 unloaded{};
		std::array<world::PointRing, 2>			 outlines{outline, construction::test::points({{14'000, 1000}, {50'000, 1000}, {50'000, 19'000}, {20'000, 19'000}})};
		std::mt19937							 draws(1970); // NOLINT(cert-msc51-cpp): the same changes in every run
		const auto								 pick = [&draws](std::size_t count) { return static_cast<std::size_t>(draws()) % count; };
		const auto								 meters = [&pick](float low, float high) { return low + (high - low) * static_cast<float>(pick(1001)) / 1000.0F; };
		// Every third one leans over an edge of the field, or over the line between its tiles.
		const auto somewhere = [&] {
			constexpr std::array<float, 4> kLines{12.0F, 32.0F, 52.0F, 34.0F};
			const bool					   isAtALine = pick(3) == 0;
			const float					   line = kLines[pick(kLines.size())];
			const float					   x = isAtALine ? line + meters(-0.25F, 0.25F) : meters(11.0F, 53.0F);
			return glm::vec2{x, meters(-1.0F, 21.0F)};
		};
		const auto takeOne = [&pick](auto& from) {
			const auto one = from.begin() + static_cast<std::ptrdiff_t>(pick(from.size()));
			const auto taken = *one;
			from.erase(one);
			return taken;
		};
		const auto isThere = [&away](const Placed& thing) { return away != thing.chunk; };
		const auto otherAge = [](std::uint8_t ageClass) { return static_cast<std::uint8_t>(ageClass == 0 ? 1 : 0); };
		const auto destroyOne = [&](std::vector<EntityID>& from) {
			if (!from.empty()) {
				world->destroyEntity(takeOne(from));
			}
		};
		const auto cutOne = [&]() -> std::optional<glm::vec2> {
			if (standing.size() < 10) {
				return std::nullopt;
			}
			const Placed thing = takeOne(standing);
			if (!isThere(thing) || !fell(thing)) {
				standing.push_back(thing);
				return std::nullopt;
			}
			return world::offset(kLanding, thing.thing.point(thing.chunk));
		};
		const auto putCrate = [&](glm::vec2 at) {
			const EntityID crate = standAt(kShelf, at);
			world->addComponent<Packaged>(crate, Packaged{});
			return crate;
		};
		struct Change {
			const char*			  name;
			std::function<void()> make;
		};
		const std::vector<Change> changes{
			{"things come up",
			 [&] {
				 constexpr std::array<const char*, 6> kKinds{kTree, kBush, kSapling, kRock, kGrass, "Pebble"};
				 for (int index = 0; index < 4; ++index) {
					 const char* const kind = kKinds[pick(kKinds.size())];
					 const glm::vec2   at = somewhere();
					 const Placed	   made = placed(kind, at, meters(0.0F, 3.0F));
					 if (isThere(made)) {
						 plant(made);
						 standing.push_back(made);
					 }
				 }
			 }},
			{"a thing is removed", [&] { (void)cutOne(); }},
			{"two are removed",
			 [&] {
				 (void)cutOne();
				 (void)cutOne();
			 }},
			{"a tree is cut to a pile",
			 [&] {
				 if (const std::optional<glm::vec2> at = cutOne()) {
					 piles.push_back(pileAt(*at, "Pebble"));
				 }
			 }},
			{"a plant is cut and stands on, its goods beside it",
			 [&] {
				 const Placed&	 thing = standing[pick(standing.size())];
				 const glm::vec2 at = world::offset(kLanding, thing.thing.point(thing.chunk));
				 marks->harvested(placeKey(kLanding + at, assets::AssetRegistry::Get().getDefNameId(thing.thing.defName)), false);
				 piles.push_back(pileAt(at, "Pebble"));
			 }},
			{"a placed plant grows",
			 [&] {
				 Placed& thing = standing[pick(standing.size())];
				 if (isThere(thing)) {
					 changeChunk(thing.chunk, [&](assets::SpatialIndex& index) {
						 EXPECT_TRUE(index.remove(thing.thing.offset, thing.thing.defName));
						 thing.thing.traits.ageClass = otherAge(thing.thing.traits.ageClass);
						 index.insert(thing.thing);
					 });
				 }
			 }},
			{"a plant is put down",
			 [&] {
				 const char* const kind = pick(2) == 0 ? kTree : kSapling;
				 plants.push_back(standAt(kind, somewhere()));
			 }},
			{"a plant that was put down grows, smaller or larger",
			 [&] {
				 if (!plants.empty()) {
					 auto& appearance = *world->getComponent<Appearance>(plants[pick(plants.size())]);
					 appearance.traits.ageClass = otherAge(appearance.traits.ageClass);
					 appearance.scale = meters(0.4F, 1.0F);
				 }
			 }},
			{"a plant that was put down goes", [&] { destroyOne(plants); }},
			{"goods are dropped", [&] { piles.push_back(pileAt(somewhere(), "Pebble")); }},
			{"goods are taken", [&] { destroyOne(piles); }},
			{"goods lie elsewhere",
			 [&] {
				 if (!piles.empty()) {
					 ecs::setPosition(*world, piles[pick(piles.size())], kLanding + somewhere());
				 }
			 }},
			{"a crate is set down", [&] { crates.push_back(putCrate(somewhere())); }},
			{"a crate is lifted, or set down where it was",
			 [&] {
				 if (!crates.empty()) {
					 auto& packaged = *world->getComponent<Packaged>(crates[pick(crates.size())]);
					 packaged.beingCarried = !packaged.beingCarried;
				 }
			 }},
			{"a crate goes", [&] { destroyOne(crates); }},
			{"a table is installed", [&] { tables.push_back(standAt(kTable, somewhere())); }},
			{"a flat thing of parts is installed", [&] { tables.push_back(standAt(kFlatSpot, somewhere())); }},
			{"the ground is made again",
			 [&] {
				 makeGroundAgain();
				 isToBePlaced = true;
			 }},
			{"a table is turned",
			 [&] {
				 if (!tables.empty()) {
					 world->getComponent<Rotation>(tables[pick(tables.size())])->radians = meters(0.0F, 3.0F);
				 }
			 }},
			{"a table goes", [&] { destroyOne(tables); }},
			{"storage is built", [&] { containers.push_back(storageAt({30.0F, -5.0F})); }},
			{"storage goes", [&] { destroyOne(containers); }},
			{"a mark is lost",
			 [&] {
				 if (!marks->registry().empty()) {
					 const auto		  nth = static_cast<std::ptrdiff_t>(pick(marks->registry().size()));
					 const MarkTarget target = std::next(marks->registry().all().begin(), nth)->first;
					 marks->registry().settle(target);
				 }
			 }},
			{"the player marks a thing, or takes his marks off",
			 [&] {
				 if (marks->registry().unmarkAll() == 0) {
					 const Placed& thing = standing[pick(standing.size())];
					 marks->registry().mark(
						 ecs::testing::shippedEntries().findMark("harvest"),
						 assets::AssetRegistry::Get().getDefNameId(thing.thing.defName),
						 thing.thing.point(thing.chunk),
						 0.0
					 );
				 }
			 }},
			{"a chunk is unloaded, or loaded again",
			 [&] {
				 if (away.has_value()) {
					 executor.storeChunkResult(std::move(unloaded));
					 away.reset();
				 } else {
					 away = (kLanding + somewhere()).chunk();
					 unloaded = {};
					 unloaded.coord = *away;
					 unloaded.spatialIndex = executor.unloadChunk(*away);
				 }
			 }},
			{"the field is drawn anew",
			 [&] {
				 std::swap(outlines[0], outlines[1]);
				 outline = outlines[0];
			 }},
		};

		std::uint64_t looks = 0;
		for (int step = 0; step < 400 && !HasFailure(); ++step) {
			const Change& change = changes[pick(changes.size())];
			SCOPED_TRACE(std::to_string(step) + ": " + change.name);
			const auto make = [&] {
				change.make();
				letSystemsSee();
			};
			// Half of them come between two tiles of a round.
			const bool isMidway = pick(2) == 0;
			round(kept, field, isMidway ? std::function<void()>(make) : nullptr);
			if (!isMidway) {
				make();
			}
			round(kept, field);
			looks += 3 * kept.groundTaken(field.entity).size();
			expectAsAnew();
			if (std::exchange(isToBePlaced, false)) {
				readsAfter([&] { markGroundPlaced(); });
			}
		}
		EXPECT_LT(kept.placedReads(), looks / 2) << "nothing was kept";
	}

	// Without it a mark that went while its thing stands is never made again, since nothing on its tile changed.
	TEST_F(KeptClearingTest, AMarkThatWentIsMadeAgainWhereNothingElseChanged) {
		const glm::vec2 tree{20.0F, 5.0F};
		placeAroundTheSite({placed(kTree, tree)}, {32.0F, 10.0F});
		readsAfter([] {});
		readsAfter([] {});
		ASSERT_NE(fieldMark(field.entity, tree), nullptr);
		EXPECT_EQ(readsAfter([&] { ASSERT_TRUE(marks->registry().settle(keyOf(tree))); }), 0U);
		EXPECT_NE(fieldMark(field.entity, tree), nullptr);
		marks->registry().dropRegion(field.entity);
		ASSERT_EQ(fieldMark(field.entity, tree), nullptr);
		readsAfter([] {});
		EXPECT_NE(fieldMark(field.entity, tree), nullptr);

		const Follower other = follower();
		GoalTaskRegistry::Get().removeGoalWithChildren(std::exchange(field.root, other.root));
		readsAfter([] {});
		ASSERT_NE(fieldMark(field.entity, tree), nullptr);
		const GoalTask* goal = GoalTaskRegistry::Get().getGoal(fieldMark(field.entity, tree)->goalId);
		ASSERT_NE(goal, nullptr);
		EXPECT_EQ(goal->parentGoalId, std::optional(other.root));
	}

	// Without it a field given another outline halfway is read on from the middle, with marks outside it.
	TEST_F(FieldClearingTest, AnotherOutlineBeginsAFieldsRoundAgain) {
		const glm::vec2 first{14.0F, 5.0F};
		const glm::vec2 second{40.0F, 5.0F};
		plantTrees({first, second});
		RegionClearing clearing;
		clearing.setConstructionWorld(&topology);
		clearing.setPlacementData(&executor, &land.keeper());
		const EntityID owner = world->createEntity();
		GoalTask	   goal;
		goal.type = GoalType::Field;
		goal.owner = GoalOwner::ConstructionGoalSystem;
		goal.destinationEntity = owner;
		goal.destinationPosition = kLanding;
		const uint64_t root = GoalTaskRegistry::Get().createGoal(std::move(goal));
		const auto	   outline = [](std::int64_t west) {
			return construction::test::landingFrame().ring({{west, 0}, {west + 30'000, 0}, {west + 30'000, 10'000}, {west, 10'000}});
		};
		clearing.beginFieldRound(*world);
		EXPECT_FALSE(clearing.followField(*world, owner, outline(12'000), root));
		ASSERT_NE(fieldMark(owner, first), nullptr);
		EXPECT_FALSE(clearing.followField(*world, owner, outline(20'000), root)) << "its first tile again";
		EXPECT_EQ(fieldMark(owner, first), nullptr);
		EXPECT_FALSE(clearing.leftOn(owner).isKnown);
		EXPECT_TRUE(clearing.followField(*world, owner, outline(20'000), root));
		EXPECT_NE(fieldMark(owner, second), nullptr);
		ASSERT_EQ(clearing.leftOn(owner).standing.size(), 1U);
		EXPECT_EQ(clearing.leftOn(owner).standing.front().count, 1U);
	}

	// Without it a site drawn after a tile was read, and before the poll, takes the spot of a stone there for good.
	TEST_F(FieldClearingTest, ASiteDrawnOverASpotBetweenTwoRoundsMovesIt) {
		const glm::vec2 stone{23.0F, 5.0F};
		placeAroundTheSite({placed("Pebble", stone)});
		const EntityID field = drawField();
		step(kPoll + 1);
		ASSERT_NE(fieldMark(field, stone, "Pebble"), nullptr);
		const std::optional<world::WorldPoint> before = fieldMark(field, stone, "Pebble")->setDownAt;
		ASSERT_TRUE(before.has_value());
		const auto over =
			topology.commitFoundation(construction::test::landingFrame(), {{24'000, 0}, {34'000, 0}, {34'000, 10'000}, {24'000, 10'000}}, "wood");
		ASSERT_TRUE(over.ok());
		const FootprintBounds covered{topology.get(over.id)->ring};
		ASSERT_TRUE(covered.contains(*before));
		step(kPoll);
		const std::optional<world::WorldPoint> after = fieldMark(field, stone, "Pebble")->setDownAt;
		ASSERT_TRUE(after.has_value());
		EXPECT_FALSE(covered.contains(*after));
		const std::uint64_t searches = construction->setDownSearches();
		step(kPoll);
		EXPECT_EQ(construction->setDownSearches(), searches) << "looked for again with nothing changed";
	}

	// Without it a replay, which has no pointer to draw with, gives the marks other goals than the game it repeats.
	TEST(FieldRoundTest, TheSameWorldMakesTheSameGoalsWhateverThePlayerLooksAt) {
		const std::map<PlaceKey, uint64_t> goals = FieldRun().goalsMade(false);
		EXPECT_EQ(goals.size(), 33U);
		EXPECT_EQ(FieldRun().goalsMade(true), goals);
	}

	// Without it somebody asleep on a field has their pack carried off.
	TEST_F(FieldClearingTest, GearLaidByForASleeperIsLeft) {
		placeBareChunk({4.0F, 4.0F});
		const EntityID	field = drawField();
		const glm::vec2 lying{18.0F, 5.0F};
		const EntityID	item = packAt(lying);
		const EntityID	sleeper = world->createEntity();
		ClothesChange	change;
		change.steps.push_back({.kind = ClothesStep::Kind::PutOn, .item = item, .putOnFor = {}, .laidBy = true});
		world->addComponent<ClothesChange>(sleeper, std::move(change));
		poll();
		EXPECT_EQ(fieldMark(field, lying, "Pack"), nullptr);
		EXPECT_EQ(construction->leftOn(field).loose, 1U);

		world->removeComponent<ClothesChange>(sleeper);
		poll();
		EXPECT_NE(fieldMark(field, lying, "Pack"), nullptr) << "left behind";
	}

} // namespace ecs::test
