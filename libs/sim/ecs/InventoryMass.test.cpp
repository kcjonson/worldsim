#include "InventoryMass.h"

#include "assets/AssetDefinition.h"
#include "assets/AssetRegistry.h"

#include "ItemCounts.test.h"
#include "Ownership.h"
#include "World.h"

#include <gtest/gtest.h>

#include <functional>

using namespace ecs;

// ============================================================================
// Pure mass arithmetic: the per-trip and fit calculations that drive the
// chop-haul-build loop's carry limits. Registry-backed wrappers are exercised
// end-to-end in the game; here we pin the math.
// ============================================================================

// massUnitsPerTrip: floor(capacity / mass), clamped to at least 1.
TEST(InventoryMassTests, PerTrip_WoodAt35Kg_IsFourteen) {
	// 35 kg / 2.5 kg per wood = 14.
	EXPECT_EQ(massUnitsPerTrip(35.0F, 2.5F), 14U);
}

TEST(InventoryMassTests, PerTrip_FloorsPartialUnit) {
	// 35 / 1.5 = 23.33 -> 23.
	EXPECT_EQ(massUnitsPerTrip(35.0F, 1.5F), 23U);
}

TEST(InventoryMassTests, PerTrip_HeavierThanCapStillMakesProgress) {
	// A single unit heavier than the whole cap must not stall demand at zero.
	EXPECT_EQ(massUnitsPerTrip(35.0F, 50.0F), 1U);
}

TEST(InventoryMassTests, PerTrip_MasslessOrZeroCapIsOne) {
	EXPECT_EQ(massUnitsPerTrip(35.0F, 0.0F), 1U);
	EXPECT_EQ(massUnitsPerTrip(0.0F, 2.5F), 1U);
}

// massUnitsThatFit: how many more units fit in the remaining headroom.
TEST(InventoryMassTests, Fit_EmptyColonistFitsAFullTrip) {
	// 35 kg free, 2.5 kg wood -> 14.
	EXPECT_EQ(massUnitsThatFit(35.0F, 2.5F, /*masslessCap=*/99U), 14U);
}

TEST(InventoryMassTests, Fit_PartiallyLoadedClampsToHeadroom) {
	// Carrying 30 kg already (5 kg free) -> only 2 more wood fit (5 / 2.5).
	EXPECT_EQ(massUnitsThatFit(5.0F, 2.5F, 99U), 2U);
}

TEST(InventoryMassTests, Fit_AtOrOverCapIsZero) {
	EXPECT_EQ(massUnitsThatFit(0.0F, 2.5F, 99U), 0U);
	EXPECT_EQ(massUnitsThatFit(-3.0F, 2.5F, 99U), 0U);
}

TEST(InventoryMassTests, Fit_MasslessItemIsCappedBySlotsNotWeight) {
	// A weightless item is never weight-limited; the slot cap stands in.
	EXPECT_EQ(massUnitsThatFit(5.0F, 0.0F, 99U), 99U);
}

// The interaction that produces multi-trip hauling: a 30-wood manifest at a
// 14-per-trip cap takes three trips (14 + 14 + 2).
TEST(InventoryMassTests, PerTrip_DrivesMultipleTripsForLargeManifest) {
	const uint32_t perTrip = massUnitsPerTrip(35.0F, 2.5F); // 14
	uint32_t	   remaining = 30;
	int			   trips = 0;
	while (remaining > 0) {
		const uint32_t thisTrip = std::min(perTrip, remaining);
		remaining -= thisTrip;
		++trips;
	}
	EXPECT_EQ(trips, 3);
}

// Stick is one-hand; Wood and Log are two-hand. Two of the same def in both hands is a mirrored
// armful only for a two-hand def; for a one-hand def it is two units.
class HandsTest : public ::testing::Test {
  protected:
	void SetUp() override {
		auto& reg = assets::AssetRegistry::Get();
		reg.clearDefinitions();
		registerItem("Stick", 1, 0.5F);
		registerItem("Wood", 2, 2.5F);
		registerItem("Log", 2, 2.0F);
	}

	void TearDown() override { assets::AssetRegistry::Get().clearDefinitions(); }

	static void registerItem(const char* name, uint8_t hands, float massKg) {
		assets::AssetDefinition def;
		def.defName = name;
		def.handsRequired = hands;
		def.itemProperties = assets::ItemProperties{};
		def.itemProperties->stackSize = 40;
		def.itemProperties->massKg = massKg;
		assets::AssetRegistry::Get().registerTestDefinition(std::move(def));
	}
};

// ============================================================================
// Hand-carried bulk materials: a two-hand armful occupies BOTH hands as one
// logical stack, so it must be counted once and the mirror kept in sync. A
// one-hand def in both hands is two units instead (Stick below).
// ============================================================================

TEST_F(HandsTest, HandHeldQuantity_TwoHandMirrorCountsOnce) {
	Inventory inv;
	inv.leftHand = ItemStack{"Wood", 12};
	inv.rightHand = ItemStack{"Wood", 12}; // same stack mirrored across both hands
	EXPECT_EQ(handHeldQuantity(inv, "Wood"), 12U);
}

TEST(InventoryMassTests, HandHeldQuantity_DistinctOneHandItemsCountPerHand) {
	Inventory inv;
	inv.leftHand = ItemStack{"Knife", 1};
	inv.rightHand = ItemStack{"Torch", 1};
	EXPECT_EQ(handHeldQuantity(inv, "Knife"), 1U);
	EXPECT_EQ(handHeldQuantity(inv, "Torch"), 1U);
	EXPECT_EQ(handHeldQuantity(inv, "Wood"), 0U);
}

TEST_F(HandsTest, AvailableQuantity_SumsBackpackAndHands) {
	Inventory inv;
	addItem(inv, "Stone", 5);
	inv.leftHand = ItemStack{"Wood", 10};
	inv.rightHand = ItemStack{"Wood", 10};
	EXPECT_EQ(availableQuantity(inv, "Wood"), 10U); // hands, counted once
	EXPECT_EQ(availableQuantity(inv, "Stone"), 5U); // backpack
}

TEST_F(HandsTest, RemoveFromHands_DecrementsMirrorInSync) {
	Inventory inv;
	inv.leftHand = ItemStack{"Wood", 10};
	inv.rightHand = ItemStack{"Wood", 10};
	EXPECT_EQ(unitsOf(removeFromHands(inv, "Wood", 4)), 4U);
	ASSERT_TRUE(inv.leftHand.has_value());
	ASSERT_TRUE(inv.rightHand.has_value());
	EXPECT_EQ(inv.leftHand->quantity, 6U);
	EXPECT_EQ(inv.rightHand->quantity, 6U); // both hands stay equal
}

TEST_F(HandsTest, RemoveFromHands_ClearsBothHandsWhenEmptied) {
	Inventory inv;
	inv.leftHand = ItemStack{"Wood", 8};
	inv.rightHand = ItemStack{"Wood", 8};
	EXPECT_EQ(unitsOf(removeFromHands(inv, "Wood", 99)), 8U); // clamped to held
	EXPECT_FALSE(inv.leftHand.has_value());
	EXPECT_FALSE(inv.rightHand.has_value());
}

TEST(InventoryMassTests, RemoveFromHands_MissingItemRemovesNothing) {
	Inventory inv;
	inv.leftHand = ItemStack{"Wood", 5};
	inv.rightHand = ItemStack{"Wood", 5};
	EXPECT_EQ(unitsOf(removeFromHands(inv, "Stone", 3)), 0U);
	ASSERT_TRUE(inv.leftHand.has_value());
	EXPECT_EQ(inv.leftHand->quantity, 5U); // untouched
}

// ============================================================================
// addArmful stack-size clamp: an armful is one stack, bounded by carry weight AND
// the item's stackSize (weight or count, whichever binds first). Registry-backed.
// ============================================================================

class ArmfulStackClampTest : public ::testing::Test {
  protected:
	void SetUp() override {
		auto& reg = assets::AssetRegistry::Get();
		// Featherweight: stackSize 5 binds long before weight (0.01 kg -> 3500 fit at 35 kg).
		assets::AssetDefinition feather;
		feather.defName = "Feather";
		feather.handsRequired = 2;
		feather.itemProperties = assets::ItemProperties{};
		feather.itemProperties->stackSize = 5;
		feather.itemProperties->massKg = 0.01F;
		reg.registerTestDefinition(std::move(feather));
		// Wood: weight (14 at 35 kg / 2.5 kg) binds well below stackSize 40.
		assets::AssetDefinition wood;
		wood.defName = "Wood";
		wood.handsRequired = 2;
		wood.itemProperties = assets::ItemProperties{};
		wood.itemProperties->stackSize = 40;
		wood.itemProperties->massKg = 2.5F;
		reg.registerTestDefinition(std::move(wood));
	}
	void TearDown() override { assets::AssetRegistry::Get().clearDefinitions(); }
};

TEST_F(ArmfulStackClampTest, CappedByStackSizeWhenWeightAllowsMore) {
	Inventory inv = Inventory::createForColonist(); // 35 kg cap
	auto&	  reg = assets::AssetRegistry::Get();
	// Weight would allow ~3500 feathers; the stackSize of 5 is the binding cap.
	EXPECT_EQ(liftArmful(inv, reg, "Feather", 100), 5U);
	ASSERT_TRUE(inv.leftHand.has_value());
	ASSERT_TRUE(inv.rightHand.has_value());
	EXPECT_EQ(inv.leftHand->quantity, 5U);
	EXPECT_EQ(inv.rightHand->quantity, 5U); // mirror in sync
}

TEST_F(ArmfulStackClampTest, CappedByWeightWhenStackAllowsMore) {
	Inventory inv = Inventory::createForColonist();
	auto&	  reg = assets::AssetRegistry::Get();
	// stackSize 40 exceeds the 14 wood that 35 kg allows -> weight still binds (unchanged).
	EXPECT_EQ(liftArmful(inv, reg, "Wood", 100), 14U);
}

TEST_F(ArmfulStackClampTest, GrowsOnlyUpToStackCap) {
	Inventory inv = Inventory::createForColonist();
	auto&	  reg = assets::AssetRegistry::Get();
	EXPECT_EQ(liftArmful(inv, reg, "Feather", 3), 3U); // seat 3
	EXPECT_EQ(liftArmful(inv, reg, "Feather", 5), 2U); // grow toward the 5 cap: only 2 more fit
	EXPECT_EQ(handHeldQuantity(inv, "Feather"), 5U);
}

// ============================================================================
// giveItemToColonist: the canonical hand -> belt -> backpack -> drop cascade a
// freshly crafted item flows through, weight-respecting at every step.
// ============================================================================

class GiveItemCascadeTest : public ::testing::Test {
  protected:
	void SetUp() override {
		auto& reg = assets::AssetRegistry::Get();
		// Axe: one-hand tool. Tools are equipment (excluded from carry weight), so seating is
		// gated only by hand/belt/backpack slots -- the case that matters for a crafted tool.
		assets::AssetDefinition axe;
		axe.defName = "Axe";
		axe.handsRequired = 1;
		axe.category = assets::ItemCategory::Tool;
		axe.itemProperties = assets::ItemProperties{};
		axe.itemProperties->stackSize = 1; // tools don't stack
		axe.itemProperties->massKg = 1.5F;
		reg.registerTestDefinition(std::move(axe));
		// Brick: one-hand cargo (not a tool), heavy, so carry weight binds. 10 kg each against a
		// 35 kg cap -> only 3 fit. Used to prove weight gates the cascade and overflow drops.
		assets::AssetDefinition brick;
		brick.defName = "Brick";
		brick.handsRequired = 1;
		brick.category = assets::ItemCategory::None;
		brick.itemProperties = assets::ItemProperties{};
		brick.itemProperties->stackSize = 10;
		brick.itemProperties->massKg = 10.0F;
		reg.registerTestDefinition(std::move(brick));
	}
	void TearDown() override { assets::AssetRegistry::Get().clearDefinitions(); }

	World world;

	// Collect everything the cascade drops, so a test can assert on overflow.
	struct DropLog {
		uint32_t total = 0;
		void	 operator()(Goods goods) { total += unitsOf(std::move(goods)); }
	};
};

TEST_F(GiveItemCascadeTest, EmptyColonist_GoesToHandFirst) {
	Inventory inv = Inventory::createForColonist();
	auto&	  reg = assets::AssetRegistry::Get();
	DropLog	  drops;
	EXPECT_EQ(giveItemToColonist(inv, reg, makeGoods(world, "Axe", 1), std::ref(drops)), 1U);
	EXPECT_TRUE(inv.isHolding("Axe")); // landed in a hand, not the backpack
	EXPECT_FALSE(inv.hasItem("Axe"));  // backpack untouched
	EXPECT_EQ(drops.total, 0U);
}

TEST_F(GiveItemCascadeTest, FullHands_SpillsToBelt) {
	Inventory inv = Inventory::createForColonist();
	auto&	  reg = assets::AssetRegistry::Get();
	inv.leftHand = stackOf(world, "Axe");
	inv.rightHand = stackOf(world, "Axe"); // both hands occupied (distinct one-hand items)
	DropLog drops;
	EXPECT_EQ(giveItemToColonist(inv, reg, makeGoods(world, "Axe", 1), std::ref(drops)), 1U);
	EXPECT_TRUE(inv.belt[0].has_value()); // spilled to the first belt slot
	EXPECT_EQ(inv.belt[0]->defName, "Axe");
	EXPECT_FALSE(inv.hasItem("Axe")); // not yet in the backpack
	EXPECT_EQ(drops.total, 0U);
}

TEST_F(GiveItemCascadeTest, FullHandsAndBelt_SpillsToBackpack) {
	Inventory inv = Inventory::createForColonist();
	auto&	  reg = assets::AssetRegistry::Get();
	inv.leftHand = stackOf(world, "Axe");
	inv.rightHand = stackOf(world, "Axe");
	inv.belt[0] = stackOf(world, "Axe");
	inv.belt[1] = stackOf(world, "Axe"); // hands + both belt slots full
	DropLog drops;
	EXPECT_EQ(giveItemToColonist(inv, reg, makeGoods(world, "Axe", 1), std::ref(drops)), 1U);
	EXPECT_TRUE(inv.hasItem("Axe")); // backpack catches it
	EXPECT_EQ(inv.getQuantity("Axe"), 1U);
	EXPECT_EQ(drops.total, 0U);
}

TEST_F(GiveItemCascadeTest, NoSlotAnywhere_Drops) {
	Inventory inv = Inventory::createForColonist();
	auto&	  reg = assets::AssetRegistry::Get();
	inv.maxCapacity = 0; // no backpack slots at all
	inv.leftHand = stackOf(world, "Axe");
	inv.rightHand = stackOf(world, "Axe");
	inv.belt[0] = stackOf(world, "Axe");
	inv.belt[1] = stackOf(world, "Axe"); // hands + belt full, backpack has zero slots
	DropLog drops;
	EXPECT_EQ(giveItemToColonist(inv, reg, makeGoods(world, "Axe", 1), std::ref(drops)), 0U);
	EXPECT_EQ(drops.total, 1U); // nowhere to put it -> dropped
}

TEST_F(GiveItemCascadeTest, WeightCapBinds_OverflowDrops) {
	Inventory inv = Inventory::createForColonist(); // 35 kg cap
	auto&	  reg = assets::AssetRegistry::Get();
	DropLog	  drops;
	// 5 bricks at 10 kg each = 50 kg, but only 35 kg fits -> 3 carried, 2 dropped.
	EXPECT_EQ(giveItemToColonist(inv, reg, GoodsForTest::of("Brick", 5), std::ref(drops)), 3U);
	EXPECT_EQ(drops.total, 2U);
	EXPECT_LE(carriedCargoMassKg(inv, reg), 35.0F); // never exceeds the cap
}

TEST_F(GiveItemCascadeTest, OverweightColonist_OutputDropsEntirely) {
	Inventory inv = Inventory::createForColonist();
	auto&	  reg = assets::AssetRegistry::Get();
	// Preload to the cap: 3 bricks (30 kg) leaves 5 kg, not enough for another 10 kg brick.
	addItem(inv, "Brick", 3);
	DropLog drops;
	EXPECT_EQ(giveItemToColonist(inv, reg, GoodsForTest::of("Brick", 1), std::ref(drops)), 0U);
	EXPECT_EQ(drops.total, 1U); // over weight -> the whole output drops
}

// ============================================================================
// stowHeldOneHandItemsToFreeHands: move a held one-hand tool out of the hands (belt ->
// pack -> drop) so both hands are free for a two-hand armful. Reuses the cascade
// fixture's Axe (one-hand tool) and Brick (heavy one-hand cargo).
// ============================================================================

TEST_F(GiveItemCascadeTest, StowHeldTool_GoesToBeltFirst) {
	Inventory inv = Inventory::createForColonist();
	auto&	  reg = assets::AssetRegistry::Get();
	inv.rightHand = stackOf(world, "Axe");
	DropLog drops;
	stowHeldOneHandItemsToFreeHands(inv, reg, std::ref(drops));
	EXPECT_TRUE(inv.hasHandsFree(2)) << "Both hands freed for an armful";
	EXPECT_TRUE(inv.belt[0].has_value() && inv.belt[0]->defName == "Axe") << "Axe parked on the belt";
	EXPECT_EQ(drops.total, 0U);
}

TEST_F(GiveItemCascadeTest, StowHeldTool_BeltFull_FallsBackToPack) {
	Inventory inv = Inventory::createForColonist();
	auto&	  reg = assets::AssetRegistry::Get();
	inv.leftHand = stackOf(world, "Axe");
	inv.belt[0] = stackOf(world, "Axe");
	inv.belt[1] = stackOf(world, "Axe"); // belt full
	DropLog drops;
	stowHeldOneHandItemsToFreeHands(inv, reg, std::ref(drops));
	EXPECT_TRUE(inv.hasHandsFree(2));
	EXPECT_EQ(inv.getQuantity("Axe"), 1U) << "Belt full -> tool stowed to the pack";
	EXPECT_EQ(drops.total, 0U);
}

// Goods on the belt would be counted nowhere and never come off it.
TEST_F(GiveItemCascadeTest, GoodsInAHandGoToThePackAndNeverOnTheBelt) {
	auto&	  reg = assets::AssetRegistry::Get();
	Inventory held = Inventory::createForColonist();
	held.rightHand = ItemStack{"Brick", 1};
	DropLog drops;
	stowHeldOneHandItemsToFreeHands(held, reg, std::ref(drops));
	EXPECT_TRUE(held.hasHandsFree(2));
	EXPECT_EQ(availableQuantity(held, "Brick"), 1U);

	Inventory given = Inventory::createForColonist();
	given.leftHand = stackOf(world, "Axe");
	given.rightHand = stackOf(world, "Axe");
	EXPECT_EQ(giveItemToColonist(given, reg, GoodsForTest::of("Brick", 1), std::ref(drops)), 1U);
	EXPECT_EQ(availableQuantity(given, "Brick"), 1U);
	EXPECT_EQ(drops.total, 0U);
}

// Laden to the cap, he still has a slot for the axe he works with, and doesn't lay it down where anybody could take it.
TEST_F(GiveItemCascadeTest, StowHeldTool_BeltFullAndLaden_StillGoesInThePack) {
	Inventory inv = Inventory::createForColonist();
	auto&	  reg = assets::AssetRegistry::Get();
	inv.rightHand = stackOf(world, "Axe");
	inv.belt[0] = stackOf(world, "Axe");
	inv.belt[1] = stackOf(world, "Axe");
	inv.carryCapacityKg = 31.0F;
	addItem(inv, "Brick", 3); // 1 kg short of the cap, the axe 1.5 kg
	DropLog drops;
	stowHeldOneHandItemsToFreeHands(inv, reg, std::ref(drops));
	EXPECT_EQ(inv.getQuantity("Axe"), 1U);
	EXPECT_EQ(drops.total, 0U);
}

TEST_F(GiveItemCascadeTest, StowHeldTool_NoRoomAnywhere_Drops) {
	Inventory inv = Inventory::createForColonist();
	auto&	  reg = assets::AssetRegistry::Get();
	inv.maxCapacity = 0;			   // no pack slots
	inv.rightHand = stackOf(world, "Axe");
	inv.belt[0] = stackOf(world, "Axe");
	inv.belt[1] = stackOf(world, "Axe"); // belt full
	DropLog drops;
	stowHeldOneHandItemsToFreeHands(inv, reg, std::ref(drops));
	EXPECT_TRUE(inv.hasHandsFree(2)) << "Hand freed even when the tool had to be dropped";
	EXPECT_EQ(drops.total, 1U) << "Nowhere to stow -> dropped on the ground";
}

TEST_F(GiveItemCascadeTest, StowHeldTool_TwoHandArmfulLeftAlone) {
	Inventory inv = Inventory::createForColonist();
	auto&	  reg = assets::AssetRegistry::Get();
	// A Brick is one-hand here, so fake a two-hand armful by registering a bulky def inline.
	assets::AssetDefinition log;
	log.defName = "BulkLog";
	log.handsRequired = 2;
	log.category = assets::ItemCategory::RawMaterial;
	log.itemProperties = assets::ItemProperties{};
	log.itemProperties->stackSize = 40;
	log.itemProperties->massKg = 2.5F;
	reg.registerTestDefinition(std::move(log));
	inv.leftHand = ItemStack{"BulkLog", 5};
	inv.rightHand = ItemStack{"BulkLog", 5}; // a mirrored two-hand armful
	DropLog drops;
	stowHeldOneHandItemsToFreeHands(inv, reg, std::ref(drops));
	// A two-hand armful can't be stowed and isn't in its own way; it stays put.
	EXPECT_EQ(handHeldQuantity(inv, "BulkLog"), 5U) << "Two-hand armful untouched";
	EXPECT_EQ(drops.total, 0U);
}

// ============================================================================
// One-hand units of the same def, one per hand, are two units: counted,
// weighed, and removed individually.
// ============================================================================

TEST_F(HandsTest, OneHandPair_CountsBothUnits) {
	Inventory inv;
	inv.leftHand = ItemStack{"Stick", 1};
	inv.rightHand = ItemStack{"Stick", 1};
	EXPECT_EQ(handHeldQuantity(inv, "Stick"), 2U);
}

TEST_F(HandsTest, OneHandPair_WeighsBothUnits) {
	Inventory inv;
	inv.leftHand = ItemStack{"Stick", 1};
	inv.rightHand = ItemStack{"Stick", 1};
	EXPECT_FLOAT_EQ(carriedCargoMassKg(inv, assets::AssetRegistry::Get()), 1.0F);
}

TEST_F(HandsTest, OneHandPair_RemoveFromHandsTakesOneUnitAtATime) {
	Inventory inv;
	inv.leftHand = ItemStack{"Stick", 1};
	inv.rightHand = ItemStack{"Stick", 1};
	EXPECT_EQ(unitsOf(removeFromHands(inv, "Stick", 1)), 1U);
	EXPECT_EQ(handHeldQuantity(inv, "Stick"), 1U);
	EXPECT_EQ(unitsOf(removeFromHands(inv, "Stick", 5)), 1U);
	EXPECT_FALSE(inv.leftHand.has_value());
	EXPECT_FALSE(inv.rightHand.has_value());
}

TEST_F(HandsTest, RemoveSharedTakesThePackBeforeTheHands) {
	World	  world;
	Inventory inv;
	inv.rightHand = ItemStack{"Stick", 1};
	addItem(inv, "Stick", 2);
	EXPECT_EQ(unitsOf(removeShared(world, inv, "Stick", 2)), 2U);
	EXPECT_EQ(inv.getQuantity("Stick"), 0U);
	EXPECT_EQ(handHeldQuantity(inv, "Stick"), 1U) << "the unit in the hand goes last";
	EXPECT_EQ(unitsOf(removeShared(world, inv, "Stick", 0)), 0U);
	EXPECT_EQ(handHeldQuantity(inv, "Stick"), 1U);
	EXPECT_EQ(unitsOf(removeShared(world, inv, "Stick", 5)), 1U);
	EXPECT_EQ(availableQuantity(inv, "Stick"), 0U);

	// A two-hand armful is one stack mirrored across both hands, and comes off both together.
	inv.leftHand = ItemStack{"Log", 3};
	inv.rightHand = ItemStack{"Log", 3};
	EXPECT_EQ(unitsOf(removeShared(world, inv, "Log", 0)), 0U);
	EXPECT_EQ(unitsOf(removeShared(world, inv, "Log", 2)), 2U);
	ASSERT_TRUE(inv.leftHand.has_value());
	ASSERT_TRUE(inv.rightHand.has_value());
	EXPECT_EQ(inv.leftHand->quantity, 1U);
	EXPECT_EQ(inv.rightHand->quantity, 1U);
	EXPECT_EQ(availableQuantity(inv, "Log"), 1U);
	// One in the pack all the same (addItem does not check the hand class) is counted, and goes first.
	addItem(inv, "Log", 1);
	EXPECT_EQ(unitsOf(removeShared(world, inv, "Log", 1)), 1U);
	EXPECT_EQ(inv.getQuantity("Log"), 0U);
	EXPECT_EQ(handHeldQuantity(inv, "Log"), 1U);
}

TEST_F(HandsTest, TwoHandMirrorStillCountsAndWeighsOnce) {
	Inventory inv;
	inv.leftHand = ItemStack{"Log", 3};
	inv.rightHand = ItemStack{"Log", 3};
	EXPECT_EQ(handHeldQuantity(inv, "Log"), 3U);
	EXPECT_FLOAT_EQ(carriedCargoMassKg(inv, assets::AssetRegistry::Get()), 6.0F);
	EXPECT_FLOAT_EQ(carriedMassKg(inv, assets::AssetRegistry::Get()), 6.0F);
}

TEST_F(HandsTest, AllThatIsCarriedWeighsTheToolsAndTheBeltTheCargoLeavesOut) {
	assets::AssetDefinition axe;
	axe.defName = "Axe";
	axe.category = assets::ItemCategory::Tool;
	axe.itemProperties = assets::ItemProperties{};
	axe.itemProperties->massKg = 1.5F;
	assets::AssetRegistry::Get().registerTestDefinition(std::move(axe));
	Inventory inv;
	inv.leftHand = ItemStack{"Axe", 1};
	inv.rightHand = ItemStack{"Stick", 1};
	inv.belt[1] = ItemStack{"Axe", 1};
	addItem(inv, "Stick", 4);
	EXPECT_FLOAT_EQ(carriedCargoMassKg(inv, assets::AssetRegistry::Get()), 2.5F);
	EXPECT_FLOAT_EQ(carriedMassKg(inv, assets::AssetRegistry::Get()), 5.5F);
}
