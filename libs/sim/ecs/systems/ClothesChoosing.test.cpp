// Colonists choosing their clothes (docs/technical/outfits.md, When they choose) through the shipped chains, conditions,
// and weights: what makes them look, what they go for, and that they leave it be otherwise.

#include "Dressing.test.h"

#include "../ColonyClothing.h"
#include "../components/ChosenClothes.h"

#include <outfits/ChooseClothes.h>
#include <outfits/ClothingConditions.h>
#include <outfits/ColonyOutfits.h>
#include <outfits/OutfitWeights.h>

#include <assets/figure/GarmentTypes.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <map>
#include <optional>
#include <random>
#include <set>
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
				assets::AssetDefinition bed;
				bed.defName = "Bed";
				bed.capabilities.sleepable = assets::SleepableCapability{.quality = 70.0F};
				assets::AssetRegistry::Get().registerTestDefinition(std::move(bed));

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
				treeToChop(colonist, position);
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
				offEarly = offEarly || (atWork(ada) && isRunning(ada, "human/cut_marked") && !hasOn(ada, gloves));
				return !hasOn(ada, gloves) && !isChanging(*world, ada);
			}, 40000));
			EXPECT_FALSE(offEarly);
			EXPECT_EQ(ownerOf(*world, gloves), ada);
			EXPECT_EQ(whereIs(gloves).place, ItemPlace::Pack) << "for the next time";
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
			remember(ada, {150.0F, 0.0F}, "Gloves", assets::CapabilityType::Carryable);
			when("always", outfitOf("Again", {{ClothingSlot::Hands, "Gloves"}}));
			runFrames(300);
			EXPECT_EQ(answer(ada, ClothingSlot::Hands).notWorn->why, outfits::WhyNot::TooFar);
			EXPECT_EQ(ownerOf(*world, far), kInvalidEntity);
			EXPECT_FALSE(isChanging(*world, ada));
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

		// ===== Twelve days =====

		// Four colonists with work, needs, and nights, while the player makes and deletes outfits and conditions, and gives,
		// makes, and destroys garments. Left alone they settle, nobody who had shoes is barefoot, no garment is lost, doubled, or
		// gone for by two, and the work gets done.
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
			const auto lastDay = day + 12;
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
						if (step.kind == ClothesStep::Kind::PutOn) {
							const bool first = goingFor.emplace(step.item, settler).second;
							ASSERT_TRUE(first) << "two go for item " << step.item;
						}
					}
					if (!isChanging(*world, settler)) {
						const bool shod = std::ranges::any_of(inventoryOf(settler).worn, [](const ItemStack& each) { return each.defName == "Shoes"; });
						ASSERT_TRUE(shod) << "barefoot";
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
				if (oneIn(120)) {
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
					meddling = lastDay - day > 4;
					choicesToday.clear();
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
			RecordProperty("choices", choices);
			RecordProperty("felled", felled);
		}

	} // namespace

} // namespace ecs::test
