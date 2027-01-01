// Colonists choosing their clothes (docs/technical/outfits.md, When they choose) through the shipped chains, conditions,
// and weights: what makes them look, what they go for, and that they leave it be otherwise.

#include "Dressing.test.h"

#include "../ColonyClothing.h"
#include "../FieldSeed.test.h"
#include "../WorkPriorities.h"
#include "../components/ChosenClothes.h"
#include "../components/Owner.h"
#include "../components/PlayerControlled.h"
#include "PlacedItemSystem.h"
#include "StripSystem.h"

#include <outfits/ChooseClothes.h>
#include <outfits/ClothingConditions.h>
#include <outfits/ColonyOutfits.h>
#include <outfits/OutfitWeights.h>

#include <assets/figure/GarmentTypes.h>
#include <construction/ConstructionPoints.test.h>
#include <fields/FieldStore.h>
#include <fields/FieldTestSupport.h>
#include <fields/WorkedGround.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <map>
#include <optional>
#include <random>
#include <set>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace ecs::test {

	namespace {

		using assets::ClothingSlot;
		using Reason = ChosenClothes::Reason;

		class ChoosingClothesTest : public DressingTest {
		  protected:
			void SetUp() override {
				DressingTest::SetUp();
				registerGarment("Underclothes", {ClothingSlot::Underwear});
				registerGarment("Shoes", {ClothingSlot::Footwear});
				registerGarment("GuardShirt", {ClothingSlot::Tops});
				registerGarment("Gloves", {ClothingSlot::Hands});
				registerGarment("Nightshirt", {ClothingSlot::Tops, ClothingSlot::Bottoms}).everyday = false;
				registerBed();

				const std::vector<std::string> noEffects;
				auto						   loaded =
					outfits::loadClothingConditions(testing::repoConfig() / "outfits" / "conditions", testing::shippedVocabulary(), noEffects);
				ASSERT_TRUE(loaded.errors.empty()) << ::testing::PrintToString(loaded.errors);
				definitions = std::move(loaded.conditions);
				const outfits::OutfitWeightsLoad weighed = outfits::loadOutfitWeights(testing::repoConfig() / "outfits" / "weights.xml");
				ASSERT_TRUE(weighed.errors.empty()) << ::testing::PrintToString(weighed.errors);
				weights = weighed.weights;
				setUpColonyOutfits(*world, definitions);
				ai->setClothesRules(testing::shippedVocabulary(), weights);
				world->getSystem<TimeSystem>().setSpeed(GameSpeed::VeryFast);
			}

			/// In underclothes, a shirt, trousers, and shoes.
			std::map<std::string, EntityID> dress(EntityID colonist) {
				std::map<std::string, EntityID> on;
				for (const char* garment : {"Underclothes", "Shirt", "Trousers", "Shoes"}) {
					on[garment] = wearing(colonist, garment);
				}
				return on;
			}

			outfits::ColonyOutfits& colony() { return *colonyOutfits(*world); }

			static outfits::TypeTicks ticking(ClothingSlot slot, const std::string& garment) {
				outfits::TypeTicks ticks;
				ticks.set({.branches = {}, .garment = garment}, true, assets::garmentTypes(assets::AssetRegistry::Get(), slot));
				return ticks;
			}

			outfits::OutfitId outfitOf(const std::string& name, std::initializer_list<std::pair<ClothingSlot, const char*>> garments) {
				const outfits::OutfitId outfit = colony().createOutfit(name);
				for (const auto& [slot, garment] : garments) {
					colony().setSlot(outfit, slot, ticking(slot, garment));
				}
				return outfit;
			}

			outfits::ConditionId when(const std::string& definition, outfits::OutfitId outfit, const std::string& work = {}) {
				outfits::TriggeringCondition condition;
				condition.definition = definition;
				condition.work = work;
				condition.outfits = {outfit};
				return colony().addCondition(std::move(condition));
			}

			/// A tree is three game hours' work.
			void realTreeToChop(EntityID colonist, glm::vec2 position) {
				registerTree();
				treeToChop(colonist, position);
			}
			/// One nobody marked, for what a storage container is short of.
			void realTree(EntityID colonist, glm::vec2 position) {
				registerTree();
				remember(colonist, position, "Tree", assets::CapabilityType::Harvestable);
			}
			static void registerTree() {
				if (assets::AssetRegistry::Get().getDefinition("Tree") == nullptr) {
					assets::AssetDefinition tree;
					tree.defName = "Tree";
					tree.capabilities.harvestable = assets::HarvestableCapability{};
					tree.capabilities.harvestable->orderKind = "chop";
					tree.capabilities.harvestable->yieldDefName = "Stone";
					tree.capabilities.harvestable->amountMin = tree.capabilities.harvestable->amountMax = 1;
					tree.capabilities.harvestable->durability = 1800.0F;
					assets::AssetRegistry::Get().registerTestDefinition(std::move(tree));
				}
			}

			[[nodiscard]] const ChosenClothes& chosen(EntityID colonist) { return *world->getComponent<ChosenClothes>(colonist); }
			[[nodiscard]] bool				   hasOn(EntityID colonist, EntityID item) {
				const std::vector<EntityID> on = wornItems(inventoryOf(colonist));
				return std::ranges::find(on, item) != on.end();
			}
			[[nodiscard]] bool atWork(EntityID colonist) {
				const Task& task = *world->getComponent<Task>(colonist);
				return task.chain.active() && task.chain.entryKind == ChainEntryKind::Work;
			}
			[[nodiscard]] const outfits::SlotAnswer& answer(EntityID colonist, ClothingSlot slot) {
				return (*slotAnswersOf(*world, colonist))[static_cast<size_t>(slot)];
			}
			/// Why `colonist` isn't wearing what was asked for in `slot`, as the player reads it now; "" with no reason to read.
			[[nodiscard]] std::string whyNot(EntityID colonist, ClothingSlot slot, const std::string& asked) {
				const std::optional<outfits::NotWorn> notWorn = answer(colonist, slot).notWorn;
				return notWorn.has_value() ? outfits::describe(*notWorn, asked, "Ben") : std::string{};
			}

			/// A storage container that takes stone, short of `wanted` of it.
			EntityID stoneStore(glm::vec2 position, uint32_t wanted) {
				const EntityID box = world->createEntity();
				setPosition(*world, box, kLanding + position);
				world->addComponent<Appearance>(box, Appearance{"Wardrobe"});
				world->addComponent<Inventory>(box, Inventory::createForStorage());
				StorageConfiguration config;
				config.setRule(StorageRule{.defName = "Stone", .category = assets::ItemCategory::RawMaterial, .minAmount = wanted});
				world->addComponent<StorageConfiguration>(box, std::move(config));
				remember(ada, position, "Wardrobe", assets::CapabilityType::Storage);
				return box;
			}

			/// How often `colonist` chose what to wear in `frames` more.
			int looksIn(EntityID colonist, int frames) {
				int	   looks = 0;
				double last = world->hasComponent<ChosenClothes>(colonist) ? chosen(colonist).chosenAt : 0.0;
				runUntil([&] {
					if (world->hasComponent<ChosenClothes>(colonist) && chosen(colonist).chosenAt != last) {
						last = chosen(colonist).chosenAt;
						++looks;
					}
					return false;
				}, frames);
				return looks;
			}
			[[nodiscard]] int framesOfHours(double hours) {
				const auto& time = world->getSystem<TimeSystem>();
				const double before = time.simulationSeconds();
				runFrames(1);
				return static_cast<int>(hours * 3600.0 / (time.simulationSeconds() - before)) + 1;
			}

			/// Those of `settlers` cutting a tree 64 m off with two more there that none of them is at.
			std::vector<EntityID> atTheClump(const std::vector<EntityID>& settlers) {
				std::size_t standing = 0;
				const auto	kind = testing::shippedEntries().findMark("chop");
				GoalTaskRegistry::Get().forEachMarkedPlaceNearestFirst(
					kind, kLanding + glm::vec2{64.0F, 7.0F}, [](MarkedPlaceGroup) { return true; },
					[&](const GoalTask&, float meters) {
						standing += meters < 10.0F ? 1U : 0U;
						return meters < 10.0F;
					}
				);
				std::vector<EntityID> felling;
				for (const EntityID settler : settlers) {
					const bool there = world::distanceMeters(world->getComponent<Location>(settler)->point, kLanding + glm::vec2{64.0F, 7.0F}) < 10.0;
					if (standing >= settlers.size() + 2 && there && isRunning(settler, "cut_marked")) {
						felling.push_back(settler);
					}
				}
				return felling;
			}

			outfits::ClothingConditions definitions;
			outfits::OutfitWeights		weights;
		};

		// ===== Nothing set up =====

		TEST_F(ChoosingClothesTest, WithNothingSetUpSomebodyDressedLooksOnceAndDoesNothing) {
			const auto on = dress(ada);
			const EntityID other = lying("GuardShirt", {2.0F, 0.0F});
			remember(ada, {2.0F, 0.0F}, "GuardShirt", assets::CapabilityType::Carryable);
			const std::vector<EntityID> before = wornItems(inventoryOf(ada));
			runFrames(2000);
			EXPECT_EQ(wornItems(inventoryOf(ada)), before);
			EXPECT_FALSE(world->hasComponent<ClothesChange>(ada));
			EXPECT_EQ(chosen(ada).reason, Reason::None) << "the rule was never asked";
			EXPECT_EQ(ownerOf(*world, other), kInvalidEntity);
		}

		TEST_F(ChoosingClothesTest, SomebodyBarefootTakesTheNearestShoesNobodyOwns) {
			const EntityID far = lying("Shoes", {40.0F, 0.0F});
			const EntityID near = lying("Shoes", {5.0F, 0.0F});
			const EntityID unseen = lying("Shoes", {3.0F, 0.0F});
			remember(ada, {40.0F, 0.0F}, "Shoes", assets::CapabilityType::Carryable);
			remember(ada, {5.0F, 0.0F}, "Shoes", assets::CapabilityType::Carryable);
			ASSERT_TRUE(runUntil([&] { return !inventoryOf(ada).worn.empty() && !isChanging(*world, ada); }));
			EXPECT_TRUE(hasOn(ada, near));
			EXPECT_EQ(ownerOf(*world, near), ada);
			EXPECT_EQ(ownerOf(*world, far), kInvalidEntity);
			EXPECT_EQ(ownerOf(*world, unseen), kInvalidEntity) << "the nearest, which they have never seen";
		}

		// Barefoot, she carries somebody's shoes to their wardrobe: they are none to put on, and she goes for a pair nobody owns.
		TEST_F(ChoosingClothesTest, ShoesSheHaulsForTheirOwnerAreNotHersToWear) {
			world->registerSystem<StorageGoalSystem>();
			const EntityID cyd = createColonist({300.0F, 0.0F});
			world->addComponent<PlayerControlled>(cyd, PlayerControlled{});
			const EntityID his = wardrobe({40.0F, 0.0F});
			setOwner(*world, his, cyd);
			const EntityID shoes = lying("Shoes", {5.0F, 0.0F});
			setOwner(*world, shoes, cyd);
			remember(ada, {5.0F, 0.0F}, "Shoes", assets::CapabilityType::Carryable);
			ASSERT_TRUE(runUntil([&] { return holdsItem(inventoryOf(ada), shoes); }));
			const EntityID shared = lying("Shoes", {0.0F, 5.0F});
			remember(ada, {0.0F, 5.0F}, "Shoes", assets::CapabilityType::Carryable);
			const double carriedSince = world->getSystem<TimeSystem>().simulationSeconds();
			while (world->getSystem<TimeSystem>().simulationSeconds() < carriedSince + 2.0 * kSimulationSecondsPerGameHour) {
				world->update(0.1F);
			}
			EXPECT_EQ(clothesStepFor(*world, ada, ClothesStep::Kind::PutOn, shoes), nullptr);
			EXPECT_NE(clothesStepFor(*world, ada, ClothesStep::Kind::PutOn, shared), nullptr);
			ASSERT_TRUE(runUntil([&] { return hasOn(ada, shared); }));
			EXPECT_EQ(ownerOf(*world, shoes), cyd);
		}

		// Called away as she hauls a shirt of her own, she sets it down, unless it is one she is about to put on.
		TEST_F(ChoosingClothesTest, OfHerOwnThatSheHaulsOnlyWhatSheIsToPutOnStaysWithHer) {
			for (const bool toPutOn : {false, true}) {
				SCOPED_TRACE(toPutOn);
				TearDown();
				SetUp();
				world->registerSystem<StorageGoalSystem>();
				dress(ada);
				wardrobe({40.0F, 0.0F});
				const EntityID shirt = lying("GuardShirt", {5.0F, 0.0F});
				setOwner(*world, shirt, ada);
				remember(ada, {5.0F, 0.0F}, "GuardShirt", assets::CapabilityType::Carryable);
				ASSERT_TRUE(runUntil([&] { return holdsItem(inventoryOf(ada), shirt); }));
				ASSERT_EQ(world->getComponent<Task>(ada)->chain.goal.uniqueItem, shirt);
				if (toPutOn) {
					tellAda({on(shirt)});
				}
				world->getComponent<Task>(ada)->clear();
				runFrames(1);
				EXPECT_EQ(holdsItem(inventoryOf(ada), shirt), toPutOn);
				if (toPutOn) {
					EXPECT_TRUE(runUntil([&] { return hasOn(ada, shirt); }));
				} else {
					EXPECT_EQ(whereIs(shirt).place, ItemPlace::Pile);
				}
			}
		}

		/// Her own shoes on their way to a wardrobe in Ben's hands, or about to be, and a shared pair lying nearer her.
		class ShoesOnTheirWayTest : public ChoosingClothesTest {
		  protected:
			void SetUp() override {
				ChoosingClothesTest::SetUp();
				world->registerSystem<StorageGoalSystem>();
				dress(ada);
				spend(*world, takeOff(*world, ada, wornItems(inventoryOf(ada)).back()));
				world->addComponent<PlayerControlled>(ada, PlayerControlled{});
				const auto& rows = testing::shippedEntries().workRows;
				setWorkPriority(*world, rows, ada, testing::shippedEntries().findWorkRow("hauling"), kWorkForbidden);
				ben = createColonist({10.0F, 0.0F});
				remember(ben, {20.0F, 0.0F}, "Wardrobe", assets::CapabilityType::Storage);
				box = wardrobe({20.0F, 0.0F});
				hers = lying("Shoes", {15.0F, 0.0F});
				setOwner(*world, hers, ada);
				remember(ben, {15.0F, 0.0F}, "Shoes", assets::CapabilityType::Carryable);
				shared = lying("Shoes", {0.0F, 5.0F});
				remember(ada, {0.0F, 5.0F}, "Shoes", assets::CapabilityType::Carryable);
			}

			[[nodiscard]] bool hauls(EntityID colonist) { return world->getComponent<Task>(colonist)->chain.goal.uniqueItem == hers; }

			/// Ben has them in his pack, and nobody walks from then on.
			[[nodiscard]] bool benLifts() {
				return runUntil([&] {
					const Action& action = *world->getComponent<Action>(ben);
					walking = walking || (action.isActive() && action.hasTakeSource() && action.takeSource().uniqueItem == hers);
					return holdsItem(inventoryOf(ben), hers);
				});
			}

			/// Until she has her own on, never having chosen the others.
			[[nodiscard]] bool waitsForHers() {
				bool otherChosen = false;
				const bool on = runUntil([&] {
					otherChosen = otherChosen || clothesStepFor(*world, ada, ClothesStep::Kind::PutOn, shared) != nullptr;
					return hasOn(ada, hers);
				}, 20000);
				EXPECT_FALSE(otherChosen);
				return on && !otherChosen;
			}

			EntityID ben = kInvalidEntity;
			EntityID box = kInvalidEntity;
			EntityID hers = kInvalidEntity;
			EntityID shared = kInvalidEntity;
		};

		TEST_F(ShoesOnTheirWayTest, SheWaitsForTheHaulerAndFetchesThemWhereTheyWerePut) {
			ASSERT_TRUE(benLifts());
			world->removeComponent<PlayerControlled>(ada);
			ASSERT_TRUE(runUntil([&] { return clothesStepFor(*world, ada, ClothesStep::Kind::PutOn, hers) != nullptr; }));
			runFrames(1000);
			EXPECT_NE(clothesStepFor(*world, ada, ClothesStep::Kind::PutOn, hers), nullptr) << "she still waits";
			EXPECT_TRUE(holdsItem(inventoryOf(ben), hers));
			walking = false;
			EXPECT_TRUE(waitsForHers());
		}

		// Told to put them on while he has them, she isn't refused.
		TEST_F(ShoesOnTheirWayTest, ToldToPutThemOnSheWaitsToo) {
			ASSERT_TRUE(benLifts());
			tellAda({on(hers)});
			world->removeComponent<PlayerControlled>(ada);
			runFrames(1000);
			walking = false;
			EXPECT_TRUE(waitsForHers());
		}

		// However his haul ends, her wait does too.
		TEST_F(ShoesOnTheirWayTest, HerWaitEndsWithTheHaul) {
			enum class End : std::uint8_t { Sleeps, TakenOver, Dies, BoxGone };
			for (const End end : {End::Sleeps, End::TakenOver, End::Dies, End::BoxGone}) {
				SCOPED_TRACE(static_cast<int>(end));
				TearDown();
				walking = false;
				SetUp();
				ASSERT_TRUE(benLifts());
				world->removeComponent<PlayerControlled>(ada);
				ASSERT_TRUE(runUntil([&] { return clothesStepFor(*world, ada, ClothesStep::Kind::PutOn, hers) != nullptr; }));
				switch (end) {
					case End::Sleeps: setNeed(ben, "energy", 0.0F); break;
					case End::TakenOver:
						world->getComponent<Task>(ben)->clear();
						world->addComponent<PlayerControlled>(ben, PlayerControlled{});
						break;
					case End::Dies: {
						Goods left = takeItem(inventoryOf(ben), hers);
						world->destroyEntity(ben);
						land(std::move(left), kLanding + glm::vec2{15.0F, 0.0F});
						break;
					}
					case End::BoxGone: world->destroyEntity(box); break;
				}
				walking = false;
				EXPECT_TRUE(waitsForHers());
			}
		}

		// He has yet to pick them up: he lets them be, whether she is told to wear them or thinks of it herself.
		TEST_F(ShoesOnTheirWayTest, AHaulerWhoHasYetToLiftThemGivesWay) {
			walking = true;
			ASSERT_TRUE(runUntil([&] { return hauls(ben); }));
			runFrames(10);
			ASSERT_FALSE(holdsItem(inventoryOf(ben), hers));
			world->removeComponent<PlayerControlled>(ada);
			ASSERT_TRUE(runUntil([&] { return clothesStepFor(*world, ada, ClothesStep::Kind::PutOn, hers) != nullptr; }));
			runFrames(2);
			EXPECT_FALSE(hauls(ben));
			walking = false;
			EXPECT_TRUE(waitsForHers());
			EXPECT_FALSE(hauls(ben));
		}

		/// Those shoes where a way to them, or to the wardrobe, can be known to fail for her.
		class ShoesOutOfHerReachTest : public ShoesOnTheirWayTest {
		  protected:
			void SetUp() override {
				ShoesOnTheirWayTest::SetUp();
				meshGround();
			}

			/// Until `done`, she having no way to the shoes where they lie, nor to the wardrobe.
			template <typename Done> [[nodiscard]] bool runWithNoWay(Done done, int mostFrames = 4000) {
				return runUntil(
					[&] {
						noWayTo(ada, "Shoes", {15.0F, 0.0F});
						noWayTo(ada, "Wardrobe", {20.0F, 0.0F});
						return done();
					},
					mostFrames
				);
			}

			[[nodiscard]] bool isAfter(EntityID shoes) { return clothesStepFor(*world, ada, ClothesStep::Kind::PutOn, shoes) != nullptr; }
		};

		// Ben is on his way to them, or has them: either way she could never get to them, so she lets them be and takes the others.
		TEST_F(ShoesOutOfHerReachTest, SheDoesNotWaitForWhatSheCouldNotGetTo) {
			for (const bool lifted : {false, true}) {
				SCOPED_TRACE(lifted);
				TearDown();
				walking = false;
				SetUp();
				if (lifted) {
					ASSERT_TRUE(benLifts());
				} else {
					walking = true;
					ASSERT_TRUE(runUntil([&] { return hauls(ben); }));
				}
				noWayTo(ada, "Shoes", {15.0F, 0.0F});
				noWayTo(ada, "Wardrobe", {20.0F, 0.0F});
				world->removeComponent<PlayerControlled>(ada);
				bool wanted = false;
				EXPECT_TRUE(runWithNoWay([&] {
					wanted = wanted || isAfter(hers);
					return isAfter(shared);
				}));
				EXPECT_FALSE(wanted);
				EXPECT_TRUE(hauls(ben));
				walking = false;
				EXPECT_TRUE(runWithNoWay([&] { return whereIs(hers).holder == box && hasOn(ada, shared); }));
				EXPECT_EQ(ownerOf(*world, hers), ada);
			}
		}

		// She waits for him, and the way to the wardrobe shuts: she waits no longer.
		TEST_F(ShoesOutOfHerReachTest, HerWaitEndsOnceSheCouldNotGetToThemWhereTheyGo) {
			ASSERT_TRUE(benLifts());
			world->removeComponent<PlayerControlled>(ada);
			ASSERT_TRUE(runUntil([&] { return isAfter(hers); }));
			runFrames(200);
			ASSERT_TRUE(isAfter(hers));
			ASSERT_TRUE(holdsItem(inventoryOf(ben), hers));
			EXPECT_TRUE(runWithNoWay([&] { return !isAfter(hers) && isAfter(shared); }));
			walking = false;
			EXPECT_TRUE(runWithNoWay([&] { return whereIs(hers).holder == box && hasOn(ada, shared); }));
		}

		// Nobody is moving them: she gives them up, and they are anybody's to haul again. Told to wear them, she goes for those
		// very ones once there is a way, though she has others on by then.
		TEST_F(ShoesOutOfHerReachTest, GivenUpOnTheyAreHauledAndWornOnceThereIsAWay) {
			colony().tellToWear(ada, {.item = hers, .slots = {ClothingSlot::Footwear}});
			world->removeComponent<PlayerControlled>(ada);
			EXPECT_TRUE(runWithNoWay([&] { return whereIs(hers).holder == box && hasOn(ada, shared); }));
			EXPECT_FALSE(isAfter(hers));
			EXPECT_EQ(ownerOf(*world, hers), ada);
			++world->getComponent<Memory>(ada)->beliefVersion;
			EXPECT_TRUE(runUntil([&] { return hasOn(ada, hers); }, framesOfHours(1.5)));
		}

		// ===== Work =====

		TEST_F(ChoosingClothesTest, ARunOfTreesBringsGlovesAndASingleTreeDoesNot) {
			dress(ada);
			const EntityID box = wardrobe({6.0F, 0.0F});
			const EntityID gloves = store(box, "Gloves");
			const outfits::ConditionId felling = when("activity", outfitOf("Felling", {{ClothingSlot::Hands, "Gloves"}}), "fell_trees");
			realTreeToChop(ada, {4.0F, 4.0F});
			ASSERT_TRUE(runUntil([&] { return inventoryOf(ada).hasItem("Stone") || !drops.empty(); }, 20000)) << "the tree was never felled";
			EXPECT_FALSE(hasOn(ada, gloves));
			EXPECT_EQ(ownerOf(*world, gloves), kInvalidEntity);

			for (float at : {4.0F, 6.0F, 8.0F}) {
				realTreeToChop(ada, {at, 8.0F});
			}
			bool workedBare = false;
			ASSERT_TRUE(runUntil([&] {
				workedBare = workedBare || (atWork(ada) && !hasOn(ada, gloves));
				return hasOn(ada, gloves) && atWork(ada);
			}));
			EXPECT_FALSE(workedBare);
			EXPECT_EQ(world->getComponent<UniqueItem>(gloves)->putOnFor.condition, felling);
			EXPECT_EQ(chosen(ada).reason, Reason::Activity);
			// On through the last tree, though that one alone is no stretch, and off once it is down.
			bool offEarly = false;
			ASSERT_TRUE(runUntil([&] {
				offEarly = offEarly || (atWork(ada) && isRunning(ada, "cut_marked") && !hasOn(ada, gloves));
				return !hasOn(ada, gloves) && !isChanging(*world, ada);
			}, 40000));
			EXPECT_FALSE(offEarly);
			EXPECT_EQ(ownerOf(*world, gloves), ada);
			EXPECT_EQ(whereIs(gloves).place, ItemPlace::Pack) << "for the next time";
		}

		// The trees are what a stretch is measured round, wherever they stand from her and wherever the wood goes.
		TEST_F(ChoosingClothesTest, ForTreesFarFromWhereSheStandsGlovesGoOnBeforeSheSetsOff) {
			dress(ada);
			const EntityID gloves = store(wardrobe({6.0F, 0.0F}), "Gloves");
			when("activity", outfitOf("Felling", {{ClothingSlot::Hands, "Gloves"}}), "fell_trees");
			for (const float away : {48.0F, 64.0F}) {
				SCOPED_TRACE(away);
				setPosition(*world, ada, kLanding);
				for (const float across : {0.0F, 4.0F, 8.0F}) {
					realTreeToChop(ada, {away, across});
				}
				ASSERT_TRUE(runUntil([&] { return isRunning(ada, "cut_marked"); }));
				EXPECT_TRUE(hasOn(ada, gloves));
				bool bare = false;
				ASSERT_TRUE(runUntil([&] {
					bare = bare || (isRunning(ada, "cut_marked") && !hasOn(ada, gloves));
					return !hasOn(ada, gloves) && !isChanging(*world, ada);
				}, 40000));
				EXPECT_FALSE(bare);
			}
		}

		TEST_F(ChoosingClothesTest, ADrinkPutDownForFellingGlovesGoOnFirst) {
			dress(ada);
			const EntityID gloves = store(wardrobe({6.0F, 0.0F}), "Gloves");
			when("activity", outfitOf("Felling", {{ClothingSlot::Hands, "Gloves"}}), "fell_trees");
			remember(ada, {30.0F, 0.0F}, "Pond", assets::CapabilityType::Drinkable);
			setNeed(ada, "thirst", 41.0F);
			walking = true;
			ASSERT_TRUE(runUntil([&] { return world->getComponent<Task>(ada)->chain.entryKind == ChainEntryKind::Need; }));
			for (const float across : {0.0F, 4.0F, 8.0F}) {
				realTreeToChop(ada, {8.0F, across});
			}
			walking = false;
			ASSERT_TRUE(runUntil([&] { return isRunning(ada, "cut_marked"); }));
			EXPECT_TRUE(hasOn(ada, gloves));
		}

		// The wood of each tree is wanted in store and still on her as she turns to the next: she is between two jobs all the same.
		TEST_F(ChoosingClothesTest, WithWoodToBringInSheStillLooksBetweenOneTreeAndTheNext) {
			world->registerSystem<StorageGoalSystem>();
			dress(ada);
			stoneStore({0.0F, 4.0F}, 20);
			const EntityID gloves = store(wardrobe({6.0F, 0.0F}), "Gloves");
			when("activity", outfitOf("Felling", {{ClothingSlot::Hands, "Gloves"}}), "fell_trees");
			realTreeToChop(ada, {58.0F, 0.0F});
			ASSERT_TRUE(runUntil([&] { return isRunning(ada, "cut_marked"); }));
			ASSERT_FALSE(hasOn(ada, gloves)) << "one tree is no stretch";
			for (const float across : {4.0F, 8.0F, 12.0F, 16.0F}) {
				realTreeToChop(ada, {58.0F, across});
			}
			ASSERT_TRUE(runUntil([&] { return hasOn(ada, gloves); }, 40000));
			EXPECT_GE(GoalTaskRegistry::Get().goalCount(GoalType::Marked), 4U) << "she went on felling without them";
		}

		// What a storage container is short of is cut where the trees are, not where it stands, and a tree counts once however
		// many containers want its wood. The western trees are nearer, so she fells those three first, and puts the gloves on
		// for the eastern ones once she has carried that wood in.
		TEST_F(ChoosingClothesTest, CuttingForStorageGoesByWhereTheTreesAreAndCountsEachOnce) {
			world->registerSystem<StorageGoalSystem>();
			dress(ada);
			const EntityID gloves = store(wardrobe({6.0F, 0.0F}), "Gloves");
			when("activity", outfitOf("Felling", {{ClothingSlot::Hands, "Gloves"}}), "fell_trees");
			stoneStore({0.0F, 4.0F}, 3);
			stoneStore({0.0F, 8.0F}, 3);
			realTree(ada, {70.0F, 0.0F});
			realTree(ada, {-60.0F, 0.0F});
			ASSERT_TRUE(runUntil([&] { return performs(ada, "harvest") || inventoryOf(ada).hasItem("Stone") || !drops.empty(); }, 20000));
			EXPECT_FALSE(hasOn(ada, gloves)) << "one tree at each end is no stretch";

			for (const float across : {4.0F, 8.0F}) {
				realTree(ada, {70.0F, across});
				realTree(ada, {-60.0F, across});
			}
			EXPECT_TRUE(runUntil([&] { return hasOn(ada, gloves); }, 40000));
		}

		// A category's minimum is one amount however many of its items could be cut for it: one unit short is one tree's work,
		// among six of two kinds.
		TEST_F(ChoosingClothesTest, ACategoryShortOfOneIsOneTreesWork) {
			world->registerSystem<StorageGoalSystem>();
			dress(ada);
			const EntityID gloves = store(wardrobe({6.0F, 0.0F}), "Gloves");
			when("activity", outfitOf("Felling", {{ClothingSlot::Hands, "Gloves"}}), "fell_trees");
			registerTree();
			assets::AssetDefinition item = *assets::AssetRegistry::Get().getDefinition("Stone");
			assets::AssetDefinition tree = *assets::AssetRegistry::Get().getDefinition("Tree");
			item.defName = "Resin";
			tree.defName = "Pine";
			tree.capabilities.harvestable->yieldDefName = "Resin";
			assets::AssetRegistry::Get().registerTestDefinition(std::move(item));
			assets::AssetRegistry::Get().registerTestDefinition(std::move(tree));
			const EntityID box = stoneStore({0.0F, 4.0F}, 0);
			auto&		   rules = *world->getComponent<StorageConfiguration>(box);
			const auto	   raw = assets::ItemCategory::RawMaterial;
			rules.takeCategory(raw);
			rules.setRule(StorageRule{.defName = "*", .category = raw, .minAmount = 1});
			for (const float across : {0.0F, 4.0F, 8.0F}) {
				remember(ada, {70.0F, across}, "Tree", assets::CapabilityType::Harvestable);
				remember(ada, {74.0F, across}, "Pine", assets::CapabilityType::Harvestable);
			}
			ASSERT_TRUE(runUntil([&] { return performs(ada, "harvest"); }, 20000));
			EXPECT_FALSE(hasOn(ada, gloves));
		}

		// A field's goal asks for all its seed, whatever lies about: with nine of ten units there, one plant is what is left.
		TEST_F(ChoosingClothesTest, SeedThatLiesAboutIsNoReasonToDressForGatheringIt) {
			dress(ada);
			const EntityID gloves = store(wardrobe({6.0F, 0.0F}), "Gloves");
			when("activity", outfitOf("Foraging", {{ClothingSlot::Hands, "Gloves"}}), "foraging");
			const uint32_t			crop = defineCrop();
			auto&					registry = assets::AssetRegistry::Get();
			const uint32_t			seed = registry.getDefNameId(kSeed);
			assets::AssetDefinition plant = *registry.getDefinition(kCrop);
			plant.capabilities.harvestable->orderKind = "harvest";
			plant.capabilities.harvestable->amountMin = plant.capabilities.harvestable->amountMax = 1;
			plant.capabilities.harvestable->durability = 1800.0F;
			registry.registerTestDefinition(std::move(plant));

			fields::FieldStore				drawn{fields::test::kRules};
			fields::WorkedGround			worked;
			const fields::FieldStore::Added added =
				drawn.add(construction::test::landingFrame(), {{20'000, 0}, {25'000, 0}, {25'000, 4000}, {20'000, 4000}}, 0); // wants ten
			ASSERT_EQ(added.refusal, "");
			ASSERT_EQ(drawn.setCrop(added.id, crop), "");
			drawn.setEntity(added.id, world->createEntity());
			auto& strips = world->registerSystem<StripSystem>();
			strips.setFields(&drawn, &worked);
			strips.setGroundTaken([](EntityID) { return std::span<const TileGround>(); });
			GoalTask field;
			field.type = GoalType::Field;
			field.owner = GoalOwner::ConstructionGoalSystem;
			field.destinationEntity = drawn.get(added.id)->entity;
			field.destinationPosition = kLanding + glm::vec2{20.0F, 0.0F};
			field.status = GoalStatus::Blocked;
			GoalTask wanted = field;
			wanted.type = GoalType::Seed;
			wanted.acceptedDefNameIds = {seed};
			wanted.yieldDefNameId = seed;
			wanted.status = GoalStatus::Available;
			wanted.parentGoalId = GoalTaskRegistry::Get().createGoal(std::move(field));
			GoalTaskRegistry::Get().createGoal(std::move(wanted));

			const glm::vec2 liesAt{10.0F, -5.0F};
			const EntityID	pile = world->createEntity();
			setPosition(*world, pile, kLanding + liesAt);
			world->addComponent<Appearance>(pile, Appearance{kSeed});
			makeLoosePile(*world, pile, seed, kLanding + liesAt, 9);
			remember(ada, liesAt, kSeed, assets::CapabilityType::Carryable);
			for (const float across : {0.0F, 4.0F, 8.0F, 12.0F}) {
				remember(ada, {40.0F, across}, kCrop, assets::CapabilityType::Harvestable);
			}
			ASSERT_TRUE(runUntil([&] { return performs(ada, "harvest"); }, 20000));
			EXPECT_FALSE(hasOn(ada, gloves));
			world->getComponent<ResourceStack>(pile)->quantity = 1;
			EXPECT_TRUE(runUntil([&] { return hasOn(ada, gloves); }, 40000));
		}

		// Back at the container with the first load, she is 60 m from the trees still to cut and is sent for a pile among them.
		TEST_F(ChoosingClothesTest, HaulingAPileFromAmongTheTreesToAFarContainerIsNoReasonToChangeBack) {
			world->registerSystem<StorageGoalSystem>();
			dress(ada);
			const EntityID gloves = store(wardrobe({6.0F, 0.0F}), "Gloves");
			when("activity", outfitOf("Felling", {{ClothingSlot::Hands, "Gloves"}}), "fell_trees");
			const EntityID box = stoneStore({0.0F, 4.0F}, 20);
			for (const float across : {0.0F, 4.0F, 8.0F}) {
				realTree(ada, {60.0F, across});
			}
			ASSERT_TRUE(runUntil([&] { return inventoryOf(box).hasItem("Stone"); }, 40000));
			ASSERT_TRUE(hasOn(ada, gloves));
			for (const float across : {12.0F, 16.0F, 20.0F}) {
				realTree(ada, {60.0F, across});
			}
			land(makeGoods(*world, "Stone", 1), kLanding + glm::vec2{60.0F, 2.0F});
			remember(ada, {60.0F, 2.0F}, "Stone", assets::CapabilityType::Carryable);
			bool hauled = false;
			bool bare = false;
			ASSERT_TRUE(runUntil([&] {
				hauled = hauled || isRunning(ada, "haul_from_pile");
				bare = bare || !hasOn(ada, gloves);
				return hauled && performs(ada, "harvest");
			}, 40000));
			EXPECT_FALSE(bare);
		}

		TEST_F(ChoosingClothesTest, ATreeThereIsNoWayToHoldsNoStretchOpen) {
			meshGround();
			dress(ada);
			const EntityID gloves = store(wardrobe({6.0F, 0.0F}), "Gloves");
			when("activity", outfitOf("Felling", {{ClothingSlot::Hands, "Gloves"}}), "fell_trees");
			for (const float across : {0.0F, 3.0F, 6.0F}) {
				realTreeToChop(ada, {8.0F, across});
			}
			ASSERT_TRUE(runUntil([&] { return hasOn(ada, gloves) && isRunning(ada, "cut_marked"); }));
			realTreeToChop(ada, {12.0F, 12.0F});
			noWayTo(ada, "Tree", {12.0F, 12.0F});
			// Three things to set up keep her from idling, which would end the stretch by itself.
			ASSERT_TRUE(runUntil([&] {
				noWayTo(ada, "Tree", {12.0F, 12.0F});
				return GoalTaskRegistry::Get().goalCount(GoalType::Marked) == 1;
			}, 40000));
			crateToPlace({4.0F, 4.0F}, false);
			ASSERT_TRUE(runUntil([&] {
				noWayTo(ada, "Tree", {12.0F, 12.0F});
				return atWork(ada) || !hasOn(ada, gloves);
			}));
			EXPECT_TRUE(runUntil([&] {
				noWayTo(ada, "Tree", {12.0F, 12.0F});
				return !hasOn(ada, gloves);
			}, framesOfHours(0.8)));
			EXPECT_EQ(GoalTaskRegistry::Get().goalCount(GoalType::Marked), 1U);
		}

		// ===== What the player set =====

		TEST_F(ChoosingClothesTest, AnAssignedOutfitIsChangedIntoAndUnassignedTheyStayAsTheyAre) {
			const auto on = dress(ada);
			const EntityID box = wardrobe({6.0F, 0.0F});
			const EntityID guard = store(box, "GuardShirt");
			runFrames(100);
			EXPECT_TRUE(hasOn(ada, on.at("Shirt")));
			colony().assign(ada, outfitOf("Guard", {{ClothingSlot::Tops, "GuardShirt"}}));
			ASSERT_TRUE(runUntil([&] { return hasOn(ada, guard) && !isChanging(*world, ada); }));
			EXPECT_EQ(chosen(ada).reason, Reason::Setup);
			EXPECT_TRUE(hasOn(ada, on.at("Trousers")));
			ASSERT_NE(slotAnswersOf(*world, ada), nullptr);
			EXPECT_TRUE(answer(ada, ClothingSlot::Tops).metFor.has_value());
			colony().assign(ada, std::nullopt);
			runFrames(500);
			EXPECT_TRUE(hasOn(ada, guard)) << "as good as any other shirt";
		}

		TEST_F(ChoosingClothesTest, WhatCannotBeHadIsSaidAndNotGoneFor) {
			dress(ada);
			const EntityID ben = createColonist({4.0F, 0.0F});
			dress(ben);
			wearing(ben, "Gloves");
			when("always", outfitOf("Gloved", {{ClothingSlot::Hands, "Gloves"}}));
			ASSERT_TRUE(runUntil([&] { return slotAnswersOf(*world, ada) != nullptr; }));
			ASSERT_TRUE(answer(ada, ClothingSlot::Hands).notWorn.has_value());
			EXPECT_EQ(answer(ada, ClothingSlot::Hands).notWorn->why, outfits::WhyNot::SomebodyElses);
			EXPECT_EQ(answer(ada, ClothingSlot::Hands).notWorn->owner, ben);
			// A pair no nearer than a walk nobody makes for clothes.
			const EntityID far = lying("Gloves", {150.0F, 0.0F});
			EXPECT_EQ(whyNot(ada, ClothingSlot::Hands, "gloves"), "no gloves they have seen");
			remember(ada, {150.0F, 0.0F}, "Gloves", assets::CapabilityType::Carryable);
			EXPECT_EQ(whyNot(ada, ClothingSlot::Hands, "gloves"), "no gloves close enough");
			EXPECT_EQ(looksIn(ada, 300), 0);
			EXPECT_EQ(whyNot(ada, ClothingSlot::Hands, "gloves"), "no gloves close enough");
			EXPECT_EQ(ownerOf(*world, far), kInvalidEntity);
			EXPECT_FALSE(isChanging(*world, ada));
		}

		// ===== What turns up =====

		TEST_F(ChoosingClothesTest, GlovesMadeAfterSheWasAskedForThemGoOnWhenTheyComeIntoStore) {
			dress(ada);
			const EntityID ben = createColonist({4.0F, 0.0F});
			dress(ben);
			const EntityID box = wardrobe({6.0F, 0.0F});
			colony().assign(ada, outfitOf("Gloved", {{ClothingSlot::Hands, "Gloves"}}));
			ASSERT_TRUE(runUntil([&] { return slotAnswersOf(*world, ada) != nullptr; }));
			EXPECT_EQ(whyNot(ada, ClothingSlot::Hands, "gloves"), "no gloves in the colony");
			EXPECT_EQ(looksIn(ada, 1000), 0);
			store(box, "Shoes");
			EXPECT_EQ(looksIn(ada, 300), 0) << "nothing she lacks";
			const EntityID gloves = store(box, "Gloves");
			EXPECT_EQ(whyNot(ada, ClothingSlot::Hands, "gloves"), "") << "there is a pair, and she'll look at it next";
			ASSERT_TRUE(runUntil([&] { return hasOn(ada, gloves); }));
			EXPECT_EQ(chosen(ada).reason, Reason::TurnedUp);
			EXPECT_EQ(whyNot(ada, ClothingSlot::Hands, "gloves"), "");
			EXPECT_TRUE(chosen(ben).lacking.wouldDo.empty()) << "he goes without nothing";
		}

		TEST_F(ChoosingClothesTest, AGarmentNobodyToldThemOfCountsFromWhenTheySeeIt) {
			dress(ada);
			colony().assign(ada, outfitOf("Gloved", {{ClothingSlot::Hands, "Gloves"}}));
			ASSERT_TRUE(runUntil([&] { return slotAnswersOf(*world, ada) != nullptr; }));
			const EntityID gloves = lying("Gloves", {5.0F, 0.0F});
			EXPECT_EQ(looksIn(ada, framesOfHours(3.0)), 0);
			EXPECT_EQ(ownerOf(*world, gloves), kInvalidEntity);
			EXPECT_EQ(whyNot(ada, ClothingSlot::Hands, "gloves"), "no gloves they have seen");
			remember(ada, {5.0F, 0.0F}, "Gloves", assets::CapabilityType::Carryable);
			EXPECT_TRUE(runUntil([&] { return hasOn(ada, gloves); }));
		}

		TEST_F(ChoosingClothesTest, BarefootTheyTakeShoesTheyComeToSeeAreGivenOrSomebodyLetsGo) {
			for (const char* way : {"seen", "given", "let go"}) {
				SCOPED_TRACE(way);
				const EntityID who = createColonist({0.0F, 0.0F});
				for (const char* garment : {"Underclothes", "Shirt", "Trousers"}) {
					wearing(who, garment);
				}
				const EntityID ben = createColonist({30.0F, 0.0F});
				dress(ben);
				const glm::vec2 at{5.0F, 3.0F};
				const EntityID	shoes = lying("Shoes", at);
				if (way == std::string("let go")) {
					setOwner(*world, shoes, ben);
					remember(who, at, "Shoes", assets::CapabilityType::Carryable);
				}
				runFrames(300);
				ASSERT_FALSE(isChanging(*world, who));
				if (way == std::string("seen")) {
					remember(who, at, "Shoes", assets::CapabilityType::Carryable);
				} else if (way == std::string("given")) {
					giveTo(*world, shoes, who);
				} else {
					setOwner(*world, shoes, kInvalidEntity);
				}
				EXPECT_TRUE(runUntil([&] { return hasOn(who, shoes); }, 500));
				EXPECT_EQ(looksIn(who, 500), 0);
			}
		}

		// Nothing tells her that she has come near enough, so she looks round every hour.
		TEST_F(ChoosingClothesTest, BackWithinReachOfWhatWasTooFarSheGoesForItWithinTheHour) {
			dress(ada);
			const EntityID gloves = lying("Gloves", {150.0F, 0.0F});
			remember(ada, {150.0F, 0.0F}, "Gloves", assets::CapabilityType::Carryable);
			colony().assign(ada, outfitOf("Gloved", {{ClothingSlot::Hands, "Gloves"}}));
			ASSERT_TRUE(runUntil([&] { return slotAnswersOf(*world, ada) != nullptr; }));
			walking = true;
			setPosition(*world, ada, kLanding + glm::vec2{100.0F, 0.0F});
			EXPECT_EQ(whyNot(ada, ClothingSlot::Hands, "gloves"), "");
			ASSERT_TRUE(runUntil([&] { return isChanging(*world, ada); }, framesOfHours(1.2)));
			walking = false;
			EXPECT_TRUE(runUntil([&] { return hasOn(ada, gloves); }));
		}

		// Nor that a way has opened to one, whether her outfit asks for it or she was told to wear that very one.
		TEST_F(ChoosingClothesTest, OnceAWayOpensSheGoesForWhatSheCouldNotGetTo) {
			meshGround();
			dress(ada);
			for (const bool told : {false, true}) {
				SCOPED_TRACE(told);
				const glm::vec2	  at{6.0F, told ? 4.0F : 0.0F};
				const std::string kind = told ? "Coat" : "Gloves";
				const EntityID	  garment = lying(kind, at);
				remember(ada, at, kind, assets::CapabilityType::Carryable);
				noWayTo(ada, kind, at);
				if (told) {
					colony().tellToWear(ada, {.item = garment, .slots = {ClothingSlot::Outerwear}});
				} else {
					colony().assign(ada, outfitOf("Gloved", {{ClothingSlot::Hands, "Gloves"}}));
				}
				int looks = 0;
				for (int frame = 0, frames = framesOfHours(3.0); frame < frames; ++frame) {
					noWayTo(ada, kind, at);
					looks += looksIn(ada, 1);
				}
				ASSERT_FALSE(hasOn(ada, garment));
				EXPECT_LE(looks, 5);
				if (!told) {
					EXPECT_EQ(whyNot(ada, ClothingSlot::Hands, "gloves"), "no gloves they can get to");
				}
				++world->getComponent<Memory>(ada)->beliefVersion;
				EXPECT_TRUE(runUntil([&] { return hasOn(ada, garment); }, framesOfHours(1.5)));
			}
		}

		// Something she'd rather not wear lies there, day after day: she looks once, and a second one like it is no news.
		TEST_F(ChoosingClothesTest, WhatSheRatherDoesNotWearIsNoReasonToLookAgain) {
			const auto on = dress(ada);
			const EntityID box = wardrobe({6.0F, 0.0F});
			colony().tellToWear(ada, {.item = on.at("Shirt"), .slots = {ClothingSlot::Tops}});
			when("always", outfitOf("Night", {{ClothingSlot::Bottoms, "Nightshirt"}}));
			ASSERT_TRUE(runUntil([&] { return slotAnswersOf(*world, ada) != nullptr; }));
			EXPECT_EQ(whyNot(ada, ClothingSlot::Bottoms, "nightshirts"), "no nightshirts in the colony");
			store(box, "Nightshirt");
			EXPECT_LE(looksIn(ada, framesOfHours(5.0)), 1);
			EXPECT_EQ(whyNot(ada, ClothingSlot::Bottoms, "nightshirts"), "ruled out by their own slots");
			store(box, "Nightshirt");
			EXPECT_EQ(looksIn(ada, framesOfHours(5.0)), 0);
		}


		TEST_F(ChoosingClothesTest, TwoNeverGoForOnePair) {
			const EntityID ben = createColonist({4.0F, 0.0F});
			dress(ada);
			dress(ben);
			const EntityID gloves = lying("Gloves", {20.0F, 0.0F});
			for (const EntityID each : {ada, ben}) {
				remember(each, {20.0F, 0.0F}, "Gloves", assets::CapabilityType::Carryable);
			}
			when("always", outfitOf("Gloved", {{ClothingSlot::Hands, "Gloves"}}));
			walking = true;
			runFrames(200);
			EXPECT_NE(isChanging(*world, ada), isChanging(*world, ben));
			walking = false;
			ASSERT_TRUE(runUntil([&] { return whereIs(gloves).place == ItemPlace::Worn; }));
			const EntityID without = whereIs(gloves).holder == ada ? ben : ada;
			EXPECT_FALSE(isChanging(*world, without));
			EXPECT_EQ(answer(without, ClothingSlot::Hands).notWorn->why, outfits::WhyNot::SomebodyElses);
		}

		// Ben has a tree to finish before he goes for the pair he was told to wear, and until then nobody owns it.
		TEST_F(ChoosingClothesTest, APairAnotherWasToldToWearNeitherHidesOneLikeItNorCountsAsOneTheyCouldHave) {
			dress(ada);
			const EntityID ben = createColonist({30.0F, 0.0F});
			dress(ben);
			const EntityID cleo = createColonist({8.0F, 0.0F});
			dress(cleo);
			const EntityID box = wardrobe({6.0F, 0.0F});
			remember(cleo, {6.0F, 0.0F}, "Wardrobe", assets::CapabilityType::Storage);
			const EntityID bens = store(box, "Gloves");
			realTreeToChop(ben, {32.0F, 0.0F});
			ASSERT_TRUE(runUntil([&] { return isRunning(ben, "cut_marked"); }));
			colony().tellToWear(ben, {.item = bens, .slots = {ClothingSlot::Hands}});

			const outfits::OutfitId gloved = outfitOf("Gloved", {{ClothingSlot::Hands, "Gloves"}});
			colony().assign(ada, gloved);
			ASSERT_TRUE(runUntil([&] { return slotAnswersOf(*world, ada) != nullptr; }));
			EXPECT_EQ(whyNot(ada, ClothingSlot::Hands, "gloves"), "no gloves but Ben's");
			const EntityID madeLater = store(box, "Gloves");
			EXPECT_TRUE(runUntil([&] { return hasOn(ada, madeLater); }, 500)) << "with his alone when she first looked";

			const EntityID besideHis = store(box, "Gloves");
			colony().assign(cleo, gloved);
			EXPECT_TRUE(runUntil([&] { return hasOn(cleo, besideHis); }, 500)) << "with his there too when she first looked";
			EXPECT_EQ(ownerOf(*world, bens), kInvalidEntity) << "he looked before they had chosen";
		}

		TEST_F(ChoosingClothesTest, ToldToWearACoatAnotherHasOnTheOtherTakesItOffForThem) {
			const EntityID ben = createColonist({4.0F, 0.0F});
			dress(ada);
			dress(ben);
			const EntityID coat = wearing(ben, "Coat");
			runFrames(200);
			ASSERT_TRUE(hasOn(ben, coat));
			colony().tellToWear(ada, {.item = coat, .slots = {ClothingSlot::Outerwear}});
			ASSERT_TRUE(runUntil([&] { return hasOn(ada, coat); }));
			EXPECT_EQ(ownerOf(*world, coat), ada);
			runFrames(1000);
			EXPECT_TRUE(hasOn(ada, coat));
			EXPECT_FALSE(isChanging(*world, ben));
			EXPECT_TRUE(uniqueItemFaults(*world).empty()) << ::testing::PrintToString(uniqueItemFaults(*world));
		}

		// Farther than anyone goes for work, never seen by her, and Ben's: she fetches it all the same, and it is hers.
		TEST_F(ChoosingClothesTest, ToldToWearACoatLyingFarOffThatIsAnothersAndSheNeverSawSheFetchesIt) {
			dress(ada);
			const EntityID ben = createColonist({4.0F, 0.0F});
			dress(ben);
			const EntityID coat = lying("Coat", {kWorkDistanceLimitMeters + 500.0F, 0.0F});
			giveTo(*world, coat, ben);
			runFrames(200);
			ASSERT_FALSE(isChanging(*world, ada));
			colony().tellToWear(ada, {.item = coat, .slots = {ClothingSlot::Outerwear}});
			ASSERT_TRUE(runUntil([&] { return hasOn(ada, coat); }));
			EXPECT_EQ(ownerOf(*world, coat), ada);
			EXPECT_EQ(colony().toldToWear(coat), ada) << "becoming hers doesn't end it";
			runFrames(1000);
			EXPECT_TRUE(hasOn(ada, coat));
			EXPECT_TRUE(uniqueItemFaults(*world).empty()) << ::testing::PrintToString(uniqueItemFaults(*world));
		}

		TEST_F(ChoosingClothesTest, AGarmentToldWhileOnItsWayToTheGroundIsPutOnOnceThere) {
			dress(ada);
			const EntityID ben = createColonist({4.0F, 0.0F});
			dress(ben);
			const EntityID coat = wearing(ben, "Coat");
			runFrames(200);
			Goods falling = takeOff(*world, ben, coat);
			colony().tellToWear(ada, {.item = coat, .slots = {ClothingSlot::Outerwear}});
			runFrames(200);
			ASSERT_EQ(chosen(ada).reason, Reason::Setup) << "she looked while it was nowhere";
			land(std::move(falling), kLanding + glm::vec2{4.0F, 0.0F});
			EXPECT_TRUE(runUntil([&] { return hasOn(ada, coat); }));
		}

		TEST_F(ChoosingClothesTest, AGarmentDestroyedOnThemIsReplaced) {
			const auto on = dress(ada);
			const EntityID box = wardrobe({6.0F, 0.0F});
			const EntityID spare = store(box, "Shoes");
			runFrames(100);
			EXPECT_EQ(ownerOf(*world, spare), kInvalidEntity);
			spend(*world, takeOff(*world, ada, on.at("Shoes")));
			ASSERT_TRUE(runUntil([&] { return hasOn(ada, spare); }));
			EXPECT_EQ(chosen(ada).reason, Reason::GarmentGone);
		}

		// ===== Bed =====

		TEST_F(ChoosingClothesTest, ClothesForBedGoOnBeforeItAndOffInTheMorning) {
			const auto on = dress(ada);
			const EntityID armour = wearing(ada, "Breastplate");
			const EntityID pack = wearing(ada, "Backpack");
			const EntityID nightshirt = store(ada, "Nightshirt");
			setOwner(*world, nightshirt, ada);
			when("sleep", outfitOf("Night", {{ClothingSlot::Tops, "Nightshirt"}, {ClothingSlot::Bottoms, "Nightshirt"}}));
			runFrames(300);
			ASSERT_FALSE(hasOn(ada, nightshirt));
			setNeed(ada, "energy", 25.0F);
			ASSERT_TRUE(runUntil([&] { return performs(ada, "human/sleep"); }));
			EXPECT_TRUE(hasOn(ada, nightshirt));
			EXPECT_FALSE(hasOn(ada, on.at("Shirt")));
			EXPECT_FALSE(hasOn(ada, armour));
			EXPECT_FALSE(hasOn(ada, pack));
			setNeed(ada, "energy", 100.0F);
			world->getComponent<Task>(ada)->clear();
			world->getComponent<Action>(ada)->clear();
			ASSERT_TRUE(runUntil([&] { return hasOn(ada, on.at("Shirt")) && !isChanging(*world, ada); }));
			EXPECT_FALSE(hasOn(ada, nightshirt));
			EXPECT_TRUE(hasOn(ada, on.at("Trousers")));
			EXPECT_TRUE(hasOn(ada, armour));
			EXPECT_TRUE(hasOn(ada, pack));
			EXPECT_EQ(chosen(ada).reason, Reason::Woke);
			EXPECT_TRUE(uniqueItemFaults(*world).empty()) << ::testing::PrintToString(uniqueItemFaults(*world));
		}

		// With goods for a box in hand, on her way to other goods for it, she lies down as she is.
		TEST_F(ChoosingClothesTest, OnHerWayToAddAnotherKindToHerLoadSheDoesNotChangeForBed) {
			world->registerSystem<StorageGoalSystem>();
			dress(ada);
			const EntityID nightshirt = store(ada, "Nightshirt");
			setOwner(*world, nightshirt, ada);
			when("sleep", outfitOf("Night", {{ClothingSlot::Tops, "Nightshirt"}, {ClothingSlot::Bottoms, "Nightshirt"}}));
			runFrames(300);
			assets::AssetDefinition item = *assets::AssetRegistry::Get().getDefinition("Stone");
			item.defName = "Resin";
			assets::AssetRegistry::Get().registerTestDefinition(std::move(item));
			const EntityID box = stoneStore({0.0F, 4.0F}, 20);
			world->getComponent<StorageConfiguration>(box)->setRule(
				StorageRule{.defName = "Resin", .category = assets::ItemCategory::RawMaterial, .minAmount = 20}
			);
			land(makeGoods(*world, "Stone", 1), kLanding + glm::vec2{2.0F, 0.0F});
			remember(ada, {2.0F, 0.0F}, "Stone", assets::CapabilityType::Carryable);
			land(makeGoods(*world, "Resin", 1), kLanding + glm::vec2{6.0F, 0.0F});
			remember(ada, {6.0F, 0.0F}, "Resin", assets::CapabilityType::Carryable);
			const auto carriesOne = [&] {
				return std::ranges::any_of(std::array{"Stone", "Resin"}, [&](const char* each) {
					return inventoryOf(ada).isHolding(each) || inventoryOf(ada).hasItem(each);
				});
			};
			ASSERT_TRUE(runUntil([&] { return carriesOne() && isRunning(ada, "haul_from_pile") && !world->getComponent<Task>(ada)->chain.goodsTaken; }));
			setNeed(ada, "energy", 25.0F);
			ASSERT_TRUE(runUntil([&] { return performs(ada, "human/sleep"); }));
			EXPECT_NE(chosen(ada).reason, Reason::BoundForSleep) << "she chose night clothes with goods on her";
			EXPECT_FALSE(hasOn(ada, nightshirt));
		}

		// Her bed is another's by the time she has her nightshirt on: she sleeps elsewhere in it, and in the morning dresses for the day.
		TEST_F(ChoosingClothesTest, HerBedGivenAwayAsSheChangesForItSheKeepsHerNightClothes) {
			meshGround();
			world->registerSystem<PlacedItemSystem>();
			const auto on = dress(ada);
			const EntityID nightshirt = store(ada, "Nightshirt");
			setOwner(*world, nightshirt, ada);
			const EntityID bed = makeBed({5.0F, 0.0F});
			const EntityID other = makeBed({12.0F, 0.0F});
			const EntityID ben = createColonist({30.0F, 0.0F});
			dress(ben);
			giveTo(*world, bed, ada);
			when("sleep", outfitOf("Night", {{ClothingSlot::Tops, "Nightshirt"}, {ClothingSlot::Bottoms, "Nightshirt"}}));
			runFrames(100);
			setNeed(ada, "energy", 25.0F);
			ASSERT_TRUE(runUntil([&] { return hasOn(ada, nightshirt); }));
			ASSERT_FALSE(performs(ada, "human/sleep"));
			giveTo(*world, bed, ben);
			ASSERT_TRUE(runUntil([&] { return performs(ada, "human/sleep"); }));
			EXPECT_TRUE(hasOn(ada, nightshirt));
			EXPECT_EQ(ownerOf(*world, bed), ben);
			EXPECT_EQ(ownerOf(*world, other), ada);
			EXPECT_EQ(chosen(ada).reason, Reason::BoundForSleep);
			setNeed(ada, "energy", 100.0F);
			world->getComponent<Task>(ada)->clear();
			world->getComponent<Action>(ada)->clear();
			ASSERT_TRUE(runUntil([&] { return hasOn(ada, on.at("Shirt")) && !isChanging(*world, ada); }));
			EXPECT_FALSE(hasOn(ada, nightshirt));
		}

		TEST_F(ChoosingClothesTest, AboutToDropTheySleepAsTheyAre) {
			const auto on = dress(ada);
			const EntityID nightshirt = store(ada, "Nightshirt");
			setOwner(*world, nightshirt, ada);
			when("sleep", outfitOf("Night", {{ClothingSlot::Tops, "Nightshirt"}, {ClothingSlot::Bottoms, "Nightshirt"}}));
			runFrames(100);
			setNeed(ada, "energy", 5.0F);
			ASSERT_TRUE(runUntil([&] { return performs(ada, "human/sleep"); }));
			EXPECT_TRUE(hasOn(ada, on.at("Shirt")));
		}

		// ===== Letting go =====

		TEST_F(ChoosingClothesTest, AReplacedShirtIsSharedUnlessThePlayerGaveIt) {
			const EntityID box = wardrobe({6.0F, 0.0F});
			const EntityID ben = createColonist({4.0F, 0.0F});
			remember(ben, {6.0F, 0.0F}, "Wardrobe", assets::CapabilityType::Storage);
			const auto adas = dress(ada);
			const auto bens = dress(ben);
			giveTo(*world, bens.at("Shirt"), ben);
			store(box, "GuardShirt");
			store(box, "GuardShirt");
			runFrames(100);
			const outfits::OutfitId guard = outfitOf("Guard", {{ClothingSlot::Tops, "GuardShirt"}});
			colony().assign(ada, guard);
			colony().assign(ben, guard);
			ASSERT_TRUE(runUntil([&] {
				return !hasOn(ada, adas.at("Shirt")) && !hasOn(ben, bens.at("Shirt")) && !isChanging(*world, ada) && !isChanging(*world, ben);
			}));
			runFrames(100);
			EXPECT_EQ(ownerOf(*world, adas.at("Shirt")), kInvalidEntity);
			EXPECT_EQ(whereIs(adas.at("Shirt")).holder, box);
			EXPECT_EQ(ownerOf(*world, bens.at("Shirt")), ben);
		}

		// Given on before the new one was, or while the old one waited to come off.
		TEST_F(ChoosingClothesTest, WhatThePlayerGivesOrTellsThemToWearMeanwhileIsNotLetGo) {
			dress(ada);
			for (const bool told : {false, true}) {
				SCOPED_TRACE(told);
				const EntityID who = createColonist({0.0F, 0.0F});
				const auto	   on = dress(who);
				const glm::vec2 at{6.0F, told ? 6.0F : 0.0F};
				const EntityID	box = wardrobe(at);
				remember(who, at, "Wardrobe", assets::CapabilityType::Storage);
				const EntityID guard = store(box, "GuardShirt");
				runFrames(100);
				colony().assign(who, outfitOf("Guard", {{ClothingSlot::Tops, "GuardShirt"}}));
				walking = true;
				ASSERT_TRUE(runUntil([&] { return isChanging(*world, who); }));
				ASSERT_FALSE(chosen(who).replaced.empty());
				if (told) {
					// Theirs already, so it is only marked as given.
					colony().tellToWear(who, {.item = on.at("Shirt"), .slots = {ClothingSlot::Tops}});
				} else {
					giveTo(*world, on.at("Shirt"), who);
				}
				walking = false;
				runFrames(2000);
				EXPECT_EQ(hasOn(who, guard), !told);
				ASSERT_NE(world->getComponent<Owner>(on.at("Shirt")), nullptr);
				EXPECT_EQ(world->getComponent<Owner>(on.at("Shirt"))->colonist, who);
				EXPECT_TRUE(world->getComponent<Owner>(on.at("Shirt"))->given);
			}
		}

		// The player sets something else just as the new shirt goes on: the old one is let go of all the same.
		TEST_F(ChoosingClothesTest, ANewReasonInTheSameMomentLosesNoLettingGo) {
			const auto	   on = dress(ada);
			const EntityID box = wardrobe({6.0F, 0.0F});
			const EntityID guard = store(box, "GuardShirt");
			runFrames(100);
			colony().assign(ada, outfitOf("Guard", {{ClothingSlot::Tops, "GuardShirt"}}));
			ASSERT_TRUE(runUntil([&] { return hasOn(ada, guard); }));
			ASSERT_FALSE(chosen(ada).replaced.empty());
			when("always", outfitOf("Coat", {{ClothingSlot::Outerwear, "Coat"}}));
			runFrames(500);
			EXPECT_EQ(ownerOf(*world, on.at("Shirt")), kInvalidEntity);
			EXPECT_EQ(whereIs(on.at("Shirt")).holder, box);
		}

		// Her only shirt was given to Ben, who dies before she has it off. Shared, and still what she'd wear, it is hers again,
		// and she looks no more.
		TEST_F(ChoosingClothesTest, WhatTheyKeepOnWhileNobodyOwnsItIsTheirsAndSettled) {
			const auto on = dress(ada);
			realTreeToChop(ada, {4.0F, 4.0F});
			const EntityID ben = createColonist({8.0F, 0.0F});
			dress(ben);
			ASSERT_TRUE(runUntil([&] { return isRunning(ada, "cut_marked"); }));
			colony().tellToWear(ben, {.item = on.at("Shirt"), .slots = {ClothingSlot::Tops}});
			ASSERT_TRUE(runUntil([&] { return ownerOf(*world, on.at("Shirt")) == ben; }));
			ASSERT_TRUE(isRunning(ada, "cut_marked") && hasOn(ada, on.at("Shirt")));
			world->destroyEntity(ben);
			ASSERT_EQ(ownerOf(*world, on.at("Shirt")), kInvalidEntity);
			EXPECT_LE(looksIn(ada, 20000), 2);
			EXPECT_TRUE(hasOn(ada, on.at("Shirt")));
			EXPECT_EQ(ownerOf(*world, on.at("Shirt")), ada);
		}

		// ===== Twelve days =====

		// Four colonists with work, needs, and nights, while the player makes and deletes outfits and conditions, and gives,
		// makes, and destroys garments. Left alone they settle, nobody who had shoes is barefoot, no garment is lost, doubled, or
		// gone for by two, and the work gets done. One wants a hat, and has it on the day the first is made; and a clump of trees
		// 64 m off is felled in gloves from the first.
		TEST_F(ChoosingClothesTest, TwelveDaysOfOutfitsMadeAndDeletedAndGarmentsComingAndGoing) {
			registerItem("Berry", assets::ItemCategory::Food, 20).itemProperties->massKg = 0.01F;
			world->registerSystem<NeedsDecaySystem>().setRates(testing::shippedEntries(), testing::shippedRowConditions());
			assets::AssetDefinition pondDef;
			pondDef.defName = "Pond";
			pondDef.capabilities.drinkable = assets::DrinkableCapability{};
			assets::AssetRegistry::Get().registerTestDefinition(std::move(pondDef));
			auto& clock = world->getSystem<TimeSystem>();

			std::vector<EntityID> settlers{ada, createColonist({4.0F, 0.0F}), createColonist({8.0F, 0.0F}), createColonist({12.0F, 0.0F})};
			const EntityID		  box = wardrobe({10.0F, 4.0F}, 60);
			for (std::size_t index = 0; index < settlers.size(); ++index) {
				const EntityID settler = settlers[index];
				for (float at : {0.0F, 6.0F, 12.0F, 18.0F}) {
					remember(settler, {at, -8.0F}, "Bed", assets::CapabilityType::Sleepable);
				}
				remember(settler, {-10.0F, 5.0F}, "Pond", assets::CapabilityType::Drinkable);
				remember(settler, {10.0F, 4.0F}, "Wardrobe", assets::CapabilityType::Storage);
				dress(settler);
				wearing(settler, "Backpack");
				if (index % 2 == 0) {
					wearing(settler, "Breastplate");
				}
				addItem(inventoryOf(settler), "Berry", 40);
			}
			for (const char* garment : {"Gloves", "Gloves", "Gloves", "GuardShirt", "GuardShirt", "Nightshirt", "Nightshirt", "Shoes", "Coat"}) {
				store(box, garment);
			}
			for (float at : {0.0F, 6.0F, 12.0F, 18.0F}) {
				const EntityID bed = world->createEntity();
				setPosition(*world, bed, kLanding + glm::vec2{at, -8.0F});
				world->addComponent<Appearance>(bed, Appearance{"Bed"});
			}
			registerGarment("Hat", {ClothingSlot::Head});
			colony().setSlot(ada, ClothingSlot::Head, ticking(ClothingSlot::Head, "Hat"));
			EntityID hat = kInvalidEntity;

			std::set<EntityID> garments;
			world->visitEach<UniqueItem>([&](EntityID item, const UniqueItem&) { return garments.insert(item).second; });

			std::mt19937 random(1603);
			const auto	 oneIn = [&random](uint32_t count) { return random() % count == 0; };
			std::vector<outfits::OutfitId>	  made;
			std::vector<outfits::ConditionId> set;
			const auto makeOne = [&] {
				switch (random() % 4) {
					case 0:
						made.push_back(outfitOf("Felling", {{ClothingSlot::Hands, "Gloves"}}));
						set.push_back(when("activity", made.back(), "fell_trees"));
						break;
					case 1:
						made.push_back(outfitOf("Night", {{ClothingSlot::Tops, "Nightshirt"}, {ClothingSlot::Bottoms, "Nightshirt"}}));
						set.push_back(when("sleep", made.back()));
						break;
					case 2:
						made.push_back(outfitOf("Coat", {{ClothingSlot::Outerwear, "Coat"}}));
						set.push_back(when("always", made.back()));
						break;
					default:
						made.push_back(outfitOf("Guard", {{ClothingSlot::Tops, "GuardShirt"}}));
						colony().assign(settlers[random() % settlers.size()], made.back());
				}
			};

			int	 felled = 0;
			int	 choices = 0;
			int	 quiet = 0; // days with nothing asked anew
			std::map<EntityID, double> lastChoice;
			std::map<EntityID, int>	   choicesToday;
			auto day = clock.clockTime().day;
			const auto firstDay = day;
			const auto lastDay = day + 12;
			// Too many trees for all four to be at the last of them.
			constexpr std::size_t kClump = 8;
			int					  felledInTheClump = 0;
			bool meddling = true;
			for (int frame = 0; day < lastDay; ++frame) {
				SCOPED_TRACE("frame " + std::to_string(frame) + ", day " + std::to_string(day));
				ASSERT_LT(frame, 60000);
				world->update(0.1F); // a game minute
				for (auto& [goods, at] : std::exchange(drops, {})) {
					felled += goods.defName() == "Stone" ? 1 : 0;
					land(std::move(goods), at);
				}
				for (auto [entity, task, position] : world->view<Task, Location>()) {
					if (task.state == TaskState::Moving && oneIn(4)) {
						setPosition(*world, entity, task.targetPosition);
						task.state = TaskState::Arrived;
					}
				}

				std::map<EntityID, EntityID> goingFor;
				for (const EntityID settler : settlers) {
					if (const auto* choice = world->getComponent<ChosenClothes>(settler); choice != nullptr && choice->chosenAt != lastChoice[settler]) {
						lastChoice[settler] = choice->chosenAt;
						++choices;
						++choicesToday[settler];
					}
					const auto* change = world->getComponent<ClothesChange>(settler);
					for (const ClothesStep& step : change != nullptr ? change->steps : std::vector<ClothesStep>{}) {
						// Told to wear what another laid by to sleep, somebody goes for it before that one wakes to find it theirs no more.
						if (step.kind == ClothesStep::Kind::PutOn && mayTake(*world, settler, step.item)) {
							const bool first = goingFor.emplace(step.item, settler).second;
							ASSERT_TRUE(first) << "two go for item " << step.item;
						}
					}
					if (!isChanging(*world, settler)) {
						const bool shod = std::ranges::any_of(inventoryOf(settler).worn, [](const ItemStack& each) { return each.defName == "Shoes"; });
						ASSERT_TRUE(shod) << "barefoot";
					}
				}

				if (!meddling) {
					const std::vector<EntityID> felling = atTheClump(settlers);
					felledInTheClump += static_cast<int>(felling.size());
					for (const EntityID settler : felling) {
						ASSERT_TRUE(std::ranges::any_of(inventoryOf(settler).worn, [](const ItemStack& each) { return each.defName == "Gloves"; }))
							<< "settler " << settler << " fells the clump without gloves";
					}
				}

				if (meddling && oneIn(400)) {
					if (made.size() > 6 || (made.size() > 2 && oneIn(3))) {
						const std::size_t gone = random() % made.size();
						colony().deleteOutfit(made[gone]);
						made.erase(made.begin() + static_cast<std::ptrdiff_t>(gone));
						if (!set.empty() && oneIn(2)) {
							colony().removeCondition(set.front());
							set.erase(set.begin());
						}
					} else {
						makeOne();
					}
				}
				if (meddling && oneIn(500)) {
					constexpr std::array<const char*, 5> kMade = {"Gloves", "Shirt", "Coat", "Nightshirt", "GuardShirt"};
					garments.insert(store(box, kMade[random() % kMade.size()]));
				}
				if (meddling && oneIn(700)) {
					// Anything but shoes, wherever it is.
					std::vector<EntityID> loseable;
					for (const EntityID item : garments) {
						const std::string& name = world->getComponent<UniqueItem>(item)->defName;
						if (name != "Shoes" && name != "Backpack" && whereIs(item).place == ItemPlace::Worn) {
							loseable.push_back(item);
						}
					}
					if (!loseable.empty()) {
						const EntityID gone = loseable[random() % loseable.size()];
						spend(*world, takeOff(*world, whereIs(gone).holder, gone));
						garments.erase(gone);
					}
				}
				if (meddling && oneIn(600)) {
					std::vector<EntityID> all(garments.begin(), garments.end());
					const EntityID		  one = all[random() % all.size()];
					const auto*			  definition = assets::AssetRegistry::Get().getDefinition(world->getComponent<UniqueItem>(one)->defName);
					if (definition->defName != "Shoes" && !definition->garment->wornIn.empty()) {
						colony().tellToWear(settlers[random() % settlers.size()], {.item = one, .slots = definition->garment->wornIn});
					}
				}
				// Later there are the trees of the clump and no nearer ones.
				if (meddling && oneIn(120)) {
					const glm::vec2 at{static_cast<float>(random() % 20U), 12.0F + static_cast<float>(random() % 9U)};
					for (const EntityID settler : settlers) {
						realTreeToChop(settler, at);
					}
				}
				if (const auto today = clock.clockTime().day; today != day) {
					day = today;
					// The last four days the player leaves it alone, and a day is work, bed, and the like, not one change after another.
					if (!meddling) {
						++quiet;
						for (const auto& [settler, count] : choicesToday) {
							EXPECT_LE(count, 12) << "settler " << settler;
						}
					}
					const bool wasMeddling = std::exchange(meddling, lastDay - day > 4);
					choicesToday.clear();
					if (day == firstDay + 3) {
						EXPECT_EQ(whyNot(ada, ClothingSlot::Head, "hats"), "no hats in the colony");
						hat = store(box, "Hat");
					} else if (day == firstDay + 4) {
						EXPECT_TRUE(hasOn(ada, hat)) << "a day after it was made";
					}
					if (wasMeddling && !meddling) {
						for (const outfits::ConditionId each : std::exchange(set, {})) {
							colony().removeCondition(each);
						}
						for (const outfits::OutfitId each : std::exchange(made, {})) {
							colony().deleteOutfit(each);
						}
						when("activity", outfitOf("Felling", {{ClothingSlot::Hands, "Gloves"}}), "fell_trees");
						for (std::size_t pair = 0; pair < settlers.size(); ++pair) {
							garments.insert(store(box, "Gloves"));
						}
					}
					if (!meddling) {
						for (std::size_t tree = 0; tree < kClump; ++tree) {
							for (const EntityID settler : settlers) {
								realTreeToChop(settler, {64.0F, 2.0F * static_cast<float>(tree)});
							}
						}
					}
					for (const EntityID settler : settlers) {
						spend(*world, inventoryOf(settler).addItem(makeGoods(*world, "Berry", 20)));
					}
				}
				std::vector<EntityID> onTheirWay;
				for (const auto& [goods, at] : drops) {
					onTheirWay.insert(onTheirWay.end(), goods.uniqueItems().begin(), goods.uniqueItems().end());
				}
				const std::vector<std::string> faults = uniqueItemFaults(*world, onTheirWay);
				ASSERT_TRUE(faults.empty()) << ::testing::PrintToString(faults);
			}
			for (const EntityID item : garments) {
				EXPECT_TRUE(world->isAlive(item));
			}
			EXPECT_GE(quiet, 3);
			EXPECT_GT(choices, 30);
			EXPECT_GT(felled, 15);
			EXPECT_GT(felledInTheClump, 0);
			RecordProperty("choices", choices);
			RecordProperty("felled", felled);
		}

	} // namespace

} // namespace ecs::test
