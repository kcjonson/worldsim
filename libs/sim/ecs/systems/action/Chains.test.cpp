// The chain runner on synthetic chains, queries, and actions loaded through the real loader (beside the shipped
// actions, which the chains' do steps may name), run by the real AIDecisionSystem, MovementSystem, and ActionSystem.
// One test per requirement on the chain runner (queries-and-chains.md, Requirements on the chain runner), numbered
// R01 to R22, then every step kind, every way a step ends, every primitive started from a `do`, and the claims.

#include "../../ColonyMembership.h"
#include "../../Goods.h"
#include "../AIDecisionSystem.h"
#include "../ActionSystem.h"
#include "../ChainClaims.h"
#include "../ChainWiring.test.h"
#include "../CollisionSystem.h"
#include "../CropSystem.h"
#include "../DeliveryStands.h"
#include "../FootprintRectangle.test.h"
#include "../MarkSystem.h"
#include "../MeshBand.test.h"
#include "../MovementSystem.h"
#include "../NavigationSystem.h"
#include "../OpenLand.test.h"
#include "../PhysicsSystem.h"
#include "../PlacedNothing.test.h"
#include "../ShippedPriorityConfig.test.h"
#include "../StorageGoalSystem.h"
#include "../StripSystem.h"
#include "../ThoughtSystem.h"
#include "../TimeSystem.h"
#include "../WallCollisionSystem.h"
#include "../WeatherSystem.h"
#include <construction/ConstructionPoints.test.h>

#include "../../ChainEntries.h"
#include "../../ClothesChange.h"
#include "../../FieldSeed.test.h"
#include "../../GoalTaskRegistry.h"
#include "../../InventoryMass.h"
#include "../../Ownership.h"
#include "../../ShippedConfig.test.h"
#include "../../SimulationChecksum.h"
#include "../../StorageChanges.h"
#include "../../SyntheticEntries.test.h"
#include "../../TestClimate.test.h"
#include "../../ThoughtTesting.test.h"
#include "../../UniqueItems.h"
#include "../../Wearing.h"
#include "../../WorkPriorities.h"
#include "../../World.h"
#include "../../components/Action.h"
#include "../../components/AgentRadius.h"
#include "../../components/Appearance.h"
#include "../../components/Colonist.h"
#include "../../components/DecisionTrace.h"
#include "../../components/Inventory.h"
#include "../../components/Location.h"
#include "../../components/Memory.h"
#include "../../components/Movement.h"
#include "../../components/NavPath.h"
#include "../../components/Needs.h"
#include "../../components/Packaged.h"
#include "../../components/ResourceStack.h"
#include "../../components/Skills.h"
#include "../../components/SourceReachMemo.h"
#include "../../components/StorageConfiguration.h"
#include "../../components/Structure.h"
#include "../../components/StructureBlueprint.h"
#include "../../components/Task.h"
#include "../../components/Thoughts.h"
#include "../../components/Transform.h"
#include "../../components/WorkQueue.h"
#include "../ChainClaims.h"

#include <assets/AssetRegistry.h>
#include <assets/ConstructionRegistry.h>
#include <assets/RecipeRegistry.h>
#include <assets/figure/FigureDef.h>
#include <construction/ConstructionWorld.h>
#include <construction/CourtyardFloor.test.h>
#include <fields/FieldStore.h>
#include <fields/FieldTestSupport.h>
#include <fields/StripKey.h>
#include <fields/WorkedGround.h>
#include <polygon/Region.h>
#include <ecs/EntityPosition.h>
#include <queries/QueryEvaluator.h>
#include <ticks/Tick.h>
#include <world/coordinates/WorldGrid.h>
#include <world/coordinates/WorldPoint.h>
#include <world/coordinates/WorldPointTestSupport.h>

#include "../../ItemCounts.test.h"

#include <gtest/gtest.h>
#include <test-support/RepoRoot.h>

#include <algorithm>
#include <array>
#include <bit>
#include <cstdint>
#include <cmath>
#include <functional>
#include <filesystem>
#include <initializer_list>
#include <map>
#include <memory>
#include <numeric>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>
#include <ecs/TestPlanetClock.test.h>
#include <ecs/NearPlaces.test.h>
#include <ecs/LandingPoints.test.h>

using ecs::test::fromLanding;
using ecs::test::isNear;
using ecs::test::kLanding;

namespace ecs::test {

	namespace {

		constexpr const char* kChains = R"(<behavior id="chains">
  <query id="water"><from capability="drinkable"/><weigh fact="distance" by="-1"/></query>
  <query id="bush"><from yields="Berry"/><weigh fact="distance" by="-1"/></query>
  <query id="toilet_or_here"><from capability="toilet"/><from place="here" fallback="true"/><weigh fact="distance" by="-1"/></query>
  <query id="ring"><from place="around" minRadius="2" radius="6" count="1"/><exclude fact="distance" above="6"/></query>

  <action id="sip" label="Sip" seconds="60" interruptable="false"><restore need="thirst" amount="40"/></action>
  <action id="rinse" label="Rinse" seconds="60" interruptable="false"><restore need="hygiene" amount="30"/></action>
  <action id="snack" label="Snack" seconds="60" interruptable="false"><consume capability="edible" count="1"/><restore need="hunger" from="nutrition" scale="100"/></action>
  <action id="dawdle" label="Dawdle" seconds="1800" interruptable="true"><restore need="recreation" amount="5"/></action>
  <action id="linger" label="Linger" seconds="1800" interruptable="false"><restore need="recreation" amount="5"/></action>
  <action id="snooze" label="Snooze" seconds="60" interruptable="false"><restore need="energy" amount="40" scaleBy="sleep_quality"/></action>
  <action id="mark" label="Mark" seconds="60" interruptable="false"><spawn def="Misc_BioPile"/></action>
  <action id="slumber" label="Slumber" seconds="60" interruptable="false" asleep="true"><restore need="energy" amount="10"/></action>

  <chain id="drink"><go query="water"/><do action="sip"/></chain>
  <chain id="drink_and_rinse"><go query="water"/><do action="sip"/><do action="rinse"/></chain>
  <chain id="snack_then_settle"><do action="snack"/><need id="digestion" change="-10"/></chain>
  <chain id="dawdle"><go to="target"/><do action="dawdle"/></chain>
  <chain id="dawdle_where_it_stood"><go to="target" follow="false"/><do action="dawdle"/></chain>
  <chain id="dawdle_watching"><go to="target"/><do action="dawdle"><ends on="target_gone"/><ends on="target_left"/></do><need id="hygiene" change="-7"/></chain>
  <chain id="dawdle_in_earshot"><go to="target"/><do action="dawdle"><ends on="target_left" beyond="5"/></do><need id="hygiene" change="-7"/></chain>
  <action id="nibble" label="Nibble" seconds="1800" interruptable="true"><consume capability="edible" count="1"/><restore need="hunger" from="nutrition" scale="100"/></action>
  <chain id="snack_watching"><do action="nibble"><ends on="held_gone"/></do></chain>
  <chain id="linger"><go to="target"/><do action="linger"/></chain>
  <chain id="dawdle_if_hungry"><go to="target"/><do action="dawdle" claims="use" when="need(hunger) &lt; 50"/><do action="linger"/></chain>
  <chain id="only_if_hungry"><do action="dawdle" when="need(hunger) &lt; 50"/></chain>
  <chain id="gather"><go query="bush"/><do action="take" claims="use source_quantity"/></chain>
  <chain id="take_target"><go to="target"/><do action="take" claims="use source_quantity"/></chain>
  <chain id="take_and_drop"><go to="target"/><do action="take" claims="use source_quantity"/><drop/></chain>
  <chain id="take_and_fling"><go to="target"/><do action="take" claims="use source_quantity"/><drop to="ground"/></chain>
  <chain id="relieve"><go query="toilet_or_here"/><do action="mark"/></chain>
  <chain id="sleep"><go query="toilet_or_here"/><do action="snooze"/></chain>
  <chain id="wander"><go query="ring"/></chain>
  <chain id="sip_and_think"><do action="sip"/><think thought="sipped" to="self"/></chain>
  <chain id="fetch_berry"><go to="source"/><do action="pickup" claims="source_quantity"/></chain>
  <chain id="have_berry"><have item="Berry" fetch="fetch_berry"/><do action="snack"/></chain>
  <chain id="run_drink"><run chain="drink"/><need id="hunger" change="5"/></chain>
  <chain id="slumber"><do action="slumber"/></chain>
  <chain id="sip_then_leave"><do action="sip"/><leave_colony/></chain>
  <chain id="deliver"><go to="source"/><do action="pickup" claims="source_quantity"/><go to="destination"/><do action="deposit" claims="inbound in_flight" amount="carried"/></chain>
  <chain id="build"><go to="destination"/><do action="build" claims="slot"/></chain>
  <chain id="tear_down"><go to="destination"/><do action="deconstruct"/></chain>
  <chain id="craft"><go to="destination"/><do action="craft" claims="slot"/></chain>
  <query id="sticks"><from yields="Stick"/><weigh fact="distance" by="-1"/></query>
  <query id="bed_or_here"><from capability="sleepable"/><from place="here" fallback="true"/><weigh fact="distance" by="-1"/></query>
  <chain id="gather_sticks"><go query="sticks"/><do action="take" claims="use"/></chain>
  <chain id="sleep_in_bed"><go query="bed_or_here"/><do action="snooze"/></chain>
  <chain id="cut_and_deliver"><go to="source"/><do action="harvest" claims="use"/><go to="destination"/><do action="deposit" claims="inbound in_flight" amount="carried"/></chain>
  <chain id="take_twice"><go to="target"/><do action="take" claims="use source_quantity"/><go to="source"/><do action="take" claims="use source_quantity"/></chain>
  <chain id="deliver_carried"><go to="destination"/><do action="deposit" claims="inbound in_flight" amount="carried"/></chain>
  <chain id="deliver_for_goal"><go to="destination"/><do action="deposit"/></chain>
  <chain id="go_watching"><go to="target"><ends on="target_gone"/></go><do action="sip"/></chain>
  <chain id="dawdle_claimed"><go to="target"/><do action="dawdle" claims="use"><ends on="target_gone"/></do><do action="linger"/></chain>
  <chain id="take_twice_deliver"><go to="target"/><do action="take" claims="use source_quantity"/><go to="source"/><do action="take" claims="use source_quantity"/><go to="destination"/><do action="deposit" claims="inbound in_flight" amount="carried"/></chain>
  <chain id="take_drop_take_deliver"><go to="target"/><do action="take" claims="use source_quantity"/><drop/><do action="sip"/><go to="source"/><do action="take" claims="use source_quantity"/><go to="destination"/><do action="deposit" claims="inbound in_flight" amount="carried"/></chain>
  <chain id="tool_then_deliver"><go to="target"/><do action="take" claims="use source_quantity"/><go to="source"/><do action="pickup" claims="source_quantity"/><go to="destination"/><do action="deposit" claims="inbound in_flight" amount="carried"/></chain>
  <chain id="take_then_run_deliver"><go to="source"/><do action="pickup" claims="source_quantity"/><run chain="deliver_carried"/></chain>
  <chain id="cut_marked"><go to="source"/><do action="harvest" claims="use"/></chain>
  <query id="beds"><from capability="sleepable"/><weigh fact="distance" by="-1"/></query>
  <action id="doze" label="Doze" seconds="1800" interruptable="true"><restore need="energy" amount="10"/></action>
  <chain id="nap"><go query="beds"/><do action="doze" claims="use"/></chain>
  <query id="stick_containers"><from container="Stick"/><weigh fact="distance" by="-1"/></query>
  <chain id="raid"><go query="stick_containers"/><do action="take" claims="source_quantity"/></chain>
  <query id="nearby_hatchet"><from pile="Hatchet"/><from container="Hatchet"/><weigh fact="distance" by="-1"/><weigh fact="owned_by_self" by="20"/></query>
  <chain id="fetch_hatchet"><go query="nearby_hatchet"/><do action="take" claims="use source_quantity"/></chain>
  <chain id="go_to_destination"><go to="destination"/><do action="linger"/></chain>
</behavior>)";

		/// A `have` naming the goal's item is work's, so it lives in work/; the take group is the shipped one.
		constexpr const char* kWork = R"(<colonyWork>
  <chain id="lift_package"><go to="target"/><do action="pickup_packaged" claims="use"/></chain>
  <chain id="place"><have item="goal" fetch="lift_package"/><go to="destination"/><do action="place_packaged"/></chain>
  <chain id="fetch_for_goal"><go to="source"/><do action="pickup" claims="source_quantity"/></chain>
  <chain id="haul_from_pile"><have item="goal" fetch="fetch_for_goal"/><go to="destination"/><do action="deposit" claims="inbound in_flight" amount="carried"/></chain>
</colonyWork>)";

		/// A creature's needs met by chains, one chain named by both, and an idle row: what the decision offers as chain
		/// options. Only a need's own rows offer it, so every option for these two is one of these chains.
		constexpr const char* kTending = R"(<behavior id="tending" label="Tending">
  <need id="recreation" label="Recreation" seek="50" urgent="25" critical="10"><drains perGameMinute="0.01"/><satisfiedBy chain="unwind"/><satisfiedBy chain="bask"/></need>
  <need id="temperature" label="Temperature" seek="50" urgent="25" critical="10"><drains perGameMinute="0.01"/><satisfiedBy chain="bask"/></need>
  <idle chain="stroll"/>
  <query id="pond"><from capability="drinkable"/><weigh fact="distance" by="-1"/></query>
  <query id="rocks"><from item="Rock"/><weigh fact="distance" by="-1"/></query>
  <action id="relax" label="Relax" seconds="1800" interruptable="true"><restore need="recreation" amount="30"/></action>
  <action id="sun" label="Sun" seconds="120" hands="free" interruptable="false"><restore need="temperature" amount="60"/><restore need="recreation" amount="60"/></action>
  <chain id="unwind"><go query="pond"/><do action="relax"/></chain>
  <chain id="bask"><go query="rocks"/><do action="sun"/></chain>
  <chain id="stroll"><go query="ring"/></chain>
</behavior>)";

		constexpr const char* kTester = R"(<AssetDefinitions><AssetDef><defName>Tester</defName><assetType>simple</assetType>
  <creature mood="false"><behavior id="test/tending"/></creature>
</AssetDef></AssetDefinitions>)";

		/// A creature that eats as the human does, its food in its pack eaten where it stands: a need met at once.
		constexpr const char* kEater = R"(<AssetDefinitions><AssetDef><defName>Eater</defName><assetType>simple</assetType>
  <creature mood="false"><behavior id="human/eating"/></creature>
</AssetDef></AssetDefinitions>)";

		/// kTending's needs with their chains named in the other order, so a creature of it makes its options in the other
		/// order.
		constexpr const char* kTendingBackward = R"(<behavior id="tending_backward" label="Tending">
  <need id="recreation" label="Recreation" seek="50" urgent="25" critical="10"><drains perGameMinute="0.01"/><satisfiedBy chain="bask"/><satisfiedBy chain="unwind"/></need>
  <need id="temperature" label="Temperature" seek="50" urgent="25" critical="10"><drains perGameMinute="0.01"/><satisfiedBy chain="bask"/></need>
</behavior>)";

		constexpr const char* kBackward = R"(<AssetDefinitions><AssetDef><defName>Backward</defName><assetType>simple</assetType>
  <creature mood="false"><behavior id="test/tending_backward"/></creature>
</AssetDef></AssetDefinitions>)";

		/// A need whose one chain cannot start (its relax names goods' claims with no goal to size them), and an idle row.
		constexpr const char* kDooming = R"(<behavior id="dooming" label="Dooming">
  <need id="recreation" label="Recreation" seek="50" urgent="25" critical="10"><drains perGameMinute="0.01"/><satisfiedBy chain="doomed"/></need>
  <idle chain="stroll"/>
  <chain id="doomed"><go query="pond"/><do action="relax" claims="inbound in_flight"/></chain>
</behavior>)";

		constexpr const char* kDoomer = R"(<AssetDefinitions><AssetDef><defName>Doomer</defName><assetType>simple</assetType>
  <creature mood="false"><behavior id="test/dooming"/><behavior id="common/drinking_at_water"/></creature>
</AssetDef></AssetDefinitions>)";

		/// A need whose one chain is a `go` alone, which finishes as it starts for a creature already at its target.
		constexpr const char* kArriving = R"(<behavior id="arriving" label="Arriving">
  <need id="recreation" label="Recreation" seek="50" urgent="25" critical="10"><drains perGameMinute="0.01"/><satisfiedBy chain="arrive"/></need>
  <chain id="arrive"><go query="pond"/></chain>
</behavior>)";

		constexpr const char* kArriver = R"(<AssetDefinitions><AssetDef><defName>Arriver</defName><assetType>simple</assetType>
  <creature mood="false"><behavior id="test/arriving"/></creature>
</AssetDef></AssetDefinitions>)";

		/// An idle row whose chain walks to a drawn point and cannot start (its relax names goods' claims with no goal).
		constexpr const char* kIdling = R"(<behavior id="idling" label="Idling">
  <idle chain="doomed_stroll"/>
  <chain id="doomed_stroll"><go query="ring"/><do action="relax" claims="inbound in_flight"/></chain>
</behavior>)";

		constexpr const char* kIdler = R"(<AssetDefinitions><AssetDef><defName>Idler</defName><assetType>simple</assetType>
  <creature mood="false"><behavior id="test/idling"/><behavior id="common/wandering"/></creature>
</AssetDef></AssetDefinitions>)";

		/// Rows with conditions: recreation's chain offered while the creature is cold, another whose condition reads an
		/// attribute the test creatures lack (Unknown), temperature naming the same chain only while recreation is very
		/// low, and two idle rows, the first offered while the creature is not cold.
		constexpr const char* kChoosing = R"(<behavior id="choosing" label="Choosing">
  <need id="recreation" label="Recreation" seek="50" urgent="25" critical="10"><drains perGameMinute="0.01"/><satisfiedBy chain="unwind" when="need(temperature) &lt; 50"/><satisfiedBy chain="bask" when="attribute(sanity) >= 0"/></need>
  <need id="temperature" label="Temperature" seek="50" urgent="25" critical="10"><drains perGameMinute="0.01"/><satisfiedBy chain="unwind" when="need(recreation) &lt; 20"/></need>
  <idle chain="stroll" when="need(temperature) >= 50"/>
  <idle chain="amble"/>
  <chain id="amble"><go query="ring"/></chain>
</behavior>)";

		constexpr const char* kChooser = R"(<AssetDefinitions><AssetDef><defName>Chooser</defName><assetType>simple</assetType>
  <creature mood="false"><behavior id="test/choosing"/></creature>
</AssetDef></AssetDefinitions>)";

		/// Two needs with a chain each and one chain for both, which each need's row offers while the other seeks too, all
		/// walking to a place the ring draws; a third need met at the pond, which shares no need with them; and a chain both
		/// of the first two name, also at the pond.
		constexpr const char* kPairing = R"xml(<behavior id="pairing" label="Pairing">
  <need id="recreation" label="Recreation" seek="50" urgent="25" critical="10"><drains perGameMinute="0.01"/><satisfiedBy chain="rest_alone"/><satisfiedBy chain="rest_and_warm" when="seeking(temperature)"/><satisfiedBy chain="soak"/></need>
  <need id="temperature" label="Temperature" seek="50" urgent="25" critical="10"><drains perGameMinute="0.01"/><satisfiedBy chain="warm_alone"/><satisfiedBy chain="rest_and_warm" when="seeking(recreation)"/><satisfiedBy chain="soak"/></need>
  <need id="hygiene" label="Hygiene" seek="50" urgent="25" critical="10"><drains perGameMinute="0.01"/><satisfiedBy chain="scrub"/></need>
  <action id="rest" label="Rest" seconds="120" interruptable="false"><restore need="recreation" amount="60"/></action>
  <action id="warm" label="Warm" seconds="120" interruptable="false"><restore need="temperature" amount="60"/></action>
  <action id="rest_and_warm" label="Rest and warm" seconds="120" interruptable="false"><restore need="recreation" amount="60"/><restore need="temperature" amount="60"/></action>
  <action id="scrub" label="Scrub" seconds="120" interruptable="false"><restore need="hygiene" amount="60"/></action>
  <chain id="rest_alone"><go query="ring"/><do action="rest"/></chain>
  <chain id="warm_alone"><go query="ring"/><do action="warm"/></chain>
  <chain id="rest_and_warm"><go query="ring"/><do action="rest_and_warm"/></chain>
  <chain id="scrub"><go query="pond"/><do action="scrub"/></chain>
  <chain id="soak"><go query="pond"/><do action="rest_and_warm"/></chain>
</behavior>)xml";

		constexpr const char* kPairer = R"(<AssetDefinitions><AssetDef><defName>Pairer</defName><assetType>simple</assetType>
  <creature mood="false"><behavior id="test/pairing"/><behavior id="common/wandering"/></creature>
</AssetDef></AssetDefinitions>)";

		/// A creature that does nothing but wander, looking for better every half second of play while it walks.
		constexpr const char* kWanderer = R"(<AssetDefinitions><AssetDef><defName>Wanderer</defName><assetType>simple</assetType>
  <creature mood="false"><behavior id="common/wandering"/></creature>
</AssetDef></AssetDefinitions>)";

		/// kPairing's two needs, whose chain for both cannot start (its action names goods' claims with no goal to size them).
		constexpr const char* kPairingDoomed = R"xml(<behavior id="pairing_doomed" label="Pairing">
  <need id="recreation" label="Recreation" seek="50" urgent="25" critical="10"><drains perGameMinute="0.01"/><satisfiedBy chain="rest_alone"/><satisfiedBy chain="doomed_both" when="seeking(temperature)"/></need>
  <need id="temperature" label="Temperature" seek="50" urgent="25" critical="10"><drains perGameMinute="0.01"/><satisfiedBy chain="warm_alone"/><satisfiedBy chain="doomed_both" when="seeking(recreation)"/></need>
  <chain id="doomed_both"><go query="ring"/><do action="rest_and_warm" claims="inbound in_flight"/></chain>
</behavior>)xml";

		constexpr const char* kDoomedPairer = R"(<AssetDefinitions><AssetDef><defName>DoomedPairer</defName><assetType>simple</assetType>
  <creature mood="false"><behavior id="test/pairing_doomed"/></creature>
</AssetDef></AssetDefinitions>)";

		/// A need whose one chain walks twice, each leg to a target its own query picks: a sip at the pond, then a rest at
		/// a rock.
		constexpr const char* kTwoLegs = R"(<behavior id="two_legs" label="Two legs">
  <need id="recreation" label="Recreation" seek="50" urgent="25" critical="10"><drains perGameMinute="0.01"/><satisfiedBy chain="pond_then_rock"/></need>
  <chain id="pond_then_rock"><go query="pond"/><do action="sip"/><go query="rocks"/><do action="relax"/></chain>
</behavior>)";

		constexpr const char* kTwoLegger = R"(<AssetDefinitions><AssetDef><defName>TwoLegger</defName><assetType>simple</assetType>
  <creature mood="false"><behavior id="test/two_legs"/></creature>
</AssetDef></AssetDefinitions>)";

		/// Work the colony's goals offer as chain options: sticks fetched from a pile to a site that wants them.
		constexpr const char* kSupplyWork = R"(<colonyWork>
  <row id="hauling" label="Hauling"/>
  <work id="supply_site" goal="build" category="hauling" rung="opportunistic_work"><source query="pile_for_goal"/><chain id="haul_from_pile"/></work>
  <work id="cut_for_site" goal="build" category="hauling" rung="opportunistic_work"><source query="cut_for_goal"/><chain id="test/cut_and_deliver"/></work>
  <query id="pile_for_goal"><from pile="goal"/><weigh fact="distance" by="-1"/></query>
  <query id="cut_for_goal"><from yields="goal"/><weigh fact="distance" by="-1"/></query>
  <work id="carry_sticks_in" goal="root" source="carried" category="hauling" rung="opportunistic_work"><chain id="test/deliver_carried"/></work>
  <!-- Stocking work on committed_work, so it outranks the hand-written haul the same storage goal offers. -->
  <work id="stock_from_pile" goal="haul" category="hauling" rung="committed_work"><source query="pile_for_goal"/><chain id="haul_from_pile"/></work>
  <work id="cut_for_stock" goal="haul" category="hauling" rung="committed_work"><source query="cut_for_goal"/><chain id="test/cut_and_deliver"/></work>
  <work id="bring_package" goal="place_packaged" category="hauling" rung="opportunistic_work" carrying="Bringing {}"><chain id="place"/></work>
</colonyWork>)";

		/// A gathering's legs as work entries with `gathers`: a cut and a pile pickup for a build site's due materials, the
		/// carry-in of what a colonist carries toward any root, a pile pickup stocking a storage container (on
		/// committed_work, so it outranks the hand-written haul the same storage goal offers), and a build that brings no goods.
		constexpr const char* kGatheringWork = R"(<colonyWork>
  <row id="gathering" label="Gathering"/>
  <work id="gather_cut" goal="build" category="gathering" rung="opportunistic_work" gathers="true"><source query="gathered_cut"/><chain id="test/cut_and_deliver"/></work>
  <work id="gather_pile" goal="build" category="gathering" rung="opportunistic_work" gathers="true"><source query="gathered_pile"/><chain id="haul_from_pile"/></work>
  <work id="gather_in" goal="root" source="carried" category="gathering" rung="opportunistic_work" gathers="true"><chain id="test/deliver_carried"/></work>
  <work id="stock_by_priority" goal="haul" category="gathering" rung="committed_work" gathers="true"><source query="gathered_pile"/><chain id="haul_from_pile"/></work>
  <work id="raise" goal="build" category="gathering" rung="committed_work"><chain id="test/build"/></work>
  <work id="stock_cut" goal="haul" category="gathering" rung="committed_work" gathers="true"><source query="gathered_cut"/><chain id="test/cut_and_deliver"/></work>
  <work id="pull_with_gathers" goal="haul" category="gathering" rung="committed_work" gathers="true"><source query="other_containers"/><chain id="haul_from_container"/></work>
  <query id="gathered_cut"><from yields="goal"/><weigh fact="marked" by="9000"/><weigh fact="trip_seconds" by="-1"/></query>
  <query id="gathered_pile"><from pile="goal"/><weigh fact="trip_seconds" by="-1"/></query>
  <query id="other_containers"><from container="goal"/><weigh fact="distance" by="-1"/></query>
  <chain id="withdraw_for_goal"><go to="source"/><do action="take" claims="source_quantity"/></chain>
  <chain id="haul_from_container"><have item="goal" fetch="withdraw_for_goal"/><go to="destination"/><do action="deposit" claims="inbound in_flight" amount="carried"/></chain>
  <chain id="stand_at_destination"><go to="destination"/></chain>
</colonyWork>)";

		/// The pull between storage containers as a work entry without `gathers`, from a storage container of strictly lower
		/// priority than the destination, and a gathering's carry-in; both on committed_work, so they outrank the
		/// hand-written pull and carry-in the same storage goal offers.
		constexpr const char* kPullWork = R"(<colonyWork>
  <row id="pulling" label="Pulling"/>
  <work id="pull_up" goal="haul" category="pulling" rung="committed_work"><source query="lower_container"/><chain id="pull_from_container"/></work>
  <work id="carry_up" goal="root" source="carried" category="pulling" rung="committed_work" gathers="true"><chain id="test/deliver_carried"/></work>
  <work id="cut_to_stock" goal="haul" category="pulling" rung="committed_work" gathers="true"><source query="cut_yield"/><chain id="test/cut_and_deliver"/></work>
  <work id="stock_pile" goal="haul" category="pulling" rung="committed_work" gathers="true"><source query="pile_by_trip"/><chain id="haul_from_pile"/></work>
  <query id="cut_yield"><from yields="goal"/><weigh fact="distance" by="-1"/></query>
  <query id="pile_by_trip"><from pile="goal"/><weigh fact="distance" by="-1"/><weigh fact="destination_distance" by="-1"/></query>
  <query id="lower_container"><from container="goal"/><exclude fact="below_destination" below="1"/><weigh fact="distance" by="-1"/><weigh fact="destination_distance" by="-1"/></query>
  <chain id="withdraw_from_container"><go to="source"/><do action="withdraw" claims="source_quantity"/></chain>
  <chain id="pull_from_container"><have item="goal" fetch="withdraw_from_container"/><go to="destination"/><do action="deposit" claims="inbound in_flight" amount="carried"/></chain>
</colonyWork>)";

		/// A fetch for a build site with `gathers` whose source query reads storage containers beside piles.
		constexpr const char* kEitherSourceWork = R"(<colonyWork>
  <row id="fetching" label="Fetching"/>
  <work id="fetch_either" goal="build" category="fetching" rung="committed_work" gathers="true"><source query="pile_or_container"/><chain id="haul_either"/></work>
  <query id="pile_or_container"><from pile="goal"/><from container="goal"/><weigh fact="distance" by="-1"/></query>
  <chain id="take_either"><go to="source"/><do action="take" claims="source_quantity"/></chain>
  <chain id="haul_either"><have item="goal" fetch="take_either"/><go to="destination"/><do action="deposit" claims="inbound in_flight" amount="carried"/></chain>
</colonyWork>)";

		/// A gathering's cut stocking a storage container, and a carry-in whose chain finishes where the destination is: a
		/// hand-over that does not run.
		constexpr const char* kHandOverWork = R"(<colonyWork>
  <row id="handing" label="Handing"/>
  <work id="stock_cut_on" goal="haul" category="handing" rung="committed_work" gathers="true"><source query="any_cut"/><chain id="test/cut_and_deliver"/></work>
  <work id="arrive_in" goal="root" source="carried" category="handing" rung="committed_work" gathers="true"><chain id="arrive_at_destination"/></work>
  <query id="any_cut"><from yields="goal"/><weigh fact="distance" by="-1"/></query>
  <chain id="arrive_at_destination"><go to="destination"/></chain>
</colonyWork>)";

		/// A pull whose walk to its source is picked by its query, which a walking chain asks again when its source is taken.
		constexpr const char* kRequeryPullWork = R"(<colonyWork>
  <row id="pulling" label="Pulling"/>
  <work id="pull_by_query" goal="haul" category="pulling" rung="committed_work"><chain id="pull_picked_on_the_way"/></work>
  <query id="lower_container_go"><from container="goal"/><exclude fact="below_destination" below="1"/><weigh fact="distance" by="-1"/></query>
  <chain id="withdraw_where_picked"><go query="lower_container_go"/><do action="withdraw" claims="source_quantity"/></chain>
  <chain id="pull_picked_on_the_way"><have item="goal" fetch="withdraw_where_picked"/><go to="destination"/><do action="deposit" claims="inbound in_flight" amount="carried"/></chain>
</colonyWork>)";

		/// The gathering's legs and the pull with the texts the hand-written builders print, by status and by the kind of
		/// root: a cut for a harvest goal, a pile pickup for a haul goal (a craft's fetch or a storage container's), a pile
		/// pickup for a build site, the carry-in toward any root, and the pull. All on committed_work.
		constexpr const char* kTextWork = R"xml(<colonyWork>
  <row id="texts" label="Texts"/>
  <work id="text_cut" goal="harvest" category="texts" rung="committed_work" gathers="true" label="Cutting {source} for {item}"
        noRoom="Cutting for {item} (no room to carry it)" noRoomForCut="Cutting for {item} (too little room left for another cut)"
        noContainerRoomForCut="Cutting for {item} (too little room in the storage container for another cut)"
        regrowing="Cutting {source} for {item} (regrowing)" card="Harvesting" delivering="Delivering {item}" deliveringCard="Hauling">
    <source query="text_cut_source"/><chain id="test/cut_and_deliver"/>
  </work>
  <work id="text_pile" goal="haul" category="texts" rung="committed_work" gathers="true">
    <text root="craft" label="Fetching {item} for crafting" noRoom="Fetching for crafting ({item}: no room to carry it)"/>
    <text root="storage" label="Hauling {item} to storage" noRoom="Hauling to storage ({item}: no room to carry it)"/>
    <source query="text_pile_source"/><chain id="haul_from_pile"/>
  </work>
  <work id="text_site_pile" goal="build" category="texts" rung="committed_work" gathers="true" label="Fetching {item} for a build site"
        noRoom="Fetching {item} for a build site (no room to carry it)"><source query="text_pile_source"/><chain id="haul_from_pile"/></work>
  <work id="text_carry_in" goal="root" source="carried" category="texts" rung="committed_work" gathers="true">
    <text root="build" label="Delivering {item} to build site"/>
    <text root="craft" label="Delivering {item} to crafting station"/>
    <text root="storage" label="Stocking {item} into storage"/>
    <chain id="test/deliver_carried"/>
  </work>
  <work id="text_pull" goal="haul" category="texts" rung="committed_work" label="Pulling {item} from other storage"
        noRoom="Pulling from other storage ({item}: no room to carry it)"><source query="text_lower_source"/><chain id="text_pull_up"/></work>
  <query id="text_cut_source"><from yields="goal"/><weigh fact="distance" by="-1"/></query>
  <query id="text_pile_source"><from pile="goal"/><weigh fact="distance" by="-1"/></query>
  <query id="text_lower_source"><from container="goal"/><exclude fact="below_destination" below="1"/><weigh fact="distance" by="-1"/></query>
  <chain id="text_withdraw"><go to="source"/><do action="withdraw" claims="source_quantity"/></chain>
  <chain id="text_pull_up"><have item="goal" fetch="text_withdraw"/><go to="destination"/><do action="deposit" claims="inbound in_flight" amount="carried"/></chain>
</colonyWork>)xml";

		/// A field's strips, each taken by what it costs, and one whose start fails: what it does names goods' claims, and
		/// tilling brings none.
		constexpr const char* kTillWork = R"(<colonyWork>
  <row id="tilling" label="Tilling"/>
  <work id="till" goal="till" category="tilling" rung="committed_work"><source query="open_strip"/><chain id="till"/></work>
  <query id="open_strip"><from goal="strips"/><weigh fact="trip_seconds" by="-1"/></query>
  <chain id="till"><go to="source"/><do action="turn_soil" claims="use"/></chain>
  <action id="turn_soil" label="Turn soil" seconds="7200" interruptable="true"><restore need="recreation" amount="5"/></action>
</colonyWork>)";
		/// A whole strip is 1,000 game seconds' work to somebody of level 10, and 1,800 to one who never did any.
		constexpr const char* kRealTillWork = R"(<colonyWork>
  <row id="tilling" label="Tilling"/>
  <work id="till" goal="till" category="tilling" rung="committed_work"><source query="open_strip"/><chain id="till"/></work>
  <query id="open_strip"><from goal="strips"/><weigh fact="trip_seconds" by="-1"/></query>
  <chain id="till"><go to="source"/><do action="turn_soil" claims="use"/></chain>
  <action id="turn_soil" label="Turn soil" interruptable="true" pays="along"><till squareMetersPerHour="36" stubbleSquareMetersPerHour="144" skill="Farming"/></action>
</colonyWork>)";
		/// Reaping what is ripe, and tilling again where it stood.
		constexpr const char* kReapAndTillWork = R"(<colonyWork>
  <row id="reaping" label="Reaping"/>
  <work id="till" goal="till" category="reaping" rung="committed_work"><source query="ripe_strip"/><chain id="till"/></work>
  <work id="reap_field" goal="reap" category="reaping" rung="committed_work"><source query="ripe_strip"/><chain id="reap_strip"/></work>
  <query id="ripe_strip"><from goal="strips"/><weigh fact="trip_seconds" by="-1"/><weigh fact="past_ripe" by="600"/></query>
  <chain id="till"><go to="source"/><do action="turn_soil" claims="use"/></chain>
  <chain id="reap_strip"><go to="source"/><do action="cut_strip" claims="use"/></chain>
  <action id="turn_soil" label="Turn soil" interruptable="true" pays="along"><till squareMetersPerHour="36" stubbleSquareMetersPerHour="144" skill="Farming"/></action>
  <action id="cut_strip" label="Cut" interruptable="true" pays="along"><reap squareMetersPerHour="36" skill="Farming"/></action>
</colonyWork>)";
		/// Tilling at the real rate beside stocking on its own rung, as shipped.
		constexpr const char* kTillAndStockWork = R"(<colonyWork>
  <row id="tilling" label="Tilling"/>
  <work id="till" goal="till" category="tilling" rung="committed_work"><source query="open_strip"/><chain id="till"/></work>
  <work id="stock_pile" goal="haul" category="tilling" rung="opportunistic_work" gathers="true"><source query="pile_by_trip"/><chain id="haul_from_pile"/></work>
  <work id="stock_in" goal="root" source="carried" category="tilling" rung="opportunistic_work" gathers="true"><chain id="test/deliver_carried"/></work>
  <query id="open_strip"><from goal="strips"/><weigh fact="trip_seconds" by="-1"/></query>
  <query id="pile_by_trip"><from pile="goal"/><weigh fact="trip_seconds" by="-1"/></query>
  <chain id="till"><go to="source"/><do action="turn_soil" claims="use"/></chain>
  <action id="turn_soil" label="Turn soil" interruptable="true" pays="along"><till squareMetersPerHour="36" skill="Farming"/></action>
</colonyWork>)";
		constexpr const char* kDoomedTillWork = R"(<colonyWork>
  <row id="tilling" label="Tilling"/>
  <work id="till" goal="till" category="tilling" rung="committed_work"><source query="open_strip"/><chain id="till"/></work>
  <query id="open_strip"><from goal="strips"/><weigh fact="trip_seconds" by="-1"/></query>
  <chain id="till"><go to="source"/><do action="turn_soil" claims="use inbound in_flight"/></chain>
  <action id="turn_soil" label="Turn soil" seconds="7200" interruptable="true"><restore need="recreation" amount="5"/></action>
</colonyWork>)";
		/// kRealTillWork and kSowWork together.
		constexpr const char* kTillAndSowWork = R"(<colonyWork>
  <row id="sowing" label="Sowing"/>
  <work id="till" goal="till" category="sowing" rung="committed_work"><source query="open_strip"/><chain id="till"/></work>
  <work id="sow" goal="sow" category="sowing" rung="committed_work"><source query="open_strip"/><chain id="sow"/></work>
  <query id="open_strip"><from goal="strips"/><weigh fact="trip_seconds" by="-1"/></query>
  <query id="seed_to_get"><from container="goal"/><weigh fact="trip_seconds" by="-1"/></query>
  <chain id="till"><go to="source"/><do action="turn_soil" claims="use"/></chain>
  <chain id="sow"><have item="seed" fetch="get_seed"/><go to="source"/><do action="sow_strip" claims="use inbound in_flight"/></chain>
  <chain id="get_seed"><go query="seed_to_get"/><do action="withdraw" claims="source_quantity"/></chain>
  <action id="turn_soil" label="Turn soil" interruptable="true" pays="along"><till squareMetersPerHour="36" skill="Farming"/></action>
  <action id="sow_strip" label="Sow" interruptable="true" pays="along"><sow squareMetersPerHour="36" skill="Farming"/></action>
</colonyWork>)";
		/// Sowing at the pace kRealTillWork tills, the seed for a strip fetched first as shipped.
		constexpr const char* kSowWork = R"(<colonyWork>
  <row id="sowing" label="Sowing"/>
  <work id="sow" goal="sow" category="sowing" rung="committed_work"><source query="open_strip"/><chain id="sow"/></work>
  <query id="open_strip"><from goal="strips"/><weigh fact="trip_seconds" by="-1"/></query>
  <query id="seed_to_get"><from container="goal"/><weigh fact="trip_seconds" by="-1"/></query>
  <chain id="sow"><have item="seed" fetch="get_seed"/><go to="source"/><do action="sow_strip" claims="use inbound in_flight"/></chain>
  <chain id="get_seed"><go query="seed_to_get"/><do action="withdraw" claims="source_quantity"/></chain>
  <action id="sow_strip" label="Sow" interruptable="true" pays="along"><sow squareMetersPerHour="36" skill="Farming"/></action>
</colonyWork>)";
		/// The cut for a field's seed, whose own chain leaves it where it was cut.
		constexpr const char* kSeedWork = R"(<colonyWork>
  <row id="seeding" label="Seeding"/>
  <work id="gather_seed" goal="seed" category="seeding" rung="opportunistic_work"><source query="wild_seed"/><chain id="cut_and_leave"/></work>
  <query id="wild_seed"><from yields="goal"/><weigh fact="trip_seconds" by="-1"/></query>
  <chain id="cut_and_leave"><go to="source"/><do action="harvest" claims="use"/><drop to="ground"/></chain>
</colonyWork>)";
		constexpr const char* kFieldhand = R"(<AssetDefinitions><AssetDef><defName>Fieldhand</defName><assetType>simple</assetType>
  <creature mood="false"><behavior id="human/sleeping"/><behavior id="human/dressing"/><behavior id="common/drinking_at_water"/></creature>
</AssetDef></AssetDefinitions>)";

		/// The tests' thought, and the one the shipped hold it together's chain gives, which the shipped behaviors bring.
		constexpr std::string_view kThoughts = R"(
  <thought id="sipped" label="Sipped" importance="trivial"><feeling is="content"/></thought>
)";

		constexpr float kTick = 0.1F;

		/// The chains above with the shipped actions, run on a headless world: the AI decides (no nav mesh, so movement
		/// follows its target straight), MovementSystem walks, ActionSystem runs the chains.
		class ChainsTest : public ::testing::Test {
		  protected:
			void SetUp() override {
				ASSERT_TRUE(loadShippedPriorityConfig());
				GoalTaskRegistry::Get().clear();
				registerDefinitions();

				entries.emplace(
					"chains",
					ecs::testing::SyntheticEntryOptions{
						.definitions = ecs::testing::SyntheticDefinitions::RegistryThenShipped,
						.shippedFolders = {"behaviors", "actions"},
						.creatures = {"Tester", "Eater", "Backward", "Doomer", "Arriver", "Idler", "Chooser", "Pairer", "DoomedPairer", "TwoLegger", "Wanderer", "Fieldhand"},
					}
				);
				entries->write("behaviors/test/chains.xml", kChains);
				entries->write("behaviors/test/tending.xml", kTending);
				entries->write("behaviors/test/tending_backward.xml", kTendingBackward);
				entries->write("behaviors/test/dooming.xml", kDooming);
				entries->write("creatures/Tester/Tester.xml", kTester);
				entries->write("creatures/Eater/Eater.xml", kEater);
				entries->write("creatures/Backward/Backward.xml", kBackward);
				entries->write("creatures/Doomer/Doomer.xml", kDoomer);
				entries->write("behaviors/test/arriving.xml", kArriving);
				entries->write("creatures/Arriver/Arriver.xml", kArriver);
				entries->write("behaviors/test/idling.xml", kIdling);
				entries->write("creatures/Idler/Idler.xml", kIdler);
				entries->write("behaviors/test/choosing.xml", kChoosing);
				entries->write("creatures/Chooser/Chooser.xml", kChooser);
				entries->write("behaviors/test/pairing.xml", kPairing);
				entries->write("creatures/Pairer/Pairer.xml", kPairer);
				entries->write("behaviors/test/pairing_doomed.xml", kPairingDoomed);
				entries->write("creatures/DoomedPairer/DoomedPairer.xml", kDoomedPairer);
				entries->write("behaviors/test/two_legs.xml", kTwoLegs);
				entries->write("creatures/TwoLegger/TwoLegger.xml", kTwoLegger);
				entries->write("creatures/Wanderer/Wanderer.xml", kWanderer);
				entries->write("creatures/Fieldhand/Fieldhand.xml", kFieldhand);
				entries->write("work/test_work.xml", kWork);
				if (supplyWork) {
					entries->write("work/test_supply.xml", kSupplyWork);
				}
				if (gatheringWork) {
					entries->write("work/test_gathering.xml", kGatheringWork);
				}
				if (extraWork != nullptr) {
					entries->write("work/test_extra.xml", extraWork);
				}
				if (extraOrders != nullptr) {
					entries->write("orders/test_orders.xml", extraOrders);
				}
				assets::EntryLoad loaded = entries->load();
				ASSERT_TRUE(loaded.errors.empty()) << ::testing::PrintToString(loaded.errors);
				library = std::move(loaded.library);
				ActionEntriesLoad actions = resolveActionEntries(library);
				ASSERT_TRUE(actions.errors.empty()) << ::testing::PrintToString(actions.errors);
				actionEntries = std::move(actions.actions);
				thoughts = std::make_unique<ecs::testing::TestThoughtTypes>(std::string(kThoughts) + std::string(ecs::testing::kShippedThinkThoughts));
				ASSERT_TRUE(thoughts->errors.empty()) << ::testing::PrintToString(thoughts->errors);
				wired = ecs::testing::WiredChains::of(library, actionEntries, &thoughts->types, thoughts->vocabulary);
				ASSERT_TRUE(wired.errors.empty()) << ::testing::PrintToString(wired.errors);
				buildWorld();
			}

			/// A fresh headless world of the systems above, empty of entities.
			void buildWorld() {
				world = std::make_unique<World>();
				world->registerSystem<TimeSystem>(testPlanetClock());
				ai = &world->registerSystem<AIDecisionSystem>(assets::AssetRegistry::Get(), assets::RecipeRegistry::Get());
				world->registerSystem<MovementSystem>();
				world->registerSystem<PhysicsSystem>();
				actionSystem = &world->registerSystem<ActionSystem>(actionEntries);
				world->registerSystem<ThoughtSystem>(thoughts->types);
				ecs::testing::wireChains(*world, library, wired, regrowing);
				actionSystem->setDropResourceCallback(countedDrops([this](const std::string& defName, world::WorldPoint at, uint32_t quantity, world::WorldPoint) {
				const glm::vec2 landed = world::offset(kLanding, at);
				const float		x = landed.x;
				const float		y = landed.y;
					dropped.emplace_back(defName, quantity);
					droppedAt.emplace_back(x, y);
				}));
				actionSystem->addActionObserver([this](const ActionEvent& event) {
					(event.moment == ActionMoment::Started ? started : finished).push_back(library.actions[event.action.index].id);
				});
			}

			void TearDown() override {
				world.reset();
				wired.evaluator.reset();
				assets::AssetRegistry::Get().clearDefinitions();
				assets::RecipeRegistry::Get().clear();
				GoalTaskRegistry::Get().clear();
				entries.reset();
			}

			static void registerDefinitions() {
				auto&					registry = assets::AssetRegistry::Get();
				assets::AssetDefinition berry;
				berry.defName = "Berry";
				berry.label = "Berry";
				berry.itemProperties = assets::ItemProperties{};
				berry.itemProperties->stackSize = 20;
				berry.itemProperties->edible = assets::EdibleCapability{0.3F, 50.0F, true};
				berry.capabilities.carryable = assets::CarryableCapability{.quantity = 5};
				registry.registerTestDefinition(std::move(berry));
				assets::AssetDefinition bush;
				bush.defName = "BerryBush";
				bush.capabilities.harvestable = assets::HarvestableCapability{
					.yieldDefName = "Berry",
					.amountMin = 3,
					.amountMax = 3,
					.durability = 10.0F,
					.destructive = false,
					.regrowthTime = 60.0F
				};
				registry.registerTestDefinition(std::move(bush));
				assets::AssetDefinition pond;
				pond.defName = "Pond";
				pond.capabilities.drinkable = assets::DrinkableCapability{};
				registry.registerTestDefinition(std::move(pond));
				assets::AssetDefinition rock;
				rock.defName = "Rock";
				registry.registerTestDefinition(std::move(rock));
				assets::AssetDefinition stick;
				stick.defName = "Stick";
				stick.label = "Stick";
				stick.itemProperties = assets::ItemProperties{};
				stick.itemProperties->stackSize = 20;
				stick.capabilities.carryable = assets::CarryableCapability{.quantity = 4};
				registry.registerTestDefinition(std::move(stick));
				assets::AssetDefinition container;
				container.defName = "StorageContainer";
				container.capabilities.storage = assets::StorageCapability{};
				registry.registerTestDefinition(std::move(container));
				assets::AssetDefinition crate;
				crate.defName = "Crate";
				registry.registerTestDefinition(std::move(crate));
				assets::AssetDefinition stickBush;
				stickBush.defName = "StickBush";
				stickBush.capabilities.harvestable = assets::HarvestableCapability{
					.yieldDefName = "Stick",
					.amountMin = 5,
					.amountMax = 5,
					.durability = 10.0F,
					.destructive = false,
					.regrowthTime = 60.0F
				};
				registry.registerTestDefinition(std::move(stickBush));
				assets::AssetDefinition ironTree;
				ironTree.defName = "IronTree";
				ironTree.capabilities.harvestable =
					assets::HarvestableCapability{.yieldDefName = "Stick", .durability = 10.0F, .requiredToolType = "Axe"};
				registry.registerTestDefinition(std::move(ironTree));
				for (const char* name : {"Log", "Boulder"}) {
					assets::AssetDefinition armful;
					armful.defName = name;
					armful.label = name;
					armful.itemProperties = assets::ItemProperties{};
					armful.itemProperties->stackSize = 10;
					armful.handsRequired = 2;
					registry.registerTestDefinition(std::move(armful));
				}
				// A carryable two-hand material at 2.5 kg a unit: a full armful is 14 on a colonist's carry.
				assets::AssetDefinition timber;
				timber.defName = "Timber";
				timber.label = "Timber";
				timber.itemProperties = assets::ItemProperties{};
				timber.itemProperties->stackSize = 40;
				timber.itemProperties->massKg = 2.5F;
				timber.handsRequired = 2;
				timber.capabilities.carryable = assets::CarryableCapability{.quantity = 1};
				registry.registerTestDefinition(std::move(timber));
				assets::AssetDefinition tree;
				tree.defName = "Tree";
				tree.capabilities.harvestable = assets::HarvestableCapability{
					.yieldDefName = "Log", .amountMin = 3, .amountMax = 3, .durability = 10.0F, .destructive = true
				};
				registry.registerTestDefinition(std::move(tree));
				// A cut that takes the whole thing, so a gathering's next cut is of another.
				assets::AssetDefinition stickTree;
				stickTree.defName = "StickTree";
				stickTree.capabilities.harvestable = assets::HarvestableCapability{
					.yieldDefName = "Stick", .amountMin = 3, .amountMax = 3, .durability = 10.0F, .destructive = true
				};
				registry.registerTestDefinition(std::move(stickTree));
				// Goods with a weight, so a carry fills.
				assets::AssetDefinition pebble;
				pebble.defName = "Pebble";
				pebble.label = "Pebble";
				pebble.itemProperties = assets::ItemProperties{};
				pebble.itemProperties->stackSize = 40;
				pebble.itemProperties->massKg = 1.0F;
				pebble.capabilities.carryable = assets::CarryableCapability{.quantity = 1};
				registry.registerTestDefinition(std::move(pebble));
				assets::AssetDefinition pebbleRock;
				pebbleRock.defName = "PebbleRock";
				pebbleRock.capabilities.harvestable = assets::HarvestableCapability{
					.yieldDefName = "Pebble", .amountMin = 3, .amountMax = 3, .durability = 10.0F, .destructive = true
				};
				registry.registerTestDefinition(std::move(pebbleRock));
				assets::AssetDefinition hatchet;
				hatchet.defName = "Hatchet";
				hatchet.label = "Hatchet";
				hatchet.itemProperties = assets::ItemProperties{};
				hatchet.itemProperties->stackSize = 1;
				hatchet.itemProperties->massKg = 1.0F;
				hatchet.capabilities.carryable = assets::CarryableCapability{.quantity = 1};
				registry.registerTestDefinition(std::move(hatchet));
				assets::AssetDefinition bed;
				bed.defName = "Bed";
				bed.capabilities.sleepable = assets::SleepableCapability{.quality = 70.0F};
				registry.registerTestDefinition(std::move(bed));
			}

			[[nodiscard]] static uint32_t id(const std::string& defName) { return assets::AssetRegistry::Get().getDefNameId(defName); }

			EntityID createColonist(glm::vec2 position = {0.0F, 0.0F}) { return createColonist(kLanding + position); }

			EntityID createColonist(world::WorldPoint position) {
				const EntityID entity = world->createEntity();
				ecs::setPosition(*world, entity, position);
				world->addComponent<AgentRadius>(entity, AgentRadius{});
				world->addComponent<Velocity>(entity, Velocity{{0.0F, 0.0F}});
				world->addComponent<MovementTarget>(entity, MovementTarget{position, 2.0F, false});
				NeedsComponent needs = ecs::testing::shippedNeeds();
				for (Need& need : needs.all()) {
					need.value = 100.0F;
				}
				world->addComponent<NeedsComponent>(entity, needs);
				world->addComponent<Memory>(entity, Memory{});
				world->addComponent<Inventory>(entity, Inventory::createForColonist());
				world->addComponent<Task>(entity, Task{});
				world->addComponent<Action>(entity, Action{});
				world->addComponent<DecisionTrace>(entity, DecisionTrace{});
				world->addComponent<SourceReachMemo>(entity, SourceReachMemo{});
				world->addComponent<Thoughts>(entity, Thoughts{});
				joinColony(*world, entity);
				return entity;
			}

			/// A colonist of the Tester creature, whose needs and idle row the decision offers as chain options.
			EntityID createTester(glm::vec2 position = {0.0F, 0.0F}, const char* creature = "Tester") {
				const EntityID entity = createColonist(position);
				world->addComponent<Appearance>(entity, Appearance{creature});
				return entity;
			}

			/// The options of `colonist`'s last decision, each a chain's.
			[[nodiscard]] std::vector<EvaluatedOption> tracedOptionsOf(EntityID colonist) {
				return world->getComponent<DecisionTrace>(colonist)->options;
			}

			/// A remembered thing of `defName` at `at`, as a chain's target: what a query's pick of it would be.
			ChainTarget remember(EntityID colonist, glm::vec2 at, const std::string& defName, assets::CapabilityType capability) {
				Memory& memory = *world->getComponent<Memory>(colonist);
				memory.rememberWorldEntity(kLanding + at, id(defName), static_cast<uint16_t>(1U << static_cast<unsigned>(capability)));
				const auto* def = assets::AssetRegistry::Get().getDefinition(defName);
				ChainTarget target;
				target.identity = placeKey(kLanding + at, id(defName));
				target.defNameId = id(defName);
				target.item =
					def != nullptr && def->capabilities.harvestable ? id(def->capabilities.harvestable->yieldDefName) : id(defName);
				target.position = kLanding + at;
				target.goal = kLanding + at;
				return target;
			}

			[[nodiscard]] ChainTarget entityTarget(EntityID entity, glm::vec2 at) const {
				ChainTarget target;
				target.identity = EntityKey{entity};
				target.position = kLanding + at;
				target.goal = kLanding + at;
				if (const auto* appearance = world->getComponent<Appearance>(entity)) {
					target.defNameId = id(appearance->defName);
				}
				return target;
			}

			[[nodiscard]] static ChainTarget placeTarget(glm::vec2 at) {
				ChainTarget target;
				target.identity = PointPlace{};
				target.position = kLanding + at;
				target.goal = kLanding + at;
				return target;
			}

			/// A loose pile of `quantity` units of `defName` at `at`: a real pile entity filed with the pile index, which the
			/// colonist remembers. Its target carries the source share the query would size.
			ChainTarget pileAt(
				EntityID		   colonist,
				glm::vec2		   at,
				const std::string& defName,
				uint32_t		   quantity,
				uint32_t		   share,
				EntityID*		   pile = nullptr
			) {
				const EntityID entity = world->createEntity();
				ecs::setPosition(*world, entity, kLanding + at);
				world->addComponent<Appearance>(entity, Appearance{defName});
				layOnPile(world->addComponent<ResourceStack>(entity), makeGoods(*world, defName, quantity));
				actionSystem->loosePiles().add(entity, id(defName), kLanding + at);
				if (pile != nullptr) {
					*pile = entity;
				}
				ChainTarget target = remember(colonist, at, defName, assets::CapabilityType::Carryable);
				target.claimKind = assets::ClaimKind::SourceQuantity;
				target.claimQuantity = share;
				return target;
			}

			struct Root {
				uint64_t goal = 0;
				EntityID site = kInvalidEntity;
			};

			/// A build site at `at` whose foundation still needs `quantity` of `defName`, and its build goal: the root a work
			/// chain delivers toward.
			Root buildRoot(const std::string& defName, uint32_t quantity, glm::vec2 at) {
				const EntityID	   site = world->createEntity();
				StructureBlueprint blueprint;
				blueprint.phase = StructureBlueprint::BuildPhase::AwaitingMaterials;
				blueprint.required = {{defName, quantity}};
				ecs::setPosition(*world, site, kLanding + at);
				world->addComponent<StructureBlueprint>(site, blueprint);
				GoalTask goal;
				goal.type = GoalType::Build;
				goal.owner = GoalOwner::ConstructionGoalSystem;
				goal.destinationEntity = site;
				goal.destinationPosition = kLanding + at;
				goal.acceptedDefNameIds = {id(defName)};
				return {.goal = GoalTaskRegistry::Get().createGoal(goal), .site = site};
			}

			/// buildRoot with its goal `status` and its blueprint in `phase`.
			Root gatheringSite(
				const std::string&			   defName,
				uint32_t					   quantity,
				glm::vec2					   at,
				GoalStatus					   status = GoalStatus::Available,
				StructureBlueprint::BuildPhase phase = StructureBlueprint::BuildPhase::AwaitingMaterials
			) {
				const Root site = buildRoot(defName, quantity, at);
				world->getComponent<StructureBlueprint>(site.site)->phase = phase;
				GoalTaskRegistry::Get().updateGoal(site.goal, [status](GoalTask& goal) { goal.status = status; });
				return site;
			}

			struct StorageRoot {
				uint64_t goal = 0;
				EntityID container = kInvalidEntity;
			};

			/// A storage container at `where` with `slots` slots, holding `sticks` sticks and taking sticks and logs by name,
			/// and its storage goal: the root stocking work delivers toward.
			StorageRoot storageRoot(glm::vec2 where, uint32_t slots, uint32_t sticks) {
				const EntityID container = world->createEntity();
				ecs::setPosition(*world, container, kLanding + where);
				world->addComponent<Appearance>(container, Appearance{"StorageContainer"});
				Inventory store = Inventory::createForStorage();
				store.maxCapacity = slots;
				addItem(store, "Stick", sticks);
				world->addComponent<Inventory>(container, std::move(store));
				StorageConfiguration config;
				config.setRule(StorageRule{.defName = "Stick", .category = assets::ItemCategory::None});
				config.setRule(StorageRule{.defName = "Log", .category = assets::ItemCategory::None});
				world->addComponent<StorageConfiguration>(container, std::move(config));
				GoalTask goal;
				goal.type = GoalType::Haul;
				goal.owner = GoalOwner::StorageGoalSystem;
				goal.destinationEntity = container;
				goal.destinationPosition = kLanding + where;
				goal.acceptedDefNameIds = {id("Log"), id("Stick")};
				return {.goal = GoalTaskRegistry::Get().createGoal(std::move(goal)), .container = container};
			}

			/// A colonist carrying a full stack of ten logs toward `root` takes them in, promising the storage container's last
			/// free slot to them whole; whether he did.
			bool promiseASlotToLogs(const StorageRoot& root) {
				const EntityID logger = createTester({0.0F, 2.0F});
				addItem(inventory(logger), "Log", 10);
				world->update(kTick);
				return ai->claimIndex().inboundItems(root.container, id("Log"), {}) == 10U;
			}

			/// How many of `colonist`'s last chain options toward `goal` he could take.
			[[nodiscard]] std::ptrdiff_t offeredToward(EntityID colonist, uint64_t goal) {
				return std::ranges::count_if(tracedOptionsOf(colonist), [goal](const EvaluatedOption& option) {
					return option.chainGoalId == goal && (option.status == OptionStatus::Available || option.status == OptionStatus::Selected);
				});
			}

			[[nodiscard]] static uint32_t claimed(const Task& task, ClaimKind kind) {
				uint32_t quantity = 0;
				for (const Claim& claim : task.claims) {
					quantity += claim.kind() == kind ? claim.quantity() : 0U;
				}
				return quantity;
			}

			struct ChainOption {
				ChainTarget source;
				ChainTarget destination;
				ChainGoal	goal;
				/// The rung it was selected on; the player-order rung unless a test names one, as an order the decision does
				/// not offer would be, so the ordinary needs a test lowers and the work its world offers (committed work
				/// included) do not take the creature from the chain under test.
				std::optional<uint8_t> tier;
			};

			/// The one way a test starts a chain (2026-12-14-behavior-data-migration.md, Porting tests): `chain` on `colonist` at
			/// `step`, with the option's target and, for work, its source, destination, goal, and rung.
			bool startChainAt(
				EntityID		   colonist,
				const std::string& chain,
				uint8_t			   step,
				const ChainTarget& target,
				const ChainOption& option = {}
			) {
				return startChainRun(colonist, chain, step, target, option) == ChainRun::Running;
			}

			/// startChainAt, telling a chain that finished as it started from one that failed.
			ChainRun startChainRun(
				EntityID		   colonist,
				const std::string& chain,
				uint8_t			   step,
				const ChainTarget& target,
				const ChainOption& option = {}
			) {
				EXPECT_TRUE(library.findChain(chainId(chain)).valid()) << chain;
				return ecs::testing::startChainAt(
					*world,
					library,
					colonist,
					chainId(chain),
					step,
					{.target = target,
					 .source = option.source,
					 .destination = option.destination,
					 .goal = option.goal,
					 .tier = option.tier.value_or(rungNamed("player_order"))}
				);
			}

			void run(float seconds) {
				for (int tick = 0; tick < static_cast<int>(seconds / kTick + 0.5F); ++tick) {
					world->update(kTick);
				}
			}

			/// Ticks until `done` holds, at most `seconds`; whether it held.
			bool runUntil(const std::function<bool()>& done, float seconds = 30.0F) {
				for (int tick = 0; tick < static_cast<int>(seconds / kTick); ++tick) {
					if (done()) {
						return true;
					}
					world->update(kTick);
				}
				return done();
			}

			[[nodiscard]] Task&		 task(EntityID colonist) { return *world->getComponent<Task>(colonist); }
			[[nodiscard]] Action&	 action(EntityID colonist) { return *world->getComponent<Action>(colonist); }
			[[nodiscard]] Inventory& inventory(EntityID colonist) { return *world->getComponent<Inventory>(colonist); }
			[[nodiscard]] Memory&	 memory(EntityID colonist) { return *world->getComponent<Memory>(colonist); }
			[[nodiscard]] glm::vec2	 position(EntityID colonist) { return world::offset(kLanding, world->getComponent<ecs::Location>(colonist)->point); }
			[[nodiscard]] float		 need(EntityID colonist, std::string_view type) {
				 return world->getComponent<NeedsComponent>(colonist)->get(type).value;
			}
			void setNeed(EntityID colonist, std::string_view type, float value) {
				world->getComponent<NeedsComponent>(colonist)->get(type).value = value;
			}
			[[nodiscard]] bool running(EntityID colonist, const std::string& chain) {
				return ecs::testing::isRunning(library, task(colonist), chainId(chain));
			}
			/// A chain's full id: the behavior's, or work's top-level one.
			[[nodiscard]] std::string chainId(const std::string& chain) const {
				return library.findChain("test/" + chain).valid() ? "test/" + chain : chain;
			}
			[[nodiscard]] std::size_t finishedCount(const std::string& action) const { return std::ranges::count(finished, action); }
			[[nodiscard]] std::size_t startedCount(const std::string& action) const { return std::ranges::count(started, action); }

			/// Claims the index holds for `colonist`'s current task, after an AI update rebuilt it.
			[[nodiscard]] std::vector<Claim> indexedClaims(uint64_t instance) const {
				std::vector<Claim> claims;
				ai->claimIndex().forEachClaim([&](const Claim& claim, const ClaimHolder& holder) {
					if (holder.instanceId == instance) {
						claims.push_back(claim);
					}
				});
				return claims;
			}

			/// The colony's goals offer kSupplyWork (ChainWorkTest).
			bool											supplyWork = false;
			/// The colony's goals offer kGatheringWork (ChainGatheringTest).
			bool											gatheringWork = false;
			/// Work entries a fixture of its own adds, alone beside kWork.
			const char*										extraWork = nullptr;
			const char*										extraOrders = nullptr;
			std::optional<ecs::testing::SyntheticEntries>	entries;
			assets::EntryLibrary							library;
			ActionEntries									actionEntries;
			std::unique_ptr<ecs::testing::TestThoughtTypes> thoughts;
			ecs::testing::WiredChains						wired;
			std::unique_ptr<World>							world;
			AIDecisionSystem*								ai = nullptr;
			ActionSystem*									actionSystem = nullptr;
			std::vector<std::string>						started;
			std::vector<std::string>						finished;
			std::vector<std::pair<std::string, uint32_t>>	dropped;
			std::vector<glm::vec2>							droppedAt;
			/// The regrowing sources the runner's queries read: position x to when it is ready again.
			std::vector<std::pair<float, double>> regrowingAt;
			queries::RegrowthQuery				  regrowing = [this](uint32_t, world::WorldPoint point, double) -> std::optional<double> {
				   const glm::vec2 at = world::offset(kLanding, point);
				   for (const auto& [x, readyAt] : regrowingAt) {
					   if (std::abs(x - at.x) <= kPlaceRoundingMeters) {
						   return readyAt;
					   }
				   }
				   return std::nullopt;
			};
		};

		/// ChainsTest whose colony's goals offer kSupplyWork.
		class ChainWorkTest : public ChainsTest {
		  protected:
			void SetUp() override {
				supplyWork = true;
				ChainsTest::SetUp();
			}
		};

		/// ChainsTest that reads the options of its work entries by entry.
		class ChainEntryTest : public ChainsTest {
		  protected:
			[[nodiscard]] uint32_t deliveredTo(const Root& site, const std::string& defName) {
				for (const auto& [name, quantity] : world->getComponent<StructureBlueprint>(site.site)->delivered) {
					if (name == defName) {
						return quantity;
					}
				}
				return 0U;
			}

			/// `colonist`'s last options of work entry `work` toward `goal`.
			[[nodiscard]] std::vector<EvaluatedOption> optionsOf(EntityID colonist, const std::string& work, uint64_t goal) {
				const assets::EntryHandle<assets::ChainEntry> chain = library.work[workIndex(work)].chain.handle;
				std::vector<EvaluatedOption> found;
				for (const EvaluatedOption& option : tracedOptionsOf(colonist)) {
					if (option.chain == chain && option.chainGoalId == goal) {
						found.push_back(option);
					}
				}
				return found;
			}

			[[nodiscard]] std::size_t workIndex(const std::string& work) const {
				for (std::size_t index = 0; index < library.work.size(); ++index) {
					if (library.work[index].id == work || library.work[index].id.ends_with("/" + work)) {
						return index;
					}
				}
				ADD_FAILURE() << "no work entry " << work;
				return 0;
			}

			/// A colonist whose decision is due at the next update.
			void decideAtOnce(EntityID colonist) { requestDecision(task(colonist)); }

			/// A storage container at `where` holding `quantity` of `item`, whose one rule names the item at `priority` with
			/// its `minimum` and `maximum` (0 for none), known to the colony through `colonist`'s memory.
			EntityID ruledContainer(
				EntityID		   colonist,
				glm::vec2		   where,
				const std::string& item,
				uint32_t		   quantity,
				StoragePriority	   priority,
				uint32_t		   minimum = 0,
				uint32_t		   maximum = 0
			) {
				const EntityID container = world->createEntity();
				ecs::setPosition(*world, container, kLanding + where);
				world->addComponent<Appearance>(container, Appearance{"StorageContainer"});
				Inventory store = Inventory::createForStorage();
				store.maxCapacity = 4;
				if (quantity > 0) {
					addItem(store, item, quantity);
				}
				world->addComponent<Inventory>(container, std::move(store));
				StorageConfiguration config;
				const auto*			 definition = assets::AssetRegistry::Get().getDefinition(item);
				config.setRule(
					StorageRule{.defName = item, .category = definition != nullptr ? definition->category : assets::ItemCategory::None, .priority = priority, .minAmount = minimum, .maxAmount = maximum}
				);
				world->addComponent<StorageConfiguration>(container, std::move(config));
				remember(colonist, where, "StorageContainer", assets::CapabilityType::Storage);
				return container;
			}

			/// The player sets the minimum of `container`'s one rule, as the storage dialog does (ecs::storageChanged).
			void setMinimum(EntityID container, uint32_t minimum) {
				world->getComponent<StorageConfiguration>(container)->rules[0].minAmount = minimum;
				storageChanged(*world);
			}

			/// ruledContainer with its storage goal for `item`: the root a pull stocks.
			StorageRoot ruledRoot(
				EntityID		   colonist,
				glm::vec2		   where,
				const std::string& item,
				uint32_t		   quantity,
				StoragePriority	   priority,
				uint32_t		   minimum = 0,
				uint32_t		   maximum = 0
			) {
				const EntityID container = ruledContainer(colonist, where, item, quantity, priority, minimum, maximum);
				GoalTask	   goal;
				goal.type = GoalType::Haul;
				goal.owner = GoalOwner::StorageGoalSystem;
				goal.destinationEntity = container;
				goal.destinationPosition = kLanding + where;
				goal.acceptedDefNameIds = {id(item)};
				return {.goal = GoalTaskRegistry::Get().createGoal(std::move(goal)), .container = container};
			}

			/// The one option of `colonist`'s last decision of work entry `work` toward `goal` he could take; none when there
			/// is none.
			[[nodiscard]] std::optional<EvaluatedOption> offeredOf(EntityID colonist, const std::string& work, uint64_t goal) {
				for (const EvaluatedOption& option : optionsOf(colonist, work, goal)) {
					if (option.status == OptionStatus::Available || option.status == OptionStatus::Selected) {
						return option;
					}
				}
				return std::nullopt;
			}

			[[nodiscard]] static std::optional<Claim> claimOf(const Task& task, ClaimKind kind) {
				for (const Claim& claim : task.claims) {
					if (claim.kind() == kind) {
						return claim;
					}
				}
				return std::nullopt;
			}
		};

		/// ChainEntryTest whose colony's goals offer kGatheringWork.
		class ChainGatheringTest : public ChainEntryTest {
		  protected:
			void SetUp() override {
				gatheringWork = true;
				ChainsTest::SetUp();
			}
		};

		/// ChainEntryTest whose colony's goals offer kPullWork.
		class ChainPullTest : public ChainEntryTest {
		  protected:
			void SetUp() override {
				extraWork = kPullWork;
				ChainsTest::SetUp();
			}
		};

		/// ChainEntryTest whose colony's goals offer kRequeryPullWork.
		class ChainRequeryPullTest : public ChainEntryTest {
		  protected:
			void SetUp() override {
				extraWork = kRequeryPullWork;
				ChainsTest::SetUp();
			}
		};

		/// ChainEntryTest whose colony's goals offer kEitherSourceWork.
		class ChainEitherSourceTest : public ChainEntryTest {
		  protected:
			void SetUp() override {
				extraWork = kEitherSourceWork;
				ChainsTest::SetUp();
			}
		};

		/// ChainEntryTest whose colony's goals offer kHandOverWork.
		class ChainHandOverTest : public ChainEntryTest {
		  protected:
			void SetUp() override {
				extraWork = kHandOverWork;
				ChainsTest::SetUp();
			}
		};

		/// ChainEntryTest whose colony's goals offer kTextWork, reading each row as the player does.
		class ChainTextTest : public ChainEntryTest {
		  protected:
			void SetUp() override {
				extraWork = kTextWork;
				ChainsTest::SetUp();
			}

			/// The text of each of `colonist`'s last options of work entry `work` toward `goal`, sorted.
			[[nodiscard]] std::vector<std::string> chainTexts(EntityID colonist, const std::string& work, uint64_t goal) {
				std::vector<std::string> texts;
				for (const EvaluatedOption& option : optionsOf(colonist, work, goal)) {
					texts.push_back(describeOption(*world, option));
				}
				std::ranges::sort(texts);
				return texts;
			}

			/// A harvest goal under `root` for `item`, owned as `owner`'s: what a cut is offered for.
			uint64_t harvestGoal(uint64_t root, const std::string& item, GoalOwner owner) {
				const GoalTask* parent = GoalTaskRegistry::Get().getGoal(root);
				GoalTask		goal;
				goal.type = GoalType::Harvest;
				goal.owner = owner;
				goal.destinationEntity = parent->destinationEntity;
				goal.destinationPosition = parent->destinationPosition;
				goal.acceptedDefNameIds = {id(item)};
				goal.yieldDefNameId = id(item);
				goal.parentGoalId = root;
				return GoalTaskRegistry::Get().createGoal(std::move(goal));
			}

			struct CraftRoot {
				uint64_t goal = 0;
				uint64_t fetch = 0;
			};

			/// A crafting station at `where` whose next job needs `count` of `item`, its craft goal waiting on the item, and
			/// the craft's fetch goal for it.
			CraftRoot craftRoot(glm::vec2 where, const std::string& item, uint32_t count) {
				const EntityID	  station = world->createEntity();
				assets::RecipeDef recipe;
				recipe.defName = "Recipe_" + item;
				recipe.label = recipe.defName;
				recipe.inputs.push_back({item, count});
				recipe.workAmount = 10.0F;
				assets::RecipeRegistry::Get().registerTestRecipe(recipe);
				ecs::setPosition(*world, station, kLanding + where);
				world->addComponent<WorkQueue>(station).addJob(recipe.defName, 1);
				world->addComponent<Inventory>(station, Inventory::createForStorage());
				GoalTask craft;
				craft.type = GoalType::Craft;
				craft.owner = GoalOwner::CraftingGoalSystem;
				craft.destinationEntity = station;
				craft.destinationPosition = kLanding + where;
				craft.acceptedDefNameIds = {id(item)};
				craft.status = GoalStatus::Blocked;
				const uint64_t root = GoalTaskRegistry::Get().createGoal(std::move(craft));
				GoalTask	   fetch;
				fetch.type = GoalType::Haul;
				fetch.owner = GoalOwner::CraftingGoalSystem;
				fetch.destinationEntity = station;
				fetch.destinationPosition = kLanding + where;
				fetch.acceptedDefNameIds = {id(item)};
				fetch.parentGoalId = root;
				return {.goal = root, .fetch = GoalTaskRegistry::Get().createGoal(std::move(fetch))};
			}

			/// `colonist` on the carry-in of `carried` units of `item` toward `site`, so he gathers for it.
			void gatherFor(EntityID colonist, const Root& site, const std::string& item, uint32_t carried) {
				addItem(inventory(colonist), item, carried);
				const glm::vec2 destination = world::offset(kLanding, world->getComponent<ecs::Location>(site.site)->point);
				EXPECT_TRUE(startChainAt(
					colonist,
					"deliver_carried",
					0,
					{},
					{.destination = entityTarget(site.site, destination),
					 .goal = {.goalId = site.goal, .rootGoalId = site.goal, .item = id(item), .quantity = carried, .carried = true}}
				));
			}

			/// A carryable item of `category` named `defName`, registered for this test alone.
			static void registerItem(const std::string& defName, const std::string& label, assets::ItemCategory category) {
				assets::AssetDefinition item;
				item.defName = defName;
				item.label = label;
				item.category = category;
				item.itemProperties = assets::ItemProperties{};
				item.itemProperties->stackSize = 20;
				item.capabilities.carryable = assets::CarryableCapability{.quantity = 4};
				assets::AssetRegistry::Get().registerTestDefinition(std::move(item));
			}
		};

		/// Rows of the work table that tell options apart: a cut after a snack, and a pile stocked by what it holds.
		constexpr const char* kRowWork = R"xml(<colonyWork>
  <row id="rows" label="Rows"/>
  <row id="felled" label="Felled"><match work="cut_after_a_snack" cut="chop"/></row>
  <row id="stock_materials" label="Materials"><match work="stock_row" root="storage" itemCategory="RawMaterial"/></row>
  <row id="stock_food" label="Food"><match work="stock_row" root="storage" itemCategory="Food"/></row>
  <work id="cut_after_a_snack" goal="harvest" category="rows" rung="committed_work" gathers="true">
    <source query="row_cut"/><chain id="snack_then_cut"/>
  </work>
  <work id="stock_row" goal="haul" category="rows" rung="committed_work"><source query="row_pile"/><chain id="haul_from_pile"/></work>
  <chain id="snack_then_cut"><have capability="edible" fetch="fetch_snack"/><go to="source"/><do action="harvest" claims="use"/><go to="destination"/><do action="deposit" claims="inbound in_flight" amount="carried"/></chain>
  <chain id="fetch_snack"><go query="snacks"/><do action="pickup" claims="source_quantity"/></chain>
  <query id="snacks"><from item="Berry"/><weigh fact="distance" by="-1"/></query>
  <query id="row_cut"><from yields="goal"/><weigh fact="distance" by="-1"/></query>
  <query id="row_pile"><from pile="goal"/><weigh fact="distance" by="-1"/></query>
</colonyWork>)xml";

		class ChainRowTest : public ChainTextTest {
		  protected:
			void SetUp() override {
				extraWork = kRowWork;
				extraOrders = R"(<orders><mark id="chop" label="Chop" icon="axe" colour="mark-chop" on="harvestable"/></orders>)";
				ChainsTest::SetUp();
			}

			[[nodiscard]] std::string rowName(const EvaluatedOption& option) const {
				return option.row.valid() ? library.workRows[option.row.index].id : "none";
			}
		};

		/// Work entries that leave texts out, so every status falls back as the entry's texts say: a cut with `label`
		/// alone, a cut with `label` and `noRoom`, a pickup whose storage `<text>` row leaves out `noRoom`, and a pickup on
		/// the opportunistic rung beside one on committed work.
		constexpr const char* kTextFallbackWork = R"xml(<colonyWork>
  <row id="fallbacks" label="Fallbacks"/>
  <work id="cut_label_only" goal="harvest" category="fallbacks" rung="committed_work" gathers="true" label="Cut for {item}">
    <source query="fallback_cut_source"/><chain id="test/cut_and_deliver"/>
  </work>
  <work id="cut_label_and_no_room" goal="harvest" category="fallbacks" rung="committed_work" gathers="true" label="Cut {source}"
        noRoom="No room for {item}"><source query="fallback_cut_source"/><chain id="fallback_cut_and_deliver"/></work>
  <chain id="fallback_cut_and_deliver"><go to="source"/><do action="harvest" claims="use"/><go to="destination"/><do action="deposit" claims="inbound in_flight" amount="carried"/></chain>
  <work id="pile_rooted" goal="haul" category="fallbacks" rung="opportunistic_work" gathers="true" label="Fetch {item}"
        noRoom="No room for {item}">
    <text root="storage" label="Stock {item}"/>
    <source query="fallback_pile_source"/><chain id="haul_from_pile"/>
  </work>
  <query id="fallback_cut_source"><from yields="goal"/><weigh fact="distance" by="-1"/></query>
  <query id="fallback_pile_source"><from pile="goal"/><weigh fact="distance" by="-1"/></query>
</colonyWork>)xml";

		/// ChainTextTest whose colony's goals offer kTextFallbackWork in place of kTextWork.
		class ChainTextFallbackTest : public ChainTextTest {
		  protected:
			void SetUp() override {
				extraWork = kTextFallbackWork;
				ChainsTest::SetUp();
			}
		};

	} // namespace

	// --- The 22 requirements on the chain runner ---

	TEST_F(ChainsTest, R01_TheActionGoesWithTheTaskWhenAChainIsReplacedOrTheCreatureTakenUnderControl) {
		const EntityID colonist = createColonist();
		ASSERT_TRUE(startChainAt(colonist, "dawdle", 0, placeTarget({0.0F, 0.0F})));
		run(0.5F);
		ASSERT_TRUE(action(colonist).isActive());
		ASSERT_TRUE(startChainAt(colonist, "dawdle", 0, placeTarget({4.0F, 0.0F})));
		EXPECT_FALSE(action(colonist).isActive()) << "the new chain's walk started with no action left from the old one";

		run(3.0F);
		ASSERT_TRUE(action(colonist).isActive());
		ai->enterControl(colonist);
		EXPECT_FALSE(action(colonist).isActive());
		EXPECT_FALSE(task(colonist).chain.active());
	}

	TEST_F(ChainsTest, R02_AChainKeepsItsIdentityAcrossDecisionsAndOneWhoseRouteFailedIsAFreshPick) {
		const EntityID colonist = createColonist();
		ASSERT_TRUE(startChainAt(colonist, "dawdle", 0, placeTarget({6.0F, 0.0F})));
		const uint64_t instance = task(colonist).instanceId;
		run(4.0F);
		EXPECT_TRUE(running(colonist, "dawdle"));
		EXPECT_EQ(task(colonist).instanceId, instance) << "decisions on the way and on arrival kept the chain";
		EXPECT_EQ(task(colonist).chain.frames[0].step, 1) << "its step moved on under the same task";

		ASSERT_TRUE(startChainAt(colonist, "dawdle", 0, placeTarget({-20.0F, 0.0F})));
		// As a route's answer leaves it: a path it walks, then no way found.
		world->addComponent<NavPath>(colonist, NavPath{.waypoints = {kLanding + position(colonist), fromLanding(-20.0F, 0.0F)}, .valid = true});
		task(colonist).navState = NavState::CantFindWayTo;
		world->update(kTick);
		EXPECT_FALSE(running(colonist, "dawdle")) << "a chain whose route failed is not held";
	}

	TEST_F(ChainsTest, R03_HysteresisHoldsAChainOptionAgainstASlightlyNearerOneAndYieldsToAClearlyNearerOne) {
		const EntityID colonist = createTester();
		world->getComponent<MovementTarget>(colonist)->speed = 0.0F; // it stays 30 m from the pond while it decides
		remember(colonist, {30.0F, 0.0F}, "Pond", assets::CapabilityType::Drinkable);
		setNeed(colonist, "recreation", 25.0F);
		run(0.2F);
		ASSERT_TRUE(running(colonist, "unwind"));
		const uint64_t instance = task(colonist).instanceId;
		const uint8_t  ordinary = assets::PriorityConfig::Get().decisionRungs().ordinaryNeed;
		EXPECT_EQ(task(colonist).priorityTier, ordinary);

		remember(colonist, {-27.0F, 0.0F}, "Rock", assets::CapabilityType::Carryable); // 3 m nearer, less than the margin
		run(1.0F);
		EXPECT_TRUE(running(colonist, "unwind")) << "a slightly nearer option on its rung does not beat the margin";
		EXPECT_EQ(task(colonist).instanceId, instance) << "the decisions kept the chain by its identity";

		remember(colonist, {-15.0F, 0.0F}, "Rock", assets::CapabilityType::Carryable); // 15 m nearer, past the margin
		run(1.0F);
		EXPECT_TRUE(running(colonist, "bask")) << "a clearly nearer option on its rung takes over";
	}

	TEST_F(ChainsTest, R04_ANonInterruptableDoBlocksEverySwitchAndAnInterruptableOneYieldsToAHigherRung) {
		const EntityID colonist = createColonist();
		const uint8_t  ordinary = assets::PriorityConfig::Get().decisionRungs().ordinaryNeed;
		ASSERT_TRUE(startChainAt(colonist, "linger", 0, placeTarget({0.0F, 0.0F}), {.tier = ordinary}));
		run(0.3F);
		// A need met where he stands (food in his pack), so nothing but the action in progress holds it off.
		world->addComponent<Appearance>(colonist, Appearance{"Eater"});
		addItem(inventory(colonist), "Berry", 1);
		setNeed(colonist, "hunger", 5.0F);
		run(2.0F);
		EXPECT_TRUE(running(colonist, "linger")) << "a non-interruptable action holds even against a critical need";

		ASSERT_TRUE(startChainAt(colonist, "dawdle", 0, placeTarget({0.0F, 0.0F}), {.tier = ordinary}));
		EXPECT_TRUE(runUntil([&] { return running(colonist, "human/eat_a_meal"); }, 1.0F))
			<< "an interruptable action yields to the critical need";
		EXPECT_FALSE(running(colonist, "dawdle"));
	}

	TEST_F(ChainsTest, R05_AChainThatEndsLeavesTheCreatureToDecideAtOnce) {
		const EntityID colonist = createColonist();
		addItem(inventory(colonist), "Berry", 1);
		ASSERT_TRUE(startChainAt(colonist, "snack_then_settle", 0, {}));
		ASSERT_TRUE(runUntil([&] { return !task(colonist).isActive(); }));
		const auto before = world->getComponent<DecisionTrace>(colonist)->evaluatedAt;
		world->update(kTick);
		EXPECT_NE(world->getComponent<DecisionTrace>(colonist)->evaluatedAt, before) << "decided in the next update";
	}

	TEST_F(ChainsTest, R06_ATakeWhoseTargetIsNoLongerWhatItWasForgetsItAndEndsTheChain) {
		const EntityID	  colonist = createColonist();
		const ChainTarget rock = remember(colonist, {0.0F, 0.0F}, "Rock", assets::CapabilityType::Harvestable);
		ASSERT_TRUE(startChainAt(colonist, "take_target", 0, rock)) << "it starts at the rock";
		world->update(kTick);
		EXPECT_FALSE(running(colonist, "take_target")) << "and its take started nothing";
		EXPECT_EQ(startedCount("harvest") + startedCount("pickup"), 0U);
		EXPECT_EQ(memory(colonist).getWorldEntity(std::get<PlaceKey>(rock.identity)), nullptr) << "the stale memory of it is forgotten";
	}

	TEST_F(ChainsTest, R07_AConsumeWhoseFoodVanishedFinishesNothingAndBeginsNoNextStep) {
		const EntityID colonist = createColonist();
		addItem(inventory(colonist), "Berry", 1);
		setNeed(colonist, "digestion", 50.0F);
		ASSERT_TRUE(startChainAt(colonist, "snack_then_settle", 0, {}));
		run(0.3F);
		removeItem(inventory(colonist), "Berry", 1);
		run(2.0F);
		EXPECT_EQ(finishedCount("test/snack"), 0U);
		EXPECT_FLOAT_EQ(need(colonist, "digestion"), 50.0F) << "the need step after it never ran";
		EXPECT_FALSE(running(colonist, "snack_then_settle"));
	}

	TEST_F(ChainsTest, R08_AChainWhoseRouteFailedIsLeftForWhatTheCreatureCanReach) {
		const EntityID colonist = createColonist();
		// A need met where he stands (food in his pack): a fix he can reach.
		world->addComponent<Appearance>(colonist, Appearance{"Eater"});
		addItem(inventory(colonist), "Berry", 1);
		setNeed(colonist, "hunger", 40.0F);
		const uint8_t ordinary = assets::PriorityConfig::Get().decisionRungs().ordinaryNeed;
		ASSERT_TRUE(startChainAt(colonist, "dawdle", 0, placeTarget({-30.0F, 0.0F}), {.tier = ordinary}));
		world->addComponent<NavPath>(colonist, NavPath{.waypoints = {kLanding + position(colonist), fromLanding(-30.0F, 0.0F)}, .valid = true});
		task(colonist).navState = NavState::CantFindWayTo;
		world->update(kTick);
		EXPECT_TRUE(running(colonist, "human/eat_a_meal")) << "not frozen on the chain: the need it can meet is taken";
	}

	TEST_F(ChainsTest, R09_ATakeActsOnItsTargetByMemoryKeyFromAStandPointBesideIt) {
		const EntityID colonist = createColonist();
		ChainTarget	   bush = remember(colonist, {4.0F, 0.0F}, "BerryBush", assets::CapabilityType::Harvestable);
		remember(colonist, {2.6F, 0.0F}, "BerryBush", assets::CapabilityType::Harvestable); // a decoy nearer the stand point
		bush.goal = fromLanding(2.5F, 0.0F);
		std::vector<glm::vec2> taken;
		actionSystem->setTakeSourceCallback([&](const std::string&, world::WorldPoint at, ActionSystem::SourceTake, float) {
				const glm::vec2 landed = world::offset(kLanding, at);
				const float		x = landed.x;
				const float		y = landed.y;
			taken.emplace_back(x, y);
			return ActionSystem::SourceState::Ready;
		});
		ASSERT_TRUE(startChainAt(colonist, "take_target", 0, bush));
		ASSERT_TRUE(runUntil([&] { return !running(colonist, "take_target"); }));
		ASSERT_EQ(taken.size(), 1U);
		EXPECT_NEAR(taken[0].x, 4.0F, kPlaceRoundingMeters) << "the bush it was sent to, not the one nearer where it stood";
		EXPECT_EQ(inventory(colonist).getQuantity("Berry"), 3U);
	}

	TEST_F(ChainsTest, R10_ANewLegInvalidatesTheOldPathAndLeavesTheAIToAskARoute) {
		const EntityID colonist = createColonist();
		world->addComponent<NavPath>(colonist, NavPath{});
		world->getComponent<NavPath>(colonist)->valid = true;
		ASSERT_TRUE(startChainAt(colonist, "dawdle", 0, placeTarget({5.0F, 0.0F})));
		EXPECT_FALSE(world->getComponent<NavPath>(colonist)->valid);
		EXPECT_EQ(task(colonist).state, TaskState::Moving);
		EXPECT_TRUE(isNear(task(colonist).targetPosition, glm::vec2(5.0F, 0.0F)));
		EXPECT_TRUE(world->getComponent<MovementTarget>(colonist)->active);
		EXPECT_EQ(world->getComponent<MovementTarget>(colonist)->target, fromLanding(5.0F, 0.0F));
	}

	TEST_F(ChainsTest, R11_ADoStartsOnlyWithinReachOfItsTarget) {
		const EntityID colonist = createColonist();
		ASSERT_TRUE(startChainAt(colonist, "dawdle", 0, placeTarget({5.0F, 0.0F})));
		ASSERT_TRUE(runUntil([&] { return action(colonist).isActive(); }));
		EXPECT_LE(world::distanceMeters(world->getComponent<Location>(colonist)->point, fromLanding(5.0F, 0.0F)), 0.4);
	}

	TEST_F(ChainsTest, R12_APackageACarrierLeavesForAHigherRungIsSetDownStillPackaged) {
		const EntityID colonist = createColonist();
		const EntityID crate = world->createEntity();
		ecs::setPosition(*world, crate, fromLanding(0.0F, 0.0F));
		world->addComponent<Appearance>(crate, Appearance{"Crate"});
		world->addComponent<Packaged>(crate, Packaged{.targetPosition = fromLanding(30.0F, 0.0F)});
		remember(colonist, {0.5F, 0.0F}, "Pond", assets::CapabilityType::Drinkable);
		ASSERT_TRUE(startChainAt(colonist, "place", 0, entityTarget(crate, {0.0F, 0.0F}), {.destination = placeTarget({30.0F, 0.0F})}));
		ASSERT_TRUE(runUntil([&] { return inventory(colonist).carryingPackagedEntity.has_value(); }));
		world->addComponent<Appearance>(colonist, Appearance{"Eater"});
		addItem(inventory(colonist), "Berry", 1);
		setNeed(colonist, "hunger", 5.0F); // eating needs the hands the package fills
		ASSERT_TRUE(runUntil([&] { return !running(colonist, "place"); }));
		EXPECT_FALSE(inventory(colonist).carryingPackagedEntity.has_value());
		EXPECT_TRUE(world->hasComponent<Packaged>(crate)) << "set down still packaged";
		EXPECT_FALSE(world->getComponent<Packaged>(crate)->beingCarried);
	}

	TEST_F(ChainsTest, R13_AGoQueryTargetsOnlyWhatIsRememberedAndPassesOverARegrowingSource) {
		const EntityID colonist = createColonist();
		EXPECT_FALSE(startChainAt(colonist, "gather", 0, {})) << "a bush it does not remember is no target";
		remember(colonist, {2.0F, 0.0F}, "BerryBush", assets::CapabilityType::Harvestable);
		const ChainTarget ready = remember(colonist, {5.0F, 0.0F}, "BerryBush", assets::CapabilityType::Harvestable);
		regrowingAt.emplace_back(2.0F, 1.0e9);
		ASSERT_TRUE(startChainAt(colonist, "gather", 0, {}));
		EXPECT_EQ(task(colonist).chain.stepTarget.identity, ready.identity);
	}

	TEST_F(ChainsTest, R14_TheSameSeedPicksTheSameRingPoint) {
		const EntityID colonist = createColonist();
		ASSERT_TRUE(startChainAt(colonist, "wander", 0, {}));
		const glm::vec2 first = world::offset(kLanding, task(colonist).targetPosition);
		// A second world seeded alike, its runner wired to the same library.
		World		  other;
		other.registerSystem<TimeSystem>(testPlanetClock());
		ActionSystem& otherActions = other.registerSystem<ActionSystem>(actionEntries);
		otherActions.setChains({.library = &library, .chains = &wired.chains, .evaluator = wired.evaluator.get()});
		const EntityID again = other.createEntity();
		ecs::setPosition(other, again, fromLanding(0.0F, 0.0F));
		other.addComponent<NeedsComponent>(again, ecs::testing::shippedNeeds());
		other.addComponent<Memory>(again, Memory{});
		other.addComponent<Inventory>(again, Inventory::createForColonist());
		other.addComponent<Task>(again, Task{});
		other.addComponent<Action>(again, Action{});
		foundation::Pcg32 draws = other.drawsFor(again, DrawPurpose::Decision);
		ASSERT_TRUE(otherActions.startChain(again, {.chain = library.findChain("test/wander"), .tier = 0}, draws) == ChainRun::Running);
		EXPECT_EQ(world::offset(kLanding, other.getComponent<Task>(again)->targetPosition), first);
	}

	// What a running chain draws is its colonist's own: one who harvests before him changes nothing of what he gets.
	TEST_F(ChainsTest, OneColonistsHarvestChangesNoOtherColonistsYield) {
		assets::AssetDefinition bush;
		bush.defName = "UnevenBush";
		bush.capabilities.harvestable = assets::HarvestableCapability{.yieldDefName = "Berry", .amountMin = 1, .amountMax = 1000, .durability = 10.0F};
		assets::AssetRegistry::Get().registerTestDefinition(std::move(bush));
		const auto yields = [this](bool firstHarvests) {
			buildWorld();
			const EntityID first = createColonist({0.0F, 10.0F});
			const EntityID second = createColonist();
			const auto	   sendTo = [this](EntityID colonist, glm::vec2 at) {
				EXPECT_TRUE(startChainAt(colonist, "take_target", 0, remember(colonist, at, "UnevenBush", assets::CapabilityType::Harvestable)));
			};
			if (firstHarvests) {
				sendTo(first, {3.0F, 10.0F});
			}
			sendTo(second, {4.0F, 0.0F});
			EXPECT_FALSE(action(second).isActive()) << "test setup: the yield is drawn after the walk, by the running chain";
			EXPECT_TRUE(runUntil([&] { return action(second).isActive(); }));
			EXPECT_EQ(action(first).isActive(), firstHarvests) << "test setup: the first one drew before him";
			return std::pair{firstHarvests ? action(first).takeSource().quantity : 0U, action(second).takeSource().quantity};
		};
		const auto [none, alone] = yields(false);
		const auto [firsts, beside] = yields(true);
		EXPECT_EQ(beside, alone);
		EXPECT_NE(firsts, beside) << "each has his own";
	}

	TEST_F(ChainsTest, R15_AWalkingGoKeepsItsTargetWhenANearerOneAppears) {
		const EntityID	  colonist = createColonist();
		const ChainTarget far = remember(colonist, {8.0F, 0.0F}, "Pond", assets::CapabilityType::Drinkable);
		ASSERT_TRUE(startChainAt(colonist, "drink", 0, {}));
		run(0.5F);
		remember(colonist, {1.0F, 1.0F}, "Pond", assets::CapabilityType::Drinkable);
		run(1.0F);
		EXPECT_EQ(task(colonist).chain.stepTarget.identity, far.identity) << "no query runs while it walks to a target still there";
	}

	TEST_F(ChainsTest, R16_TaskClearResetsEveryChainFieldAndKeepsTheSuspendedRecord) {
		const EntityID colonist = createColonist();
		ASSERT_TRUE(startChainAt(colonist, "dawdle", 0, placeTarget({3.0F, 0.0F})));
		task(colonist).load = {SuspendedWork{.instanceId = 99, .rootGoalId = 7, .itemDefNameId = id("Stick")}};
		task(colonist).clear();
		const ChainProgress& progress = task(colonist).chain;
		EXPECT_FALSE(progress.active());
		EXPECT_EQ(progress.depth, 0);
		EXPECT_FALSE(progress.target.resolved());
		EXPECT_FALSE(progress.stepTarget.resolved());
		EXPECT_EQ(progress.stepStartedAt, 0.0);
		EXPECT_EQ(progress.takenQuantity, 0U);
		EXPECT_EQ(progress.goal.rootGoalId, 0U);
		ASSERT_EQ(task(colonist).load.size(), 1U);
		EXPECT_EQ(task(colonist).load[0].instanceId, 99U);
	}

	TEST_F(ChainsTest, R17_AChainWaitingForGroundKeepsItsTarget) {
		const EntityID colonist = createColonist();
		ASSERT_TRUE(startChainAt(colonist, "dawdle", 0, placeTarget({7.0F, 0.0F})));
		// As nav leaves a route whose ground is on its way.
		world->addComponent<NavPath>(colonist, NavPath{.waypoints = {kLanding + position(colonist)}, .valid = true});
		task(colonist).navState = NavState::AwaitingMesh;
		world->getComponent<MovementTarget>(colonist)->active = false;
		run(2.0F);
		EXPECT_TRUE(running(colonist, "dawdle"));
		EXPECT_TRUE(isNear(task(colonist).chain.stepTarget.position, glm::vec2(7.0F, 0.0F)));
	}

	TEST_F(ChainsTest, R19_AGoQueryWhoseEveryCandidateRegrowsWaitsUntilOneIsReady) {
		const EntityID colonist = createColonist();
		remember(colonist, {3.0F, 0.0F}, "BerryBush", assets::CapabilityType::Harvestable);
		regrowingAt.emplace_back(3.0F, 1.0e9);
		EXPECT_FALSE(startChainAt(colonist, "gather", 0, {}));
		regrowingAt.clear();
		remember(colonist, {40.0F, 40.0F}, "Rock", assets::CapabilityType::Carryable); // its memory moves
		EXPECT_TRUE(startChainAt(colonist, "gather", 0, {})) << "walked again once something it read changed";
	}

	TEST_F(ChainsTest, R20_ARingPointFallsInsideItsRing) {
		const EntityID colonist = createColonist({10.0F, 10.0F});
		ASSERT_TRUE(startChainAt(colonist, "wander", 0, {}));
		const float distance = glm::distance(world::offset(kLanding, task(colonist).targetPosition), glm::vec2(10.0F, 10.0F));
		EXPECT_GE(distance, 2.0F);
		EXPECT_LE(distance, 6.0F);
		ASSERT_TRUE(runUntil([&] { return !running(colonist, "wander"); }));
		EXPECT_FALSE(action(colonist).isActive()) << "a chain that ends on a go acts on nothing";
	}

	TEST_F(ChainsTest, R21_AReliefOrASleepWithNoBetterPlaceHappensWhereTheCreatureStands) {
		const EntityID colonist = createColonist({3.0F, 4.0F});
		ASSERT_TRUE(startChainAt(colonist, "relieve", 0, {}));
		world->update(kTick);
		ASSERT_TRUE(action(colonist).isActive()) << "started where it stands, with no walk";
		EXPECT_TRUE(isNear(position(colonist), {3.0F, 4.0F}));
		ASSERT_TRUE(runUntil([&] { return !running(colonist, "relieve"); }));
		std::size_t piles = 0;
		for (auto [entity, appearance, at] : world->view<Appearance, Location>()) {
			piles += appearance.defName == "Misc_BioPile" && isNear(at.point, {3.0F, 4.0F}) ? 1U : 0U;
		}
		EXPECT_EQ(piles, 1U);

		setNeed(colonist, "energy", 20.0F);
		ASSERT_TRUE(startChainAt(colonist, "sleep", 0, {}));
		ASSERT_TRUE(runUntil([&] { return !running(colonist, "sleep"); }));
		EXPECT_NEAR(need(colonist, "energy"), 20.0F + 40.0F * actionEntries.groundSleepQuality, 0.01F) << "at the ground's quality";
	}

	TEST_F(ChainsTest, R22_TwoDoStepsAtOnePlaceRunOneAfterTheOther) {
		const EntityID colonist = createColonist();
		remember(colonist, {2.0F, 0.0F}, "Pond", assets::CapabilityType::Drinkable);
		setNeed(colonist, "thirst", 30.0F);
		setNeed(colonist, "hygiene", 30.0F);
		ASSERT_TRUE(startChainAt(colonist, "drink_and_rinse", 0, {}));
		ASSERT_TRUE(runUntil([&] { return finishedCount("test/sip") == 1; }));
		EXPECT_EQ(finishedCount("test/rinse"), 0U);
		ASSERT_TRUE(runUntil([&] { return finishedCount("test/rinse") == 1; }));
		EXPECT_FLOAT_EQ(need(colonist, "thirst"), 70.0F);
		EXPECT_FLOAT_EQ(need(colonist, "hygiene"), 60.0F);
	}

	// --- Step kinds ---

	// --- Chains in the decision ---

	// --- Re-checked on arrival ---

	// A need's chain on its second leg is still its option: the decision's pick for the first `go` is not the target the
	// second leg walks to, so it neither keeps it nor sends him back to the first leg.
	TEST_F(ChainsTest, ANeedChainOnItsSecondLegKeepsItsWalk) {
		const EntityID colonist = createTester({0.0F, 0.0F}, "TwoLegger");
		remember(colonist, {3.0F, 0.0F}, "Pond", assets::CapabilityType::Drinkable);
		const ChainTarget rock = remember(colonist, {12.0F, 0.0F}, "Rock", assets::CapabilityType::Carryable);
		setNeed(colonist, "recreation", 20.0F);
		ASSERT_TRUE(runUntil(
			[&] { return running(colonist, "pond_then_rock") && task(colonist).chain.frames[0].step == 2 && task(colonist).state == TaskState::Moving; }, 10.0F
		));
		EXPECT_EQ(task(colonist).chain.stepTarget.identity, rock.identity);
		run(2.0F);
		ASSERT_TRUE(running(colonist, "pond_then_rock"));
		EXPECT_GE(task(colonist).chain.frames[0].step, 2U) << "still on the second leg";
		EXPECT_EQ(task(colonist).chain.stepTarget.identity, rock.identity);
		EXPECT_TRUE(runUntil([&] { return startedCount("test/relax") > 0; }, 15.0F)) << "he rests at the rock";
		EXPECT_EQ(startedCount("test/sip"), 1U) << "one trip to the pond";
	}

	// A need met by something else on the way: where the walk ends the trip is no longer needed, so its action does not
	// start, the chain ends, and he decides again at once.
	TEST_F(ChainsTest, ANeedMetOnTheWayIsNotActedOnWhereTheWalkEnds) {
		const EntityID colonist = createTester({0.0F, 0.0F}, "Pairer");
		setNeed(colonist, "recreation", 25.0F);
		ASSERT_TRUE(runUntil([&] { return running(colonist, "rest_alone"); }, 1.0F));
		ASSERT_EQ(task(colonist).state, TaskState::Moving);
		const glm::vec2 walkedTo = world::offset(kLanding, task(colonist).chain.stepTarget.position);
		// While he walks his chain is not offered, and it holds against the idle rung below it.
		setNeed(colonist, "recreation", 100.0F);
		ASSERT_TRUE(runUntil([&] { return !running(colonist, "rest_alone"); }, 10.0F));
		EXPECT_LE(glm::distance(position(colonist), walkedTo), ActionSystem::kSameSpotMeters) << "it ended where the walk did";
		EXPECT_EQ(startedCount("test/rest"), 0U) << "a need no longer below seek is not acted on";
		EXPECT_FALSE(task(colonist).decideAtInterval) << "he decides again at once, not at the interval";
		world->update(kTick);
		EXPECT_TRUE(task(colonist).isActive()) << "the next update decided";
		EXPECT_EQ(startedCount("test/rest"), 0U);
	}

	// Two needs whose rows offer a chain for both while the other seeks too, as relief's do. He sets out to meet one, the
	// other crosses seek on the way, and where the walk ends the chain for both acts at once, at the same place.
	TEST_F(ChainsTest, ASecondNeedCrossingSeekOnTheWayIsMetWithTheFirstWhereTheWalkEnds) {
		const EntityID colonist = createTester({0.0F, 0.0F}, "Pairer");
		setNeed(colonist, "recreation", 25.0F);
		ASSERT_TRUE(runUntil([&] { return running(colonist, "rest_alone"); }, 1.0F));
		const glm::vec2 walkedTo = world::offset(kLanding, task(colonist).chain.stepTarget.position);
		setNeed(colonist, "temperature", 30.0F);
		// No decision of the interval falls on the way, so only the re-check where the walk ends sees the second need.
		bool walking = false;
		for (int tick = 0; tick < 100 && !action(colonist).isActive(); ++tick) {
			task(colonist).restartDecisionTimer();
			walking = running(colonist, "rest_alone") && task(colonist).state == TaskState::Moving;
			world->update(kTick);
		}
		EXPECT_TRUE(walking) << "the update that ended the walk started the action";
		EXPECT_TRUE(running(colonist, "rest_and_warm"));
		EXPECT_TRUE(ecs::testing::isPerforming(action(colonist), "test/rest_and_warm"));
		EXPECT_EQ(startedCount("test/rest"), 0U);
		EXPECT_LE(glm::distance(world::offset(kLanding, task(colonist).chain.stepTarget.position), walkedTo), ActionSystem::kSameSpotMeters) << "no second walk";
		const NeedsComponent& needs = *world->getComponent<NeedsComponent>(colonist);
		EXPECT_EQ(task(colonist).chain.needs, needs.bitOf("recreation") | needs.bitOf("temperature"));
		ASSERT_TRUE(runUntil([&] { return finishedCount("test/rest_and_warm") == 1; }, 3.0F));
		EXPECT_FLOAT_EQ(need(colonist, "temperature"), 90.0F);
		EXPECT_FLOAT_EQ(need(colonist, "recreation"), 85.0F);
	}

	// He sets out to meet both needs, and one is met by something else on the way: where the walk ends the chain for the
	// one still below seek acts, at the same place, and the need met on the way is left as it is.
	TEST_F(ChainsTest, OneOfTwoNeedsMetOnTheWayLeavesTheOtherMetAloneWhereTheWalkEnds) {
		const EntityID colonist = createTester({0.0F, 0.0F}, "Pairer");
		setNeed(colonist, "recreation", 25.0F);
		setNeed(colonist, "temperature", 30.0F);
		ASSERT_TRUE(runUntil([&] { return running(colonist, "rest_and_warm"); }, 1.0F));
		const glm::vec2 walkedTo = world::offset(kLanding, task(colonist).chain.stepTarget.position);
		setNeed(colonist, "temperature", 100.0F);
		bool walking = false;
		for (int tick = 0; tick < 100 && !action(colonist).isActive(); ++tick) {
			task(colonist).restartDecisionTimer();
			walking = running(colonist, "rest_and_warm") && task(colonist).state == TaskState::Moving;
			world->update(kTick);
		}
		EXPECT_TRUE(walking) << "the update that ended the walk started the action";
		EXPECT_TRUE(running(colonist, "rest_alone"));
		EXPECT_TRUE(ecs::testing::isPerforming(action(colonist), "test/rest"));
		EXPECT_EQ(startedCount("test/rest_and_warm"), 0U);
		EXPECT_LE(glm::distance(world::offset(kLanding, task(colonist).chain.stepTarget.position), walkedTo), ActionSystem::kSameSpotMeters) << "no second walk";
		ASSERT_TRUE(runUntil([&] { return finishedCount("test/rest") == 1; }, 3.0F));
		EXPECT_FLOAT_EQ(need(colonist, "recreation"), 85.0F);
		EXPECT_NEAR(need(colonist, "temperature"), 100.0F, 0.5F) << "the need met on the way is not acted on";
	}

	// The chain that ranks first where the walk ends cannot start: he acts on his own chain there, in the same update, and
	// the spot he stands at is not refused.
	TEST_F(ChainsTest, AReplacementThatCannotStartLeavesHimHisOwnTripWhereTheWalkEnds) {
		const EntityID colonist = createTester({0.0F, 0.0F}, "DoomedPairer");
		setNeed(colonist, "recreation", 25.0F);
		ASSERT_TRUE(runUntil([&] { return running(colonist, "rest_alone"); }, 1.0F));
		setNeed(colonist, "temperature", 30.0F);
		bool walking = false;
		for (int tick = 0; tick < 100 && !action(colonist).isActive(); ++tick) {
			task(colonist).restartDecisionTimer();
			walking = running(colonist, "rest_alone") && task(colonist).state == TaskState::Moving;
			world->update(kTick);
		}
		EXPECT_TRUE(walking) << "the update that ended the walk started the action";
		EXPECT_TRUE(running(colonist, "rest_alone"));
		EXPECT_TRUE(ecs::testing::isPerforming(action(colonist), "test/rest"));
		EXPECT_FALSE(task(colonist).decideAtInterval);
		// No refusal was left on him: once rest is done and both needs seek again, the next decision still offers the chain
		// for both rather than passing it over as refused (whether it is picked is the ring's draw: it wins only a tie).
		ASSERT_TRUE(runUntil([&] { return finishedCount("test/rest") == 1; }, 3.0F));
		setNeed(colonist, "recreation", 25.0F);
		requestDecision(task(colonist));
		world->update(kTick);
		const std::vector<EvaluatedOption> offered = tracedOptionsOf(colonist);
		const auto both = std::ranges::find(offered, uint8_t{2}, &EvaluatedOption::needsServed);
		ASSERT_NE(both, offered.end());
		EXPECT_TRUE(both->status == OptionStatus::Selected || both->status == OptionStatus::Available) << "not refused where the walk ended";
	}

	// Nothing changed on the way: the action starts in the update the walk ends, as it always has.
	TEST_F(ChainsTest, ATripThatStillFitsActsInTheUpdateItsWalkEnds) {
		const EntityID colonist = createTester({0.0F, 0.0F}, "Pairer");
		setNeed(colonist, "recreation", 25.0F);
		ASSERT_TRUE(runUntil([&] { return running(colonist, "rest_alone"); }, 1.0F));
		bool walking = false;
		for (int tick = 0; tick < 100 && !action(colonist).isActive(); ++tick) {
			walking = task(colonist).chain.frame().step == 0 && task(colonist).state == TaskState::Moving;
			world->update(kTick);
		}
		EXPECT_TRUE(ecs::testing::isPerforming(action(colonist), "test/rest"));
		EXPECT_TRUE(walking) << "the update that ended the walk started the action: no update between them";
	}

	// Needs the trip does not serve cross seek in the last moment of the walk. Their chain serves two needs and walks to the
	// same pond, so it outranks the trip's on the same rung at any decision and would act where he stands, but no decision
	// fell before the walk ended, and the re-check where it ends offers only the trip's own needs: he does what he walked
	// there for.
	TEST_F(ChainsTest, AnOptionOfNeedsTheTripDoesNotServeDoesNotTakeHimWhereItsWalkEnds) {
		const EntityID colonist = createTester({0.0F, 0.0F}, "Pairer");
		remember(colonist, {3.0F, 0.0F}, "Pond", assets::CapabilityType::Drinkable);
		setNeed(colonist, "hygiene", 30.0F);
		ASSERT_TRUE(runUntil([&] { return running(colonist, "scrub"); }, 1.0F));
		setNeed(colonist, "recreation", 25.0F);
		setNeed(colonist, "temperature", 30.0F);
		for (int tick = 0; tick < 100 && !action(colonist).isActive(); ++tick) {
			task(colonist).restartDecisionTimer();
			world->update(kTick);
		}
		EXPECT_TRUE(running(colonist, "scrub"));
		EXPECT_TRUE(ecs::testing::isPerforming(action(colonist), "test/scrub"));
		EXPECT_TRUE(runUntil([&] { return finishedCount("test/scrub") == 1; }, 3.0F));
	}

	// Temperature seeks too: bask serves both needs, but serving more needs only breaks a tie of score, so the relax in
	// progress (its distance 0 and its in-progress bonus) holds against the farther bask on the same rung. An option
	// clearly ahead on its rung takes over (R03); a higher rung interrupts the action (R04, the non-interruptable test).
	TEST_F(ChainsTest, R04_AnInterruptableChainActionHoldsAgainstAFartherChainForMoreNeedsOnItsRung) {
		const EntityID colonist = createTester();
		remember(colonist, {1.0F, 0.0F}, "Pond", assets::CapabilityType::Drinkable);
		remember(colonist, {-6.0F, 0.0F}, "Rock", assets::CapabilityType::Carryable);
		setNeed(colonist, "recreation", 25.0F);
		ASSERT_TRUE(runUntil([&] { return running(colonist, "unwind") && action(colonist).isActive(); }, 5.0F));
		setNeed(colonist, "temperature", 30.0F);
		EXPECT_FALSE(runUntil([&] { return running(colonist, "bask"); }, 1.0F)) << "the chain for both needs jumped the relax in progress";
	}

	// Unwind and bask tied on score (the pond and the rock in one place): the chain serving both needs wins the tie.
	TEST_F(ChainsTest, OneOptionForAChainSeveralNeedsNameRanksByTheNeedsItServes) {
		const EntityID colonist = createTester();
		remember(colonist, {2.0F, 0.0F}, "Pond", assets::CapabilityType::Drinkable);
		remember(colonist, {2.0F, 0.0F}, "Rock", assets::CapabilityType::Carryable);
		setNeed(colonist, "recreation", 25.0F);
		setNeed(colonist, "temperature", 30.0F);
		world->update(kTick);
		const std::vector<EvaluatedOption> offered = tracedOptionsOf(colonist);
		ASSERT_EQ(offered.size(), 3U) << "unwind, one bask for both needs, and the idle stroll";
		const auto stroll = std::ranges::find(offered, assets::PriorityConfig::Get().decisionRungs().idle, &EvaluatedOption::tier);
		ASSERT_NE(stroll, offered.end());
		EXPECT_FALSE(stroll->targetPosition.has_value()) << "never reached, so its target drew nothing from the generator";
		const auto basks = std::ranges::count_if(offered, [](const EvaluatedOption& option) { return option.needsServed == 2; });
		EXPECT_EQ(basks, 1) << "one option serves both needs that name bask";
		EXPECT_TRUE(running(colonist, "bask")) << "serving two needs, it wins its tie with unwind";
		const NeedsComponent& needs = *world->getComponent<NeedsComponent>(colonist);
		EXPECT_EQ(task(colonist).chain.needs, needs.bitOf("recreation") | needs.bitOf("temperature"));
		EXPECT_EQ(task(colonist).chain.entryKind, ChainEntryKind::Need);
		EXPECT_EQ(task(colonist).reason.rfind("Recreation at 25%", 0), 0U) << "the trace names its earlier need: " << task(colonist).reason;
	}

	TEST_F(ChainsTest, AnIdleRowIsOfferedOnTheIdleRungAndRunsItsChain) {
		const EntityID colonist = createTester();
		world->update(kTick);
		EXPECT_TRUE(running(colonist, "stroll"));
		EXPECT_EQ(task(colonist).priorityTier, assets::PriorityConfig::Get().decisionRungs().idle);
		EXPECT_EQ(task(colonist).chain.entryKind, ChainEntryKind::Idle);
	}

	TEST_F(ChainsTest, ASatisfiedByRowIsOfferedOnlyWhileItsConditionHolds) {
		const auto&	   rungs = assets::PriorityConfig::Get().decisionRungs();
		const EntityID colonist = createTester({0.0F, 0.0F}, "Chooser");
		remember(colonist, {2.0F, 0.0F}, "Pond", assets::CapabilityType::Drinkable);
		remember(colonist, {-2.0F, 0.0F}, "Rock", assets::CapabilityType::Carryable);
		// The need chains offered, and the trace rows of a seeking need none of whose rows applies.
		const auto offered = [&] {
			std::vector<EvaluatedOption> found;
			for (const EvaluatedOption& option : tracedOptionsOf(colonist)) {
				if ((option.tier == rungs.ordinaryNeed || option.tier == rungs.urgentNeed) && option.status != OptionStatus::NoRowApplies) {
					found.push_back(option);
				}
			}
			return found;
		};
		const auto unmet = [&](std::string_view need) {
			return std::ranges::count_if(tracedOptionsOf(colonist), [&](const EvaluatedOption& option) {
				return option.status == OptionStatus::NoRowApplies && option.needSlot == ecs::testing::shippedNeedSlot(need);
			});
		};
		// The trace line of recreation's row when none of its rows applies; empty when it has none.
		const auto unmetLine = [&] {
			for (const EvaluatedOption& option : tracedOptionsOf(colonist)) {
				if (option.status == OptionStatus::NoRowApplies && option.needSlot == ecs::testing::shippedNeedSlot("recreation")) {
					return describeOption(*world, option);
				}
			}
			return std::string();
		};
		const auto decidesAgain = [&] {
			const auto last = world->getComponent<DecisionTrace>(colonist)->evaluatedAt;
			return runUntil([&] { return world->getComponent<DecisionTrace>(colonist)->evaluatedAt != last; }, 5.0F);
		};

		// Recreation seeks, and neither row applies: unwind's condition is false of a warm creature, and bask's reads an
		// attribute the creature lacks, so it is Unknown. The trace says so.
		setNeed(colonist, "recreation", 25.0F);
		world->update(kTick);
		EXPECT_TRUE(offered().empty());
		EXPECT_EQ(unmet("recreation"), 1);
		EXPECT_EQ(unmetLine(), "Recreation at 25% (no way to meet it now)");
		EXPECT_FALSE(running(colonist, "unwind"));
		EXPECT_FALSE(running(colonist, "bask"));

		// Cold: recreation's unwind row applies. Temperature seeks too and names unwind, but only while recreation is
		// below 20, so the one option serves recreation alone.
		setNeed(colonist, "temperature", 20.0F);
		ASSERT_TRUE(runUntil([&] { return running(colonist, "unwind"); }, 5.0F)) << "offered once the creature is cold";
		ASSERT_EQ(offered().size(), 1U) << "unwind alone: bask's condition is still Unknown";
		EXPECT_EQ(offered().front().needsServed, 1);
		EXPECT_EQ(task(colonist).chain.needs, world->getComponent<NeedsComponent>(colonist)->bitOf("recreation"));
		EXPECT_EQ(unmet("recreation"), 0);
		EXPECT_EQ(unmet("temperature"), 1);

		// Recreation very low: temperature's row applies as well, and the one unwind option serves both needs.
		setNeed(colonist, "recreation", 15.0F);
		ASSERT_TRUE(decidesAgain());
		ASSERT_EQ(offered().size(), 1U);
		EXPECT_EQ(offered().front().needsServed, 2);
		EXPECT_EQ(unmet("temperature"), 0);

		setNeed(colonist, "temperature", 100.0F);
		ASSERT_TRUE(decidesAgain());
		EXPECT_TRUE(offered().empty()) << "no longer offered once the condition is false again";
		EXPECT_EQ(unmet("recreation"), 1);

		setNeed(colonist, "recreation", 5.0F);
		ASSERT_TRUE(decidesAgain());
		EXPECT_EQ(unmetLine(), "Recreation at 5% (critical) (no way to meet it now)");
	}

	TEST_F(ChainsTest, AnIdleRowIsOfferedOnlyWhileItsConditionHolds) {
		const auto&	   rungs = assets::PriorityConfig::Get().decisionRungs();
		const EntityID colonist = createTester({0.0F, 0.0F}, "Chooser");
		// The idle rows offered, by their rank: 254 for the creature's first row as written, 253 for its second. A met
		// need's satisfied row sits on the idle rung too, and is no idle row.
		const auto idleRanks = [&] {
			std::vector<int> ranks;
			for (const EvaluatedOption& option : tracedOptionsOf(colonist)) {
				if (option.tier == rungs.idle && option.status != OptionStatus::Satisfied) {
					ranks.push_back(option.orderRank);
				}
			}
			return ranks;
		};
		const auto decidesAgain = [&] {
			const auto last = world->getComponent<DecisionTrace>(colonist)->evaluatedAt;
			return runUntil([&] { return world->getComponent<DecisionTrace>(colonist)->evaluatedAt != last; }, 5.0F);
		};

		world->update(kTick);
		EXPECT_EQ(idleRanks(), (std::vector<int>{254, 253}));
		EXPECT_TRUE(running(colonist, "stroll")) << "warm, so the first idle row applies and ranks first";

		setNeed(colonist, "temperature", 40.0F);
		ASSERT_TRUE(decidesAgain());
		EXPECT_EQ(idleRanks(), (std::vector<int>{253})) << "the first row is not offered to a cold creature, and the second keeps its place";

		setNeed(colonist, "temperature", 100.0F);
		ASSERT_TRUE(decidesAgain());
		EXPECT_EQ(idleRanks(), (std::vector<int>{254, 253}));
	}

	// A condition that does not parse is one load error naming the file, the entry, and the row, however many creatures
	// include the behavior; a creature's own need names the creature's file. Two rows of one need or one behavior whose
	// conditions are exact negations of each other are a warning naming both.
	TEST_F(ChainsTest, RowConditionsThatDoNotParseAreLoadErrorsAndExactNegationsAWarning) {
		const ecs::testing::SyntheticEntries broken(
			"row-conditions",
			ecs::testing::SyntheticEntryOptions{
				.definitions = ecs::testing::SyntheticDefinitions::RegistryThenShipped,
				.shippedFolders = {"behaviors", "actions"},
				.creatures = {"First", "Second"},
			}
		);
		broken.write("behaviors/test/tending.xml", kTending);
		broken.write("behaviors/test/chains.xml", kChains);
		broken.write("work/test_work.xml", kWork);
		broken.write(
			"behaviors/test/guessing.xml",
			R"xml(<behavior id="guessing" label="Guessing">
  <need id="hygiene" label="Hygiene" seek="50" urgent="25" critical="10"><drains perGameMinute="0.01"/><satisfiedBy chain="unwind"/><satisfiedBy chain="bask" when="pocket_food &lt; 1"/></need>
  <idle chain="stroll" when="need(hygiene) &lt; 30"/>
  <idle chain="stroll" when="craving(digestion)"/>
</behavior>)xml"
		);
		// Recreation's first two rows are one comparison with complementary operators and its third is no negation of
		// either; the idle rows are a condition and its `not`.
		broken.write(
			"behaviors/test/opposing.xml",
			R"xml(<behavior id="opposing" label="Opposing">
  <need id="recreation" label="Recreation" seek="50" urgent="25" critical="10"><drains perGameMinute="0.01"/><satisfiedBy chain="unwind" when="need(hygiene) &lt; 30"/><satisfiedBy chain="bask" when="need(hygiene) >= 30"/><satisfiedBy chain="bask" when="need(hygiene) > 30"/></need>
  <idle chain="stroll" when="is_night and need(hygiene) &lt; 30"/>
  <idle chain="stroll"/>
  <idle chain="stroll" when="not (is_night and need(hygiene) &lt; 30)"/>
</behavior>)xml"
		);
		broken.write(
			"creatures/First/First.xml",
			R"(<AssetDefinitions><AssetDef><defName>First</defName><assetType>simple</assetType>
  <creature mood="false"><behavior id="test/guessing"/>
    <need id="thirst" label="Thirst" seek="50" urgent="25" critical="10"><drains perGameMinute="0.01"/><satisfiedBy chain="test/unwind" when="need(thirst) &lt;"/></need>
  </creature>
</AssetDef></AssetDefinitions>)"
		);
		broken.write(
			"creatures/Second/Second.xml",
			R"(<AssetDefinitions><AssetDef><defName>Second</defName><assetType>simple</assetType>
  <creature mood="false"><behavior id="test/guessing"/></creature>
</AssetDef></AssetDefinitions>)"
		);
		const assets::EntryLoad loaded = broken.load();
		ASSERT_TRUE(loaded.errors.empty()) << ::testing::PrintToString(loaded.errors);

		const conditions::RowConditionsLoad compiled = conditions::compileRowConditions(loaded.library, thoughts->vocabulary);
		ASSERT_EQ(compiled.errors.size(), 3U) << ::testing::PrintToString(compiled.errors);
		const auto named = [&](std::string_view start) {
			return std::ranges::count_if(compiled.errors, [&](const std::string& error) { return error.rfind(start, 0) == 0; });
		};
		EXPECT_EQ(named("[behaviors] test/guessing.xml: <behavior id=\"guessing\"> row 2 <idle>: "), 1) << ::testing::PrintToString(compiled.errors);
		EXPECT_EQ(named("[behaviors] test/guessing.xml: <need id=\"hygiene\"> row 2 <satisfiedBy>: "), 1)
			<< "once, for the two creatures that include it: " << ::testing::PrintToString(compiled.errors);
		EXPECT_EQ(named("[creatures] First/First.xml: <creature> <need id=\"thirst\"> row 1 <satisfiedBy>: "), 1)
			<< ::testing::PrintToString(compiled.errors);

		const std::string each = "; each row is its own option, never the else of another; when what they ask is Unknown, neither applies";
		EXPECT_EQ(
			compiled.warnings,
			(std::vector<std::string>{
				"[behaviors] test/opposing.xml: <behavior id=\"opposing\"> row 1 <idle> and row 3 <idle> have conditions that are exact "
				"negations of each other ('is_night and need(hygiene) < 30' and 'not (is_night and need(hygiene) < 30)')" +
					each,
				"[behaviors] test/opposing.xml: <need id=\"recreation\"> row 1 <satisfiedBy> and row 2 <satisfiedBy> have conditions that "
				"are exact negations of each other ('need(hygiene) < 30' and 'need(hygiene) >= 30')" +
					each,
			})
		);

		// Conditions are wired only with the library they were compiled from.
		EXPECT_TRUE(wired.rowConditions->compiledFrom(library));
		EXPECT_FALSE(wired.rowConditions->compiledFrom(loaded.library));
		EXPECT_FALSE(compiled.conditions.compiledFrom(loaded.library)) << "a row whose condition did not parse has none";
	}

	TEST_F(ChainsTest, R14_EqualChainOptionsBreakTheirTieTheSameWhateverOrderTheyWereMadeOrLearned) {
		// Two options tied on rung, needs served, and score (unwind and bask, both at one place 5 m off, each serving recreation alone),
		// made in one order by a Tester and in the other by a Backward, whose memories hold the two in either order, and
		// decided in either view order: the final tie-break picks the same chain every time.
		std::vector<std::string> picked;
		for (const bool testerFirst : {true, false}) {
			for (const char* creature : testerFirst ? std::array{"Tester", "Backward"} : std::array{"Backward", "Tester"}) {
				const float	   row = 20.0F * static_cast<float>(picked.size() + 1);
				const EntityID colonist = createTester({0.0F, row}, creature);
				const bool	   pondFirst = picked.size() % 2 == 0;
				for (const bool pond : {pondFirst, !pondFirst}) {
					if (pond) {
						remember(colonist, {5.0F, row}, "Pond", assets::CapabilityType::Drinkable);
					} else {
						remember(colonist, {5.0F, row}, "Rock", assets::CapabilityType::Carryable);
					}
				}
				setNeed(colonist, "recreation", 25.0F);
				world->update(kTick);
				ASSERT_TRUE(task(colonist).chain.active()) << creature;
				picked.push_back(library.chains[task(colonist).chain.frames[0].chain.index].id);
			}
		}
		for (const std::string& chain : picked) {
			EXPECT_EQ(chain, picked.front()) << "the final tie-break, not the order options were made or memories learned";
		}
	}

	TEST_F(ChainsTest, AChainOptionThatCannotStartDecidesAgainAtTheIntervalAndTheNextOptionWins) {
		const EntityID colonist = createTester({0.0F, 0.0F}, "Doomer");
		const ChainTarget pond = remember(colonist, {3.0F, 0.0F}, "Pond", assets::CapabilityType::Drinkable);
		setNeed(colonist, "recreation", 25.0F);
		world->update(kTick);
		EXPECT_FALSE(task(colonist).isActive()) << "the doomed chain failed to start";
		EXPECT_TRUE(task(colonist).decideAtInterval);
		EXPECT_FALSE(world->getComponent<SourceReachMemo>(colonist)->hasVerdict(std::get<PlaceKey>(pond.identity)))
			<< "a refusal, not a route verdict";
		const auto failedAt = world->getComponent<DecisionTrace>(colonist)->evaluatedAt;
		world->update(kTick);
		EXPECT_EQ(world->getComponent<DecisionTrace>(colonist)->evaluatedAt, failedAt) << "no decision the next frame";
		EXPECT_TRUE(runUntil([&] { return running(colonist, "stroll"); }, 1.0F)) << "the next option, the idle stroll, wins at the interval";
	}

	TEST_F(ChainsTest, AFailedStartIsRefusedOnItsFirstTargetAloneForAWhileAndLeavesOtherOptionsTheirTarget) {
		const auto& rungs = assets::PriorityConfig::Get().decisionRungs();
		// The doomed chain's option, by its rung (the Doomer's one need chain).
		const auto doomed = [&](EntityID colonist) -> std::optional<EvaluatedOption> {
			for (const EvaluatedOption& option : tracedOptionsOf(colonist)) {
				if (option.tier == rungs.ordinaryNeed) {
					return option;
				}
			}
			return std::nullopt;
		};
		const auto near = [](const std::optional<world::WorldPoint>& at, glm::vec2 expected) { return at.has_value() && glm::distance(world::offset(kLanding, *at), expected) < 0.6F; };

		// Refused on the pond it failed on until the refusal's AI updates have run, then offered there again.
		const EntityID colonist = createTester({0.0F, 0.0F}, "Doomer");
		world->getComponent<MovementTarget>(colonist)->speed = 0.0F;
		remember(colonist, {3.0F, 0.0F}, "Pond", assets::CapabilityType::Drinkable);
		setNeed(colonist, "recreation", 25.0F);
		world->update(kTick);
		ASSERT_FALSE(task(colonist).isActive()) << "the doomed chain failed to start";
		const auto failedAt = world->getComponent<DecisionTrace>(colonist)->evaluatedAt;
		ASSERT_TRUE(runUntil([&] { return world->getComponent<DecisionTrace>(colonist)->evaluatedAt != failedAt; }, 1.0F));
		ASSERT_TRUE(doomed(colonist).has_value());
		EXPECT_EQ(doomed(colonist)->status, OptionStatus::NoSource) << "refused on the pond it failed on";
		int updates = 0;
		const bool offeredAgain = runUntil(
			[&] {
				++updates;
				const std::optional<EvaluatedOption> option = doomed(colonist);
				return option.has_value() && option->status == OptionStatus::Selected && near(option->targetPosition, {3.0F, 0.0F});
			},
			40.0F
		);
		EXPECT_TRUE(offeredAgain) << "the refusal expires";
		EXPECT_GE(updates, static_cast<int>(ticks::updatesFor(4.8))) << "after about kChainRefusalTicks AI updates";

		// Another chain's option for the same pond does not pass it over: the refusal is the doomed chain's alone.
		setNeed(colonist, "recreation", 100.0F);
		setNeed(colonist, "thirst", 30.0F);
		ASSERT_TRUE(runUntil([&] { return running(colonist, "common/drink_at_water"); }, 2.0F));
		EXPECT_LT(glm::distance(world::offset(kLanding, task(colonist).targetPosition), glm::vec2{3.0F, 0.0F}), 0.6F) << "the drink heads for the near pond";

		// The same chain is offered on the next pond its query ranked, the creature standing where it was.
		const EntityID other = createTester({0.0F, 40.0F}, "Doomer");
		world->getComponent<MovementTarget>(other)->speed = 0.0F;
		remember(other, {3.0F, 40.0F}, "Pond", assets::CapabilityType::Drinkable);
		remember(other, {9.0F, 40.0F}, "Pond", assets::CapabilityType::Drinkable);
		setNeed(other, "recreation", 25.0F);
		world->update(kTick);
		ASSERT_FALSE(task(other).isActive());
		ASSERT_TRUE(near(doomed(other)->targetPosition, {3.0F, 40.0F})) << "it failed on the nearer pond";
		EXPECT_TRUE(runUntil(
			[&] {
				const std::optional<EvaluatedOption> option = doomed(other);
				return option.has_value() && option->status == OptionStatus::Selected && near(option->targetPosition, {9.0F, 40.0F});
			},
			1.0F
		)) << "offered on the farther pond at the next interval";
	}

	TEST_F(ChainsTest, AnIdleRowRefusedOnADrawnPlaceStaysRefusedWhereverTheNextPointFallsAndWanderWins) {
		const EntityID colonist = createTester({0.0F, 0.0F}, "Idler");
		world->update(kTick);
		ASSERT_FALSE(task(colonist).isActive()) << "the idle row above wander failed to start";
		EXPECT_TRUE(runUntil([&] { return running(colonist, "common/wander"); }, 1.0F)) << "wander wins at the next decision";
	}

	TEST_F(ChainsTest, AChainThatFinishesAsItStartsIsStartedAtMostOncePerInterval) {
		const EntityID colonist = createTester({0.0F, 0.0F}, "Arriver");
		remember(colonist, {0.2F, 0.0F}, "Pond", assets::CapabilityType::Drinkable);
		setNeed(colonist, "recreation", 25.0F);
		int		  decisions = 0;
		uint64_t  last = 0;
		for (int tick = 0; tick < 20; ++tick) {
			world->update(kTick);
			const auto at = world->getComponent<DecisionTrace>(colonist)->evaluatedAt;
			decisions += at != last ? 1 : 0;
			last = at;
		}
		EXPECT_FALSE(task(colonist).isActive()) << "its go is already met, so it finished as it started";
		EXPECT_LE(decisions, 5) << "two seconds hold at most one decision per half-second interval, not one a frame";
		EXPECT_GE(decisions, 3);
	}

	TEST_F(ChainWorkTest, AWorkOptionStartsItsChainWithTheGoalAndTakesEveryClaimItsStepsNameAtSelection) {
		const EntityID colonist = createTester();
		const Root	   site = buildRoot("Stick", 2, {8.0F, 0.0F});
		pileAt(colonist, {3.0F, 0.0F}, "Stick", 5, 2);
		world->update(kTick);
		ASSERT_TRUE(running(colonist, "haul_from_pile"));
		const Task& working = task(colonist);
		EXPECT_EQ(working.chain.entryKind, ChainEntryKind::Work);
		EXPECT_EQ(working.chain.goal.goalId, site.goal);
		EXPECT_EQ(working.chain.goal.rootGoalId, site.goal);
		EXPECT_EQ(working.chain.goal.item, id("Stick"));
		EXPECT_EQ(working.chain.goal.quantity, 2U);
		EXPECT_EQ(working.chain.goal.cargo, 0U);
		EXPECT_EQ(working.priorityTier, assets::PriorityConfig::Get().decisionRungs().committedWork) << "its root is a build";
		EXPECT_EQ(claimed(working, ClaimKind::SourceQuantity), 2U) << "the unmet have's fetch claims its take";
		EXPECT_EQ(claimed(working, ClaimKind::Inbound), 2U);
		EXPECT_EQ(claimed(working, ClaimKind::InFlight), 2U);
		EXPECT_EQ(indexedClaims(working.instanceId).size(), working.claims.size()) << "filed with the index at selection";
		ASSERT_TRUE(runUntil([&] { return !running(colonist, "haul_from_pile"); }));
		EXPECT_EQ(world->getComponent<StructureBlueprint>(site.site)->delivered.size(), 1U);
	}

	TEST_F(ChainWorkTest, TwoCreaturesContestingOneChainsClaimInOneUpdateNeverBothTakeIt) {
		const EntityID first = createTester({0.0F, 0.0F});
		const EntityID second = createTester({0.0F, 1.0F});
		buildRoot("Stick", 2, {8.0F, 0.0F});
		pileAt(first, {3.0F, 0.0F}, "Stick", 2, 2);
		remember(second, {3.0F, 0.0F}, "Stick", assets::CapabilityType::Carryable);
		world->update(kTick);
		const int hauling = (running(first, "haul_from_pile") ? 1 : 0) + (running(second, "haul_from_pile") ? 1 : 0);
		EXPECT_EQ(hauling, 1) << "the first selection's claim, filed at once, takes the pile from the second";
	}

	TEST_F(ChainWorkTest, ACutOptionClaimsItsExpectedYieldAndAColonistWhoCannotLiftShowsNoRoom) {
		const EntityID colonist = createTester();
		const Root	   site = buildRoot("Stick", 2, {8.0F, 0.0F});
		remember(colonist, {3.0F, 0.0F}, "StickBush", assets::CapabilityType::Harvestable);
		world->update(kTick);
		ASSERT_TRUE(running(colonist, "cut_and_deliver"));
		EXPECT_EQ(task(colonist).chain.goal.expectedYield, 2U) << "the bush's five, capped at the site's need";
		EXPECT_EQ(claimed(task(colonist), ClaimKind::InFlight), 2U);

		const Root	   other = buildRoot("Stick", 2, {8.0F, 20.0F});
		const EntityID weak = createTester({0.0F, 20.0F});
		inventory(weak).carryCapacityKg = 0.0F;
		pileAt(weak, {3.0F, 20.0F}, "Stick", 5, 2);
		world->update(kTick);
		const auto noRoom = std::ranges::count_if(tracedOptionsOf(weak), [&](const EvaluatedOption& option) {
			return option.chainGoalId == other.goal && option.status == OptionStatus::NoRoom;
		});
		EXPECT_EQ(noRoom, 1) << "a pile it cannot lift any of is no option, shown as NoRoom";
	}

	TEST_F(ChainWorkTest, ACutForARootIsSizedNetOfTheGoodsHeCarriesTowardIt) {
		const EntityID colonist = createTester();
		buildRoot("Stick", 4, {8.0F, 0.0F});
		remember(colonist, {3.0F, 0.0F}, "StickBush", assets::CapabilityType::Harvestable);
		addItem(inventory(colonist), "Stick", 2);
		world->update(kTick);
		ASSERT_TRUE(running(colonist, "cut_and_deliver"));
		EXPECT_EQ(task(colonist).chain.goal.expectedYield, 2U) << "the site's four, less the two he carries toward it";
	}

	TEST_F(ChainWorkTest, ACarryInToAStorageContainerIsNoMoreThanTheRoomOthersInboundLeavesIt) {
		const StorageRoot root = storageRoot({8.0F, 0.0F}, 1, 0);
		ASSERT_TRUE(promiseASlotToLogs(root));

		const EntityID carrier = createTester();
		addItem(inventory(carrier), "Stick", 4);
		world->update(kTick);
		EXPECT_EQ(offeredToward(carrier, root.goal), 0) << "the sticks would have no room once the logs are in";
	}

	TEST_F(ChainWorkTest, APickupTowardAStorageContainerIsNoLargerThanTheRoomOthersInboundLeavesIt) {
		// Nineteen sticks fill one of its two slots, and the logs are promised the other: one more stick fits, though the
		// storage container's rules ask for twenty-one.
		const StorageRoot root = storageRoot({8.0F, 0.0F}, 2, 19);
		ASSERT_TRUE(promiseASlotToLogs(root));

		const EntityID stocker = createTester({0.0F, -4.0F});
		pileAt(stocker, {3.0F, -4.0F}, "Stick", 5, 5);
		world->update(kTick);
		ASSERT_TRUE(running(stocker, "haul_from_pile"));
		EXPECT_EQ(task(stocker).chain.goal.quantity, 1U) << "the room the logs leave, not the pile's five";
		EXPECT_EQ(claimed(task(stocker), ClaimKind::SourceQuantity), 1U);
	}

	TEST_F(ChainWorkTest, NothingIsFetchedOrCutForAStorageContainerWithNoRoomAndNoSourceIsAsked) {
		const StorageRoot root = storageRoot({8.0F, 0.0F}, 1, 0);
		ASSERT_TRUE(promiseASlotToLogs(root));

#ifdef DEVELOPMENT_BUILD
		// The logger's own asks for the storage container are filed already.
		const std::size_t recordsBefore = wired.evaluator->recordCount(root.goal);
#endif
		const EntityID stocker = createTester({0.0F, -4.0F});
		pileAt(stocker, {3.0F, -4.0F}, "Stick", 5, 5);
		remember(stocker, {-3.0F, -4.0F}, "StickBush", assets::CapabilityType::Harvestable);
		world->update(kTick);
		EXPECT_EQ(offeredToward(stocker, root.goal), 0) << "neither the pickup nor the cut";
		EXPECT_FALSE(running(stocker, "haul_from_pile"));
		EXPECT_FALSE(running(stocker, "cut_and_deliver"));
#ifdef DEVELOPMENT_BUILD
		EXPECT_EQ(wired.evaluator->recordCount(root.goal), recordsBefore) << "he asked no source query for the storage container";
#endif
	}

	TEST_F(ChainWorkTest, AHaulerWhoseRouteToItsDestinationFailsKeepsItsCargoClaimedAndDeliversOnceItRoutes) {
		const EntityID hauler = createTester();
		const Root	   site = buildRoot("Stick", 2, {8.0F, 0.0F});
		pileAt(hauler, {3.0F, 0.0F}, "Stick", 2, 2);
		world->update(kTick);
		ASSERT_TRUE(running(hauler, "haul_from_pile"));
		ASSERT_TRUE(runUntil([&] { return task(hauler).chain.goodsTaken; }));
		// As failRoute leaves it: stopped, its prompt decision had, a verdict on its destination.
		Task& carrying = task(hauler);
		carrying.navState = NavState::CantFindWayTo;
		carrying.routeFailureDecided = true;
		carrying.restartDecisionTimer();
		world->getComponent<MovementTarget>(hauler)->active = false;
		world->getComponent<SourceReachMemo>(hauler)->recordVerdict(placeKey(fromLanding(8.0F, 0.0F), 0), {}, 1);
		world->update(kTick);
		EXPECT_TRUE(running(hauler, "haul_from_pile")) << "a verdict on the destination it was given does not end the chain";
		EXPECT_EQ(ai->claimIndex().inFlight(site.goal, id("Stick"), {}), 2U) << "the carried sticks are still on their way";
		// Its next decision is a fresh pick, which the hand-written carry-in of what it holds wins on the same rung: the
		// final delivery arrives through that carry-in, not the chain.
		runUntil([&] { return !world->getComponent<StructureBlueprint>(site.site)->delivered.empty(); });
		EXPECT_EQ(world->getComponent<StructureBlueprint>(site.site)->delivered.size(), 1U) << "delivered once a route was found again";
	}

	TEST_F(ChainsTest, ANeedChainWhoseNeedIsMetOnTheWayHoldsAgainstLowerRungsAndIsNotActedOnWhereItEnds) {
		const EntityID colonist = createTester();
		remember(colonist, {4.0F, 0.0F}, "Pond", assets::CapabilityType::Drinkable);
		setNeed(colonist, "recreation", 25.0F);
		ASSERT_TRUE(runUntil([&] { return running(colonist, "unwind"); }, 1.0F));
		setNeed(colonist, "recreation", 100.0F); // its option is no longer offered
		// The walk outlasts several decisions of the interval, none of which hands him to the idle stroll.
		int walkingUpdates = 0;
		while (task(colonist).state == TaskState::Moving && walkingUpdates < 100) {
			ASSERT_TRUE(running(colonist, "unwind")) << "no idle option took it from its chain on the way";
			world->update(kTick);
			++walkingUpdates;
		}
		EXPECT_GT(walkingUpdates, 10);
		run(2.0F);
		EXPECT_EQ(startedCount("test/relax"), 0U) << "a need no longer below seek is not acted on where the walk ends";
	}

	TEST_F(ChainWorkTest, AWorkChainWhoseGoalIsNoLongerAvailableKeepsItsTaskAgainstLowerRungs) {
		const EntityID colonist = createTester();
		world->getComponent<MovementTarget>(colonist)->speed = 0.0F;
		const Root site = buildRoot("Stick", 2, {8.0F, 0.0F});
		pileAt(colonist, {3.0F, 0.0F}, "Stick", 5, 2);
		world->update(kTick);
		ASSERT_TRUE(running(colonist, "haul_from_pile"));
		// Its goal stands but waits on nothing he can bring: its option is no longer offered, nor any other on its rung.
		GoalTaskRegistry::Get().updateGoal(site.goal, [](GoalTask& goal) { goal.status = GoalStatus::NoSource; });
		run(2.0F);
		EXPECT_TRUE(running(colonist, "haul_from_pile")) << "the idle stroll did not take it from its chain";
	}

	// A work entry whose take draws from its source, a pickup from a pile as a cut, leaves no row with nothing known.
	TEST_F(ChainWorkTest, APileEntryAndACutEntryWithNothingKnownLeaveNoRow) {
		const EntityID colonist = createTester();
		buildRoot("Stick", 2, {8.0F, 0.0F});
		world->update(kTick);
		const auto rowsOf = [&](std::string_view chain) {
			const assets::EntryHandle<assets::ChainEntry> handle = library.findChain(chainId(std::string(chain)));
			std::vector<OptionStatus> statuses;
			for (const EvaluatedOption& option : tracedOptionsOf(colonist)) {
				if (option.chain == handle) {
					statuses.push_back(option.status);
				}
			}
			return statuses;
		};
		EXPECT_TRUE(rowsOf("haul_from_pile").empty()) << "a row for a pickup with no pile known";
		EXPECT_TRUE(rowsOf("cut_and_deliver").empty()) << "a row for a cut with nothing known to cut";
	}

	// A work chain whose goal becomes NowhereToStand (its item has no room in its use areas, rotatable-placed-items 12) is
	// offered no more, is dropped though only lower rungs are left, and its claims go with it.
	TEST_F(ChainWorkTest, AWorkChainWhoseGoalHasNowhereToStandIsDroppedAndItsClaimsGo) {
		const EntityID colonist = createTester();
		world->getComponent<MovementTarget>(colonist)->speed = 0.0F;
		const Root site = buildRoot("Stick", 2, {8.0F, 0.0F});
		pileAt(colonist, {3.0F, 0.0F}, "Stick", 5, 2);
		world->update(kTick);
		ASSERT_TRUE(running(colonist, "haul_from_pile"));
		const uint64_t instance = task(colonist).instanceId;
		ASSERT_FALSE(indexedClaims(instance).empty());
		GoalTaskRegistry::Get().updateGoal(site.goal, [](GoalTask& goal) { goal.status = GoalStatus::NowhereToStand; });
		run(1.0F);
		EXPECT_FALSE(running(colonist, "haul_from_pile")) << "kept a chain for an item with nowhere to stand";
		EXPECT_TRUE(indexedClaims(instance).empty()) << "its claims stayed after the drop";
		EXPECT_FALSE(std::ranges::any_of(tracedOptionsOf(colonist), [&](const EvaluatedOption& option) { return option.chainGoalId == site.goal; }))
			<< "offered again";
	}

	TEST_F(ChainWorkTest, AnIdleRowIsReachedWhenTheCutAboveItIsRegrowing) {
		// Every bush regrows: the cut for the site is offered, regrowing, and the idle row is resolved only once the
		// selection reaches it past the cut.
		ai->setSourceRegrowthCallback([](uint32_t, world::WorldPoint, double) -> std::optional<double> { return 1.0e9; });
		const EntityID colonist = createTester();
		const Root	   site = buildRoot("Stick", 2, {8.0F, 0.0F});
		GoalTask	   cut;
		cut.type = GoalType::Harvest;
		cut.owner = GoalOwner::ConstructionGoalSystem;
		cut.parentGoalId = site.goal;
		cut.destinationEntity = site.site;
		cut.destinationPosition = fromLanding(8.0F, 0.0F);
		cut.yieldDefNameId = id("Stick");
		GoalTaskRegistry::Get().createGoal(cut);
		remember(colonist, {3.0F, 0.0F}, "StickBush", assets::CapabilityType::Harvestable);
		world->update(kTick);
		const assets::EntryHandle<assets::ChainEntry> cutChain = library.findChain(chainId("cut_and_deliver"));
		const std::vector<EvaluatedOption>			  options = tracedOptionsOf(colonist);
		const auto harvest = std::ranges::find_if(options, [&](const EvaluatedOption& option) {
			return option.chain == cutChain && option.chainGoalId == site.goal;
		});
		ASSERT_NE(harvest, options.end()) << "the cut was offered";
		EXPECT_EQ(harvest->status, OptionStatus::Regrowing);
		EXPECT_TRUE(running(colonist, "stroll")) << "the idle row below it was offered, reached, and taken";
	}

	// An entry giving its carrying text and no label reads that text whole while the thing is carried, its `{}` filled.
	TEST_F(ChainWorkTest, ACarryingTextWithNoLabelReadsWholeWhileCarried) {
		const EntityID colonist = createTester();
		const EntityID crate = world->createEntity();
		ecs::setPosition(*world, crate, fromLanding(0.0F, 0.0F));
		world->addComponent<Appearance>(crate, Appearance{"Crate"});
		world->addComponent<Packaged>(crate, Packaged{.targetPosition = fromLanding(6.0F, 0.0F), .beingCarried = true});
		inventory(colonist).carryingPackagedEntity = static_cast<uint64_t>(crate);
		GoalTask placement;
		placement.type = GoalType::PlacePackaged;
		placement.owner = GoalOwner::BuildGoalSystem;
		placement.destinationEntity = crate;
		placement.destinationPosition = fromLanding(6.0F, 0.0F);
		const uint64_t goal = GoalTaskRegistry::Get().createGoal(std::move(placement));
		world->update(kTick);
		const auto& options = world->getComponent<DecisionTrace>(colonist)->options;
		const auto	bring = std::ranges::find(options, goal, &EvaluatedOption::chainGoalId);
		ASSERT_NE(bring, options.end());
		EXPECT_EQ(describeOption(*world, *bring), "Bringing Crate");
	}

#ifdef DEVELOPMENT_BUILD
	TEST_F(ChainWorkTest, AGoalRemovedLeavesNoEvaluatorRecordForIt) {
		const EntityID colonist = createTester();
		world->getComponent<MovementTarget>(colonist)->speed = 0.0F;
		const Root site = buildRoot("Stick", 2, {8.0F, 0.0F});
		pileAt(colonist, {3.0F, 0.0F}, "Stick", 5, 2);
		world->update(kTick);
		ASSERT_GT(wired.evaluator->recordCount(site.goal), 0U) << "the work option's source query kept a record for the goal";
		GoalTaskRegistry::Get().removeGoal(site.goal);
		world->update(kTick);
		EXPECT_EQ(wired.evaluator->recordCount(site.goal), 0U);
	}
#endif

	TEST_F(ChainsTest, AChainSeveralNeedsNameIsShownByTheNeedThatSetItsRung) {
		const EntityID colonist = createTester();
		remember(colonist, {-4.0F, 0.0F}, "Rock", assets::CapabilityType::Carryable);
		setNeed(colonist, "recreation", 12.0F);	 // below seek, above its critical 10
		setNeed(colonist, "temperature", 14.0F); // below its critical 15
		world->update(kTick);
		ASSERT_TRUE(running(colonist, "bask"));
		EXPECT_EQ(task(colonist).priorityTier, assets::PriorityConfig::Get().decisionRungs().criticalNeed);
		EXPECT_EQ(task(colonist).reason.rfind("Temperature at 14% (critical)", 0), 0U) << task(colonist).reason;
	}

	TEST_F(ChainsTest, AChainedNeedNewlyCriticalDecidesAtOnceAndInterrupts) {
		const EntityID colonist = createTester();
		remember(colonist, {1.0F, 0.0F}, "Pond", assets::CapabilityType::Drinkable);
		ASSERT_TRUE(startChainAt(colonist, "dawdle", 0, placeTarget({0.0F, 0.0F}), {.tier = assets::PriorityConfig::Get().decisionRungs().committedWork}));
		run(0.3F);
		ASSERT_TRUE(action(colonist).isActive());
		setNeed(colonist, "recreation", 5.0F);
		world->update(kTick);
		EXPECT_TRUE(running(colonist, "unwind")) << "recreation turning critical decided at once and took the creature";
	}

	// Nobody decides in any of these updates: the runner's own read builds the index.
	TEST_F(ChainsTest, AWalkingGoAsksAgainWhenAnotherClaimTakesItsTarget) {
		const EntityID colonist = createColonist();
		world->getComponent<MovementTarget>(colonist)->speed = 0.0F;
		const ChainTarget near = remember(colonist, {4.0F, 0.0F}, "Bed", assets::CapabilityType::Sleepable);
		const ChainTarget far = remember(colonist, {9.0F, 0.0F}, "Bed", assets::CapabilityType::Sleepable);
		ASSERT_TRUE(startChainAt(colonist, "nap", 0, {}));
		ASSERT_EQ(task(colonist).chain.stepTarget.identity, near.identity);
		// Another creature's task takes the near bed.
		const EntityID other = world->createEntity();
		Task&		   taking = world->addComponent<Task>(other, Task{});
		ASSERT_TRUE(ecs::testing::holdChain(taking, library, chainId("nap")));
		taking.instanceId = GoalTaskRegistry::Get().allocateClaimSeq();
		taking.claimSeq = taking.instanceId;
		taking.priorityTier = assets::PriorityConfig::Get().decisionRungs().opportunisticWork;
		ASSERT_TRUE(taking.claims.push(Claim::use(std::get<PlaceKey>(near.identity))));
		run(0.3F);
		EXPECT_EQ(task(colonist).chain.stepTarget.identity, far.identity) << "its query asked again and took the free bed";
		EXPECT_EQ(ai->decisionCounts().total(MoverKind::Colonist).made, 0U);
	}

	TEST_F(ChainsTest, AWalkingGoToAStorageContainerAsksAgainWhenTheStorageContainerIsGoneFromTheColonysList) {
		const EntityID colonist = createColonist();
		world->getComponent<MovementTarget>(colonist)->speed = 0.0F;
		const auto container = [&](glm::vec2 at) {
			const EntityID entity = world->createEntity();
			ecs::setPosition(*world, entity, kLanding + at);
			world->addComponent<Appearance>(entity, Appearance{"StorageContainer"});
			world->addComponent<StorageConfiguration>(entity, StorageConfiguration{});
			Inventory store;
			addItem(store, "Stick", 3);
			world->addComponent<Inventory>(entity, store);
			remember(colonist, at, "StorageContainer", assets::CapabilityType::Storage);
			return entity;
		};
		const EntityID near = container({4.0F, 0.0F});
		const EntityID far = container({9.0F, 0.0F});
		world->update(kTick); // the storage container list, which the runner's query reads, is listed by the decision
		ASSERT_TRUE(startChainAt(colonist, "raid", 0, {}));
		ASSERT_EQ(task(colonist).chain.stepTarget.entity(), near) << "the runner's query read the storage container list";
		world->destroyEntity(near);
		run(0.3F);
		EXPECT_EQ(task(colonist).chain.stepTarget.entity(), far) << "the storage container gone, its query asked again";
	}

	TEST_F(ChainsTest, AGoToAnEntityTheOptionNamedEndsWhenItIsGoneAndAGoalPointBesideItIsNoMove) {
		const EntityID colonist = createColonist();
		const EntityID crate = world->createEntity();
		ecs::setPosition(*world, crate, fromLanding(10.0F, 0.0F));
		world->addComponent<Appearance>(crate, Appearance{"Crate"});
		// A destination whose goal point (inside a footprint) is not where its entity stands.
		ChainTarget destination = entityTarget(crate, {8.0F, 0.0F});
		ASSERT_TRUE(startChainAt(colonist, "go_to_destination", 0, {}, {.destination = destination}));
		run(0.5F);
		EXPECT_TRUE(running(colonist, "go_to_destination")) << "a goal point beside its entity is not the entity moving";
		world->destroyEntity(crate);
		run(0.3F);
		EXPECT_FALSE(running(colonist, "go_to_destination")) << "the entity the option named is gone";

		ASSERT_TRUE(startChainAt(colonist, "go_to_destination", 0, {}, {.destination = placeTarget({3.0F, 0.0F})}));
		EXPECT_TRUE(runUntil([&] { return action(colonist).isActive(); }, 5.0F)) << "a destination with no entity is walked to and acted at";
	}

	TEST_F(ChainsTest, TheHandsKeyIsTheFirstActionsIncludingAGroupsMemberForItsTarget) {
		const EntityID	  colonist = createColonist();
		const ChainTarget bush = remember(colonist, {3.0F, 0.0F}, "BerryBush", assets::CapabilityType::Harvestable);
		const auto		  handsFor = [&](const std::string& chain, const ChainTarget& target) {
			   return actionSystem->firstActionNeedsHands(colonist, {.chain = library.findChain(chainId(chain)), .target = target});
		};
		EXPECT_EQ(handsFor("gather", bush), actionEntries.of(library.findAction("harvest")).freeHands) << "the take group's harvest member, for a bush";
		EXPECT_FALSE(handsFor("drink", remember(colonist, {2.0F, 0.0F}, "Pond", assets::CapabilityType::Drinkable))) << "sip takes any hands";

		// A carried package: a need chain whose first action takes free hands sets it down; one that needs none keeps it.
		const EntityID tester = createTester({0.0F, 20.0F});
		const EntityID crate = world->createEntity();
		ecs::setPosition(*world, crate, fromLanding(0.0F, 20.0F));
		world->addComponent<Appearance>(crate, Appearance{"Crate"});
		world->addComponent<Packaged>(crate, Packaged{.beingCarried = true}); // no placement target, so nothing places it
		inventory(tester).carryingPackagedEntity = static_cast<uint64_t>(crate);
		remember(tester, {1.0F, 20.0F}, "Pond", assets::CapabilityType::Drinkable);
		setNeed(tester, "recreation", 25.0F);
		world->update(kTick);
		ASSERT_TRUE(running(tester, "unwind"));
		EXPECT_TRUE(inventory(tester).carryingPackagedEntity.has_value()) << "relax needs no free hands";
		remember(tester, {-1.0F, 20.0F}, "Rock", assets::CapabilityType::Carryable);
		setNeed(tester, "temperature", 14.0F);
		ASSERT_TRUE(runUntil([&] { return running(tester, "bask"); }, 2.0F));
		EXPECT_FALSE(inventory(tester).carryingPackagedEntity.has_value()) << "sun needs free hands: set down, still packaged";
		EXPECT_TRUE(world->hasComponent<Packaged>(crate));
	}

	TEST_F(ChainsTest, AChainPastItsTakeIsTheCarryInOfItsGoodsToTheSameRootAndDestination) {
		Task carrying;
		ASSERT_TRUE(ecs::testing::holdChain(carrying, library, "test/deliver"));
		carrying.chain.frames[0].step = 2;
		carrying.chain.entryKind = ChainEntryKind::Work;
		carrying.chain.work = {0};
		carrying.chain.goodsTaken = true;
		carrying.chain.goal = {.goalId = 9, .rootGoalId = 7, .item = id("Stick")};
		carrying.chain.destination = entityTarget(42, {5.0F, 0.0F});
		ChainOffer carryIn{.chain = library.findChain("deliver_carried"), .kind = ChainEntryKind::Work, .work = {1}, .carriesIn = true};
		carryIn.goal = {.goalId = 7, .rootGoalId = 7, .item = id("Stick")};
		carryIn.destination = entityTarget(42, {5.0F, 0.0F});
		EXPECT_TRUE(chainMatches(carryIn, carrying)) << "past its take, the carry-in of its goods";
		carryIn.destination = entityTarget(43, {9.0F, 0.0F});
		EXPECT_FALSE(chainMatches(carryIn, carrying)) << "not to another destination";
		carryIn.destination = entityTarget(42, {5.0F, 0.0F});
		carrying.chain.goodsTaken = false;
		EXPECT_FALSE(chainMatches(carryIn, carrying)) << "not before its take";
	}

#ifdef DEVELOPMENT_BUILD
	TEST_F(ChainsTest, DestroyingACreatureForgetsWhatTheEvaluatorKeptForIt) {
		world->addDestroyObserver([this](EntityID entity) { wired.evaluator->forget(entity); });
		const std::size_t before = wired.evaluator->recordCount();
		const EntityID	  colonist = createTester();
		remember(colonist, {2.0F, 0.0F}, "Pond", assets::CapabilityType::Drinkable);
		setNeed(colonist, "recreation", 25.0F);
		world->update(kTick);
		ASSERT_GT(wired.evaluator->recordCount(), before);
		world->destroyEntity(colonist);
		EXPECT_EQ(wired.evaluator->recordCount(), before);
	}

	TEST_F(ChainWorkTest, R15_AChainDecisionsLookupsQueriesAndCachesDoNotGrowWithMemory) {
		// Need options, and work for two sites (a source query for each of two work entries, two goals, one item), for a
		// colonist remembering N and then 2N of everything: the decision asks the registry by name, and the evaluator by
		// query, the same number of times, and the evaluator's records stay one per creature, query, and goal. Route
		// requests are R18's (on a mesh).
		auto& registry = assets::AssetRegistry::Get();
		// Sites needing more than one colonist's trip, so the first colonist's claims leave work for the second.
		buildRoot("Stick", 40, {8.0F, 0.0F});
		buildRoot("Stick", 40, {-8.0F, 0.0F});
		struct Asked {
			uint64_t	lookups = 0;
			uint64_t	queries = 0;
			std::size_t records = 0;
		};
		const auto oneDecision = [&](int perKind) {
			const EntityID	colonist = createTester({0.0F, 3.0F * static_cast<float>(perKind)}); // within his work-distance limit of both sites
			const glm::vec2 home = position(colonist);
			for (int i = 0; i < perKind; ++i) {
				const float		angle = static_cast<float>(i) * 0.37F;
				const glm::vec2 out = (3.0F + static_cast<float>(i) * 0.05F) * glm::vec2{std::cos(angle), std::sin(angle)};
				remember(colonist, home + out, "Pond", assets::CapabilityType::Drinkable);
				remember(colonist, home - out, "Rock", assets::CapabilityType::Carryable);
				remember(colonist, home + 2.0F * out, "Stick", assets::CapabilityType::Carryable);
			}
			setNeed(colonist, "recreation", 25.0F);
			setNeed(colonist, "temperature", 30.0F);
			const std::size_t recordsBefore = wired.evaluator->recordCount();
			const uint64_t	  queriesBefore = wired.evaluator->evaluations;
			registry.countNameLookups(true);
			const uint64_t before = registry.nameLookups();
			world->update(kTick);
			Asked asked{.lookups = registry.nameLookups() - before, .queries = wired.evaluator->evaluations - queriesBefore};
			registry.countNameLookups(false);
			asked.records = wired.evaluator->recordCount() - recordsBefore;
			EXPECT_TRUE(task(colonist).chain.active());
			return asked;
		};
		const Asked single = oneDecision(300);
		const Asked doubled = oneDecision(600);
		EXPECT_EQ(doubled.lookups, single.lookups);
		EXPECT_EQ(doubled.queries, single.queries);
		EXPECT_EQ(single.queries, 6U) << "unwind's and bask's queries, and one source query per work entry and site";
		EXPECT_LE(single.records, single.queries) << "at most one record per creature, query, and goal asked";
	}

	TEST_F(ChainWorkTest, ASiteJustInsideTheWorkDistanceLimitIsWorkedAndOneJustBeyondGivesNoRow) {
		const float limit = kWorkDistanceLimitMeters;
		const Root	inside = buildRoot("Stick", 2, {limit - 10.0F, 0.0F});
		const Root	beyond = buildRoot("Stick", 2, {-(limit + 10.0F), 0.0F});
		const EntityID colonist = createTester({0.0F, 0.0F});
		for (int i = 0; i < 4; ++i) {
			remember(colonist, {3.0F + static_cast<float>(i), 1.0F}, "Stick", assets::CapabilityType::Carryable);
		}
		world->update(kTick);
		EXPECT_TRUE(task(colonist).chain.active());
		EXPECT_EQ(task(colonist).chain.goal.rootGoalId, inside.goal) << "the site 1990 m off is worked";
		for (const EvaluatedOption& option : tracedOptionsOf(colonist)) {
			EXPECT_NE(option.chainGoalId, beyond.goal) << "a row toward the site 2010 m off";
		}
	}

	TEST_F(ChainWorkTest, AChainWhoseSourceIsPastTheWorkDistanceLimitFromItsSiteKeepsItsTaskAtTheSource) {
		// The site 1.5 km east, the pile 1 km west: at the pile he is 2.5 km from the site, past the limit, and re-deciding
		// there his chain still has its row, so he keeps it, takes the goods, and carries them on.
		const EntityID colonist = createTester({0.0F, 0.0F});
		const Root	   site = buildRoot("Stick", 2, {1500.0F, 0.0F});
		pileAt(colonist, {-1000.0F, 0.0F}, "Stick", 5, 2);
		world->update(kTick);
		ASSERT_TRUE(running(colonist, "haul_from_pile"));
		ASSERT_EQ(task(colonist).chain.goal.rootGoalId, site.goal);
		const uint64_t instance = task(colonist).instanceId;
		ecs::setPosition(*world, colonist, kLanding + glm::vec2{-999.6F, 0.0F});
		auto lastDecision = world->getComponent<DecisionTrace>(colonist)->evaluatedAt;
		int	  decisions = 0;
		int	  withoutItsRow = 0;
		for (int i = 0; i < 600; ++i) {
			world->update(kTick);
			const auto decided = world->getComponent<DecisionTrace>(colonist)->evaluatedAt;
			if (decided != lastDecision) {
				++decisions;
				withoutItsRow += std::ranges::any_of(tracedOptionsOf(colonist), [&](const EvaluatedOption& option) { return option.chainGoalId == site.goal; }) ? 0 : 1;
			}
			lastDecision = decided;
		}
		EXPECT_GT(decisions, 0) << "he never re-decided at the pile";
		EXPECT_EQ(withoutItsRow, 0) << "decisions at the pile with no row for the chain he runs";
		EXPECT_TRUE(running(colonist, "haul_from_pile"));
		EXPECT_EQ(task(colonist).instanceId, instance);
		EXPECT_TRUE(task(colonist).chain.goodsTaken) << "he took the goods at the pile";
	}

	TEST_F(ChainWorkTest, GoalsBeyondTheWorkDistanceLimitCostHisDecisionNothing) {
		// Two sites beside him, then two hundred held far off: a colonist deciding after they are made asks the evaluator
		// as many queries as one deciding before, and is offered work toward the same goals, none of them far.
		buildRoot("Stick", 40, {8.0F, 0.0F});
		buildRoot("Stick", 40, {-8.0F, 0.0F});
		const auto oneDecision = [&](glm::vec2 at) {
			const EntityID colonist = createTester(at);
			for (int i = 0; i < 20; ++i) {
				const float angle = static_cast<float>(i) * 0.37F;
				remember(colonist, at + (3.0F + static_cast<float>(i) * 0.05F) * glm::vec2{std::cos(angle), std::sin(angle)}, "Stick",
						 assets::CapabilityType::Carryable);
			}
			const uint64_t queriesBefore = wired.evaluator->evaluations;
			world->update(kTick);
			std::set<uint64_t> offered;
			for (const EvaluatedOption& option : tracedOptionsOf(colonist)) {
				if (option.chainGoalId != 0) {
					offered.insert(option.chainGoalId);
				}
			}
			return std::pair{wired.evaluator->evaluations - queriesBefore, offered};
		};
		const auto [nearQueries, nearOffered] = oneDecision({0.0F, 1.0F});
		std::set<uint64_t> far;
		for (int i = 0; i < 200; ++i) {
			far.insert(buildRoot("Stick", 40, {20'000.0F + 20.0F * static_cast<float>(i), 0.0F}).goal);
		}
		const auto [withFarQueries, withFarOffered] = oneDecision({0.0F, -1.0F});
		ASSERT_FALSE(nearOffered.empty());
		EXPECT_EQ(withFarQueries, nearQueries);
		EXPECT_EQ(withFarOffered, nearOffered);
		for (const uint64_t goal : withFarOffered) {
			EXPECT_FALSE(far.contains(goal)) << "work offered toward a goal 20 km off";
		}
	}
#endif

	TEST_F(ChainsTest, AHaveMetSkipsItsFetch) {
		const EntityID colonist = createColonist();
		addItem(inventory(colonist), "Berry", 1);
		setNeed(colonist, "hunger", 50.0F);
		ASSERT_TRUE(startChainAt(colonist, "have_berry", 0, {}));
		EXPECT_EQ(task(colonist).chain.depth, 1) << "no fetch chain was run";
		ASSERT_TRUE(runUntil([&] { return !running(colonist, "have_berry"); }));
		EXPECT_FLOAT_EQ(need(colonist, "hunger"), 80.0F);
	}

	TEST_F(ChainsTest, AHaveUnmetRunsItsFetchThenGoesOn) {
		const EntityID	  colonist = createColonist();
		const ChainTarget pile = remember(colonist, {3.0F, 0.0F}, "Berry", assets::CapabilityType::Carryable);
		setNeed(colonist, "hunger", 50.0F);
		ASSERT_TRUE(startChainAt(colonist, "have_berry", 0, {}, {.source = pile}));
		EXPECT_EQ(task(colonist).chain.depth, 2) << "its fetch chain runs";
		ASSERT_TRUE(runUntil([&] { return !running(colonist, "have_berry"); }));
		EXPECT_EQ(finishedCount("pickup"), 1U);
		EXPECT_EQ(finishedCount("test/snack"), 1U);
		EXPECT_FLOAT_EQ(need(colonist, "hunger"), 80.0F);
	}

	TEST_F(ChainsTest, AThinkStepGivesItsThought) {
		const EntityID colonist = createColonist();
		ASSERT_TRUE(startChainAt(colonist, "sip_and_think", 0, {}));
		ASSERT_TRUE(runUntil([&] { return !running(colonist, "sip_and_think"); }));
		const Thoughts& held = *world->getComponent<Thoughts>(colonist);
		ASSERT_EQ(held.record.size(), 1U);
		EXPECT_EQ(held.record[0].eventType, thoughts->type("sipped"));
	}

	TEST_F(ChainsTest, ANeedStepMovesTheNeed) {
		const EntityID colonist = createColonist();
		addItem(inventory(colonist), "Berry", 1);
		setNeed(colonist, "digestion", 50.0F);
		ASSERT_TRUE(startChainAt(colonist, "snack_then_settle", 0, {}));
		ASSERT_TRUE(runUntil([&] { return !running(colonist, "snack_then_settle"); }));
		EXPECT_FLOAT_EQ(need(colonist, "digestion"), 40.0F);
	}

	TEST_F(ChainsTest, ADropStepSetsDownWhatTheChainTookAndItsClaimsGo) {
		const EntityID	  colonist = createColonist();
		EntityID		  heap = kInvalidEntity;
		const ChainTarget pile = pileAt(colonist, {1.0F, 0.0F}, "Stick", 4, 1, &heap);
		ASSERT_TRUE(startChainAt(colonist, "take_and_drop", 0, pile));
		ASSERT_TRUE(runUntil([&] { return !running(colonist, "take_and_drop"); }));
		EXPECT_EQ(finishedCount("pickup"), 1U);
		EXPECT_EQ(inventory(colonist).getQuantity("Stick"), 0U);
		ASSERT_EQ(dropped.size(), 1U);
		EXPECT_EQ(dropped[0], std::make_pair(std::string("Stick"), 1U));
		EXPECT_EQ(world->getComponent<ResourceStack>(heap)->quantity, 3U);
	}

	// A storage container within reach that takes the goods: a drop puts them in it, a drop to the ground passes it over
	// and leaves them as a pile where he stands.
	TEST_F(ChainsTest, ADropToTheGroundPassesOverAStorageContainerWithinReach) {
		const auto containerBeside = [&](glm::vec2 at) {
			const EntityID container = world->createEntity();
			ecs::setPosition(*world, container, kLanding + at);
			world->addComponent<Appearance>(container, Appearance{"StorageContainer"});
			world->addComponent<Inventory>(container, Inventory::createForStorage());
			StorageConfiguration config;
			config.setRule(StorageRule{.defName = "Stick", .category = assets::ItemCategory::None});
			world->addComponent<StorageConfiguration>(container, std::move(config));
			return container;
		};
		const EntityID	  dropper = createColonist({0.0F, 0.0F});
		const EntityID	  flinger = createColonist({0.0F, 40.0F});
		const ChainTarget kept = pileAt(dropper, {1.0F, 0.0F}, "Stick", 4, 1);
		const ChainTarget flung = pileAt(flinger, {1.0F, 40.0F}, "Stick", 4, 1);
		const EntityID	  keptIn = containerBeside({1.0F, 0.5F});
		const EntityID	  passedOver = containerBeside({1.0F, 40.5F});
		ASSERT_TRUE(startChainAt(dropper, "take_and_drop", 0, kept));
		ASSERT_TRUE(startChainAt(flinger, "take_and_fling", 0, flung));
		ASSERT_TRUE(runUntil([&] { return !running(dropper, "take_and_drop") && !running(flinger, "take_and_fling"); }));
		EXPECT_EQ(world->getComponent<Inventory>(keptIn)->getQuantity("Stick"), 1U) << "put away within reach";
		EXPECT_EQ(world->getComponent<Inventory>(passedOver)->getQuantity("Stick"), 0U) << "passed over";
		ASSERT_EQ(dropped.size(), 1U) << "only the flung stick lands on the ground";
		EXPECT_EQ(dropped[0], std::make_pair(std::string("Stick"), 1U));
		EXPECT_EQ(inventory(flinger).getQuantity("Stick"), 0U);
	}

	TEST_F(ChainsTest, ARunStepRunsItsChainThenTheNextStep) {
		const EntityID colonist = createColonist();
		remember(colonist, {2.0F, 0.0F}, "Pond", assets::CapabilityType::Drinkable);
		setNeed(colonist, "thirst", 30.0F);
		setNeed(colonist, "hunger", 50.0F);
		ASSERT_TRUE(startChainAt(colonist, "run_drink", 0, {}));
		EXPECT_EQ(task(colonist).chain.depth, 2);
		ASSERT_TRUE(runUntil([&] { return !running(colonist, "run_drink"); }));
		EXPECT_FLOAT_EQ(need(colonist, "thirst"), 70.0F);
		EXPECT_FLOAT_EQ(need(colonist, "hunger"), 55.0F);
	}

	TEST_F(ChainsTest, ALeaveColonyStepEndsMembershipAndTheChainGoesOn) {
		const EntityID colonist = createColonist();
		setNeed(colonist, "thirst", 30.0F);
		ASSERT_TRUE(isColonyMember(*world, colonist));
		ASSERT_TRUE(startChainAt(colonist, "sip_then_leave", 0, {}));
		ASSERT_TRUE(runUntil([&] { return !running(colonist, "sip_then_leave"); }));
		EXPECT_FALSE(isColonyMember(*world, colonist));
		EXPECT_FLOAT_EQ(need(colonist, "thirst"), 70.0F);
		EXPECT_TRUE(world->isAlive(colonist)) << "he leaves the colony, not the world";
	}

	TEST_F(ChainWorkTest, AHumanWhoIsNotAMemberIsOfferedNoWorkEntry) {
		const EntityID colonist = createTester();
		leaveColony(*world, colonist);
		buildRoot("Stick", 2, {8.0F, 0.0F});
		pileAt(colonist, {3.0F, 0.0F}, "Stick", 5, 2);
		world->update(kTick);
		EXPECT_FALSE(running(colonist, "haul_from_pile"));
		const assets::DecisionRungs& rungs = assets::PriorityConfig::Get().decisionRungs();
		for (const EvaluatedOption& option : world->getComponent<DecisionTrace>(colonist)->options) {
			EXPECT_NE(option.tier, rungs.committedWork);
			EXPECT_NE(option.tier, rungs.opportunisticWork);
		}
	}

	// A hauler who leaves the colony mid-haul drops it as an interruption does: his claims go, and a member takes it up.
	TEST_F(ChainWorkTest, AHaulerWhoLeavesTheColonyDropsTheHaulForAMemberToTakeUp) {
		const EntityID first = createTester({0.0F, 0.0F});
		const EntityID second = createTester({0.0F, 1.0F});
		buildRoot("Stick", 2, {8.0F, 0.0F});
		pileAt(first, {3.0F, 0.0F}, "Stick", 5, 2);
		remember(second, {3.0F, 0.0F}, "Stick", assets::CapabilityType::Carryable);
		world->update(kTick);
		const EntityID hauler = running(first, "haul_from_pile") ? first : second;
		const EntityID other = hauler == first ? second : first;
		ASSERT_TRUE(running(hauler, "haul_from_pile"));
		ASSERT_FALSE(running(other, "haul_from_pile")) << "the hauler's claims hold the whole job";
		run(0.3F);
		ASSERT_TRUE(running(hauler, "haul_from_pile"));
		const uint64_t instance = task(hauler).instanceId;

		leaveColony(*world, hauler);
		world->update(kTick);
		EXPECT_FALSE(running(hauler, "haul_from_pile"));
		EXPECT_TRUE(indexedClaims(instance).empty());
		EXPECT_TRUE(runUntil([&] { return running(other, "haul_from_pile"); }, 10.0F)) << "the job is free for a member";
	}

	TEST_F(ChainsTest, TheLoadRefusesWhatTheRunnerCannotRun) {
		entries->write("behaviors/test/faulty.xml", R"(<behavior id="faulty">
  <chain id="leave"><leave_colony/></chain>
  <chain id="deep_1"><run chain="deep_2"/></chain>
  <chain id="deep_2"><run chain="deep_3"/></chain>
  <chain id="deep_3"><run chain="deep_4"/></chain>
  <chain id="deep_4"><run chain="deep_5"/></chain>
  <chain id="deep_5"><need id="hunger" change="1"/></chain>
  <chain id="half"><go to="destination"/><do action="deposit" claims="inbound"/></chain>
  <chain id="musing"><think thought="pondered" to="self"/></chain>
  <chain id="empty_drop"><go to="target"/><drop/></chain>
  <chain id="claimed_take"><go to="source"/><do action="pickup" claims="inbound in_flight"/></chain>
  <chain id="nowhere"><do action="deposit"/></chain>
  <query id="piles_only"><from pile="Stick"/><weigh fact="distance" by="-1"/></query>
  <chain id="wrong_kind"><go query="piles_only"/><do action="harvest"/></chain>
  <chain id="held_walk"><go to="target"><ends on="held_gone"/></go></chain>
</behavior>)");
		assets::EntryLoad loaded = entries->load();
		ASSERT_TRUE(loaded.errors.empty()) << ::testing::PrintToString(loaded.errors);
		const ActionEntriesLoad actions = resolveActionEntries(loaded.library);
		const ChainEntriesLoad	chains = resolveChainEntries(loaded.library, actions.actions, &thoughts->types);
		const std::string		all = ::testing::PrintToString(chains.errors);
		EXPECT_EQ(all.find("<chain id=\\\"leave\\\">"), std::string::npos) << "a <leave_colony/> step loads: " << all;
		EXPECT_NE(all.find("<chain id=\\\"deep_1\\\"> nests chains more than 4 deep"), std::string::npos) << all;
		EXPECT_EQ(all.find("<chain id=\\\"deep_2\\\"> nests"), std::string::npos) << all;
		EXPECT_NE(all.find("<chain id=\\\"half\\\"> step 2 <do> names inbound without in_flight"), std::string::npos) << all;
		EXPECT_NE(all.find("<chain id=\\\"musing\\\"> step 1 <think> thought \\\"pondered\\\" is no thought type"), std::string::npos)
			<< all;
		EXPECT_NE(
			all.find("<chain id=\\\"empty_drop\\\"> step 2 <drop> sets down what the chain took, and no step before it takes"),
			std::string::npos
		) << all;
		EXPECT_NE(all.find("<chain id=\\\"claimed_take\\\"> step 2 <do> claims inbound or in_flight on a take"), std::string::npos) << all;
		EXPECT_NE(
			all.find("<chain id=\\\"nowhere\\\"> step 1 <do> performs \\\"deposit\\\", which acts on a target, with no `on`"),
			std::string::npos
		) << all;
		EXPECT_NE(
			all.find("<chain id=\\\"wrong_kind\\\"> step 2 <do> performs \\\"harvest\\\" on what query \\\"test/piles_only\\\" picks"),
			std::string::npos
		) << all;
		EXPECT_NE(all.find("<chain id=\\\"held_walk\\\"> step 1 <go> ends on held_gone"), std::string::npos) << all;
	}

	// A `<do>` whose `when` is false as it is reached is skipped: no action starts, the claims it names are not held, and
	// the next step starts; true, it runs as any step. A chain whose every step is skipped finishes.
	TEST_F(ChainsTest, ADoStepWhoseConditionIsFalseIsSkipped) {
		const EntityID	  full = createColonist();
		const ChainTarget rock = remember(full, {0.0F, 0.0F}, "Rock", assets::CapabilityType::Carryable);
		setNeed(full, "hunger", 90.0F);
		ASSERT_TRUE(startChainAt(full, "dawdle_if_hungry", 0, rock));
		world->update(kTick);
		EXPECT_EQ(startedCount("test/dawdle"), 0U) << "the skipped step starts nothing";
		EXPECT_TRUE(ecs::testing::isPerforming(action(full), "test/linger")) << "the next step starts";
		EXPECT_FALSE(std::ranges::any_of(task(full).claims, [&](const Claim& claim) {
			return claim.kind() == ClaimKind::Use && claim.target() == ClaimTarget::worldKey(std::get<PlaceKey>(rock.identity));
		})) << "the skipped step's use of the rock is not held";

		const EntityID hungry = createColonist({5.0F, 0.0F});
		const ChainTarget stone = remember(hungry, {5.0F, 0.0F}, "Rock", assets::CapabilityType::Carryable);
		setNeed(hungry, "hunger", 40.0F);
		ASSERT_TRUE(startChainAt(hungry, "dawdle_if_hungry", 0, stone));
		world->update(kTick);
		EXPECT_TRUE(ecs::testing::isPerforming(action(hungry), "test/dawdle")) << "true, the step runs";
		EXPECT_TRUE(std::ranges::any_of(task(hungry).claims, [&](const Claim& claim) {
			return claim.kind() == ClaimKind::Use && claim.target() == ClaimTarget::worldKey(std::get<PlaceKey>(stone.identity));
		}));

		const EntityID idle = createColonist({-5.0F, 0.0F});
		setNeed(idle, "hunger", 90.0F);
		startChainAt(idle, "only_if_hungry", 0, {});
		world->update(kTick);
		EXPECT_FALSE(running(idle, "only_if_hungry")) << "every step skipped, the chain is over";
		EXPECT_FALSE(action(idle).isActive());
	}

	// A step's `when` is read at load as every condition is: `when` on a step that takes none, an empty one, one that does
	// not parse, one reading the query engine, and one naming `target` are each an error.
	TEST_F(ChainsTest, TheLoadRefusesAStepConditionItCannotAsk) {
		entries->write("behaviors/test/steps.xml", R"(<behavior id="steps">
  <chain id="walk_if"><go to="target" when="need(hunger) &lt; 50"/></chain>
  <chain id="blank"><do action="dawdle" when=""/></chain>
</behavior>)");
		const assets::EntryLoad refused = entries->load();
		const std::string		read = ::testing::PrintToString(refused.errors);
		EXPECT_NE(read.find("<chain id=\\\"walk_if\\\">"), std::string::npos) << read;
		EXPECT_NE(read.find("<chain id=\\\"blank\\\">"), std::string::npos) << read;

		entries->write("behaviors/test/steps.xml", R"(<behavior id="steps">
  <chain id="garbled"><do action="dawdle" when="need(hunger) &lt;"/></chain>
  <chain id="counting"><do action="dawdle" when="count_of(human/latrine_known) > 0"/></chain>
  <chain id="aimed"><go to="target"/><do action="dawdle" when="target != self"/></chain>
</behavior>)");
		const assets::EntryLoad loaded = entries->load();
		ASSERT_TRUE(loaded.errors.empty()) << ::testing::PrintToString(loaded.errors);
		const conditions::RowConditionsLoad compiled = conditions::compileRowConditions(loaded.library, thoughts->vocabulary);
		const std::string					all = ::testing::PrintToString(compiled.errors);
		EXPECT_NE(all.find("<chain id=\\\"garbled\\\"> step 1 <do> when"), std::string::npos) << all;
		EXPECT_NE(all.find("<chain id=\\\"counting\\\"> step 1 <do> when reads count_of"), std::string::npos) << all;
		EXPECT_NE(all.find("<chain id=\\\"aimed\\\"> step 2 <do> when names target"), std::string::npos) << all;
		EXPECT_EQ(compiled.errors.size(), 3U) << all;
	}

	// A work entry whose <work> acts on no target its option names is refused, naming the entry and the action: the
	// decision could not read the work's guards before offering it, so a refused start would be offered again at every
	// decision. One acting on its destination loads.
	TEST_F(ChainsTest, TheLoadRefusesAWorkEntryWhoseWorkActsOnNoTargetItsOptionNames) {
		entries->write("work/test_teardowns.xml", R"(<colonyWork>
  <row id="tearing" label="Tearing"/>
  <work id="tear_at_pick" goal="deconstruct" category="tearing" rung="committed_work"><chain id="tear_at_pick"/></work>
  <work id="tear_at_source" goal="deconstruct" category="tearing" rung="committed_work"><chain id="tear_at_source"/></work>
  <work id="tear_at_destination" goal="deconstruct" category="tearing" rung="committed_work"><chain id="tear_at_destination"/></work>
  <work id="tear_after_a_detour" goal="deconstruct" category="tearing" rung="committed_work"><chain id="tear_after_a_detour"/></work>
  <work id="tear_named_after_a_detour" goal="deconstruct" category="tearing" rung="committed_work"><chain id="tear_named_after_a_detour"/></work>
  <query id="any_water"><from capability="drinkable"/><weigh fact="distance" by="-1"/></query>
  <chain id="to_water"><go query="any_water"/></chain>
  <chain id="tear_after_a_detour"><go to="destination"/><run chain="to_water"/><do action="deconstruct"/></chain>
  <chain id="tear_named_after_a_detour"><go to="destination"/><run chain="to_water"/><go to="destination"/><do action="deconstruct" on="destination"/></chain>
  <chain id="tear_at_pick"><go query="any_water"/><do action="deconstruct"/></chain>
  <chain id="tear_at_source"><go to="destination"/><do action="deconstruct" on="source"/></chain>
  <chain id="tear_at_destination"><go to="destination"/><do action="deconstruct"/></chain>
</colonyWork>)");
		const assets::EntryLoad loaded = entries->load();
		ASSERT_TRUE(loaded.errors.empty()) << ::testing::PrintToString(loaded.errors);
		const ActionEntriesLoad actions = resolveActionEntries(loaded.library);
		const ChainEntriesLoad	chains = resolveChainEntries(loaded.library, actions.actions, &thoughts->types);
		const std::string		all = ::testing::PrintToString(chains.errors);
		const std::string		refusal = "\\\"> performs \\\"deconstruct\\\", a <work>, on no target its option names";
		EXPECT_NE(all.find("<work id=\\\"tear_at_pick" + refusal), std::string::npos) << all;
		EXPECT_NE(all.find("<work id=\\\"tear_at_source" + refusal), std::string::npos) << all;
		EXPECT_NE(all.find("<work id=\\\"tear_after_a_detour" + refusal), std::string::npos) << "a chain it runs walks elsewhere: " << all;
		EXPECT_EQ(all.find("<work id=\\\"tear_at_destination\\\">"), std::string::npos) << all;
		EXPECT_EQ(all.find("<work id=\\\"tear_named_after_a_detour\\\">"), std::string::npos) << all;
		EXPECT_EQ(chains.errors.size(), 3U) << all;
	}

	// A source query costing its sources by the trip belongs to work that takes from its source: a site's spot is worked at,
	// and what a chain takes elsewhere is not its source's.
	TEST_F(ChainsTest, TheLoadRefusesATripCostInWorkThatTakesNothingFromItsSource) {
		entries->write("work/test_trips.xml", R"(<colonyWork>
  <row id="tripping" label="Tripping"/>
  <work id="cut_by_trip" goal="harvest" category="tripping" rung="committed_work"><source query="cut_trip"/><chain id="test/cut_and_deliver"/></work>
  <work id="fetch_by_trip" goal="haul" category="tripping" rung="committed_work"><source query="pile_trip"/><chain id="haul_from_pile"/></work>
  <work id="build_by_trip" goal="build" category="tripping" rung="committed_work"><source query="cut_trip"/><chain id="test/build"/></work>
  <work id="take_elsewhere" goal="haul" category="tripping" rung="committed_work"><source query="pile_trip"/><chain id="pick_elsewhere"/></work>
  <work id="till_by_trip" goal="till" category="tripping" rung="committed_work"><source query="strip_trip"/><chain id="till_source"/></work>
  <work id="till_elsewhere" goal="till" category="tripping" rung="committed_work"><source query="field_trip"/><chain id="till_source"/></work>
  <query id="field_trip"><from goal="destination"/><weigh fact="trip_seconds" by="-1"/></query>
  <chain id="till_source"><go to="source"/><do action="test/dawdle" claims="use"/></chain>
  <query id="strip_trip"><from goal="strips"/><weigh fact="trip_seconds" by="-1"/></query>
  <query id="cut_trip"><from yields="goal"/><weigh fact="trip_seconds" by="-1"/></query>
  <query id="pile_trip"><from pile="goal"/><weigh fact="trip_seconds" by="-1"/></query>
  <query id="any_pile"><from pile="Pebble"/><weigh fact="distance" by="-1"/></query>
  <chain id="pick_elsewhere"><go query="any_pile"/><do action="pickup" claims="source_quantity"/><go to="destination"/><do action="deposit" amount="carried"/></chain>
</colonyWork>)");
		const assets::EntryLoad loaded = entries->load();
		ASSERT_TRUE(loaded.errors.empty()) << ::testing::PrintToString(loaded.errors);
		const ActionEntriesLoad actions = resolveActionEntries(loaded.library);
		const ChainEntriesLoad	chains = resolveChainEntries(loaded.library, actions.actions, &thoughts->types);
		const auto				refused = [](const std::string& work, const std::string& query) {
			 return "[work] test_trips.xml: <work id=\"" + work + "\"> <source> query \"" + query +
					"\" reads trip_seconds, which only work whose first action takes from its source has";
		};
		EXPECT_EQ(
			chains.errors,
			(std::vector<std::string>{
				refused("build_by_trip", "cut_trip"), refused("take_elsewhere", "pile_trip"), refused("till_elsewhere", "field_trip")
			})
		);
	}

	// An action a chain runs is shown to the player by its label, so one without is refused, naming the chain, the step,
	// and the action.
	TEST_F(ChainsTest, TheLoadRefusesAChainRunningAnActionWithNoLabel) {
		entries->write("behaviors/test/mute.xml", R"(<behavior id="mute">
  <action id="hum" seconds="60" interruptable="false"><restore need="recreation" amount="5"/></action>
  <chain id="hum_along"><do action="hum"/></chain>
</behavior>)");
		const assets::EntryLoad loaded = entries->load();
		ASSERT_TRUE(loaded.errors.empty()) << ::testing::PrintToString(loaded.errors);
		const ActionEntriesLoad actions = resolveActionEntries(loaded.library);
		const ChainEntriesLoad	chains = resolveChainEntries(loaded.library, actions.actions, &thoughts->types);
		EXPECT_EQ(
			chains.errors,
			(std::vector<std::string>{"[behaviors] test/mute.xml: <chain id=\"hum_along\"> step 1 <do> performs \"test/hum\", which has no "
									  "label; the player sees a running action by its label"})
		);
	}

	// --- Ways a step ends ---

	TEST_F(ChainsTest, ADoEndsOnItsTargetGoneAndTheChainGoesOn) {
		const EntityID	  colonist = createColonist();
		const ChainTarget pond = remember(colonist, {0.0F, 0.0F}, "Pond", assets::CapabilityType::Drinkable);
		setNeed(colonist, "hygiene", 50.0F);
		ASSERT_TRUE(startChainAt(colonist, "dawdle_watching", 0, pond));
		run(1.0F);
		ASSERT_TRUE(action(colonist).isActive());
		memory(colonist).forgetWorldEntity(fromLanding(0.0F, 0.0F), id("Pond"));
		run(0.3F);
		EXPECT_FALSE(running(colonist, "dawdle_watching"));
		EXPECT_EQ(finishedCount("test/dawdle"), 0U) << "cut short, it finishes nothing";
		EXPECT_FLOAT_EQ(need(colonist, "hygiene"), 43.0F) << "the step after it ran";
	}

	TEST_F(ChainsTest, ADoEndsWhenItsCreatureTargetLeaves) {
		const EntityID colonist = createColonist();
		const EntityID friendly = world->createEntity();
		ecs::setPosition(*world, friendly, fromLanding(0.2F, 0.0F));
		ChainTarget target = entityTarget(friendly, {0.2F, 0.0F});
		target.identity = MoverKey{target.entity()};
		target.goal = fromLanding(0.0F, 0.0F);
		setNeed(colonist, "hygiene", 50.0F);
		ASSERT_TRUE(startChainAt(colonist, "dawdle_watching", 0, target));
		run(0.5F);
		ecs::setPosition(*world, friendly, fromLanding(3.0F, 0.0F));
		run(0.3F);
		EXPECT_FALSE(running(colonist, "dawdle_watching"));
		EXPECT_FLOAT_EQ(need(colonist, "hygiene"), 43.0F);
	}

	// With `beyond`, a creature target has left only once it is farther than that from him: out of earshot, not a step
	// from where it stood.
	TEST_F(ChainsTest, ADoEndsWhenItsCreatureTargetIsFartherThanItsBeyond) {
		const EntityID colonist = createColonist();
		const EntityID listener = world->createEntity();
		ecs::setPosition(*world, listener, fromLanding(0.2F, 0.0F));
		ChainTarget target = entityTarget(listener, {0.2F, 0.0F});
		target.identity = MoverKey{target.entity()};
		target.goal = fromLanding(0.0F, 0.0F);
		setNeed(colonist, "hygiene", 50.0F);
		ASSERT_TRUE(startChainAt(colonist, "dawdle_in_earshot", 0, target));
		run(0.5F);
		ecs::setPosition(*world, listener, fromLanding(4.5F, 0.0F));
		run(0.3F);
		EXPECT_TRUE(running(colonist, "dawdle_in_earshot")) << "4.5 m off, still in earshot";
		ecs::setPosition(*world, listener, fromLanding(5.5F, 0.0F));
		run(0.3F);
		EXPECT_FALSE(running(colonist, "dawdle_in_earshot"));
		EXPECT_FLOAT_EQ(need(colonist, "hygiene"), 43.0F) << "the step after it ran";
	}

	// A walk to a creature ends beside it, the two discs a reach apart: neither ever stands on the other's spot.
	TEST_F(ChainsTest, AGoToACreatureEndsBesideIt) {
		const EntityID colonist = createColonist();
		const EntityID other = createColonist({10.0F, 0.0F});
		ChainTarget	   target = entityTarget(other, {10.0F, 0.0F});
		target.identity = MoverKey{target.entity()};
		ASSERT_TRUE(startChainAt(colonist, "dawdle", 0, target));
		// Each tick he walks 0.2 m on before the runner looks.
		ecs::setPosition(*world, colonist, fromLanding(8.5F, 0.0F));
		world->update(kTick);
		EXPECT_FALSE(action(colonist).isActive()) << "1.3 m off, past two radii and a reach";
		ecs::setPosition(*world, colonist, fromLanding(9.05F, 0.0F));
		world->update(kTick);
		EXPECT_TRUE(ecs::testing::isPerforming(action(colonist), "test/dawdle")) << "0.75 m off, beside him, though not within a reach of his spot";
		EXPECT_FALSE(world->getComponent<MovementTarget>(colonist)->active) << "he stops there";
	}

	TEST_F(ChainsTest, ADoEndsWhenWhatItHeldIsUsedUp) {
		const EntityID colonist = createColonist();
		addItem(inventory(colonist), "Berry", 2);
		ASSERT_TRUE(startChainAt(colonist, "snack_watching", 0, {}));
		run(0.5F);
		removeItem(inventory(colonist), "Berry", 2);
		run(0.3F);
		EXPECT_FALSE(running(colonist, "snack_watching"));
		EXPECT_EQ(finishedCount("test/nibble"), 0U);
	}

	TEST_F(ChainsTest, AGoWhoseTargetIsForgottenOnTheWayAsksItsQueryAgain) {
		const EntityID	  colonist = createColonist();
		const ChainTarget first = remember(colonist, {6.0F, 0.0F}, "Pond", assets::CapabilityType::Drinkable);
		const ChainTarget second = remember(colonist, {-8.0F, 0.0F}, "Pond", assets::CapabilityType::Drinkable);
		ASSERT_TRUE(startChainAt(colonist, "drink", 0, {}));
		ASSERT_EQ(task(colonist).chain.stepTarget.identity, first.identity);
		run(0.5F);
		memory(colonist).forgetWorldEntity(fromLanding(6.0F, 0.0F), id("Pond"));
		run(0.2F);
		EXPECT_EQ(task(colonist).chain.stepTarget.identity, second.identity);
		memory(colonist).forgetWorldEntity(fromLanding(-8.0F, 0.0F), id("Pond"));
		run(0.2F);
		EXPECT_FALSE(running(colonist, "drink")) << "with nothing left to walk to, the chain ends";
	}

	// --- Primitives started through the do path ---

	TEST_F(ChainsTest, RestoreAndSpawnAndConsumeRunFromTheDoPath) {
		const EntityID colonist = createColonist();
		remember(colonist, {1.0F, 0.0F}, "Pond", assets::CapabilityType::Drinkable);
		setNeed(colonist, "thirst", 30.0F);
		ASSERT_TRUE(startChainAt(colonist, "drink", 0, {}));
		ASSERT_TRUE(runUntil([&] { return !running(colonist, "drink"); }));
		EXPECT_FLOAT_EQ(need(colonist, "thirst"), 70.0F);
		EXPECT_FALSE(action(colonist).isActive());

		addItem(inventory(colonist), "Berry", 1);
		setNeed(colonist, "hunger", 40.0F);
		ASSERT_TRUE(startChainAt(colonist, "snack_then_settle", 0, {}));
		world->update(kTick);
		EXPECT_TRUE(action(colonist).isActive());
		EXPECT_STREQ(actionName(action(colonist)), "test/snack");
		ASSERT_TRUE(runUntil([&] { return !running(colonist, "snack_then_settle"); }));
		EXPECT_EQ(inventory(colonist).getQuantity("Berry"), 0U);
		EXPECT_FLOAT_EQ(need(colonist, "hunger"), 70.0F);
		ASSERT_TRUE(startChainAt(colonist, "snack_then_settle", 0, {}));
		world->update(kTick);
		EXPECT_FALSE(running(colonist, "snack_then_settle")) << "a consume with nothing held starts nothing";
	}

	TEST_F(ChainsTest, AGroupTakesFromABushWithItsHarvestMemberForItsDurability) {
		const EntityID colonist = createColonist();
		remember(colonist, {1.0F, 0.0F}, "BerryBush", assets::CapabilityType::Harvestable);
		ASSERT_TRUE(startChainAt(colonist, "gather", 0, {}));
		ASSERT_TRUE(runUntil([&] { return action(colonist).isActive(); }));
		EXPECT_STREQ(actionName(action(colonist)), "harvest");
		EXPECT_NEAR(action(colonist).duration, 60.0F, 0.01F) << "durability 10 at the untrained rate of 10 a game minute";
		ASSERT_TRUE(runUntil([&] { return !running(colonist, "gather"); }));
		EXPECT_EQ(inventory(colonist).getQuantity("Berry"), 3U);
	}

	TEST_F(ChainsTest, AGroupTakesFromAPileWithItsPickupMember) {
		const EntityID	  colonist = createColonist();
		EntityID		  heap = kInvalidEntity;
		const ChainTarget pile = pileAt(colonist, {1.0F, 0.0F}, "Berry", 5, 2, &heap);
		ASSERT_TRUE(startChainAt(colonist, "take_target", 0, pile));
		ASSERT_TRUE(runUntil([&] { return action(colonist).isActive(); }));
		EXPECT_STREQ(actionName(action(colonist)), "pickup");
		ASSERT_TRUE(runUntil([&] { return !running(colonist, "take_target"); }));
		EXPECT_EQ(inventory(colonist).getQuantity("Berry"), 2U);
		EXPECT_EQ(world->getComponent<ResourceStack>(heap)->quantity, 3U) << "the pile keeps the rest";
	}

	TEST_F(ChainsTest, AGroupTakesFromAStorageContainerWithItsWithdrawMember) {
		const EntityID colonist = createColonist();
		const EntityID container = world->createEntity();
		ecs::setPosition(*world, container, fromLanding(1.0F, 0.0F));
		world->addComponent<Appearance>(container, Appearance{"StorageContainer"});
		world->addComponent<Inventory>(container, Inventory::createForStorage());
		addItem(*world->getComponent<Inventory>(container), "Berry", 6);
		ChainTarget target = entityTarget(container, {1.0F, 0.0F});
		target.identity = StorageContainerKey{.place = placeKey(target.position, 0), .container = target.entity()};
		target.item = id("Berry");
		target.claimKind = assets::ClaimKind::SourceQuantity;
		target.claimQuantity = 4;
		ASSERT_TRUE(startChainAt(colonist, "take_target", 0, target));
		ASSERT_TRUE(runUntil([&] { return action(colonist).isActive(); }));
		EXPECT_STREQ(actionName(action(colonist)), "withdraw");
		ASSERT_TRUE(runUntil([&] { return !running(colonist, "take_target"); }));
		EXPECT_EQ(inventory(colonist).getQuantity("Berry"), 4U);
		EXPECT_EQ(world->getComponent<Inventory>(container)->getQuantity("Berry"), 2U);
	}

	TEST_F(ChainsTest, ADeliveryTakesThenPutsItsClaimsFollowingTheGoods) {
		const EntityID colonist = createColonist();
		const Root	   root = buildRoot("Berry", 3, {6.0F, 0.0F});
		EntityID		  heap = kInvalidEntity;
		const ChainTarget pile = pileAt(colonist, {2.0F, 0.0F}, "Berry", 3, 3, &heap);
		const ChainTarget destination = entityTarget(root.site, {6.0F, 0.0F});
		ASSERT_TRUE(startChainAt(
			colonist,
			"deliver",
			0,
			{},
			{.source = pile, .destination = destination, .goal = {.rootGoalId = root.goal, .item = id("Berry"), .quantity = 3}}
		));
		const uint64_t instance = task(colonist).instanceId;
		ASSERT_EQ(task(colonist).claims.size(), 3U) << "the source share, and the goods' inbound and in-flight, all taken at the start";
		world->update(kTick);
		EXPECT_EQ(indexedClaims(instance).size(), 3U) << "and indexed for every other creature";

		ASSERT_TRUE(runUntil([&] { return finishedCount("pickup") == 1; }));
		ASSERT_EQ(task(colonist).claims.size(), 2U) << "the source share is done with; the goods' claims are held across the leg";
		EXPECT_EQ(indexedClaims(instance).size(), 2U) << "and the index has them so in the update the take finished";
		for (const Claim& claim : task(colonist).claims) {
			EXPECT_NE(claim.kind(), ClaimKind::SourceQuantity);
			EXPECT_EQ(claim.quantity(), 3U) << "rewritten to what the take lifted";
		}
		ASSERT_TRUE(runUntil([&] { return !running(colonist, "deliver"); }));
		EXPECT_EQ(world->getComponent<StructureBlueprint>(root.site)->remaining("Berry"), 0U) << "recorded on the site's manifest";
		EXPECT_FALSE(
			world->isAlive(heap) && world->getComponent<ResourceStack>(heap) != nullptr &&
			world->getComponent<ResourceStack>(heap)->quantity > 0
		);
		EXPECT_EQ(inventory(colonist).getQuantity("Berry"), 0U);
		EXPECT_TRUE(task(colonist).claims.empty());
		world->update(kTick);
		EXPECT_TRUE(indexedClaims(instance).empty()) << "a finished chain leaves no claim";
	}

	TEST_F(ChainsTest, BuildWorksABlueprintUpAndDeconstructWorksItDown) {
		const EntityID colonist = createColonist();
		const EntityID site = world->createEntity();
		ecs::setPosition(*world, site, fromLanding(2.0F, 0.0F));
		StructureBlueprint blueprint;
		blueprint.phase = StructureBlueprint::BuildPhase::UnderConstruction;
		blueprint.workTotal = 10.0F;
		world->addComponent<StructureBlueprint>(site, blueprint);
		int built = 0;
		int razed = 0;
		actionSystem->setStructureCompletedCallback([&](EntityID) { ++built; });
		actionSystem->setStructureDeconstructedCallback([&](EntityID) { ++razed; });

		ChainTarget spot = placeTarget({2.0F, 1.0F});
		spot.claimKind = assets::ClaimKind::Slot;
		spot.identity = SpotIndex{2};
		ASSERT_TRUE(startChainAt(colonist, "build", 0, {}, {.source = spot, .destination = entityTarget(site, {2.0F, 0.0F})}));
		ASSERT_EQ(task(colonist).claims.size(), 1U) << "a foundation's builder spot";
		EXPECT_EQ(task(colonist).claims[0].slotIndex(), 2U);
		ASSERT_TRUE(startChainAt(colonist, "build", 0, {}, {.destination = entityTarget(site, {2.0F, 0.0F})}));
		EXPECT_TRUE(task(colonist).claims.empty()) << "a build with no spot takes no claim";
		ASSERT_TRUE(runUntil([&] { return !running(colonist, "build"); }));
		EXPECT_EQ(built, 1);
		EXPECT_FLOAT_EQ(world->getComponent<StructureBlueprint>(site)->workDone, 10.0F);

		world->getComponent<StructureBlueprint>(site)->demolishing = true;
		ASSERT_TRUE(startChainAt(colonist, "tear_down", 0, {}, {.destination = entityTarget(site, {2.0F, 0.0F})}));
		ASSERT_TRUE(runUntil([&] { return !running(colonist, "tear_down"); }));
		EXPECT_EQ(razed, 1);
		EXPECT_FLOAT_EQ(world->getComponent<StructureBlueprint>(site)->workDone, 0.0F);
	}

	TEST_F(ChainsTest, CraftMakesTheStationsJobForItsWorkAmount) {
		assets::RecipeDef recipe;
		recipe.defName = "Recipe_Stick";
		recipe.label = "Stick";
		recipe.inputs = {{.defName = "Berry", .count = 2}};
		recipe.outputs = {{.defName = "Stick", .count = 1}};
		recipe.workAmount = 150.0F;
		assets::RecipeRegistry::Get().registerTestRecipe(recipe);
		const EntityID colonist = createColonist();
		const EntityID station = world->createEntity();
		ecs::setPosition(*world, station, fromLanding(1.0F, 0.0F));
		world->addComponent<Inventory>(station, Inventory::createForStorage());
		addItem(*world->getComponent<Inventory>(station), "Berry", 2);
		WorkQueue queue;
		queue.addJob("Recipe_Stick", 2);
		world->addComponent<WorkQueue>(station, queue);

		ASSERT_TRUE(startChainAt(colonist, "craft", 0, {}, {.destination = entityTarget(station, {1.0F, 0.0F})}));
		ASSERT_TRUE(runUntil([&] { return action(colonist).isActive(); }));
		EXPECT_FLOAT_EQ(action(colonist).duration, 90.0F) << "150 work ticks at 100 a game minute";
		ASSERT_TRUE(runUntil([&] { return !running(colonist, "craft"); }));
		EXPECT_EQ(ecs::availableQuantity(inventory(colonist), "Stick"), 1U) << "the output in the crafter's hands";
		EXPECT_EQ(world->getComponent<Inventory>(station)->getQuantity("Berry"), 0U);
		EXPECT_EQ(world->getComponent<WorkQueue>(station)->getNextJob()->completed, 1U) << "one of the job's two made";

		// A put into the station's store is metered to the job's need.
		addItem(inventory(colonist), "Berry", 5);
		ASSERT_TRUE(startChainAt(
			colonist,
			"deliver_for_goal",
			0,
			{},
			{.destination = entityTarget(station, {1.0F, 0.0F}), .goal = {.item = id("Berry"), .quantity = 5}}
		));
		ASSERT_TRUE(runUntil([&] { return !running(colonist, "deliver_for_goal"); }));
		EXPECT_EQ(world->getComponent<Inventory>(station)->getQuantity("Berry"), 2U);
		EXPECT_EQ(inventory(colonist).getQuantity("Berry"), 3U);
	}

	TEST_F(ChainsTest, APackageIsLiftedThenInstalledAtItsPlacement) {
		const EntityID colonist = createColonist();
		const EntityID crate = world->createEntity();
		ecs::setPosition(*world, crate, fromLanding(2.0F, 0.0F));
		world->addComponent<Appearance>(crate, Appearance{"Crate"});
		world->addComponent<Packaged>(crate, Packaged{.targetPosition = fromLanding(5.0F, 0.0F)});
		ASSERT_TRUE(startChainAt(colonist, "place", 0, entityTarget(crate, {2.0F, 0.0F}), {.destination = placeTarget({5.0F, 0.0F})}));
		ASSERT_TRUE(runUntil([&] { return !running(colonist, "place"); }));
		EXPECT_EQ(finishedCount("pickup_packaged"), 1U);
		EXPECT_EQ(finishedCount("place_packaged"), 1U);
		EXPECT_FALSE(world->hasComponent<Packaged>(crate));
		EXPECT_TRUE(isNear(world->getComponent<ecs::Location>(crate)->point, glm::vec2(5.0F, 0.0F)));
		EXPECT_FALSE(inventory(colonist).carryingPackagedEntity.has_value());
	}

	// A crate's point is the middle of its ground's south edge. Whichever side he comes from, he lifts it from beside that
	// ground, and from where he is when he starts out standing in it.
	TEST_F(ChainsTest, ACrateIsLiftedFromBesideItsGroundOnEverySide) {
		const GroundBox covered{.center = {0.0F, -0.375F}, .half = {0.5F, 0.375F}};
		world->getSystem<ActionSystem>().setThingGround([covered](EntityID) { return covered; });
		const glm::vec2 at{6.0F, 0.0F};
		for (const glm::vec2 from : {glm::vec2{0.0F, -3.0F}, glm::vec2{0.0F, 3.0F}, glm::vec2{-3.0F, -0.2F}, glm::vec2{3.0F, -0.2F}, glm::vec2{0.0F, -0.4F}}) {
			SCOPED_TRACE(::testing::Message() << from.x << ", " << from.y);
			started.clear();
			const EntityID colonist = createColonist();
			ecs::setPosition(*world, colonist, kLanding + at + from);
			world->addComponent<AgentRadius>(colonist, AgentRadius{.radiusMeters = 0.3F});
			const EntityID crate = world->createEntity();
			ecs::setPosition(*world, crate, kLanding + at);
			world->addComponent<Appearance>(crate, Appearance{"Crate"});
			world->addComponent<Packaged>(crate, Packaged{.targetPosition = fromLanding(12.0F, 0.0F)});
			ASSERT_TRUE(startChainAt(colonist, "place", 0, entityTarget(crate, at), {.destination = placeTarget({12.0F, 0.0F})}));
			ASSERT_TRUE(runUntil([&] { return startedCount("pickup_packaged") == 1U; }));
			const glm::vec2 stands = world::offset(kLanding + at, world->getComponent<ecs::Location>(colonist)->point);
			const float		apart = -groundBoxOverlap(stands, {}, {}, covered);
			if (glm::length(from) > 1.0F) {
				EXPECT_GT(apart, 0.2F) << "on the crate, at " << stands.x << ", " << stands.y;
				EXPECT_LE(apart, 0.4F);
			} else {
				EXPECT_LT(glm::distance(stands, from), 0.11F);
			}
			world->destroyEntity(colonist);
			world->destroyEntity(crate);
		}
	}

	// --- Claims on every exit ---

	TEST_F(ChainsTest, ClaimsGoWithTheChainOnInterruptionFailureAndDestruction) {
		const EntityID colonist = createColonist();
		const auto claimedBush = [&]() {
			const ChainTarget bush = remember(colonist, {4.0F, 0.0F}, "BerryBush", assets::CapabilityType::Harvestable);
			EXPECT_TRUE(startChainAt(colonist, "take_target", 0, bush));
			EXPECT_EQ(task(colonist).claims.size(), 1U);
			EXPECT_EQ(task(colonist).claims[0].kind(), ClaimKind::Use);
			return task(colonist).instanceId;
		};

		uint64_t instance = claimedBush();
		world->update(kTick);
		ASSERT_EQ(indexedClaims(instance).size(), 1U) << "held while it walks";
		ai->enterControl(colonist);
		EXPECT_TRUE(task(colonist).claims.empty());
		ai->releaseControl(colonist);
		world->update(kTick);
		EXPECT_TRUE(indexedClaims(instance).empty()) << "interrupted";

		instance = claimedBush();
		memory(colonist).forgetWorldEntity(fromLanding(4.0F, 0.0F), id("BerryBush"));
		world->update(kTick);
		world->update(kTick);
		EXPECT_FALSE(running(colonist, "take_target"));
		EXPECT_TRUE(indexedClaims(instance).empty()) << "its target gone";

		instance = claimedBush();
		world->update(kTick);
		world->destroyEntity(colonist);
		world->update(kTick);
		EXPECT_TRUE(indexedClaims(instance).empty()) << "its creature destroyed";
	}

	// Without it two colonists till one strip, or nobody may take one whose worker the player called away.
	TEST_F(ChainsTest, AStripIsOneColonistsUntilHeLetsGo) {
		const EntityID first = createColonist();
		const EntityID second = createColonist({0.0F, 2.0F});
		const auto	   strip = [](std::int32_t band) {
			ChainTarget target = placeTarget({8.0F, static_cast<float>(band)});
			target.identity = fields::StripKey{.field = 7, .band = band};
			return target;
		};
		const auto holder = [&](std::int32_t band, ClaimExclusion asking = {}) {
			return ai->claimIndex().useHolder(ClaimTarget::strip({.field = 7, .band = band}), asking);
		};
		ASSERT_TRUE(startChainAt(first, "dawdle_claimed", 0, strip(0)));
		ASSERT_TRUE(startChainAt(second, "dawdle_claimed", 0, strip(1)));
		world->update(kTick);
		world->update(kTick);
		EXPECT_TRUE(running(first, "dawdle_claimed") && running(second, "dawdle_claimed")) << "a strip each";
		ASSERT_TRUE(holder(0).has_value() && holder(1).has_value());
		EXPECT_EQ(holder(0)->colonist, first);
		EXPECT_EQ(holder(1)->colonist, second);

		// What a decision asks before it offers a target. A chain started here is past that, and would end the first's walk.
		const std::optional<ClaimHolder> met = holder(0, {.colonist = second});
		ASSERT_TRUE(met.has_value()) << "the second finds it held";
		EXPECT_EQ(met->colonist, first);
		EXPECT_FALSE(holder(0, {.colonist = first}).has_value()) << "his own claim is not in his way";

		ai->enterControl(first);
		world->update(kTick);
		EXPECT_FALSE(holder(0).has_value());

		ASSERT_TRUE(startChainAt(second, "dawdle_claimed", 0, strip(0)));
		world->update(kTick);
		world->update(kTick);
		EXPECT_TRUE(running(second, "dawdle_claimed"));
		ASSERT_TRUE(holder(0).has_value());
		EXPECT_EQ(holder(0)->colonist, second);
		EXPECT_FALSE(holder(1).has_value()) << "he let go of the strip he left";
	}

	TEST_F(ChainsTest, AHaulClaimsItsAmountAtTheSourceAndItsAmountWithTheCargoForTheGoods) {
		const EntityID colonist = createColonist();
		const Root	   root = buildRoot("Stick", 10, {8.0F, 0.0F});
		addItem(inventory(colonist), "Stick", 2); // the cargo handed to it
		const ChainTarget pile = pileAt(colonist, {2.0F, 0.0F}, "Stick", 4, 3);
		ASSERT_TRUE(startChainAt(
			colonist,
			"deliver",
			0,
			{},
			{.source = pile,
			 .destination = entityTarget(root.site, {8.0F, 0.0F}),
			 .goal = {.rootGoalId = root.goal, .item = id("Stick"), .quantity = 3, .cargo = 2}}
		));
		EXPECT_EQ(claimed(task(colonist), ClaimKind::SourceQuantity), 3U);
		EXPECT_EQ(claimed(task(colonist), ClaimKind::Inbound), 5U);
		EXPECT_EQ(claimed(task(colonist), ClaimKind::InFlight), 5U);
	}

	TEST_F(ChainRowTest, ACutsRowIsReadFromWhatIsCutNotFromWhatIsFetchedFirst) {
		auto&					registry = assets::AssetRegistry::Get();
		assets::AssetDefinition bush = *registry.getDefinition("StickBush");
		bush.capabilities.harvestable->orderKind = "chop";
		registry.registerTestDefinition(std::move(bush));
		const EntityID colonist = createColonist();
		const Root	   root = buildRoot("Stick", 10, {8.0F, 0.0F});
		const uint64_t cut = harvestGoal(root.goal, "Stick", GoalOwner::ConstructionGoalSystem);
		remember(colonist, {4.0F, 0.0F}, "StickBush", assets::CapabilityType::Harvestable);
		pileAt(colonist, {2.0F, 0.0F}, "Berry", 3, 1);
		decideAtOnce(colonist);
		world->update(kTick);

		const std::vector<EvaluatedOption> options = optionsOf(colonist, "cut_after_a_snack", cut);
		ASSERT_EQ(options.size(), 1U);
		ASSERT_EQ(options.front().targetDefNameId, id("Berry")) << "he walks to the snack first";
		EXPECT_EQ(rowName(options.front()), "felled");
	}

	TEST_F(ChainRowTest, AStorageHaulsRowIsReadFromTheCategoryOfWhatItBrings) {
		registerItem("Stick", "Stick", assets::ItemCategory::RawMaterial);
		registerItem("Log", "Log", assets::ItemCategory::Food);
		const EntityID	  colonist = createColonist();
		const StorageRoot storage = storageRoot({8.0F, 0.0F}, 4, 0);
		// A rule takes an item by its name and its category together.
		world->getComponent<StorageConfiguration>(storage.container)->rules = {
			{.defName = "Stick", .category = assets::ItemCategory::RawMaterial}, {.defName = "Log", .category = assets::ItemCategory::Food}
		};
		pileAt(colonist, {2.0F, 0.0F}, "Stick", 4, 4);
		pileAt(colonist, {3.0F, 0.0F}, "Log", 4, 4);
		decideAtOnce(colonist);
		world->update(kTick);

		std::map<uint32_t, std::string> rows;
		for (const EvaluatedOption& option : optionsOf(colonist, "stock_row", storage.goal)) {
			rows[option.chainItem] = rowName(option);
		}
		EXPECT_EQ(rows, (std::map<uint32_t, std::string>{{id("Stick"), "stock_materials"}, {id("Log"), "stock_food"}}));
	}

	TEST_F(ChainsTest, ACutClaimsItsCargoInboundAndTheCargoWithItsExpectedYieldInFlight) {
		const EntityID	  colonist = createColonist();
		const Root		  root = buildRoot("Stick", 10, {8.0F, 0.0F});
		const ChainTarget bush = remember(colonist, {2.0F, 0.0F}, "StickBush", assets::CapabilityType::Harvestable);
		addItem(inventory(colonist), "Stick", 1);
		ASSERT_TRUE(startChainAt(
			colonist,
			"cut_and_deliver",
			0,
			{},
			{.source = bush,
			 .destination = entityTarget(root.site, {8.0F, 0.0F}),
			 .goal = {.rootGoalId = root.goal, .item = id("Stick"), .cargo = 1, .expectedYield = 3}}
		));
		EXPECT_EQ(claimed(task(colonist), ClaimKind::Use), 1U);
		EXPECT_EQ(claimed(task(colonist), ClaimKind::Inbound), 1U);
		EXPECT_EQ(claimed(task(colonist), ClaimKind::InFlight), 4U);

		// With nothing handed over, its uncut goods are no cargo: a route that fails at once leaves nothing it carries.
		removeItem(inventory(colonist), "Stick", 1);
		ASSERT_TRUE(startChainAt(
			colonist,
			"cut_and_deliver",
			0,
			{},
			{.source = bush,
			 .destination = entityTarget(root.site, {8.0F, 0.0F}),
			 .goal = {.rootGoalId = root.goal, .item = id("Stick"), .expectedYield = 3}}
		));
		EXPECT_EQ(claimed(task(colonist), ClaimKind::Inbound), 0U);
		EXPECT_EQ(cargoOnClaims(task(colonist).claims, root.goal, id("Stick")), 0U);
	}

	TEST_F(ChainsTest, ACutWithFullHandsEndsAtTheSourceHoldingNoClaims) {
		const EntityID colonist = createColonist();
		const Root	   root = buildRoot("Log", 10, {12.0F, 0.0F});
		ecs::liftArmful(inventory(colonist), assets::AssetRegistry::Get(), "Boulder", 1);
		const ChainTarget tree = remember(colonist, {1.0F, 0.0F}, "Tree", assets::CapabilityType::Harvestable);
		ASSERT_TRUE(startChainAt(
			colonist,
			"cut_and_deliver",
			0,
			{},
			{.source = tree,
			 .destination = entityTarget(root.site, {12.0F, 0.0F}),
			 .goal = {.rootGoalId = root.goal, .item = id("Log"), .expectedYield = 3}}
		));
		ASSERT_TRUE(runUntil([&] { return !running(colonist, "cut_and_deliver"); }));
		EXPECT_EQ(finishedCount("harvest"), 1U) << "the tree fell";
		EXPECT_LT(position(colonist).x, 3.0F) << "it never set off for the site";
		EXPECT_TRUE(task(colonist).claims.empty());
	}

	TEST_F(ChainsTest, AHaveCountsOnlyGoodsBeyondTheHandedCargo) {
		const EntityID colonist = createColonist();
		const Root	   root = buildRoot("Stick", 10, {6.0F, 0.0F});
		addItem(inventory(colonist), "Stick", 5);
		const ChainTarget pile = pileAt(colonist, {-3.0F, 0.0F}, "Stick", 4, 4);
		ASSERT_TRUE(startChainAt(
			colonist,
			"haul_from_pile",
			0,
			{},
			{.source = pile,
			 .destination = entityTarget(root.site, {6.0F, 0.0F}),
			 .goal = {.rootGoalId = root.goal, .item = id("Stick"), .quantity = 5}}
		));
		EXPECT_EQ(task(colonist).chain.depth, 1) << "five held for a goal of five: no fetch";
		EXPECT_GT(world::offset(kLanding, task(colonist).targetPosition).x, 0.0F) << "on its way to the site";

		// The same five, all handed over as cargo: none of them counts toward the goal, so the fetch runs.
		ASSERT_TRUE(startChainAt(
			colonist,
			"haul_from_pile",
			0,
			{},
			{.source = pile,
			 .destination = entityTarget(root.site, {6.0F, 0.0F}),
			 .goal = {.rootGoalId = root.goal, .item = id("Stick"), .quantity = 5, .cargo = 5}}
		));
		EXPECT_EQ(task(colonist).chain.depth, 2) << "the fetch runs";
		EXPECT_LT(world::offset(kLanding, task(colonist).targetPosition).x, 0.0F) << "on its way to the pile";
	}

	TEST_F(ChainsTest, ACutsClaimsAreRewrittenToWhatItLiftedCappedAtTheRootsNeed) {
		const EntityID	  colonist = createColonist();
		const Root		  root = buildRoot("Stick", 6, {12.0F, 0.0F});
		const ChainTarget bush = remember(colonist, {1.0F, 0.0F}, "StickBush", assets::CapabilityType::Harvestable);
		ASSERT_TRUE(startChainAt(
			colonist,
			"cut_and_deliver",
			0,
			{},
			{.source = bush,
			 .destination = entityTarget(root.site, {12.0F, 0.0F}),
			 .goal = {.rootGoalId = root.goal, .item = id("Stick"), .expectedYield = 3}}
		));
		ASSERT_TRUE(runUntil([&] { return finishedCount("harvest") == 1; }));
		EXPECT_EQ(claimed(task(colonist), ClaimKind::InFlight), 5U) << "planned 3, the cut gave 5, the root needs 6";
		EXPECT_EQ(claimed(task(colonist), ClaimKind::Inbound), 5U);
	}

	TEST_F(ChainsTest, TwoCreaturesRequeryingInOneUpdateNeverBothTakeOneThing) {
		const uint8_t  idle = assets::PriorityConfig::Get().decisionRungs().idle;
		const EntityID first = createColonist({0.0F, 0.0F});
		const EntityID second = createColonist({0.0F, 1.0F});
		ChainTarget	   gone;
		ChainTarget	   left;
		for (const EntityID colonist : {first, second}) {
			gone = remember(colonist, {-10.0F, 0.0F}, "StickBush", assets::CapabilityType::Harvestable);
			left = remember(colonist, {10.0F, 0.0F}, "StickBush", assets::CapabilityType::Harvestable);
		}
		for (const EntityID colonist : {first, second}) {
			ASSERT_TRUE(startChainAt(colonist, "gather_sticks", 0, gone, {.tier = idle}));
		}
		world->update(kTick);
		for (const EntityID colonist : {first, second}) {
			memory(colonist).forgetWorldEntity(fromLanding(-10.0F, 0.0F), id("StickBush"));
		}
		world->update(kTick);
		int onLeft = 0;
		for (const EntityID colonist : {first, second}) {
			onLeft += running(colonist, "gather_sticks") && task(colonist).chain.stepTarget.identity == left.identity ? 1 : 0;
		}
		EXPECT_EQ(onLeft, 1) << "the first to ask again takes the bush, and the second reads its claim";
	}

	TEST_F(ChainsTest, ACarriedPutDeliversTheCargoItsClaimsCoverAndTheDefaultPutTheGoal) {
		const EntityID colonist = createColonist();
		const EntityID container = world->createEntity();
		ecs::setPosition(*world, container, fromLanding(1.0F, 0.0F));
		world->addComponent<Inventory>(container, Inventory::createForStorage());
		addItem(inventory(colonist), "Stick", 7);
		ASSERT_TRUE(startChainAt(
			colonist,
			"deliver_carried",
			0,
			{},
			{.destination = entityTarget(container, {1.0F, 0.0F}), .goal = {.rootGoalId = 77, .item = id("Stick"), .quantity = 3}}
		));
		ASSERT_TRUE(runUntil([&] { return !running(colonist, "deliver_carried"); }));
		EXPECT_EQ(world->getComponent<Inventory>(container)->getQuantity("Stick"), 3U) << "the inbound it held, not all seven";
		ASSERT_TRUE(startChainAt(
			colonist,
			"deliver_for_goal",
			0,
			{},
			{.destination = entityTarget(container, {1.0F, 0.0F}), .goal = {.item = id("Stick"), .quantity = 2}}
		));
		ASSERT_TRUE(runUntil([&] { return !running(colonist, "deliver_for_goal"); }));
		EXPECT_EQ(world->getComponent<Inventory>(container)->getQuantity("Stick"), 5U) << "the goal's two";
		EXPECT_EQ(inventory(colonist).getQuantity("Stick"), 2U);
	}

	TEST_F(ChainsTest, ATakeOfGoodsAlreadyCarriedCountsWhatTheChainTookOnceAndAsksNothingOfItsSource) {
		const EntityID	  colonist = createColonist();
		const Root		  root = buildRoot("Stick", 10, {12.0F, 0.0F});
		const ChainTarget first = pileAt(colonist, {1.0F, 0.0F}, "Stick", 2, 2);
		const ChainTarget second = pileAt(colonist, {-1.0F, 0.0F}, "Stick", 2, 2);
		ASSERT_TRUE(startChainAt(
			colonist, "take_twice", 0, first, {.source = second, .goal = {.rootGoalId = root.goal, .item = id("Stick"), .quantity = 2}}
		));
		ASSERT_TRUE(runUntil([&] { return !running(colonist, "take_twice"); }));
		EXPECT_EQ(finishedCount("pickup"), 2U) << "the second take lifts its own two";
		EXPECT_EQ(inventory(colonist).getQuantity("Stick"), 4U);

		// Goods beyond what it was handed, at a source it no longer remembers: done as lifted, not refused.
		ChainTarget stale = second;
		stale.identity = placeKey(fromLanding(30.0F, 30.0F), id("Stick"));
		stale.goal = kLanding + position(colonist);
		stale.position = stale.goal;
		ASSERT_TRUE(
			startChainAt(colonist, "take_target", 0, stale, {.goal = {.rootGoalId = root.goal, .item = id("Stick"), .quantity = 2}})
		);
		world->update(kTick);
		EXPECT_FALSE(running(colonist, "take_target"));
		EXPECT_FALSE(task(colonist).decideAtInterval) << "it finished; nothing refused";
		EXPECT_EQ(startedCount("pickup"), 2U);
	}

	TEST_F(ChainsTest, ARefusedStartDecidesAgainOnlyAtTheInterval) {
		const EntityID	  colonist = createColonist();
		const ChainTarget tree = remember(colonist, {0.0F, 0.0F}, "IronTree", assets::CapabilityType::Harvestable);
		ASSERT_TRUE(startChainAt(colonist, "take_target", 0, tree));
		world->update(kTick);
		EXPECT_FALSE(running(colonist, "take_target")) << "no axe: the cut starts nothing";
		EXPECT_EQ(startedCount("harvest"), 0U);
		const auto refusedAt = world->getComponent<DecisionTrace>(colonist)->evaluatedAt;
		world->update(kTick);
		EXPECT_EQ(world->getComponent<DecisionTrace>(colonist)->evaluatedAt, refusedAt) << "no decision the next frame";
		run(0.6F);
		EXPECT_NE(world->getComponent<DecisionTrace>(colonist)->evaluatedAt, refusedAt) << "one at the interval";
	}

	TEST_F(ChainsTest, AGoWhoseTargetIsGoneEndsTheChainAndAGoFollowsACreature) {
		const EntityID colonist = createColonist();
		const EntityID container = world->createEntity();
		ecs::setPosition(*world, container, fromLanding(8.0F, 0.0F));
		ASSERT_TRUE(startChainAt(colonist, "go_watching", 0, entityTarget(container, {8.0F, 0.0F})));
		run(0.5F);
		world->destroyEntity(container);
		run(0.3F);
		EXPECT_FALSE(running(colonist, "go_watching"));
		EXPECT_EQ(startedCount("test/sip"), 0U) << "nothing to act on";

		const EntityID friendly = world->createEntity();
		ecs::setPosition(*world, friendly, fromLanding(10.0F, 0.0F));
		ChainTarget target = entityTarget(friendly, {10.0F, 0.0F});
		target.identity = MoverKey{target.entity()};
		ASSERT_TRUE(startChainAt(colonist, "dawdle", 0, target));
		ecs::setPosition(*world, friendly, fromLanding(10.0F, 6.0F));
		world->update(kTick);
		EXPECT_TRUE(isNear(task(colonist).targetPosition, glm::vec2(10.0F, 6.0F))) << "it walks on toward where the creature now stands";

		// A walk that does not follow goes to where the creature stood as it set off, and ends there.
		const EntityID walker = world->createEntity();
		ecs::setPosition(*world, walker, fromLanding(6.0F, 0.0F));
		ChainTarget stood = entityTarget(walker, {4.0F, 0.0F});
		stood.identity = MoverKey{stood.entity()};
		ASSERT_TRUE(startChainAt(colonist, "dawdle_where_it_stood", 0, stood));
		world->update(kTick);
		ecs::setPosition(*world, walker, fromLanding(6.0F, 12.0F));
		world->update(kTick);
		EXPECT_TRUE(isNear(task(colonist).targetPosition, glm::vec2(6.0F, 0.0F))) << "where it stood at set-off, not where the chain drew it";
		const auto dawdles = startedCount("test/dawdle");
		// 0.65 m from the spot, 0.45 m after this update's step: past the walk's own reach of it (0.4 m), within reach of
		// the creature's edge as it stood (0.4 m and his 0.3 m), and 12 m from where it stands.
		ecs::setPosition(*world, colonist, fromLanding(6.65F, 0.0F));
		world->update(kTick);
		EXPECT_EQ(startedCount("test/dawdle"), dawdles + 1) << "beside where it stood, not where it stands";
	}

	TEST_F(ChainsTest, ADoOnAStorageContainerOrAnEntityEndsWhenItIsGoneOrMoved) {
		const EntityID colonist = createColonist();
		const EntityID container = world->createEntity();
		ecs::setPosition(*world, container, fromLanding(0.2F, 0.0F));
		ChainTarget containerTarget = entityTarget(container, {0.2F, 0.0F});
		containerTarget.identity =
			StorageContainerKey{.place = placeKey(containerTarget.position, 0), .container = containerTarget.entity()};
		containerTarget.goal = fromLanding(0.0F, 0.0F);
		setNeed(colonist, "hygiene", 50.0F);
		ASSERT_TRUE(startChainAt(colonist, "dawdle_watching", 0, containerTarget));
		run(0.3F);
		world->destroyEntity(container);
		run(0.3F);
		EXPECT_FALSE(running(colonist, "dawdle_watching"));
		EXPECT_FLOAT_EQ(need(colonist, "hygiene"), 43.0F) << "the storage container gone ends the step and the chain goes on";

		const EntityID station = world->createEntity();
		ecs::setPosition(*world, station, fromLanding(0.2F, 0.0F));
		ChainTarget stationTarget = entityTarget(station, {0.2F, 0.0F});
		stationTarget.goal = fromLanding(0.0F, 0.0F);
		ASSERT_TRUE(startChainAt(colonist, "dawdle_watching", 0, stationTarget));
		run(0.3F);
		ecs::setPosition(*world, station, fromLanding(3.0F, 0.0F));
		run(0.3F);
		EXPECT_FALSE(running(colonist, "dawdle_watching"));
		EXPECT_FLOAT_EQ(need(colonist, "hygiene"), 36.0F) << "an entity no longer where it was is gone";
	}

	TEST_F(ChainsTest, ASleepInABedRestoresAtTheBedsQuality) {
		const EntityID colonist = createColonist();
		remember(colonist, {1.0F, 0.0F}, "Bed", assets::CapabilityType::Sleepable);
		setNeed(colonist, "energy", 20.0F);
		ASSERT_TRUE(startChainAt(colonist, "sleep_in_bed", 0, {}));
		ASSERT_TRUE(runUntil([&] { return !running(colonist, "sleep_in_bed"); }));
		EXPECT_NEAR(need(colonist, "energy"), 48.0F, 0.01F) << "40 at the bed's quality, 70 of 100";
	}

	// The lift works on a packaged thing: a chain sending it to a plain pile takes nothing from it.
	TEST_F(ChainsTest, ALiftOfAThingThatIsNotPackagedTakesNothing) {
		const EntityID	  colonist = createColonist();
		const ChainTarget pile = pileAt(colonist, {2.0F, 0.0F}, "Stick", 4, 4);
		ASSERT_TRUE(startChainAt(colonist, "lift_package", 0, pile));
		ASSERT_TRUE(runUntil([&] { return !running(colonist, "lift_package"); }));
		EXPECT_EQ(startedCount("pickup_packaged"), 0U);
		EXPECT_EQ(inventory(colonist).getQuantity("Stick"), 0U);
	}

	TEST_F(ChainsTest, AHaveIsMetByAPackageAlreadyAtItsPlacement) {
		const EntityID colonist = createColonist();
		const EntityID crate = world->createEntity();
		ecs::setPosition(*world, crate, fromLanding(3.0F, 0.0F));
		world->addComponent<Appearance>(crate, Appearance{"Crate"});
		world->addComponent<Packaged>(crate, Packaged{.targetPosition = fromLanding(3.0F, 0.0F)});
		ASSERT_TRUE(startChainAt(colonist, "place", 0, entityTarget(crate, {3.0F, 0.0F}), {.destination = placeTarget({3.0F, 0.0F})}));
		EXPECT_EQ(task(colonist).chain.depth, 1) << "nothing to fetch";
		ASSERT_TRUE(runUntil([&] { return !running(colonist, "place"); }));
		EXPECT_EQ(startedCount("pickup_packaged"), 0U);
		EXPECT_EQ(finishedCount("place_packaged"), 1U);
		EXPECT_FALSE(world->hasComponent<Packaged>(crate));
	}

	TEST_F(ChainsTest, AHaulWhosePileGivesLessThanPlannedClaimsAndDeliversWhatItLifted) {
		const EntityID	  colonist = createColonist();
		const Root		  root = buildRoot("Stick", 10, {8.0F, 0.0F});
		const ChainTarget pile = pileAt(colonist, {2.0F, 0.0F}, "Stick", 2, 3);
		ASSERT_TRUE(startChainAt(
			colonist,
			"deliver",
			0,
			{},
			{.source = pile,
			 .destination = entityTarget(root.site, {8.0F, 0.0F}),
			 .goal = {.rootGoalId = root.goal, .item = id("Stick"), .quantity = 3}}
		));
		ASSERT_TRUE(runUntil([&] { return finishedCount("pickup") == 1; }));
		run(0.3F);
		EXPECT_EQ(claimed(task(colonist), ClaimKind::Inbound), 2U) << "on the walk to the site, the two it lifted";
		EXPECT_EQ(claimed(task(colonist), ClaimKind::InFlight), 2U);
		ASSERT_TRUE(runUntil([&] { return !running(colonist, "deliver"); }));
		EXPECT_EQ(world->getComponent<StructureBlueprint>(root.site)->remaining("Stick"), 8U);
	}

	TEST_F(ChainsTest, AHaulWhoseRootNeedsLessThanPlannedClaimsAndDeliversOnlyTheNeed) {
		const EntityID	  colonist = createColonist();
		const Root		  root = buildRoot("Stick", 2, {8.0F, 0.0F});
		const ChainTarget pile = pileAt(colonist, {2.0F, 0.0F}, "Stick", 5, 3);
		ASSERT_TRUE(startChainAt(
			colonist,
			"deliver",
			0,
			{},
			{.source = pile,
			 .destination = entityTarget(root.site, {8.0F, 0.0F}),
			 .goal = {.rootGoalId = root.goal, .item = id("Stick"), .quantity = 3}}
		));
		ASSERT_TRUE(runUntil([&] { return finishedCount("pickup") == 1; }));
		run(0.3F);
		EXPECT_EQ(claimed(task(colonist), ClaimKind::Inbound), 2U) << "capped at what the root needs";
		EXPECT_EQ(claimed(task(colonist), ClaimKind::InFlight), 2U);
		ASSERT_TRUE(runUntil([&] { return !running(colonist, "deliver"); }));
		EXPECT_EQ(world->getComponent<StructureBlueprint>(root.site)->remaining("Stick"), 0U);
		EXPECT_EQ(inventory(colonist).getQuantity("Stick"), 1U) << "the third stays carried";
	}

	TEST_F(ChainsTest, ACutLiftingLessThanExpectedClaimsAndDeliversWhatItLifted) {
		const EntityID	  colonist = createColonist();
		const Root		  root = buildRoot("Stick", 10, {8.0F, 0.0F});
		const ChainTarget bush = remember(colonist, {1.0F, 0.0F}, "StickBush", assets::CapabilityType::Harvestable);
		ASSERT_TRUE(startChainAt(
			colonist,
			"cut_and_deliver",
			0,
			{},
			{.source = bush,
			 .destination = entityTarget(root.site, {8.0F, 0.0F}),
			 .goal = {.rootGoalId = root.goal, .item = id("Stick"), .expectedYield = 8}}
		));
		ASSERT_TRUE(runUntil([&] { return finishedCount("harvest") == 1; }));
		run(0.3F);
		EXPECT_EQ(claimed(task(colonist), ClaimKind::InFlight), 5U) << "expected 8, lifted 5";
		EXPECT_EQ(claimed(task(colonist), ClaimKind::Inbound), 5U);
		ASSERT_TRUE(runUntil([&] { return !running(colonist, "cut_and_deliver"); }));
		EXPECT_EQ(world->getComponent<StructureBlueprint>(root.site)->remaining("Stick"), 5U);
	}

	TEST_F(ChainsTest, AHaulFromAnEmptyPileEndsAtTheSourceUnlessItCarriesCargo) {
		const EntityID colonist = createColonist();
		const Root	   root = buildRoot("Stick", 10, {8.0F, 0.0F});
		// The world answers for a pile that has gone as gone.
		actionSystem->setTakeSourceCallback([](const std::string&, world::WorldPoint, ActionSystem::SourceTake, float) {
			return ActionSystem::SourceState::Gone;
		});
		const ChainTarget empty = pileAt(colonist, {1.0F, 0.0F}, "Stick", 0, 3);
		ASSERT_TRUE(startChainAt(
			colonist,
			"deliver",
			0,
			{},
			{.source = empty,
			 .destination = entityTarget(root.site, {8.0F, 0.0F}),
			 .goal = {.rootGoalId = root.goal, .item = id("Stick"), .quantity = 3}}
		));
		ASSERT_TRUE(runUntil([&] { return !running(colonist, "deliver"); }));
		EXPECT_LT(position(colonist).x, 2.0F) << "it ended at the source";
		EXPECT_TRUE(task(colonist).claims.empty());

		addItem(inventory(colonist), "Stick", 2);
		const ChainTarget emptyAgain = pileAt(colonist, {1.0F, 1.0F}, "Stick", 0, 3);
		ASSERT_TRUE(startChainAt(
			colonist,
			"deliver",
			0,
			{},
			{.source = emptyAgain,
			 .destination = entityTarget(root.site, {8.0F, 0.0F}),
			 .goal = {.rootGoalId = root.goal, .item = id("Stick"), .quantity = 3, .cargo = 2}}
		));
		ASSERT_TRUE(runUntil([&] { return task(colonist).chain.active() && task(colonist).chain.frame().step >= 2; }));
		EXPECT_TRUE(running(colonist, "deliver")) << "it carries its cargo on";
		EXPECT_EQ(claimed(task(colonist), ClaimKind::Inbound), 2U);
		EXPECT_EQ(claimed(task(colonist), ClaimKind::InFlight), 2U);
	}

	TEST_F(ChainsTest, AnEndedChainsClaimsLeaveTheIndexInTheSameUpdate) {
		const EntityID colonist = createColonist();
		const EntityID container = world->createEntity();
		ecs::setPosition(*world, container, fromLanding(0.2F, 0.0F));
		world->addComponent<Inventory>(container, Inventory::createForStorage());
		addItem(inventory(colonist), "Stick", 3);
		ASSERT_TRUE(startChainAt(
			colonist,
			"deliver_carried",
			0,
			{},
			{.destination = entityTarget(container, {0.2F, 0.0F}), .goal = {.rootGoalId = 77, .item = id("Stick"), .quantity = 3}}
		));
		const uint64_t instance = task(colonist).instanceId;
		EXPECT_EQ(indexedClaims(instance).size(), 2U) << "filed when taken";
		ASSERT_TRUE(runUntil([&] { return !running(colonist, "deliver_carried"); }));
		EXPECT_TRUE(indexedClaims(instance).empty()) << "gone from the index in the update the chain ended, before any rebuild";
	}

	// A thing a region marks is cut down where it stands, for the mark or for anything else: what can't be carried drops
	// there, on the region's ground.
	TEST_F(ChainsTest, WhatARegionMarksDropsItsSurplusWhereItStood) {
		auto&		   marks = world->registerSystem<MarkSystem>();
		const EntityID colonist = createColonist();
		inventory(colonist).carryCapacityKg = 0.0F; // it carries none of the yield
		GoalTask site;
		site.type = GoalType::Build;
		site.owner = GoalOwner::ConstructionGoalSystem;
		site.destinationEntity = kInvalidEntity;
		site.destinationPosition = kLanding;
		const uint64_t	  umbrella = GoalTaskRegistry::Get().createGoal(site);
		const ChainTarget bush = remember(colonist, {0.5F, 0.0F}, "StickBush", assets::CapabilityType::Harvestable);
		const ChainTarget tree = remember(colonist, {-1.0F, 1.0F}, "StickBush", assets::CapabilityType::Harvestable);
		const auto		  kind = ecs::testing::shippedEntries().findMark("harvest");
		ASSERT_TRUE(kind.valid());
		const RegionThing things[]{
			{.kind = kind, .defNameId = id("StickBush"), .position = bush.position},
			{.kind = kind, .defNameId = id("StickBush"), .position = tree.position}
		};
		marks.registry().keepRegion(
			{.owner = world->createEntity(), .rootGoalId = umbrella, .footprint = rectangleFootprint({-2.0F, -2.0F}, {2.0F, 2.0F})}, things, 0.0
		);
		const uint64_t markGoal = marks.registry().find(*bush.thing())->goalId;
		ASSERT_TRUE(startChainAt(colonist, "cut_marked", 0, {}, {.source = bush, .goal = {.goalId = markGoal, .rootGoalId = umbrella}}));
		ASSERT_TRUE(runUntil([&] { return !running(colonist, "cut_marked"); }));
		ASSERT_EQ(droppedAt.size(), 1U);
		EXPECT_LE(glm::distance(droppedAt[0], glm::vec2(0.5F, 0.0F)), kPlaceRoundingMeters);

		inventory(colonist).carryCapacityKg = 2.0F * assets::AssetRegistry::Get().getDefinition("Stick")->itemProperties->massKg;
		const Root root = buildRoot("Stick", 10, {8.0F, 0.0F});
		ASSERT_TRUE(startChainAt(
			colonist,
			"cut_and_deliver",
			0,
			{},
			{.source = tree,
			 .destination = entityTarget(root.site, {8.0F, 0.0F}),
			 .goal = {.rootGoalId = root.goal, .item = id("Stick"), .expectedYield = 5}}
		));
		ASSERT_TRUE(runUntil([&] { return !running(colonist, "cut_and_deliver"); }));
		ASSERT_EQ(droppedAt.size(), 2U);
		EXPECT_LE(glm::distance(droppedAt[1], glm::vec2(-1.0F, 1.0F)), kPlaceRoundingMeters);
	}

	TEST_F(ChainsTest, ARootGoneAfterATakeEndsTheChain) {
		const EntityID	  colonist = createColonist();
		const Root		  root = buildRoot("Stick", 10, {8.0F, 0.0F});
		const ChainTarget bush = remember(colonist, {0.2F, 0.0F}, "StickBush", assets::CapabilityType::Harvestable);
		ASSERT_TRUE(startChainAt(
			colonist,
			"cut_and_deliver",
			0,
			{},
			{.source = bush,
			 .destination = entityTarget(root.site, {8.0F, 0.0F}),
			 .goal = {.rootGoalId = root.goal, .item = id("Stick"), .expectedYield = 5}}
		));
		ASSERT_TRUE(runUntil([&] { return action(colonist).isActive(); }));
		GoalTaskRegistry::Get().removeGoal(root.goal);
		ASSERT_TRUE(runUntil([&] { return finishedCount("harvest") == 1; }));
		EXPECT_FALSE(running(colonist, "cut_and_deliver"));
		EXPECT_TRUE(task(colonist).claims.empty());
	}

	// A chain that ends holding a tool it lifted for a root notes it as abandoned before it drops its claims, as a
	// task the decision clears does, and the tool is set down, never left among the creature's own.
	TEST_F(ChainsTest, AChainThatEndsHoldingAToolItLiftedForARootSetsItDown) {
		assets::AssetDefinition axe;
		axe.defName = "Axe";
		axe.label = "Axe";
		axe.category = assets::ItemCategory::Tool;
		axe.itemProperties = assets::ItemProperties{};
		axe.itemProperties->stackSize = 1;
		axe.capabilities.carryable = assets::CarryableCapability{.quantity = 1};
		assets::AssetRegistry::Get().registerTestDefinition(std::move(axe));
		ai->setDropResourceCallback(countedDrops([this](const std::string& defName, world::WorldPoint, uint32_t quantity, world::WorldPoint) {
			dropped.emplace_back(defName, quantity);
		}));

		const EntityID colonist = createColonist();
		addItem(*world, inventory(colonist), "Axe", 1); // his own
		const Root		  root = buildRoot("Axe", 2, {8.0F, 0.0F});
		const ChainTarget pile = pileAt(colonist, {2.0F, 0.0F}, "Axe", 1, 1);
		ASSERT_TRUE(startChainAt(
			colonist,
			"deliver",
			0,
			{},
			{.source = pile,
			 .destination = entityTarget(root.site, {8.0F, 0.0F}),
			 .goal = {.rootGoalId = root.goal, .item = id("Axe"), .quantity = 1}}
		));
		ASSERT_TRUE(runUntil([&] { return finishedCount("pickup") == 1; }));
		ASSERT_EQ(inventory(colonist).getQuantity("Axe"), 2U);
		ASSERT_TRUE(running(colonist, "deliver"));

		world->destroyEntity(root.site);
		ASSERT_TRUE(runUntil([&] { return !running(colonist, "deliver"); }));
		run(0.2F);
		ASSERT_EQ(dropped.size(), 1U);
		EXPECT_EQ(dropped[0].first, "Axe");
		EXPECT_EQ(dropped[0].second, 1U);
		EXPECT_EQ(inventory(colonist).getQuantity("Axe"), 1U) << "his own axe stays with him";
	}

	// A carry-in chain holds the goods its option planned from its start, not from a take: ended before its deposit,
	// it notes the tool it was carrying in as abandoned, and the tool is set down.
	TEST_F(ChainsTest, ACarryInChainThatEndsHoldingAToolSetsItDown) {
		assets::AssetDefinition axe;
		axe.defName = "Axe";
		axe.label = "Axe";
		axe.category = assets::ItemCategory::Tool;
		axe.itemProperties = assets::ItemProperties{};
		axe.itemProperties->stackSize = 1;
		axe.capabilities.carryable = assets::CarryableCapability{.quantity = 1};
		assets::AssetRegistry::Get().registerTestDefinition(std::move(axe));
		ai->setDropResourceCallback(countedDrops([this](const std::string& defName, world::WorldPoint, uint32_t quantity, world::WorldPoint) {
			dropped.emplace_back(defName, quantity);
		}));

		const EntityID colonist = createColonist();
		addItem(*world, inventory(colonist), "Axe", 2); // his own, and the one he carries in
		const Root root = buildRoot("Axe", 2, {8.0F, 0.0F});
		ASSERT_TRUE(startChainAt(
			colonist,
			"deliver_carried",
			0,
			{},
			{.destination = entityTarget(root.site, {8.0F, 0.0F}),
			 .goal = {.rootGoalId = root.goal, .item = id("Axe"), .quantity = 1, .carried = true}}
		));
		ASSERT_EQ(claimed(task(colonist), ClaimKind::Inbound), 1U) << "its claims carry the axe from the start";
		run(0.3F);
		ASSERT_TRUE(running(colonist, "deliver_carried"));

		world->destroyEntity(root.site);
		ASSERT_TRUE(runUntil([&] { return !running(colonist, "deliver_carried"); }));
		run(0.2F);
		ASSERT_EQ(dropped.size(), 1U);
		EXPECT_EQ(dropped[0].first, "Axe");
		EXPECT_EQ(dropped[0].second, 1U);
		EXPECT_EQ(inventory(colonist).getQuantity("Axe"), 1U) << "his own axe stays with him";
	}

	TEST_F(ChainsTest, AStepEndedByAnEventHasReleasedItsClaims) {
		const EntityID colonist = createColonist();
		const ChainTarget pond = remember(colonist, {0.0F, 0.0F}, "Pond", assets::CapabilityType::Drinkable);
		ASSERT_TRUE(startChainAt(colonist, "dawdle_claimed", 0, pond));
		const uint64_t instance = task(colonist).instanceId;
		run(0.3F);
		ASSERT_EQ(claimed(task(colonist), ClaimKind::Use), 1U);
		memory(colonist).forgetWorldEntity(fromLanding(0.0F, 0.0F), id("Pond"));
		world->update(kTick);
		ASSERT_TRUE(running(colonist, "dawdle_claimed")) << "the chain goes on to its next step";
		EXPECT_TRUE(indexedClaims(instance).empty()) << "released, and gone from the index while the chain runs";
	}

	TEST_F(ChainsTest, ADropReleasesTheGoodsClaimsAndATakeAfterItClaimsWhatItLifted) {
		const EntityID colonist = createColonist();
		const Root		  root = buildRoot("Stick", 10, {8.0F, 0.0F});
		const ChainTarget first = pileAt(colonist, {1.0F, 0.0F}, "Stick", 2, 2);
		const ChainTarget second = pileAt(colonist, {-1.0F, 0.0F}, "Stick", 3, 3);
		ASSERT_TRUE(startChainAt(
			colonist,
			"take_drop_take_deliver",
			0,
			first,
			{.source = second,
			 .destination = entityTarget(root.site, {8.0F, 0.0F}),
			 .goal = {.rootGoalId = root.goal, .item = id("Stick"), .quantity = 3}}
		));
		const uint64_t instance = task(colonist).instanceId;
		const auto	   indexedGoods = [&] {
			return std::ranges::count_if(indexedClaims(instance), [](const Claim& claim) {
				return claim.kind() == ClaimKind::Inbound || claim.kind() == ClaimKind::InFlight;
			});
		};
		ASSERT_EQ(indexedGoods(), 2);
		ASSERT_TRUE(runUntil([&] { return finishedCount("pickup") == 1; }));
		ASSERT_TRUE(running(colonist, "take_drop_take_deliver")) << "it sips after the drop";
		EXPECT_EQ(inventory(colonist).getQuantity("Stick"), 0U) << "set down";
		EXPECT_EQ(claimed(task(colonist), ClaimKind::InFlight), 0U);
		EXPECT_EQ(indexedGoods(), 0) << "the dropped goods' claims leave the index in the update of the drop";

		ASSERT_TRUE(runUntil([&] { return finishedCount("pickup") == 2; }));
		run(0.3F);
		EXPECT_EQ(claimed(task(colonist), ClaimKind::Inbound), 3U) << "the second take's three, on the walk to the site";
		EXPECT_EQ(claimed(task(colonist), ClaimKind::InFlight), 3U);
		ASSERT_TRUE(runUntil([&] { return !running(colonist, "take_drop_take_deliver"); }));
		EXPECT_EQ(world->getComponent<StructureBlueprint>(root.site)->remaining("Stick"), 7U);
	}

	TEST_F(ChainsTest, ATakeOfAnotherGoodLeavesTheGoodsClaimsToThePlan) {
		const EntityID	  colonist = createColonist();
		const Root		  root = buildRoot("Stick", 10, {8.0F, 0.0F});
		const ChainTarget berries = pileAt(colonist, {1.0F, 0.0F}, "Berry", 1, 1);
		const ChainTarget sticks = pileAt(colonist, {-1.0F, 0.0F}, "Stick", 2, 2);
		ASSERT_TRUE(startChainAt(
			colonist,
			"tool_then_deliver",
			0,
			berries,
			{.source = sticks,
			 .destination = entityTarget(root.site, {8.0F, 0.0F}),
			 .goal = {.rootGoalId = root.goal, .item = id("Stick"), .quantity = 3}}
		));
		ASSERT_TRUE(runUntil([&] { return finishedCount("pickup") == 1; }));
		EXPECT_FALSE(task(colonist).chain.goodsTaken) << "a berry is not the goal's goods";
		EXPECT_EQ(claimed(task(colonist), ClaimKind::Inbound), 3U) << "still the plan";
		ASSERT_TRUE(runUntil([&] { return finishedCount("pickup") == 2; }));
		run(0.3F);
		EXPECT_TRUE(task(colonist).chain.goodsTaken);
		EXPECT_EQ(claimed(task(colonist), ClaimKind::Inbound), 2U) << "the two sticks it lifted";
		EXPECT_EQ(claimed(task(colonist), ClaimKind::InFlight), 2U);
		ASSERT_TRUE(runUntil([&] { return !running(colonist, "tool_then_deliver"); }));
		EXPECT_EQ(world->getComponent<StructureBlueprint>(root.site)->remaining("Stick"), 8U);
		EXPECT_EQ(inventory(colonist).getQuantity("Berry"), 1U);
	}

	TEST_F(ChainsTest, ADepositInANestedChainAfterATakeClaimsWhatIsCarried) {
		const EntityID	  colonist = createColonist();
		const Root		  root = buildRoot("Stick", 10, {8.0F, 0.0F});
		const ChainTarget pile = pileAt(colonist, {1.0F, 0.0F}, "Stick", 2, 3);
		ASSERT_TRUE(startChainAt(
			colonist,
			"take_then_run_deliver",
			0,
			{},
			{.source = pile,
			 .destination = entityTarget(root.site, {8.0F, 0.0F}),
			 .goal = {.rootGoalId = root.goal, .item = id("Stick"), .quantity = 3}}
		));
		EXPECT_EQ(claimed(task(colonist), ClaimKind::InFlight), 0U) << "the nested deposit is not claimed at the start";
		ASSERT_TRUE(runUntil([&] { return finishedCount("pickup") == 1; }));
		run(0.3F);
		EXPECT_EQ(claimed(task(colonist), ClaimKind::Inbound), 2U) << "taken at the two carried";
		EXPECT_EQ(claimed(task(colonist), ClaimKind::InFlight), 2U);
		ASSERT_TRUE(runUntil([&] { return !running(colonist, "take_then_run_deliver"); }));
		EXPECT_EQ(world->getComponent<StructureBlueprint>(root.site)->remaining("Stick"), 8U);
	}

	TEST_F(ChainsTest, AZeroLiftReadsItsCargoFromTheGoalAndWhatItTookNotFromItsClaims) {
		const EntityID colonist = createColonist();
		const Root	   root = buildRoot("Stick", 10, {8.0F, 0.0F});
		// The world answers for a pile that has gone as gone.
		actionSystem->setTakeSourceCallback([](const std::string&, world::WorldPoint, ActionSystem::SourceTake, float) {
			return ActionSystem::SourceState::Gone;
		});
		// A source share below the plan: its claims would read one carried.
		const ChainTarget empty = pileAt(colonist, {1.0F, 0.0F}, "Stick", 0, 2);
		ASSERT_TRUE(startChainAt(
			colonist,
			"deliver",
			0,
			{},
			{.source = empty,
			 .destination = entityTarget(root.site, {8.0F, 0.0F}),
			 .goal = {.rootGoalId = root.goal, .item = id("Stick"), .quantity = 3}}
		));
		ASSERT_TRUE(runUntil([&] { return !running(colonist, "deliver"); }));
		EXPECT_LT(position(colonist).x, 2.0F) << "it carries nothing, so it ends at the source";
		EXPECT_TRUE(task(colonist).claims.empty());

		// A second take that lifts nothing still carries what the first took.
		const ChainTarget first = pileAt(colonist, {1.0F, 1.0F}, "Stick", 2, 2);
		const ChainTarget gone = pileAt(colonist, {-1.0F, 0.0F}, "Stick", 0, 2);
		ASSERT_TRUE(startChainAt(
			colonist,
			"take_twice_deliver",
			0,
			first,
			{.source = gone,
			 .destination = entityTarget(root.site, {8.0F, 0.0F}),
			 .goal = {.rootGoalId = root.goal, .item = id("Stick"), .quantity = 4}}
		));
		ASSERT_TRUE(runUntil([&] { return task(colonist).chain.active() && task(colonist).chain.frame().step >= 4; }));
		EXPECT_TRUE(running(colonist, "take_twice_deliver")) << "it goes on with the two it took";
		EXPECT_EQ(claimed(task(colonist), ClaimKind::Inbound), 2U);
		EXPECT_EQ(claimed(task(colonist), ClaimKind::InFlight), 2U);
		ASSERT_TRUE(runUntil([&] { return !running(colonist, "take_twice_deliver"); }));
		EXPECT_EQ(world->getComponent<StructureBlueprint>(root.site)->remaining("Stick"), 8U);
	}

	TEST_F(ChainsTest, GoodsClaimsCappedAtTheRootsNeedStaySoForTheRestOfTheChain) {
		const EntityID	  colonist = createColonist();
		const Root		  covered = buildRoot("Stick", 3, {8.0F, 0.0F});
		const ChainTarget pile = pileAt(colonist, {2.0F, 0.0F}, "Stick", 3, 3);
		ASSERT_TRUE(startChainAt(
			colonist,
			"deliver",
			0,
			{},
			{.source = pile,
			 .destination = entityTarget(covered.site, {8.0F, 0.0F}),
			 .goal = {.rootGoalId = covered.goal, .item = id("Stick"), .quantity = 3}}
		));
		world->getComponent<StructureBlueprint>(covered.site)->delivered = {{"Stick", 3}}; // its need met by others
		ASSERT_TRUE(runUntil([&] { return finishedCount("pickup") == 1; }));
		run(0.3F);
		ASSERT_TRUE(running(colonist, "deliver")) << "it walks on with the three it lifted";
		EXPECT_EQ(claimed(task(colonist), ClaimKind::Inbound), 0U) << "capped to nothing at the take, and not taken back";
		EXPECT_EQ(claimed(task(colonist), ClaimKind::InFlight), 0U);

		// A later take that lifts nothing keeps the cap an earlier take set.
		actionSystem->setTakeSourceCallback([](const std::string&, world::WorldPoint, ActionSystem::SourceTake, float) {
			return ActionSystem::SourceState::Gone;
		});
		const EntityID	  other = createColonist({0.0F, 4.0F});
		const Root		  needsOne = buildRoot("Stick", 1, {8.0F, 4.0F});
		const ChainTarget first = pileAt(other, {1.0F, 4.0F}, "Stick", 2, 2);
		const ChainTarget gone = pileAt(other, {-1.0F, 4.0F}, "Stick", 0, 2);
		ASSERT_TRUE(startChainAt(
			other,
			"take_twice_deliver",
			0,
			first,
			{.source = gone,
			 .destination = entityTarget(needsOne.site, {8.0F, 4.0F}),
			 .goal = {.rootGoalId = needsOne.goal, .item = id("Stick"), .quantity = 4}}
		));
		ASSERT_TRUE(runUntil([&] { return task(other).chain.active() && task(other).chain.frame().step >= 4; }));
		EXPECT_EQ(claimed(task(other), ClaimKind::Inbound), 1U) << "the root needs one";
		EXPECT_EQ(claimed(task(other), ClaimKind::InFlight), 1U);
	}

	TEST_F(ChainsTest, TakingOrReleasingControlClearsARefusalsWait) {
		const EntityID	  colonist = createColonist();
		const ChainTarget tree = remember(colonist, {0.0F, 0.0F}, "IronTree", assets::CapabilityType::Harvestable);
		ASSERT_TRUE(startChainAt(colonist, "take_target", 0, tree));
		world->update(kTick);
		ASSERT_TRUE(task(colonist).decideAtInterval);
		ai->enterControl(colonist);
		EXPECT_FALSE(task(colonist).decideAtInterval);
		task(colonist).decideAtInterval = true; // as a refusal while controlled would leave it
		ai->releaseControl(colonist);
		EXPECT_FALSE(task(colonist).decideAtInterval);
		const auto releasedAt = world->getComponent<DecisionTrace>(colonist)->evaluatedAt;
		world->update(kTick);
		EXPECT_NE(world->getComponent<DecisionTrace>(colonist)->evaluatedAt, releasedAt) << "a decision at once";
	}

	TEST_F(ChainsTest, AChainStartedAfterARefusalDecidesAtOnceWhenItEnds) {
		const EntityID	  colonist = createColonist();
		const ChainTarget tree = remember(colonist, {0.0F, 0.0F}, "IronTree", assets::CapabilityType::Harvestable);
		ASSERT_TRUE(startChainAt(colonist, "take_target", 0, tree));
		world->update(kTick);
		ASSERT_TRUE(task(colonist).decideAtInterval);
		addItem(inventory(colonist), "Berry", 1);
		ASSERT_TRUE(startChainAt(colonist, "snack_then_settle", 0, {}));
		EXPECT_FALSE(task(colonist).decideAtInterval);
		ASSERT_TRUE(runUntil([&] { return !running(colonist, "snack_then_settle"); }));
		const auto endedAt = world->getComponent<DecisionTrace>(colonist)->evaluatedAt;
		world->update(kTick);
		EXPECT_NE(world->getComponent<DecisionTrace>(colonist)->evaluatedAt, endedAt) << "a decision at once";
	}

	// --- The gathering's engine pieces, on work entries with `gathers` ---

	// A landed cut asks for a decision at once, and the further cut it takes carries the goods on under the same instance:
	// the cut claims them inbound and them with its expected yield in flight, and they are delivered with the second cut's.
	TEST_F(ChainGatheringTest, ALandedCutDecidesAtOnceAndTheNextCutCarriesItsGoodsOnUnderTheSameInstance) {
		const EntityID colonist = createTester();
		const Root	   site = gatheringSite("Stick", 5, {20.0F, 0.0F});
		remember(colonist, {2.0F, 0.0F}, "StickTree", assets::CapabilityType::Harvestable);
		remember(colonist, {4.0F, 0.0F}, "StickTree", assets::CapabilityType::Harvestable);
		world->update(kTick);
		ASSERT_TRUE(running(colonist, "cut_and_deliver"));
		ASSERT_NEAR(world::offset(kLanding, task(colonist).chain.source.position).x, 2.0F, kPlaceRoundingMeters);
		const uint64_t instance = task(colonist).instanceId;
		const uint64_t sequence = task(colonist).claimSeq;
		ASSERT_TRUE(runUntil([&] { return task(colonist).chain.goodsTaken; }));
		world->update(kTick);
		ASSERT_TRUE(running(colonist, "cut_and_deliver"));
		EXPECT_NEAR(world::offset(kLanding, task(colonist).chain.source.position).x, 4.0F, kPlaceRoundingMeters) << "no further cut at the update after the first landed";
		EXPECT_FALSE(task(colonist).chain.goodsTaken);
		EXPECT_EQ(task(colonist).instanceId, instance) << "the goods were not handed on under their instance";
		EXPECT_EQ(task(colonist).claimSeq, sequence) << "the goods were not handed on with their claim sequence";
		EXPECT_EQ(task(colonist).chain.goal.cargo, 3U);
		EXPECT_EQ(claimed(task(colonist), ClaimKind::Inbound), 3U) << "the cargo";
		EXPECT_EQ(claimed(task(colonist), ClaimKind::InFlight), 5U) << "the cargo and the second cut's expected two";
		EXPECT_EQ(ai->claimIndex().inFlight(site.goal, id("Stick"), {}), 5U);
		// The second cut lands three onto the three he carries: six held, the site needs five, so five are claimed.
		ASSERT_TRUE(runUntil([&] { return task(colonist).chain.goodsTaken; }));
		EXPECT_EQ(claimed(task(colonist), ClaimKind::Inbound), 5U) << "the landed cut claimed past the site's need";
		EXPECT_EQ(claimed(task(colonist), ClaimKind::InFlight), 5U);
		ASSERT_TRUE(runUntil([&] { return deliveredTo(site, "Stick") >= 5U; }));
		EXPECT_EQ(deliveredTo(site, "Stick"), 5U);
	}

	// After a landed cut a pile on the way in tops the trip up before a further cut nearer to him, and takes the goods on
	// with what it lifts.
	TEST_F(ChainGatheringTest, AfterALandedCutAPileOnTheWayTopsTheTripUpBeforeAFurtherCut) {
		const EntityID colonist = createTester();
		const Root	   site = gatheringSite("Stick", 6, {90.0F, 0.0F});
		remember(colonist, {2.0F, 0.0F}, "StickTree", assets::CapabilityType::Harvestable);
		ASSERT_TRUE(runUntil([&] { return running(colonist, "cut_and_deliver") && task(colonist).chain.goodsTaken; }));
		const uint64_t instance = task(colonist).instanceId;
		remember(colonist, {3.0F, 0.0F}, "StickTree", assets::CapabilityType::Harvestable);
		pileAt(colonist, {30.0F, 0.0F}, "Stick", 3, 3);
		world->update(kTick);
		const std::vector<EvaluatedOption> cuts = optionsOf(colonist, "gather_cut", site.goal);
		ASSERT_EQ(cuts.size(), 1U);
		EXPECT_EQ(cuts.front().gatheringRank, kGatheringRankDearerSource);
		ASSERT_TRUE(running(colonist, "haul_from_pile")) << "the nearer tree was cut before the pile";
		EXPECT_EQ(task(colonist).instanceId, instance);
		EXPECT_EQ(claimed(task(colonist), ClaimKind::SourceQuantity), 3U);
		EXPECT_EQ(claimed(task(colonist), ClaimKind::Inbound), 6U) << "the cut's three and the pile's three";
		EXPECT_EQ(claimed(task(colonist), ClaimKind::InFlight), 6U);
		EXPECT_EQ(ai->claimIndex().inFlight(site.goal, id("Stick"), {}), 6U);
	}

	// A kept delivery is chosen: a source learned on the way in no longer turns it back.
	TEST_F(ChainGatheringTest, AKeptGatheringDeliveryIsChosenAndNoFurtherCutTurnsItBack) {
		const EntityID colonist = createTester();
		gatheringSite("Stick", 6, {20.0F, 0.0F});
		remember(colonist, {2.0F, 0.0F}, "StickTree", assets::CapabilityType::Harvestable);
		ASSERT_TRUE(runUntil([&] { return running(colonist, "cut_and_deliver") && task(colonist).chain.goodsTaken; }));
		const uint64_t instance = task(colonist).instanceId;
		world->update(kTick);
		ASSERT_TRUE(task(colonist).deliveryChosen) << "the decision that kept the walk in did not choose it";
		remember(colonist, {3.0F, 0.0F}, "StickTree", assets::CapabilityType::Harvestable);
		decideAtOnce(colonist);
		world->update(kTick);
		EXPECT_TRUE(running(colonist, "cut_and_deliver"));
		EXPECT_TRUE(task(colonist).chain.goodsTaken) << "turned back for a further cut";
		EXPECT_EQ(task(colonist).instanceId, instance);
		EXPECT_EQ(claimed(task(colonist), ClaimKind::Inbound), 3U);
		EXPECT_EQ(claimed(task(colonist), ClaimKind::InFlight), 3U);
		EXPECT_EQ(indexedClaims(instance).size(), task(colonist).claims.size());
	}

	// A plant that gives over several cuts is cut until his trip is full, not once a walk.
	TEST_F(ChainGatheringTest, APlantWithSeveralCutsInItIsCutAgainBeforeHeWalksIn) {
		assets::AssetDefinition bush;
		bush.defName = "PoolBush";
		bush.capabilities.harvestable = assets::HarvestableCapability{
			.yieldDefName = "Stick", .durability = 10.0F, .destructive = false, .totalResourceMin = 3, .totalResourceMax = 5
		};
		assets::AssetRegistry::Get().registerTestDefinition(std::move(bush));
		const EntityID colonist = createTester();
		const Root	   site = gatheringSite("Stick", 3, {20.0F, 0.0F});
		remember(colonist, {2.0F, 0.0F}, "PoolBush", assets::CapabilityType::Harvestable);
		ASSERT_TRUE(runUntil([&] { return deliveredTo(site, "Stick") > 0U; }));
		EXPECT_EQ(deliveredTo(site, "Stick"), 3U) << "walked in with part of what the bush holds";
	}

	// A trip's first pickup asks what every later one does, add more or walk in, at once and not at the next periodic
	// decision, by when he may be home: one stick of the eight wanted, and seven more lie beyond it.
	TEST_F(ChainGatheringTest, AFirstPickupThatLeavesMoreToFetchDecidesAtOnce) {
		const EntityID colonist = createTester();
		gatheringSite("Stick", 8, {2.0F, 0.0F});
		pileAt(colonist, {0.0F, 0.0F}, "Stick", 1, 1);
		pileAt(colonist, {-10.0F, 0.0F}, "Stick", 7, 7);
		ASSERT_TRUE(runUntil([&] { return task(colonist).chain.goodsTaken; }));
		ASSERT_EQ(world::offset(kLanding, task(colonist).chain.source.position).x, 0.0F);
		const uint64_t instance = task(colonist).instanceId;
		world->update(kTick);
		EXPECT_NEAR(world::offset(kLanding, task(colonist).chain.source.position).x, -10.0F, kPlaceRoundingMeters) << "walked in with one stick of eight";
		EXPECT_EQ(task(colonist).instanceId, instance);
		EXPECT_EQ(claimed(task(colonist), ClaimKind::InFlight), 8U);
	}

	// With the need covered, or his hands full, there is nothing to ask.
	// Another colonist's delivery that falls through while he walks leaves more wanted than he claimed of the pile.
	TEST_F(ChainGatheringTest, MoreFromThePileHeStandsAtIsTakenBeforeHeWalksIn) {
		const EntityID colonist = createTester();
		const EntityID carrier = createTester({0.0F, 50.0F});
		const Root	   site = gatheringSite("Stick", 8, {10.0F, 0.0F});
		addItem(inventory(carrier), "Stick", 5);
		ASSERT_TRUE(startChainAt(
			carrier,
			"deliver_carried",
			0,
			{},
			{.destination = entityTarget(site.site, {10.0F, 0.0F}),
			 .goal = {.goalId = site.goal, .rootGoalId = site.goal, .item = id("Stick"), .quantity = 5, .carried = true}}
		));
		pileAt(colonist, {-4.0F, 0.0F}, "Stick", 20, 0);
		world->update(kTick);
		ASSERT_EQ(claimed(task(colonist), ClaimKind::SourceQuantity), 3U);
		world->destroyEntity(carrier);
		ASSERT_TRUE(runUntil([&] { return deliveredTo(site, "Stick") > 0; }));
		EXPECT_EQ(deliveredTo(site, "Stick"), 8U);
	}

	TEST_F(ChainGatheringTest, AFirstPickupThatCoversTheNeedOrFillsHisHandsAsksForNoDecision) {
		const auto asksAfter = [&](float row, uint32_t needed, uint32_t pile, float capacityKg) {
			gatheringSite("Pebble", needed, {20.0F, row});
			const EntityID colonist = createTester({0.0F, row});
			inventory(colonist).carryCapacityKg = capacityKg;
			pileAt(colonist, {1.0F, row}, "Pebble", pile, pile);
			EXPECT_TRUE(runUntil([&] { return task(colonist).chain.goodsTaken; }));
			return task(colonist).decisionAskedFor.has_value();
		};
		EXPECT_TRUE(asksAfter(0.0F, 4, 3, 35.0F)) << "one more is wanted";
		EXPECT_FALSE(asksAfter(200.0F, 3, 3, 35.0F));
		EXPECT_FALSE(asksAfter(400.0F, 4, 4, 2.0F)) << "he can carry no more";
	}

	// Of the known sources of one item for one root the dearer trip ranks last: the pile's costs 330 game seconds, leaned to
	// 264, the nearer tree's 360.
	TEST_F(ChainGatheringTest, TheDearerSourceOfTheSameRootAndItemRanksLast) {
		const EntityID colonist = createTester();
		const Root	   site = gatheringSite("Stick", 3, {10.0F, 0.0F});
		remember(colonist, {1.0F, 0.0F}, "StickTree", assets::CapabilityType::Harvestable);
		pileAt(colonist, {6.0F, 0.0F}, "Stick", 3, 3);
		world->update(kTick);
		const std::vector<EvaluatedOption> cuts = optionsOf(colonist, "gather_cut", site.goal);
		ASSERT_EQ(cuts.size(), 1U);
		EXPECT_EQ(cuts.front().gatheringRank, kGatheringRankDearerSource);
		EXPECT_TRUE(running(colonist, "haul_from_pile")) << "the nearer cut was taken before the pile";
	}

	// The time to take the goods counts beside the walk: how long the cut takes at his skill, and how long the pickup takes.
	TEST_F(ChainGatheringTest, TheWorkAtASourceCountsBesideTheWalk) {
		assets::AssetDefinition hardTree;
		hardTree.defName = "HardTree";
		hardTree.capabilities.harvestable = assets::HarvestableCapability{.yieldDefName = "Stick", .amountMin = 3, .amountMax = 3, .durability = 300.0F};
		assets::AssetRegistry::Get().registerTestDefinition(std::move(hardTree));
		const auto chooser = [&](float row, float skill, const std::string& tree, float treeAt, float pileX, float siteAt) {
			gatheringSite("Stick", 3, {siteAt, row});
			const EntityID colonist = createTester({0.0F, row});
			world->getComponent<MovementTarget>(colonist)->speed = 0.0F;
			Skills skills;
			skills.setLevel("Harvesting", skill);
			world->addComponent<Skills>(colonist, skills);
			remember(colonist, {treeAt, row}, tree, assets::CapabilityType::Harvestable);
			pileAt(colonist, {pileX, row}, "Stick", 3, 3);
			return colonist;
		};
		// The pile costs 1464; the hard tree 2400 to the unskilled and 1292 to the master.
		const EntityID unskilled = chooser(0.0F, 0.0F, "HardTree", 10.0F, -30.0F, 0.0F);
		const EntityID master = chooser(200.0F, 20.0F, "HardTree", 10.0F, -30.0F, 0.0F);
		// The tree costs 360; the pile 369.6, of which the pickup's 30 seconds are 24.
		const EntityID closeCall = chooser(400.0F, 0.0F, "StickTree", 1.0F, 12.2F, 10.0F);
		world->update(kTick);
		EXPECT_TRUE(running(unskilled, "haul_from_pile"));
		EXPECT_TRUE(running(master, "cut_and_deliver")) << "his skill counted for nothing";
		EXPECT_TRUE(running(closeCall, "cut_and_deliver")) << "the pickup was priced as if it took no time";
	}

	// A loose thing nobody has counted is one of its kind, not all he wants: a lone stone 20 m off is a trip for one of ten,
	// and the rock 10 m off that gives three costs less.
	TEST_F(ChainGatheringTest, ALoneStoneNobodyCountedIsPricedAsTheOneItIs) {
		const EntityID colonist = createTester();
		world->getComponent<MovementTarget>(colonist)->speed = 0.0F;
		const Root site = gatheringSite("Pebble", 10, {0.0F, 0.0F});
		remember(colonist, {10.0F, 0.0F}, "PebbleRock", assets::CapabilityType::Harvestable);
		remember(colonist, {-20.0F, 0.0F}, "Pebble", assets::CapabilityType::Carryable);
		world->update(kTick);
		EXPECT_TRUE(running(colonist, "cut_and_deliver")) << "walked to a single stone past the rock";
		const std::vector<EvaluatedOption> stones = optionsOf(colonist, "gather_pile", site.goal);
		ASSERT_EQ(stones.size(), 1U);
		EXPECT_EQ(stones.front().gatheringRank, kGatheringRankDearerSource);
	}

	// Nor does he claim more of it than that one, or the others would think all that is wanted on its way: a second colonist
	// goes for the next stone.
	TEST_F(ChainGatheringTest, ALoneStoneNobodyCountedIsClaimedAsTheOneItIs) {
		const Root					  site = gatheringSite("Pebble", 2, {0.0F, 0.0F});
		const std::array<EntityID, 2> colonists{createTester(), createTester({0.0F, 1.0F})};
		for (const EntityID colonist : colonists) {
			world->getComponent<MovementTarget>(colonist)->speed = 0.0F;
			remember(colonist, {3.0F, 0.0F}, "Pebble", assets::CapabilityType::Carryable);
			remember(colonist, {6.0F, 0.0F}, "Pebble", assets::CapabilityType::Carryable);
		}
		world->update(kTick);
		float walked = 0.0F;
		for (const EntityID colonist : colonists) {
			ASSERT_TRUE(running(colonist, "haul_from_pile"));
			EXPECT_EQ(claimed(task(colonist), ClaimKind::SourceQuantity), 1U);
			EXPECT_EQ(claimed(task(colonist), ClaimKind::InFlight), 1U);
			walked += world::offset(kLanding, task(colonist).chain.source.position).x;
		}
		EXPECT_NEAR(walked, 9.0F, 2.0F * kPlaceRoundingMeters) << "both went for one stone";
	}

	// A mark makes a tree worth a longer trip against a pile as it does against another tree: marking the far one takes him to
	// it, never to the pile he would have passed over for the near one. The player's priority for the work adds to that and
	// does not take its place.
	TEST_F(ChainGatheringTest, AMarkedTreeWinsOverAPileAsItDoesOverANearerTree) {
		auto&		   marks = world->registerSystem<MarkSystem>().registry();
		const EntityID colonist = createTester();
		world->getComponent<MovementTarget>(colonist)->speed = 0.0F;
		gatheringSite("Stick", 3, {0.0F, 0.0F});
		remember(colonist, {5.0F, 0.0F}, "StickTree", assets::CapabilityType::Harvestable);
		remember(colonist, {100.0F, 0.0F}, "StickTree", assets::CapabilityType::Harvestable);
		pileAt(colonist, {-60.0F, 0.0F}, "Stick", 3, 3);
		marks.mark({0}, id("StickTree"), fromLanding(100.0F, 0.0F), 0.0);
		ai->update(kTick);
		ASSERT_TRUE(running(colonist, "cut_and_deliver")) << "marking a tree sent him to a pile";
		EXPECT_NEAR(world::offset(kLanding, task(colonist).chain.source.position).x, 100.0F, kPlaceRoundingMeters);
		ASSERT_TRUE(isColonyMember(*world, colonist));
		setWorkPriority(*world, library.workRows, colonist, library.findWorkRow("gathering"), workPriorityAt(9));
		decideAtOnce(colonist);
		ai->update(kTick);
		ASSERT_TRUE(running(colonist, "cut_and_deliver")) << "the priority took the mark's place";
		EXPECT_NEAR(world::offset(kLanding, task(colonist).chain.source.position).x, 100.0F, kPlaceRoundingMeters);
	}

	// With goods in hand he weighs a marked rock against coming back for that rock, the source he would come back for, not
	// against the pile beside the site that he would pass over for it.
	TEST_F(ChainGatheringTest, AMarkedRockIsWeighedAgainstComingBackForItNotForAPile) {
		auto&		   marks = world->registerSystem<MarkSystem>().registry();
		const Root	   site = gatheringSite("Pebble", 6, {30.0F, 0.0F});
		const EntityID colonist = createTester();
		world->getComponent<MovementTarget>(colonist)->speed = 0.0F;
		addItem(inventory(colonist), "Pebble", 3);
		ASSERT_TRUE(startChainAt(
			colonist,
			"deliver_carried",
			0,
			{},
			{.destination = entityTarget(site.site, {30.0F, 0.0F}),
			 .goal = {.goalId = site.goal, .rootGoalId = site.goal, .item = id("Pebble"), .quantity = 3, .carried = true}}
		));
		remember(colonist, {-20.0F, 0.0F}, "PebbleRock", assets::CapabilityType::Harvestable);
		pileAt(colonist, {29.0F, 0.0F}, "Pebble", 4, 4);
		marks.mark({0}, id("PebbleRock"), fromLanding(-20.0F, 0.0F), 0.0);
		decideAtOnce(colonist);
		ai->update(kTick);
		const std::vector<EvaluatedOption> cuts = optionsOf(colonist, "gather_cut", site.goal);
		ASSERT_EQ(cuts.size(), 1U);
		EXPECT_EQ(cuts.front().gatheringRank, kGatheringRankTopUp);
	}

	// On his way to a pile he turns only for a cut that beats it by more than the walk of the in-progress margin, 10 m here.
	// The pile's trip costs 984, and 744 with the margin; a tree at 14 m costs 900, one at 10 m 660.
	TEST_F(ChainGatheringTest, HeTurnsFromThePileHeIsHeadingForOnlyWhenACutIsCheaperByMoreThanTheMargin) {
		const EntityID colonist = createTester();
		world->getComponent<MovementTarget>(colonist)->speed = 0.0F;
		gatheringSite("Stick", 3, {0.0F, 0.0F});
		pileAt(colonist, {20.0F, 0.0F}, "Stick", 3, 3);
		world->update(kTick);
		ASSERT_TRUE(running(colonist, "haul_from_pile"));
		remember(colonist, {-14.0F, 0.0F}, "StickTree", assets::CapabilityType::Harvestable);
		decideAtOnce(colonist);
		world->update(kTick);
		EXPECT_TRUE(running(colonist, "haul_from_pile")) << "turned back for a cut hardly cheaper";
		remember(colonist, {-10.0F, 0.0F}, "StickTree", assets::CapabilityType::Harvestable);
		decideAtOnce(colonist);
		world->update(kTick);
		EXPECT_TRUE(running(colonist, "cut_and_deliver")) << "walked on to a pile far dearer";
	}

	// A source farther from him than the work distance limit is none of his, however little else there is.
	TEST_F(ChainGatheringTest, ASourcePastTheWorkDistanceLimitIsNoSource) {
		const EntityID colonist = createTester();
		const Root	   site = gatheringSite("Stick", 3, {10.0F, 0.0F});
		remember(colonist, {kWorkDistanceLimitMeters + 10.0F, 0.0F}, "StickTree", assets::CapabilityType::Harvestable);
		pileAt(colonist, {-(kWorkDistanceLimitMeters + 10.0F), 0.0F}, "Stick", 3, 3);
		world->update(kTick);
		for (const char* work : {"gather_cut", "gather_pile"}) {
			for (const EvaluatedOption& option : optionsOf(colonist, work, site.goal)) {
				EXPECT_EQ(option.status, OptionStatus::NoSource) << work;
			}
		}
		pileAt(colonist, {-(kWorkDistanceLimitMeters - 10.0F), 0.0F}, "Stick", 3, 3);
		decideAtOnce(colonist);
		world->update(kTick);
		EXPECT_TRUE(running(colonist, "haul_from_pile")) << "a source just inside the limit";
	}

	// With goods in hand he adds a far-off source only when it costs no more than coming back for as much with his hands
	// free. A rock beside the site gives more than he has room for now, so he carries his goods in first; with no rock there,
	// the small pile is worth the walk while he is out.
	TEST_F(ChainGatheringTest, HeWalksHisGoodsInFirstWhenComingBackCostsLessThanADetour) {
		const auto gatherer = [&](float row, bool rockBesideTheSite) {
			const Root	   site = gatheringSite("Pebble", 20, {30.0F, row});
			const EntityID colonist = createTester({0.0F, row});
			world->getComponent<MovementTarget>(colonist)->speed = 0.0F;
			inventory(colonist).carryCapacityKg = 10.0F;
			addItem(inventory(colonist), "Pebble", 8);
			EXPECT_EQ(
				ecs::testing::startChainAt(
					*world, library, colonist, chainId("deliver_carried"), 0,
					{.destination = entityTarget(site.site, {30.0F, row}),
					 .goal = {.goalId = site.goal, .rootGoalId = site.goal, .item = id("Pebble"), .quantity = 8, .carried = true},
					 .tier = rungNamed("opportunistic_work"),
					 .entryKind = ChainEntryKind::Work,
					 .work = library.findWork("gather_in")}
				),
				ChainRun::Running
			);
			pileAt(colonist, {-20.0F, row}, "Pebble", 2, 2);
			if (rockBesideTheSite) {
				remember(colonist, {28.0F, row}, "PebbleRock", assets::CapabilityType::Harvestable);
			}
			decideAtOnce(colonist);
			return std::pair{colonist, site.goal};
		};
		const auto [homeward, homewardGoal] = gatherer(0.0F, true);
		const auto [detouring, detouringGoal] = gatherer(100.0F, false);
		world->update(kTick);

		const std::vector<EvaluatedOption> passedBy = optionsOf(homeward, "gather_pile", homewardGoal);
		ASSERT_EQ(passedBy.size(), 1U);
		EXPECT_EQ(passedBy.front().gatheringRank, kGatheringRankDearerSource);
		EXPECT_TRUE(running(homeward, "deliver_carried"));
		const std::vector<EvaluatedOption> added = optionsOf(detouring, "gather_pile", detouringGoal);
		ASSERT_EQ(added.size(), 1U);
		EXPECT_EQ(added.front().gatheringRank, kGatheringRankTopUp);
		EXPECT_TRUE(running(detouring, "haul_from_pile"));
	}

	// While he gathers, a further cut or pile is a leg of the trip only when its goods fit his carry; a cut whose every
	// source is too big says no room, and a pile that does not fit is no option. With room, the cheaper of them is the leg.
	TEST_F(ChainGatheringTest, WhileGatheringATopUpIsTakenOnlyWhenItsGoodsFit) {
		const Root site = gatheringSite("Pebble", 20, {30.0F, 0.0F});
		const auto gatherer = [&](glm::vec2 at, uint32_t carried) {
			const EntityID colonist = createTester(at);
			world->getComponent<MovementTarget>(colonist)->speed = 0.0F;
			inventory(colonist).carryCapacityKg = 10.0F;
			addItem(inventory(colonist), "Pebble", carried);
			EXPECT_TRUE(startChainAt(
				colonist,
				"deliver_carried",
				0,
				{},
				{.destination = entityTarget(site.site, {30.0F, 0.0F}),
				 .goal = {.goalId = site.goal, .rootGoalId = site.goal, .item = id("Pebble"), .quantity = carried, .carried = true}}
			));
			remember(colonist, at + glm::vec2{2.0F, 0.0F}, "PebbleRock", assets::CapabilityType::Harvestable);
			return colonist;
		};
		const EntityID full = gatherer({0.0F, 0.0F}, 8);
		pileAt(full, {3.0F, 0.0F}, "Pebble", 5, 5);
		const EntityID roomy = gatherer({0.0F, 10.0F}, 2);
		pileAt(roomy, {3.0F, 10.0F}, "Pebble", 5, 5);
		decideAtOnce(full);
		decideAtOnce(roomy);
		world->update(kTick);

		const std::vector<EvaluatedOption> fullCuts = optionsOf(full, "gather_cut", site.goal);
		ASSERT_EQ(fullCuts.size(), 1U);
		EXPECT_EQ(fullCuts.front().status, OptionStatus::NoRoom) << "a cut of three with room for two";
		EXPECT_FALSE(fullCuts.front().targetPosition.has_value());
		EXPECT_TRUE(optionsOf(full, "gather_pile", site.goal).empty()) << "a pile of five with room for two";

		const std::vector<EvaluatedOption> roomyCuts = optionsOf(roomy, "gather_cut", site.goal);
		const std::vector<EvaluatedOption> roomyPiles = optionsOf(roomy, "gather_pile", site.goal);
		const auto offered = [](const EvaluatedOption& option) {
			return option.status == OptionStatus::Available || option.status == OptionStatus::Selected;
		};
		ASSERT_EQ(roomyCuts.size(), 1U);
		ASSERT_EQ(roomyPiles.size(), 1U);
		EXPECT_TRUE(offered(roomyCuts.front()));
		EXPECT_EQ(roomyCuts.front().gatheringRank, kGatheringRankDearerSource);
		EXPECT_TRUE(offered(roomyPiles.front()));
		EXPECT_EQ(roomyPiles.front().gatheringRank, kGatheringRankTopUp);
	}

	// A cut too big for his room says no room at every decision, though it is asked again as with empty hands to weigh coming
	// back for it, and there only regrows.
	TEST_F(ChainGatheringTest, ACutTooBigForHisRoomKeepsSayingNoRoomWhileItsSourceRegrows) {
		const Root	   site = gatheringSite("Pebble", 20, {30.0F, 0.0F});
		const EntityID colonist = createTester();
		world->getComponent<MovementTarget>(colonist)->speed = 0.0F;
		inventory(colonist).carryCapacityKg = 10.0F;
		addItem(inventory(colonist), "Pebble", 8);
		ASSERT_TRUE(startChainAt(
			colonist,
			"deliver_carried",
			0,
			{},
			{.destination = entityTarget(site.site, {30.0F, 0.0F}),
			 .goal = {.goalId = site.goal, .rootGoalId = site.goal, .item = id("Pebble"), .quantity = 8, .carried = true}}
		));
		remember(colonist, {2.0F, 0.0F}, "PebbleRock", assets::CapabilityType::Harvestable);
		ai->setSourceRegrowthCallback([](uint32_t, world::WorldPoint, double) -> std::optional<double> { return 1.0e9; });
		pileAt(colonist, {3.0F, 0.0F}, "Pebble", 2, 2);
		for (int decision = 0; decision < 3; ++decision) {
			decideAtOnce(colonist);
			world->update(kTick);
			const std::vector<EvaluatedOption> cuts = optionsOf(colonist, "gather_cut", site.goal);
			ASSERT_EQ(cuts.size(), 1U) << "decision " << decision;
			EXPECT_EQ(cuts.front().status, OptionStatus::NoRoom) << "decision " << decision;
			ASSERT_EQ(optionsOf(colonist, "gather_pile", site.goal).size(), 1U) << "with no pile to top up from, coming back is never weighed";
		}
	}

	// A gathering's take with no room to carry what it lifts says so before any source is asked.
	TEST_F(ChainGatheringTest, AGatheringTakeWithNoRoomToCarryShowsNoRoomBeforeAnySource) {
		const EntityID colonist = createTester();
		inventory(colonist).carryCapacityKg = 0.0F;
		const Root site = gatheringSite("Pebble", 4, {10.0F, 0.0F});
		remember(colonist, {2.0F, 0.0F}, "PebbleRock", assets::CapabilityType::Harvestable);
		pileAt(colonist, {3.0F, 0.0F}, "Pebble", 5, 5);
		world->update(kTick);
		for (const char* work : {"gather_cut", "gather_pile"}) {
			const std::vector<EvaluatedOption> options = optionsOf(colonist, work, site.goal);
			ASSERT_EQ(options.size(), 1U) << work;
			EXPECT_EQ(options.front().status, OptionStatus::NoRoom) << work;
			EXPECT_FALSE(options.front().targetPosition.has_value()) << work << " named a source";
		}
	}

	// Work that brings goods is offered for a goal waiting on its materials; other work for it waits.
	TEST_F(ChainGatheringTest, GoodsAreBroughtToAGoalWaitingOnItsMaterialsAndNoOtherWorkIsOfferedForIt) {
		// The carrier decides first, so the fetch does not cover the waiting site's need before he is asked.
		const EntityID carrier = createTester({0.0F, -10.0F});
		addItem(inventory(carrier), "Stick", 2);
		const EntityID colonist = createTester();
		const Root	   waiting = gatheringSite("Stick", 4, {10.0F, 0.0F}, GoalStatus::Blocked, StructureBlueprint::BuildPhase::UnderConstruction);
		const Root	   ready = gatheringSite("Stick", 4, {10.0F, 10.0F}, GoalStatus::Available, StructureBlueprint::BuildPhase::UnderConstruction);
		pileAt(colonist, {3.0F, 0.0F}, "Stick", 8, 8);
		world->update(kTick);
		EXPECT_FALSE(optionsOf(colonist, "gather_pile", waiting.goal).empty()) << "no pile fetched for the waiting site";
		EXPECT_FALSE(optionsOf(carrier, "gather_in", waiting.goal).empty()) << "no carry-in to the waiting site";
		EXPECT_TRUE(optionsOf(colonist, "raise", waiting.goal).empty()) << "work bringing nothing offered for the waiting site";
		EXPECT_FALSE(optionsOf(colonist, "raise", ready.goal).empty()) << "the same work for an available site";
	}

	// Stocking work ranks by the storage container's priority for the item before its distance.
	TEST_F(ChainGatheringTest, StockingWorkGoesFirstToTheStorageContainerOfHigherPriority) {
		const StorageRoot near = storageRoot({4.0F, 0.0F}, 4, 0);
		const StorageRoot far = storageRoot({12.0F, 0.0F}, 4, 0);
		for (StorageRule& rule : world->getComponent<StorageConfiguration>(far.container)->rules) {
			rule.priority = StoragePriority::High;
		}
		const EntityID colonist = createTester();
		pileAt(colonist, {2.0F, 0.0F}, "Stick", 5, 5);
		world->update(kTick);
		ASSERT_TRUE(running(colonist, "haul_from_pile"));
		EXPECT_EQ(task(colonist).chain.goal.goalId, far.goal) << "went to the nearer storage container of lower priority";
		const auto stickBias = [&](uint64_t goal) {
			for (const EvaluatedOption& option : optionsOf(colonist, "stock_by_priority", goal)) {
				if (option.targetDefNameId == id("Stick")) {
					return option.storagePriorityBias;
				}
			}
			ADD_FAILURE() << "no option fetching sticks toward goal " << goal;
			return int16_t{0};
		};
		EXPECT_LT(stickBias(near.goal), stickBias(far.goal));
	}

	// Filling a storage container up to its minimum goes before stocking one of a higher level that has its own, however much
	// nearer that is, until what is on its way covers the minimum.
	TEST_F(ChainPullTest, AStorageContainerShortOfItsMinimumIsFilledBeforeANearerHigherOne) {
		const EntityID	  first = createTester();
		const EntityID	  second = createTester({0.0F, 1.0F});
		const StorageRoot near = ruledRoot(first, {4.0F, 0.0F}, "Pebble", 4, StoragePriority::High, 4);
		const StorageRoot far = ruledRoot(first, {40.0F, 0.0F}, "Pebble", 0, StoragePriority::Medium, 3);
		for (const glm::vec2 at : {glm::vec2{4.0F, 0.0F}, glm::vec2{40.0F, 0.0F}}) {
			remember(second, at, "StorageContainer", assets::CapabilityType::Storage);
		}
		pileAt(first, {2.0F, 0.0F}, "Pebble", 3, 3);
		pileAt(second, {2.0F, 1.0F}, "Pebble", 3, 3);
		world->update(kTick);
		ASSERT_TRUE(running(first, "haul_from_pile"));
		EXPECT_EQ(task(first).chain.goal.goalId, far.goal) << "stocked the nearer one, above its minimum, first";
		ASSERT_TRUE(running(second, "haul_from_pile"));
		EXPECT_EQ(task(second).chain.goal.goalId, near.goal) << "drawn to a storage container whose minimum is already on its way";
	}

	// The storage container reaches its minimum while he walks: he is not turned round for the nearer one of the same level.
	TEST_F(ChainPullTest, HeKeepsFillingAStorageContainerThatReachesItsMinimumOnTheWay) {
		const EntityID	  colonist = createTester();
		const StorageRoot near = ruledRoot(colonist, {4.0F, 0.0F}, "Pebble", 4, StoragePriority::Medium, 4);
		const StorageRoot far = ruledRoot(colonist, {40.0F, 0.0F}, "Pebble", 0, StoragePriority::Medium, 3);
		pileAt(colonist, {-6.0F, 0.0F}, "Pebble", 3, 3);
		world->update(kTick);
		ASSERT_TRUE(running(colonist, "haul_from_pile"));
		ASSERT_EQ(task(colonist).chain.goal.goalId, far.goal);
		const uint64_t instance = task(colonist).instanceId;
		addItem(*world->getComponent<Inventory>(far.container), "Pebble", 3);
		storageChanged(*world);
		decideAtOnce(colonist);
		world->update(kTick);
		EXPECT_EQ(task(colonist).instanceId, instance) << "turned round for goal " << task(colonist).chain.goal.goalId << ", the nearer being "
													   << near.goal;
		ASSERT_TRUE(runUntil([&] { return world->getComponent<Inventory>(far.container)->getQuantity("Pebble") >= 6U; }, 60.0F));
	}

	// The player's limit, set while he is on the way: with nothing picked up yet the haul ends where he is; with the goods in
	// hand he goes on. His own promise filling the last of the room ends nothing.
	TEST_F(ChainPullTest, AHaulEndsOnTheWayToItsPileOnceTheContainerIsAtItsLimit) {
		const EntityID	  colonist = createTester();
		const StorageRoot box = ruledRoot(colonist, {25.0F, 0.0F}, "Pebble", 6, StoragePriority::Medium, 0, 9);
		EntityID		  pile = kInvalidEntity;
		pileAt(colonist, {-20.0F, 0.0F}, "Pebble", 3, 3, &pile);
		const auto limit = [&](uint32_t maximum) {
			world->getComponent<StorageConfiguration>(box.container)->rules[0].maxAmount = maximum;
			storageChanged(*world);
		};
		world->update(kTick);
		ASSERT_TRUE(running(colonist, "haul_from_pile"));
		ASSERT_EQ(claimed(task(colonist), ClaimKind::InFlight), 3U) << "all the room there is";
		const uint64_t instance = task(colonist).instanceId;
		run(2.0F);
		ASSERT_EQ(task(colonist).instanceId, instance) << "his own promise counted against the room";
		limit(1);
		world->update(kTick);
		EXPECT_FALSE(running(colonist, "haul_from_pile")) << "walked on for a container at its limit";
		run(20.0F);
		EXPECT_EQ(world->getComponent<ResourceStack>(pile)->quantity, 3U);
		EXPECT_EQ(ai->claimIndex().inFlight(box.goal, id("Pebble"), {}), 0U);

		limit(9);
		ASSERT_TRUE(runUntil([&] { return running(colonist, "haul_from_pile") && task(colonist).chain.goodsTaken; }));
		limit(1);
		run(2.0F);
		EXPECT_TRUE(running(colonist, "haul_from_pile")) << "goods in hand are carried on";
	}

	// A need that interrupts a gathering keeps its goods as a chain's suspended record, under the gathering's instance,
	// holding them inbound and in flight; the next cut takes the record on, its claims moving with it and counted once.
	TEST_F(ChainGatheringTest, AGatheringsGoodsKeptAcrossANeedAreTakenOnByTheNextCutUnderTheirInstance) {
		const EntityID colonist = createTester();
		const Root	   site = gatheringSite("Stick", 6, {20.0F, 0.0F});
		remember(colonist, {2.0F, 0.0F}, "StickTree", assets::CapabilityType::Harvestable);
		ASSERT_TRUE(runUntil([&] { return running(colonist, "cut_and_deliver") && task(colonist).chain.goodsTaken; }));
		const uint64_t instance = task(colonist).instanceId;
		world->update(kTick);
		ASSERT_TRUE(running(colonist, "cut_and_deliver"));

		remember(colonist, {0.0F, 6.0F}, "Pond", assets::CapabilityType::Drinkable);
		setNeed(colonist, "recreation", 5.0F);
		world->update(kTick);
		ASSERT_TRUE(running(colonist, "unwind"));
		ASSERT_EQ(task(colonist).load.size(), 1U) << "the goods were not kept across the need";
		const SuspendedWork& record = task(colonist).load[0];
		EXPECT_EQ(record.instanceId, instance);
		EXPECT_EQ(record.rootGoalId, site.goal);
		EXPECT_EQ(record.itemDefNameId, id("Stick"));
		uint32_t recordInbound = 0;
		uint32_t recordInFlight = 0;
		for (const Claim& claim : record.claims) {
			recordInbound += claim.kind() == ClaimKind::Inbound ? claim.quantity() : 0U;
			recordInFlight += claim.kind() == ClaimKind::InFlight ? claim.quantity() : 0U;
		}
		EXPECT_EQ(recordInbound, 3U);
		EXPECT_EQ(recordInFlight, 3U);
		EXPECT_EQ(ai->claimIndex().inFlight(site.goal, id("Stick"), {}), 3U) << "the record's goods are on their way";

		remember(colonist, {3.0F, 0.0F}, "StickTree", assets::CapabilityType::Harvestable);
		setNeed(colonist, "recreation", 100.0F);
		ASSERT_TRUE(runUntil([&] { return running(colonist, "cut_and_deliver"); }));
		EXPECT_EQ(task(colonist).instanceId, instance) << "the next cut did not take the record on";
		EXPECT_TRUE(task(colonist).load.empty());
		EXPECT_EQ(claimed(task(colonist), ClaimKind::Inbound), 3U);
		EXPECT_EQ(claimed(task(colonist), ClaimKind::InFlight), 6U) << "the record's three and the cut's expected three";
		world->update(kTick);
		EXPECT_EQ(ai->claimIndex().inFlight(site.goal, id("Stick"), {}), 6U) << "the goods counted twice, or not at all";
	}

	// A fresh gathering cut claims the goods he already holds toward the root as its cargo, so no one is sent for them.
	TEST_F(ChainGatheringTest, AFreshGatheringCutClaimsTheGoodsHeHoldsTowardItsRoot) {
		const EntityID colonist = createTester();
		const Root	   site = gatheringSite("Stick", 10, {30.0F, 0.0F});
		addItem(inventory(colonist), "Stick", 4);
		// By him: a step off his way in, walking straight there with what he holds would win.
		remember(colonist, {0.0F, 0.0F}, "StickTree", assets::CapabilityType::Harvestable);
		world->update(kTick);
		ASSERT_TRUE(running(colonist, "cut_and_deliver"));
		EXPECT_EQ(task(colonist).chain.goal.cargo, 4U);
		EXPECT_EQ(claimed(task(colonist), ClaimKind::Inbound), 4U) << "the sticks he holds";
		EXPECT_EQ(claimed(task(colonist), ClaimKind::InFlight), 7U) << "the sticks he holds and the cut's three";
		EXPECT_EQ(ai->claimIndex().inFlight(site.goal, id("Stick"), {}), 7U);
	}

	// A leg handed a gathering's cargo that does not run (its start fails, or it finishes as it starts) leaves no claim of
	// that cargo's instance, and the goods stay carried for the next decision's carry-in.
	TEST_F(ChainGatheringTest, AHandedLegThatDoesNotRunLeavesNoClaimOfItsInstance) {
		const EntityID colonist = createTester();
		const Root	   site = gatheringSite("Stick", 6, {20.0F, 0.0F});
		remember(colonist, {2.0F, 0.0F}, "StickTree", assets::CapabilityType::Harvestable);
		ASSERT_TRUE(runUntil([&] { return running(colonist, "cut_and_deliver") && task(colonist).chain.goodsTaken; }));
		const uint64_t instance = task(colonist).instanceId;
		world->update(kTick);
		ASSERT_FALSE(indexedClaims(instance).empty());

		const auto handOn = [&](const std::string& chain, const ChainTarget& destination) {
			const std::optional<SuspendedWork> cargo = handOverCargo(task(colonist), site.goal, id("Stick"));
			EXPECT_TRUE(cargo.has_value());
			// The decision clears the task it switches from before it starts the next leg.
			task(colonist).clear();
			return ecs::testing::startChainAt(
				*world, library, colonist, chainId(chain), 0,
				{.destination = destination,
				 .goal = {.goalId = site.goal, .rootGoalId = site.goal, .item = id("Stick"), .quantity = 3, .carried = true},
				 .tier = rungNamed("player_order"),
				 .handed = cargo ? &*cargo : nullptr}
			);
		};
		EXPECT_EQ(handOn("deliver_carried", {}), ChainRun::Failed) << "a carry-in with no destination started";
		EXPECT_TRUE(indexedClaims(instance).empty()) << "a failed start left the handed cargo's claims";
		EXPECT_EQ(ecs::availableQuantity(inventory(colonist), "Stick"), 3U) << "the goods were not kept";
		// The next decision carries them in, under a new instance, and they are counted once.
		world->update(kTick);
		EXPECT_TRUE(indexedClaims(instance).empty());
		EXPECT_NE(task(colonist).instanceId, instance);
		EXPECT_EQ(ai->claimIndex().inFlight(site.goal, id("Stick"), {}), 3U);
	}

	// A leg that finishes as it starts, handed a gathering's cargo, leaves no claim of that cargo's instance either.
	TEST_F(ChainGatheringTest, AHandedLegThatFinishesAtOnceLeavesNoClaimOfItsInstance) {
		const EntityID colonist = createTester();
		const Root	   site = gatheringSite("Stick", 6, {20.0F, 0.0F});
		remember(colonist, {2.0F, 0.0F}, "StickTree", assets::CapabilityType::Harvestable);
		ASSERT_TRUE(runUntil([&] { return running(colonist, "cut_and_deliver") && task(colonist).chain.goodsTaken; }));
		const uint64_t instance = task(colonist).instanceId;
		world->update(kTick);
		ASSERT_FALSE(indexedClaims(instance).empty());
		const std::optional<SuspendedWork> cargo = handOverCargo(task(colonist), site.goal, id("Stick"));
		ASSERT_TRUE(cargo.has_value());
		task(colonist).clear();
		EXPECT_EQ(
			ecs::testing::startChainAt(
				*world, library, colonist, chainId("stand_at_destination"), 0,
				{.destination = placeTarget(position(colonist)), .tier = rungNamed("player_order"), .handed = &*cargo}
			),
			ChainRun::Finished
		);
		EXPECT_TRUE(indexedClaims(instance).empty()) << "a leg that finished at once left the handed cargo's claims";
		world->update(kTick);
		EXPECT_TRUE(indexedClaims(instance).empty());
		EXPECT_EQ(ai->claimIndex().inFlight(site.goal, id("Stick"), {}), 3U) << "the goods he keeps counted once, by their carry-in";
	}

	// A gathering cut for a storage container is taken only where the container's room takes the smaller of what its rules
	// still ask and the cut's most: three free of a minimum asking eight is too little for a bush of five.
	TEST_F(ChainGatheringTest, AStockingCutNeedsRoomForWhatTheRulesStillAskOrTheCut) {
		const StorageRoot root = storageRoot({20.0F, 0.0F}, 1, 17);
		world->getComponent<StorageConfiguration>(root.container)->rules[0].minAmount = 25;
		const EntityID colonist = createTester();
		remember(colonist, {2.0F, 0.0F}, "StickBush", assets::CapabilityType::Harvestable);
		world->update(kTick);
		const std::vector<EvaluatedOption> cuts = optionsOf(colonist, "stock_cut", root.goal);
		ASSERT_EQ(cuts.size(), 1U);
		EXPECT_EQ(cuts.front().status, OptionStatus::NoRoom) << "cut five into three free";
		EXPECT_FALSE(running(colonist, "cut_and_deliver"));
	}

	// A gathering cut expects no more of its yield than he can carry.
	TEST_F(ChainGatheringTest, AGatheringCutExpectsNoMoreThanHeCanCarry) {
		const EntityID colonist = createTester();
		inventory(colonist).carryCapacityKg = 2.0F;
		gatheringSite("Pebble", 10, {30.0F, 0.0F});
		remember(colonist, {2.0F, 0.0F}, "PebbleRock", assets::CapabilityType::Harvestable);
		world->update(kTick);
		ASSERT_TRUE(running(colonist, "cut_and_deliver"));
		EXPECT_EQ(task(colonist).chain.goal.expectedYield, 2U) << "a rock of three, two carried";
		EXPECT_EQ(claimed(task(colonist), ClaimKind::InFlight), 2U);
	}

	// A craft's waiting texts belong to a craft, and a craft to a craft goal.
	TEST_F(ChainsTest, TheLoadRefusesACraftsTextsOnOtherWorkAndACraftForAnotherGoal) {
		entries->write("work/test_crafting.xml", R"xml(<colonyWork>
  <row id="crafting" label="Crafting"/>
  <work id="craft_here" goal="craft" category="crafting" rung="committed_work" awaiting="Waiting" unexplored="Unseen"><chain id="test/craft"/></work>
  <work id="cut_waiting" goal="harvest" category="crafting" rung="committed_work" awaiting="Waiting"><source query="yields_here"/><chain id="test/cut_and_deliver"/></work>
  <work id="craft_for_haul" goal="haul" category="crafting" rung="committed_work"><chain id="test/craft"/></work>
  <query id="yields_here"><from yields="goal"/><weigh fact="distance" by="-1"/></query>
</colonyWork>)xml");
		const assets::EntryLoad loaded = entries->load();
		ASSERT_TRUE(loaded.errors.empty()) << ::testing::PrintToString(loaded.errors);
		const ActionEntriesLoad actions = resolveActionEntries(loaded.library);
		const ChainEntriesLoad	chains = resolveChainEntries(loaded.library, actions.actions, &thoughts->types);
		const std::string		all = ::testing::PrintToString(chains.errors);
		EXPECT_NE(all.find("<work id=\\\"cut_waiting\\\"> gives awaiting or unexplored"), std::string::npos) << all;
		EXPECT_NE(all.find("<work id=\\\"craft_for_haul\\\"> crafts"), std::string::npos) << all;
		EXPECT_EQ(all.find("craft_here"), std::string::npos) << "a craft for a craft goal may wait: " << all;
	}

	// A withdraw toward a storage container is no leg of a gathering, whatever its entry says: while he gathers for the root it
	// does not rank as a pile does.
	TEST_F(ChainGatheringTest, AWithdrawFromAStorageContainerIsNoLegOfAGathering) {
		const StorageRoot destination = storageRoot({30.0F, 0.0F}, 4, 0);
		storageRoot({4.0F, 0.0F}, 4, 8);
		const EntityID colonist = createTester();
		world->getComponent<MovementTarget>(colonist)->speed = 0.0F;
		addItem(inventory(colonist), "Stick", 2);
		ASSERT_TRUE(startChainAt(
			colonist,
			"deliver_carried",
			0,
			{},
			{.destination = entityTarget(destination.container, {30.0F, 0.0F}),
			 .goal = {.goalId = destination.goal, .rootGoalId = destination.goal, .item = id("Stick"), .quantity = 2, .carried = true}}
		));
		pileAt(colonist, {3.0F, 0.0F}, "Stick", 2, 2);
		remember(colonist, {4.0F, 0.0F}, "StorageContainer", assets::CapabilityType::Storage);
		decideAtOnce(colonist);
		world->update(kTick);
		const auto stickRank = [&](const std::string& work) -> std::optional<int8_t> {
			for (const EvaluatedOption& option : optionsOf(colonist, work, destination.goal)) {
				if (option.status == OptionStatus::Available || option.status == OptionStatus::Selected) {
					return option.gatheringRank;
				}
			}
			return std::nullopt;
		};
		ASSERT_EQ(stickRank("stock_by_priority"), kGatheringRankTopUp) << "the pile, while he gathers";
		ASSERT_TRUE(stickRank("pull_with_gathers").has_value()) << "no withdraw was offered";
		EXPECT_EQ(*stickRank("pull_with_gathers"), 0) << "a withdraw ranked as a leg";
	}

	// A two-hand armful a carry-in chain still wants is held against work on its rung that would drop it. Its root is a
	// storage container's goal of a type no hand-written carry-in serves, so the chain's carry-in is the only one wanting it.
	TEST_F(ChainWorkTest, ATwoHandArmfulACarryInChainStillWantsIsNotDroppedForWorkOnItsRung) {
		const EntityID colonist = createTester();
		world->getComponent<MovementTarget>(colonist)->speed = 0.0F;
		inventory(colonist).leftHand = ItemStack{"Log", 3};
		inventory(colonist).rightHand = ItemStack{"Log", 3};
		// He is on the chain's carry-in to a build site, which the builders' carry-in of the same goods would tie and rank
		// ahead of at selection.
		const Root logs = buildRoot("Log", 6, {40.0F, 0.0F});
		ASSERT_EQ(
			ecs::testing::startChainAt(
				*world, library, colonist, chainId("deliver_carried"), 0,
				{.destination = entityTarget(logs.site, {40.0F, 0.0F}),
				 .goal = {.goalId = logs.goal, .rootGoalId = logs.goal, .item = id("Log"), .quantity = 6, .carried = true},
				 .tier = rungNamed("committed_work"),
				 .entryKind = ChainEntryKind::Work,
				 .work = library.findWork("carry_sticks_in")}
			),
			ChainRun::Running
		);
		ASSERT_TRUE(running(colonist, "deliver_carried"));
		gatheringSite("Stick", 2, {2.0F, 0.0F});
		remember(colonist, {1.0F, 0.0F}, "StickBush", assets::CapabilityType::Harvestable);
		requestDecision(task(colonist));
		world->update(kTick);
		const auto* selected = world->getComponent<DecisionTrace>(colonist)->getSelected();
		ASSERT_NE(selected, nullptr);
		ASSERT_TRUE(ai->cutsYield(*selected, id("Stick"))) << "the nearer cut was not what he would have switched to";
		EXPECT_TRUE(running(colonist, "deliver_carried"));
		EXPECT_TRUE(inventory(colonist).isHolding("Log")) << "dropped the armful its carry-in still wants";
	}

	// --- Legs that are none, hand-overs that do not run, and takes that lift nothing ---

	// Toward a build site a source query reading storage containers beside piles makes no leg of a gathering, whatever its
	// entry says: a pile it picks ranks as no leg, and its take is an ordinary one, its claims capped at the need the root has where it lands.
	TEST_F(ChainEitherSourceTest, AQueryReadingStorageContainersBesidePilesMakesNoLeg) {
		const EntityID colonist = createTester();
		const Root	   site = gatheringSite("Stick", 4, {60.0F, 0.0F});
		pileAt(colonist, {3.0F, 0.0F}, "Stick", 4, 4);
		world->update(kTick);
		ASSERT_TRUE(running(colonist, "haul_either"));
		const std::optional<EvaluatedOption> fetch = offeredOf(colonist, "fetch_either", site.goal);
		ASSERT_TRUE(fetch.has_value());
		EXPECT_EQ(fetch->gatheringRank, 0);
		EXPECT_EQ(claimed(task(colonist), ClaimKind::Inbound), 4U);
		// Another colonist delivers two before he lifts the pile.
		world->getComponent<StructureBlueprint>(site.site)->delivered = {{"Stick", 2}};
		ASSERT_TRUE(runUntil([&] { return task(colonist).chain.goodsTaken; }));
		EXPECT_EQ(claimed(task(colonist), ClaimKind::Inbound), 2U) << "claimed past the site's need, as a gathering's pickup does";
		EXPECT_EQ(claimed(task(colonist), ClaimKind::InFlight), 2U);
	}

	// A gathering's leg a decision hands the cargo to that finishes as it starts leaves no claim of the cargo's instance in
	// the index, and he keeps the goods.
	TEST_F(ChainHandOverTest, AHandedLegADecisionStartsThatFinishesAtOnceLeavesNoClaimOfItsInstance) {
		const StorageRoot root = storageRoot({0.0F, 0.0F}, 4, 0);
		// Two cuts' worth: coming back for the second would bring no more than going on for it now.
		world->getComponent<StorageConfiguration>(root.container)->rules[0].minAmount = 6;
		world->getComponent<StorageConfiguration>(root.container)->rules[0].maxAmount = 6;
		const EntityID colonist = createTester();
		world->getComponent<MovementTarget>(colonist)->speed = 0.0F;
		remember(colonist, {0.0F, 0.0F}, "StickTree", assets::CapabilityType::Harvestable);
		ASSERT_TRUE(runUntil([&] { return running(colonist, "cut_and_deliver") && task(colonist).chain.goodsTaken; }));
		remember(colonist, {20.0F, 0.0F}, "StickTree", assets::CapabilityType::Harvestable);
		world->update(kTick);
		ASSERT_TRUE(running(colonist, "cut_and_deliver"));
		ASSERT_FALSE(task(colonist).chain.goodsTaken) << "no further cut was handed the goods";
		ASSERT_EQ(task(colonist).chain.goal.cargo, 3U);
		const uint64_t instance = task(colonist).instanceId;
		ASSERT_FALSE(indexedClaims(instance).empty());

		// The further cut's tree is gone: the next decision hands the goods to the carry-in, which finishes where he stands.
		memory(colonist).forgetWorldEntity(fromLanding(20.0F, 0.0F), id("StickTree"));
		decideAtOnce(colonist);
		world->update(kTick);
		const EvaluatedOption* selected = world->getComponent<DecisionTrace>(colonist)->getSelected();
		ASSERT_NE(selected, nullptr);
		EXPECT_EQ(selected->chain, library.work[workIndex("arrive_in")].chain.handle) << "the decision started another option";
		EXPECT_FALSE(task(colonist).isActive()) << "the carry-in did not finish as it started";
		EXPECT_TRUE(indexedClaims(instance).empty()) << "the handed cargo's claims stayed in the index";
		EXPECT_EQ(ecs::availableQuantity(inventory(colonist), "Stick"), 3U) << "the goods were not kept";
	}

	// A handed start that fails before it touches the task (the creature lacks what a chain runs on) retires the handed
	// cargo's claims too, and he keeps the goods.
	TEST_F(ChainGatheringTest, AHandedStartThatFailsBeforeItTouchesTheTaskRetiresTheCargo) {
		const EntityID colonist = createTester();
		const Root	   site = gatheringSite("Stick", 6, {20.0F, 0.0F});
		remember(colonist, {2.0F, 0.0F}, "StickTree", assets::CapabilityType::Harvestable);
		ASSERT_TRUE(runUntil([&] { return running(colonist, "cut_and_deliver") && task(colonist).chain.goodsTaken; }));
		const uint64_t instance = task(colonist).instanceId;
		world->update(kTick);
		ASSERT_FALSE(indexedClaims(instance).empty());
		const std::optional<SuspendedWork> cargo = handOverCargo(task(colonist), site.goal, id("Stick"));
		ASSERT_TRUE(cargo.has_value());
		task(colonist).clear();
		world->removeComponent<Action>(colonist);
		EXPECT_EQ(
			ecs::testing::startChainAt(
				*world, library, colonist, chainId("deliver_carried"), 0,
				{.destination = entityTarget(site.site, {20.0F, 0.0F}),
				 .goal = {.goalId = site.goal, .rootGoalId = site.goal, .item = id("Stick"), .quantity = 3, .carried = true},
				 .tier = rungNamed("player_order"),
				 .handed = &*cargo}
			),
			ChainRun::Failed
		);
		EXPECT_TRUE(indexedClaims(instance).empty()) << "a start failing before the task left the handed cargo's claims";
		EXPECT_EQ(ecs::availableQuantity(inventory(colonist), "Stick"), 3U);
		world->addComponent<Action>(colonist, Action{});
	}

	// A gathering's pickup that lifts nothing, his carry filled while he picks it up, carries its cargo in: while he has no
	// room for it no decision offers the pile again, so the take is not repeated before the delivery.
	TEST_F(ChainGatheringTest, APickupThatLiftsNothingIsNotRepeatedAndItsCargoIsCarriedIn) {
		const EntityID colonist = createTester();
		inventory(colonist).carryCapacityKg = 6.0F;
		const Root site = gatheringSite("Pebble", 10, {90.0F, 0.0F});
		remember(colonist, {2.0F, 0.0F}, "PebbleRock", assets::CapabilityType::Harvestable);
		ASSERT_TRUE(runUntil([&] { return running(colonist, "cut_and_deliver") && task(colonist).chain.goodsTaken; }));
		const uint64_t instance = task(colonist).instanceId;
		memory(colonist).forgetWorldEntity(fromLanding(2.0F, 0.0F), id("PebbleRock"));
		pileAt(colonist, {6.0F, 0.0F}, "Pebble", 3, 3);
		world->update(kTick);
		ASSERT_TRUE(running(colonist, "haul_from_pile")) << "the pile did not top the trip up";
		ASSERT_EQ(task(colonist).instanceId, instance);
		const std::size_t pickups = startedCount("pickup");
		ASSERT_TRUE(runUntil([&] { return startedCount("pickup") > pickups; }));
		// His load is all he can carry by the time he lifts.
		inventory(colonist).carryCapacityKg = 3.0F;
		ASSERT_TRUE(runUntil([&] { return deliveredTo(site, "Pebble") >= 3U; }, 120.0F));
		EXPECT_EQ(startedCount("pickup"), pickups + 1) << "the take that lifted nothing was repeated";
		EXPECT_EQ(deliveredTo(site, "Pebble"), 3U);
	}

	// While he gathers, a pile too big for the room he has left is passed over for the next that fits: carrying six of a
	// site's ten with room for three, he tops his trip up from a farther pile of two, not a nearer pile of five.
	TEST_F(ChainGatheringTest, WhileGatheringAPileTooBigIsPassedOverForTheNextThatFits) {
		const Root	   site = gatheringSite("Pebble", 10, {30.0F, 0.0F});
		const EntityID colonist = createTester();
		world->getComponent<MovementTarget>(colonist)->speed = 0.0F;
		inventory(colonist).carryCapacityKg = 9.0F;
		addItem(inventory(colonist), "Pebble", 6);
		// The gathering's own carry-in, so its goods are a gathering's cargo a pile leg carries on.
		ASSERT_EQ(
			ecs::testing::startChainAt(
				*world, library, colonist, chainId("deliver_carried"), 0,
				{.destination = entityTarget(site.site, {30.0F, 0.0F}),
				 .goal = {.goalId = site.goal, .rootGoalId = site.goal, .item = id("Pebble"), .quantity = 6, .carried = true},
				 .tier = rungNamed("committed_work"),
				 .entryKind = ChainEntryKind::Work,
				 .work = {static_cast<uint32_t>(workIndex("gather_in"))}}
			),
			ChainRun::Running
		);
		pileAt(colonist, {3.0F, 0.0F}, "Pebble", 5, 5);
		pileAt(colonist, {6.0F, 0.0F}, "Pebble", 2, 2);
		decideAtOnce(colonist);
		world->update(kTick);
		const std::optional<EvaluatedOption> pile = offeredOf(colonist, "gather_pile", site.goal);
		ASSERT_TRUE(pile.has_value()) << "no pile topped the trip up";
		EXPECT_EQ(pile->gatheringRank, kGatheringRankTopUp);
		ASSERT_TRUE(pile->targetPosition.has_value());
		EXPECT_NEAR(world::offset(kLanding, *pile->targetPosition).x, 6.0F, kPlaceRoundingMeters) << "took the nearer pile of five, too big for his room";
	}

	// The pile that fits is weighed by its own trip, not by that of the pile it was taken in place of: the pile of five 3 m on
	// would beat the rock 8 m on, the pile of two 10 m behind him does not.
	TEST_F(ChainGatheringTest, APileTakenInPlaceOfOneTooBigIsWeighedByItsOwnTrip) {
		const Root	   site = gatheringSite("Pebble", 10, {30.0F, 0.0F});
		const EntityID colonist = createTester();
		world->getComponent<MovementTarget>(colonist)->speed = 0.0F;
		inventory(colonist).carryCapacityKg = 9.0F;
		addItem(inventory(colonist), "Pebble", 6);
		ASSERT_TRUE(startChainAt(
			colonist,
			"deliver_carried",
			0,
			{},
			{.destination = entityTarget(site.site, {30.0F, 0.0F}),
			 .goal = {.goalId = site.goal, .rootGoalId = site.goal, .item = id("Pebble"), .quantity = 6, .carried = true}}
		));
		pileAt(colonist, {3.0F, 0.0F}, "Pebble", 5, 5);
		pileAt(colonist, {-10.0F, 0.0F}, "Pebble", 2, 2);
		remember(colonist, {8.0F, 0.0F}, "PebbleRock", assets::CapabilityType::Harvestable);
		decideAtOnce(colonist);
		world->update(kTick);
		const std::optional<EvaluatedOption> pile = offeredOf(colonist, "gather_pile", site.goal);
		ASSERT_TRUE(pile.has_value());
		ASSERT_TRUE(pile->targetPosition.has_value());
		ASSERT_NEAR(world::offset(kLanding, *pile->targetPosition).x, -10.0F, kPlaceRoundingMeters) << "the pile of five is too big for his room";
		EXPECT_EQ(pile->gatheringRank, kGatheringRankDearerSource) << "weighed as the pile of five";
		const std::optional<EvaluatedOption> cut = offeredOf(colonist, "gather_cut", site.goal);
		ASSERT_TRUE(cut.has_value());
		EXPECT_EQ(cut->gatheringRank, kGatheringRankTopUp);
	}

	// A gathering's pickup or cut with no room to carry shows no room only when he knows a pile of the item, or a thing he
	// could cut for it; knowing none, it leaves no row.
	TEST_F(ChainGatheringTest, APickupOrACutWithNoRoomShowsNoRoomOnlyWhenHeKnowsASource) {
		const EntityID colonist = createTester();
		inventory(colonist).carryCapacityKg = 0.0F;
		const Root site = gatheringSite("Pebble", 4, {10.0F, 0.0F});
		world->update(kTick);
		EXPECT_TRUE(optionsOf(colonist, "gather_pile", site.goal).empty()) << "a row for a pile he does not know";
		EXPECT_TRUE(optionsOf(colonist, "gather_cut", site.goal).empty()) << "a row for a rock he does not know";
		remember(colonist, {4.0F, 0.0F}, "PebbleRock", assets::CapabilityType::Harvestable);
		pileAt(colonist, {3.0F, 0.0F}, "Pebble", 5, 5);
		decideAtOnce(colonist);
		world->update(kTick);
		for (const char* work : {"gather_pile", "gather_cut"}) {
			SCOPED_TRACE(work);
			const std::vector<EvaluatedOption> known = optionsOf(colonist, work, site.goal);
			ASSERT_EQ(known.size(), 1U);
			EXPECT_EQ(known.front().status, OptionStatus::NoRoom);
			EXPECT_FALSE(known.front().targetPosition.has_value()) << "the no-room row named a source";
		}
	}

	// A need that interrupts a gathering keeps its goods as a chain's suspended record; with no further cut known, the
	// carry-in takes the record on under its instance, its claims counted once. The gathering stocks a storage container
	// on committed_work, so the chain's carry-in outranks the hand-written one.
	TEST_F(ChainPullTest, AGatheringsGoodsKeptAcrossANeedAreTakenOnByTheCarryIn) {
		const EntityID	  colonist = createTester();
		const StorageRoot stock = ruledRoot(colonist, {20.0F, 0.0F}, "Stick", 0, StoragePriority::Medium, 6);
		remember(colonist, {2.0F, 0.0F}, "StickTree", assets::CapabilityType::Harvestable);
		ASSERT_TRUE(runUntil([&] { return running(colonist, "cut_and_deliver") && task(colonist).chain.goodsTaken; }));
		const uint64_t instance = task(colonist).instanceId;
		memory(colonist).forgetWorldEntity(fromLanding(2.0F, 0.0F), id("StickTree"));
		remember(colonist, {0.0F, 6.0F}, "Pond", assets::CapabilityType::Drinkable);
		setNeed(colonist, "recreation", 5.0F);
		world->update(kTick);
		ASSERT_TRUE(running(colonist, "unwind"));
		ASSERT_EQ(task(colonist).load.size(), 1U);

		setNeed(colonist, "recreation", 100.0F);
		ASSERT_TRUE(runUntil([&] { return running(colonist, "deliver_carried"); }));
		EXPECT_EQ(task(colonist).instanceId, instance) << "the carry-in did not take the record on";
		EXPECT_TRUE(task(colonist).load.empty());
		EXPECT_EQ(claimed(task(colonist), ClaimKind::Inbound), 3U);
		EXPECT_EQ(claimed(task(colonist), ClaimKind::InFlight), 3U);
		world->update(kTick);
		EXPECT_EQ(ai->claimIndex().inFlight(stock.goal, id("Stick"), {}), 3U) << "the goods counted twice, or not at all";
		ASSERT_TRUE(runUntil([&] { return world->getComponent<Inventory>(stock.container)->getQuantity("Stick") >= 3U; }, 60.0F));
	}

	// A chain's suspended record follows its goods and its root: goods he no longer holds leave its claims, and a root that
	// is gone abandons it, the goods kept.
	TEST_F(ChainGatheringTest, AChainsSuspendedRecordFollowsTheGoodsAndItsRoot) {
		const EntityID colonist = createTester();
		const Root	   site = gatheringSite("Stick", 6, {20.0F, 0.0F});
		remember(colonist, {2.0F, 0.0F}, "StickTree", assets::CapabilityType::Harvestable);
		ASSERT_TRUE(runUntil([&] { return running(colonist, "cut_and_deliver") && task(colonist).chain.goodsTaken; }));
		const uint64_t instance = task(colonist).instanceId;
		memory(colonist).forgetWorldEntity(fromLanding(2.0F, 0.0F), id("StickTree"));
		remember(colonist, {0.0F, 30.0F}, "Pond", assets::CapabilityType::Drinkable);
		setNeed(colonist, "recreation", 5.0F);
		world->update(kTick);
		ASSERT_TRUE(running(colonist, "unwind"));
		ASSERT_EQ(task(colonist).load.size(), 1U);

		ASSERT_EQ(removeItem(inventory(colonist), "Stick", 1), 1U);
		decideAtOnce(colonist);
		world->update(kTick);
		ASSERT_EQ(task(colonist).load.size(), 1U);
		for (const Claim& claim : task(colonist).load[0].claims) {
			EXPECT_EQ(claim.quantity(), 2U) << "the record still claims goods he no longer holds";
		}
		EXPECT_EQ(ai->claimIndex().inFlight(site.goal, id("Stick"), {}), 2U);

		GoalTaskRegistry::Get().removeGoal(site.goal);
		decideAtOnce(colonist);
		world->update(kTick);
		EXPECT_TRUE(task(colonist).load.empty()) << "the record outlived its root";
		EXPECT_TRUE(indexedClaims(instance).empty());
		EXPECT_EQ(ecs::availableQuantity(inventory(colonist), "Stick"), 2U) << "the goods were not kept";
	}

	// A gathering's cut sees every definition that yields its item, as one option showing the nearest of any; a nearer
	// harvestable of another yield is never its source. The bush is off the line to the site, or it and the tree would make
	// walks of one length.
	TEST_F(ChainGatheringTest, AGatheringCutSeesEveryDefinitionThatYieldsItsItem) {
		const EntityID colonist = createTester();
		const Root	   site = gatheringSite("Stick", 3, {20.0F, 0.0F});
		remember(colonist, {1.0F, 0.0F}, "BerryBush", assets::CapabilityType::Harvestable);
		remember(colonist, {5.0F, 2.0F}, "StickBush", assets::CapabilityType::Harvestable);
		remember(colonist, {3.0F, 0.0F}, "StickTree", assets::CapabilityType::Harvestable);
		world->update(kTick);
		ASSERT_EQ(optionsOf(colonist, "gather_cut", site.goal).size(), 1U) << "one option stands for every source of the goal";
		const std::optional<EvaluatedOption> tree = offeredOf(colonist, "gather_cut", site.goal);
		ASSERT_TRUE(tree.has_value());
		EXPECT_EQ(tree->targetDefNameId, id("StickTree"));
		memory(colonist).forgetWorldEntity(fromLanding(3.0F, 0.0F), id("StickTree"));
		decideAtOnce(colonist);
		world->update(kTick);
		const std::optional<EvaluatedOption> bush = offeredOf(colonist, "gather_cut", site.goal);
		ASSERT_TRUE(bush.has_value());
		EXPECT_EQ(bush->targetDefNameId, id("StickBush"));
	}

	// A goal's piles of an item are one option, showing the best of them, the item named twice by the goal offered once;
	// a nearer pile of another item is not its source.
	TEST_F(ChainGatheringTest, AGoalsPilesOfAnItemAreOneOption) {
		const EntityID colonist = createTester();
		const Root	   site = gatheringSite("Stick", 4, {20.0F, 0.0F});
		GoalTaskRegistry::Get().updateGoal(site.goal, [](GoalTask& goal) { goal.acceptedDefNameIds.push_back(goal.acceptedDefNameIds.front()); });
		pileAt(colonist, {1.0F, 0.0F}, "Berry", 2, 2);
		pileAt(colonist, {3.0F, 0.0F}, "Stick", 2, 2);
		pileAt(colonist, {5.0F, 0.0F}, "Stick", 2, 2);
		pileAt(colonist, {7.0F, 0.0F}, "Stick", 2, 2);
		world->update(kTick);
		const std::vector<EvaluatedOption> piles = optionsOf(colonist, "gather_pile", site.goal);
		ASSERT_EQ(piles.size(), 1U);
		ASSERT_TRUE(piles.front().targetPosition.has_value());
		EXPECT_NEAR(world::offset(kLanding, *piles.front().targetPosition).x, 3.0F, kPlaceRoundingMeters);
	}

	// Three sticks he carries that no claim of his carries, toward a storage container that wants five: the pile's
	// stocking pickup (committed work here, ahead of the carry-in) walks to the pile for its plan of two beyond them, as
	// main's pile haul fetched what the root still wanted, and never delivers the sticks he held in place of the pickup.
	TEST_F(ChainGatheringTest, APileHaulPicksUpItsPlanBeyondTheGoodsHeCarries) {
		const EntityID colonist = createTester();
		addItem(inventory(colonist), "Stick", 3);
		const StorageRoot high = ruledRoot(colonist, {0.0F, 8.0F}, "Stick", 0, StoragePriority::High, 0, 5);
		EntityID		  pile = kInvalidEntity;
		pileAt(colonist, {4.0F, 0.0F}, "Stick", 5, 5, &pile);
		world->update(kTick);
		ASSERT_TRUE(running(colonist, "haul_from_pile"));
		EXPECT_EQ(task(colonist).chain.goal.quantity, 2U);
		EXPECT_EQ(task(colonist).chain.depth, 2) << "the pickup was skipped for the sticks he holds";
		ASSERT_TRUE(runUntil([&] { return world->getComponent<Inventory>(high.container)->getQuantity("Stick") >= 5U; }));
		EXPECT_EQ(world->getComponent<ResourceStack>(pile)->quantity, 3U) << "the pile gave the plan";
	}

	// The same for a withdraw from another storage container (committed work here, ahead of the carry-in).
	TEST_F(ChainGatheringTest, AWithdrawTakesItsPlanBeyondTheGoodsHeCarries) {
		const EntityID colonist = createTester();
		addItem(inventory(colonist), "Stick", 3);
		const EntityID	  low = ruledContainer(colonist, {4.0F, 0.0F}, "Stick", 6, StoragePriority::Low);
		const StorageRoot high = ruledRoot(colonist, {0.0F, 8.0F}, "Stick", 0, StoragePriority::High, 0, 5);
		world->update(kTick);
		ASSERT_TRUE(running(colonist, "haul_from_container"));
		EXPECT_EQ(task(colonist).chain.goal.quantity, 2U);
		EXPECT_EQ(task(colonist).chain.depth, 2) << "the withdraw was skipped for the sticks he holds";
		ASSERT_TRUE(runUntil([&] { return task(colonist).chain.goodsTaken; }));
		EXPECT_EQ(world->getComponent<Inventory>(low)->getQuantity("Stick"), 4U) << "the source gave the plan";
		EXPECT_EQ(inventory(colonist).getQuantity("Stick"), 5U);
	}

	// --- The texts of the gathering's and the pull's rows, each beside the builders' row for the same goal ---

	// A cut reads "Cutting <source> for <item>", with the holder of a source held ahead of the pick after it, and
	// " (regrowing)" after it once every source it knows regrows.
	TEST_F(ChainTextTest, ACutReadsAsTheHandWrittenCutAvailableReservedAndRegrowing) {
		const Root	   site = gatheringSite("Stick", 6, {20.0F, 0.0F});
		const uint64_t cut = harvestGoal(site.goal, "Stick", GoalOwner::ConstructionGoalSystem);
		const EntityID first = createTester();
		const EntityID second = createTester({0.0F, 1.0F});
		remember(first, {2.0F, 0.0F}, "StickTree", assets::CapabilityType::Harvestable);
		world->update(kTick);
		const std::vector<std::string> offered = {"Cutting StickTree for Stick"};
		EXPECT_EQ(chainTexts(first, "text_cut", cut), offered);
		// He learns of the tree the first cuts, and a farther one, once the first holds it.
		remember(second, {2.0F, 0.0F}, "StickTree", assets::CapabilityType::Harvestable);
		remember(second, {8.0F, 0.0F}, "StickTree", assets::CapabilityType::Harvestable);
		decideAtOnce(second);
		world->update(kTick);
		const std::vector<std::string> held = {"Cutting StickTree for Stick", "Cutting StickTree for Stick (reserved by another colonist)"};
		EXPECT_EQ(chainTexts(second, "text_cut", cut), held);

		// A grove of its own, its need not taken by the cuts above.
		const Root	   grove = gatheringSite("Stick", 6, {20.0F, -10.0F});
		const uint64_t groveCut = harvestGoal(grove.goal, "Stick", GoalOwner::ConstructionGoalSystem);
		const EntityID waiting = createTester({0.0F, -10.0F});
		remember(waiting, {5.0F, -10.0F}, "StickBush", assets::CapabilityType::Harvestable);
		regrowingAt.emplace_back(5.0F, 1.0e9);
		ai->setSourceRegrowthCallback([this](uint32_t definition, world::WorldPoint where, double now) {
			return this->regrowing(definition, where, now);
		});
		world->update(kTick);
		const std::vector<std::string> waits = {"Cutting StickBush for Stick (regrowing)"};
		EXPECT_EQ(chainTexts(waiting, "text_cut", groveCut), waits);
	}

	// A cut reads "Harvesting" on the card until it lands; then, carrying its goods in, the task reads "Delivering <item>"
	// and the card "Hauling", again at a further cut's landing, and through the decision that keeps the walk in.
	TEST_F(ChainTextTest, ALandedCutReadsAsTheHaulItBecomes) {
		const Root site = gatheringSite("Stick", 6, {20.0F, 0.0F});
		harvestGoal(site.goal, "Stick", GoalOwner::ConstructionGoalSystem);
		const EntityID colonist = createTester();
		remember(colonist, {2.0F, 0.0F}, "StickTree", assets::CapabilityType::Harvestable);
		remember(colonist, {4.0F, 0.0F}, "StickTree", assets::CapabilityType::Harvestable);
		world->update(kTick);
		ASSERT_TRUE(running(colonist, "cut_and_deliver"));
		EXPECT_EQ(task(colonist).reason, "Cutting StickTree for Stick");
		ASSERT_NE(ai->workCardOf(task(colonist)), nullptr);
		EXPECT_EQ(*ai->workCardOf(task(colonist)), "Harvesting");
		ASSERT_TRUE(runUntil([&] { return task(colonist).chain.goodsTaken; }));
		EXPECT_EQ(task(colonist).reason, "Delivering Stick");
		ASSERT_NE(ai->workCardOf(task(colonist)), nullptr);
		EXPECT_EQ(*ai->workCardOf(task(colonist)), "Hauling");

		// The further cut takes his goods on and reads as a cut until it lands too.
		world->update(kTick);
		ASSERT_TRUE(running(colonist, "cut_and_deliver"));
		ASSERT_FALSE(task(colonist).chain.goodsTaken);
		EXPECT_EQ(task(colonist).reason, "Cutting StickTree for Stick");
		EXPECT_EQ(*ai->workCardOf(task(colonist)), "Harvesting");
		ASSERT_TRUE(runUntil([&] { return task(colonist).chain.goodsTaken; }));
		world->update(kTick);
		ASSERT_TRUE(running(colonist, "cut_and_deliver"));
		ASSERT_TRUE(task(colonist).chain.goodsTaken) << "the site's six are carried: no cut is left to take";
		EXPECT_EQ(task(colonist).reason, "Delivering Stick");
		EXPECT_EQ(*ai->workCardOf(task(colonist)), "Hauling");
	}

	// A cut that cannot be taken for want of room reads why, by the room it lacks, naming no source: his carry, the room
	// left in it for another cut while he gathers, or the storage container's room for another cut.
	TEST_F(ChainTextTest, ACutWithNoRoomReadsWhyAsTheHandWrittenCut) {
		const Root	   site = gatheringSite("Pebble", 20, {30.0F, 0.0F});
		const uint64_t cut = harvestGoal(site.goal, "Pebble", GoalOwner::ConstructionGoalSystem);
		const EntityID empty = createTester();
		inventory(empty).carryCapacityKg = 0.0F;
		remember(empty, {2.0F, 0.0F}, "PebbleRock", assets::CapabilityType::Harvestable);
		const EntityID full = createTester({0.0F, 10.0F});
		world->getComponent<MovementTarget>(full)->speed = 0.0F;
		inventory(full).carryCapacityKg = 10.0F;
		gatherFor(full, site, "Pebble", 8);
		remember(full, {2.0F, 10.0F}, "PebbleRock", assets::CapabilityType::Harvestable);
		decideAtOnce(full);
		world->update(kTick);
		const std::vector<std::string> noCarry = {"Cutting for Pebble (no room to carry it)"};
		EXPECT_EQ(chainTexts(empty, "text_cut", cut), noCarry);
		const std::vector<std::string> noRoomLeft = {"Cutting for Pebble (too little room left for another cut)"};
		EXPECT_EQ(chainTexts(full, "text_cut", cut), noRoomLeft) << "a cut of three with room for two";

		const StorageRoot root = storageRoot({20.0F, 20.0F}, 1, 17);
		world->getComponent<StorageConfiguration>(root.container)->rules[0].minAmount = 25;
		const uint64_t stocking = harvestGoal(root.goal, "Stick", GoalOwner::StorageGoalSystem);
		const EntityID stocker = createTester({0.0F, 20.0F});
		remember(stocker, {2.0F, 20.0F}, "StickBush", assets::CapabilityType::Harvestable);
		world->update(kTick);
		const std::vector<std::string> noContainerRoom = {"Cutting for Stick (too little room in the storage container for another cut)"};
		EXPECT_EQ(chainTexts(stocker, "text_cut", stocking), noContainerRoom) << "cut five into three free";
	}

	// A pile pickup reads by the kind of root it fetches for, and so does its no-room row, which names no source.
	TEST_F(ChainTextTest, APilePickupReadsByItsRootKindAvailableAndWithNoRoom) {
		const CraftRoot	  craft = craftRoot({0.0F, 30.0F}, "Stick", 4);
		const StorageRoot stock = storageRoot({30.0F, 0.0F}, 4, 0);
		const Root		  site = gatheringSite("Stick", 4, {-30.0F, 0.0F});
		const EntityID	  colonist = createTester();
		pileAt(colonist, {3.0F, 0.0F}, "Stick", 8, 8);
		world->update(kTick);
		const std::vector<std::string> crafting = {"Fetching Stick for crafting"};
		EXPECT_EQ(chainTexts(colonist, "text_pile", craft.fetch), crafting);
		const std::vector<std::string> storing = {"Hauling Stick to storage"};
		EXPECT_EQ(chainTexts(colonist, "text_pile", stock.goal), storing);
		const std::vector<std::string> building = {"Fetching Stick for a build site"};
		EXPECT_EQ(chainTexts(colonist, "text_site_pile", site.goal), building);

		const CraftRoot	  pebbleCraft = craftRoot({0.0F, -30.0F}, "Pebble", 4);
		const StorageRoot pebbleStock = ruledRoot(colonist, {30.0F, 10.0F}, "Pebble", 0, StoragePriority::Medium);
		const Root		  pebbleSite = gatheringSite("Pebble", 4, {-30.0F, 10.0F});
		const EntityID	  empty = createTester({0.0F, 5.0F});
		inventory(empty).carryCapacityKg = 0.0F;
		pileAt(empty, {3.0F, 5.0F}, "Pebble", 5, 5);
		remember(empty, {30.0F, 10.0F}, "StorageContainer", assets::CapabilityType::Storage);
		world->update(kTick);
		const std::vector<std::string> craftNoRoom = {"Fetching for crafting (Pebble: no room to carry it)"};
		EXPECT_EQ(chainTexts(empty, "text_pile", pebbleCraft.fetch), craftNoRoom);
		const std::vector<std::string> storageNoRoom = {"Hauling to storage (Pebble: no room to carry it)"};
		EXPECT_EQ(chainTexts(empty, "text_pile", pebbleStock.goal), storageNoRoom);
		const std::vector<std::string> siteNoRoom = {"Fetching Pebble for a build site (no room to carry it)"};
		EXPECT_EQ(chainTexts(empty, "text_site_pile", pebbleSite.goal), siteNoRoom);
	}

	// A pile another holds ahead of the pick reads as a Reserved row naming its holder, and with no pile fitting a top-up
	// while he gathers, the Reserved row of the pile held stays alone.
	TEST_F(ChainTextTest, APileHeldAheadReadsAsReservedAndStaysWhenNoPileFitsATopUp) {
		const StorageRoot stock = storageRoot({30.0F, 0.0F}, 4, 0);
		const EntityID	  first = createTester({3.0F, 1.0F});
		const EntityID	  second = createTester({0.0F, 1.0F});
		pileAt(first, {3.0F, 0.0F}, "Stick", 2, 2);
		world->update(kTick);
		ASSERT_TRUE(running(first, "haul_from_pile"));
		// He learns of the pile the first fetches, and a farther one, once the first holds it.
		remember(second, {3.0F, 0.0F}, "Stick", assets::CapabilityType::Carryable);
		pileAt(second, {8.0F, 0.0F}, "Stick", 2, 2);
		decideAtOnce(second);
		world->update(kTick);
		const std::vector<std::string> held = {"Hauling Stick to storage", "Hauling Stick to storage (reserved by another colonist)"};
		EXPECT_EQ(chainTexts(second, "text_pile", stock.goal), held);

		const Root	   site = gatheringSite("Pebble", 20, {-30.0F, 20.0F});
		const EntityID holder = createTester({3.0F, 21.0F});
		pileAt(holder, {3.0F, 20.0F}, "Pebble", 2, 2);
		world->update(kTick);
		ASSERT_TRUE(running(holder, "haul_from_pile"));
		const EntityID gatherer = createTester({0.0F, 20.0F});
		world->getComponent<MovementTarget>(gatherer)->speed = 0.0F;
		inventory(gatherer).carryCapacityKg = 9.0F;
		gatherFor(gatherer, site, "Pebble", 6);
		remember(gatherer, {3.0F, 20.0F}, "Pebble", assets::CapabilityType::Carryable);
		pileAt(gatherer, {6.0F, 20.0F}, "Pebble", 5, 5);
		decideAtOnce(gatherer);
		world->update(kTick);
		const std::vector<EvaluatedOption> piles = optionsOf(gatherer, "text_site_pile", site.goal);
		ASSERT_EQ(piles.size(), 1U) << "a pile of five with room for three, and the pile of two held";
		EXPECT_EQ(piles.front().status, OptionStatus::Reserved);
		EXPECT_EQ(piles.front().reservedBy, holder);
		EXPECT_EQ(describeOption(*world, piles.front()), "Fetching Pebble for a build site (reserved by another colonist)");
	}

	// The carry-in reads by the kind of root it delivers to.
	TEST_F(ChainTextTest, TheCarryInReadsByItsRootKind) {
		const CraftRoot	  craft = craftRoot({0.0F, 30.0F}, "Stick", 4);
		const StorageRoot stock = storageRoot({30.0F, 0.0F}, 4, 0);
		const Root		  site = gatheringSite("Stick", 4, {-30.0F, 0.0F});
		const EntityID	  colonist = createTester();
		addItem(inventory(colonist), "Stick", 2);
		world->update(kTick);
		const std::vector<std::string> crafting = {"Delivering Stick to crafting station"};
		EXPECT_EQ(chainTexts(colonist, "text_carry_in", craft.goal), crafting);
		const std::vector<std::string> storing = {"Stocking Stick into storage"};
		EXPECT_EQ(chainTexts(colonist, "text_carry_in", stock.goal), storing);
		const std::vector<std::string> building = {"Delivering Stick to build site"};
		EXPECT_EQ(chainTexts(colonist, "text_carry_in", site.goal), building);
	}

	// The pull reads "Pulling <item> from other storage", with the holder of a source held ahead after it, and its
	// no-room row names no source and stands alone, a source held ahead of it shown by no row.
	TEST_F(ChainTextTest, ThePullReadsAsTheHandWrittenPullAvailableReservedAndWithNoRoom) {
		// The colonist with no room decides before the second, who pulls from the farther source.
		const EntityID first = createTester();
		const EntityID empty = createTester({0.0F, 2.0F});
		const EntityID second = createTester({0.0F, 1.0F});
		inventory(empty).carryCapacityKg = 0.0F;
		ruledContainer(first, {3.0F, 0.0F}, "Pebble", 4, StoragePriority::Low);
		ruledContainer(first, {12.0F, 0.0F}, "Pebble", 4, StoragePriority::Low);
		const StorageRoot high = ruledRoot(first, {0.0F, 30.0F}, "Pebble", 0, StoragePriority::High);
		for (const EntityID colonist : {second, empty}) {
			for (const glm::vec2 place : {glm::vec2{3.0F, 0.0F}, glm::vec2{12.0F, 0.0F}, glm::vec2{0.0F, 30.0F}}) {
				remember(colonist, place, "StorageContainer", assets::CapabilityType::Storage);
			}
		}
		world->update(kTick);
		ASSERT_TRUE(running(first, "text_pull_up"));
		EXPECT_EQ(chainTexts(first, "text_pull", high.goal), std::vector<std::string>{"Pulling Pebble from other storage"});
		const std::vector<std::string> held = {
			"Pulling Pebble from other storage", "Pulling Pebble from other storage (reserved by another colonist)"
		};
		EXPECT_EQ(chainTexts(second, "text_pull", high.goal), held);
		const std::vector<std::string> noRoom = {"Pulling from other storage (Pebble: no room to carry it)"};
		EXPECT_EQ(chainTexts(empty, "text_pull", high.goal), noRoom);
		const std::vector<EvaluatedOption> pulls = optionsOf(empty, "text_pull", high.goal);
		ASSERT_EQ(pulls.size(), 1U);
		EXPECT_FALSE(pulls.front().targetPosition.has_value()) << "the no-room row named a source";
	}

	// Work that draws from a source leaves no row when he knows of nothing to take: a pickup toward each kind of root, and
	// a pull. A pile known but passed over, with nothing left, keeps its row.
	TEST_F(ChainTextTest, NothingKnownToTakeLeavesNoRow) {
		const CraftRoot	  craft = craftRoot({0.0F, 30.0F}, "Stick", 4);
		const StorageRoot stock = storageRoot({30.0F, 0.0F}, 4, 0);
		const Root		  site = gatheringSite("Stick", 4, {-30.0F, 0.0F});
		const EntityID	  colonist = createTester();
		const StorageRoot high = ruledRoot(colonist, {0.0F, -30.0F}, "Pebble", 0, StoragePriority::High);
		world->update(kTick);
		const std::vector<std::string> none;
		EXPECT_EQ(chainTexts(colonist, "text_pile", craft.fetch), none);
		EXPECT_EQ(chainTexts(colonist, "text_pile", stock.goal), none);
		EXPECT_EQ(chainTexts(colonist, "text_site_pile", site.goal), none);
		EXPECT_EQ(chainTexts(colonist, "text_pull", high.goal), none);

		pileAt(colonist, {3.0F, 0.0F}, "Stick", 0, 0);
		decideAtOnce(colonist);
		world->update(kTick);
		const std::vector<std::string> passedOver = {"Hauling Stick to storage"};
		EXPECT_EQ(chainTexts(colonist, "text_pile", stock.goal), passedOver) << "no row for a pile known with nothing left";
	}

	// A pull leaves no row when every storage container he knows holding the item is excluded: none is of lower priority
	// than the destination.
	TEST_F(ChainTextTest, APullWithNoLowerPriorityStorageContainerHoldingTheItemLeavesNoRow) {
		const EntityID	  colonist = createTester();
		const StorageRoot high = ruledRoot(colonist, {0.0F, -30.0F}, "Pebble", 0, StoragePriority::High);
		ruledContainer(colonist, {3.0F, 0.0F}, "Pebble", 4, StoragePriority::High);
		ruledContainer(colonist, {6.0F, 0.0F}, "Pebble", 4, StoragePriority::Critical);
		world->update(kTick);
		EXPECT_TRUE(optionsOf(colonist, "text_pull", high.goal).empty()) << "a row for a pull with every source excluded";

		// A storage container of lower priority holding the item is a source, and the pull is offered.
		ruledContainer(colonist, {9.0F, 0.0F}, "Pebble", 4, StoragePriority::Low);
		decideAtOnce(colonist);
		world->update(kTick);
		EXPECT_EQ(chainTexts(colonist, "text_pull", high.goal), std::vector<std::string>{"Pulling Pebble from other storage"});
	}

	/// A pile pickup for a storage container that takes only a pile within ten metres of him.
	constexpr const char* kNearPileWork = R"(<colonyWork>
  <row id="near" label="Near"/>
  <work id="near_pile" goal="haul" category="near" rung="committed_work"><source query="near_pile_source"/><chain id="haul_from_pile"/></work>
  <query id="near_pile_source"><from pile="goal"/><exclude fact="distance" above="10"/><weigh fact="distance" by="-1"/></query>
</colonyWork>)";

	/// ChainEntryTest whose colony's goals offer kNearPileWork.
	class ChainNearPileTest : public ChainEntryTest {
	  protected:
		void SetUp() override {
			extraWork = kNearPileWork;
			ChainsTest::SetUp();
		}
	};

	// A pile pickup leaves no row when every pile he knows of the item is excluded by its source query.
	TEST_F(ChainNearPileTest, APilePickupWithEveryKnownPileExcludedLeavesNoRow) {
		const StorageRoot stock = storageRoot({0.0F, 30.0F}, 4, 0);
		const EntityID	  colonist = createTester();
		pileAt(colonist, {20.0F, 0.0F}, "Stick", 5, 5);
		world->update(kTick);
		EXPECT_TRUE(optionsOf(colonist, "near_pile", stock.goal).empty()) << "a row for a pickup with every known pile excluded";

		// A pile within ten metres is a source, and the pickup is offered.
		pileAt(colonist, {4.0F, 0.0F}, "Stick", 5, 5);
		decideAtOnce(colonist);
		world->update(kTick);
		EXPECT_TRUE(offeredOf(colonist, "near_pile", stock.goal).has_value());
	}

	// A storage container with a category rule is worked for each item of the category: a pickup for each remembered item
	// of it, once for an item it also names, and a carry-in for what he carries of it; a pull for the items it names alone;
	// and no row names no item.
	TEST_F(ChainTextTest, AStorageContainersCategoryIsWorkedForEachItemOfItOnce) {
		registerItem("Flint", "Flint", assets::ItemCategory::RawMaterial);
		registerItem("Shale", "Shale", assets::ItemCategory::RawMaterial);
		const EntityID colonist = createTester();
		const EntityID container = world->createEntity();
		ecs::setPosition(*world, container, fromLanding(30.0F, 0.0F));
		world->addComponent<Appearance>(container, Appearance{"StorageContainer"});
		Inventory store = Inventory::createForStorage();
		store.maxCapacity = 8;
		world->addComponent<Inventory>(container, std::move(store));
		StorageConfiguration config = StorageConfiguration::createAcceptAll({assets::ItemCategory::RawMaterial});
		config.setRule(StorageRule{.defName = "*", .category = assets::ItemCategory::RawMaterial, .priority = StoragePriority::High});
		world->addComponent<StorageConfiguration>(container, std::move(config));
		remember(colonist, {30.0F, 0.0F}, "StorageContainer", assets::CapabilityType::Storage);
		GoalTask goal;
		goal.type = GoalType::Haul;
		goal.owner = GoalOwner::StorageGoalSystem;
		goal.destinationEntity = container;
		goal.destinationPosition = fromLanding(30.0F, 0.0F);
		goal.acceptedDefNameIds = {id("Flint"), id("Flint")};
		goal.acceptedCategories = {assets::ItemCategory::RawMaterial};
		const uint64_t stock = GoalTaskRegistry::Get().createGoal(std::move(goal));
		pileAt(colonist, {3.0F, 0.0F}, "Flint", 2, 2);
		pileAt(colonist, {5.0F, 0.0F}, "Shale", 2, 2);
		ruledContainer(colonist, {-6.0F, 0.0F}, "Shale", 4, StoragePriority::Low);
		const EntityID carrier = createTester({0.0F, 10.0F});
		addItem(inventory(carrier), "Shale", 2);
		world->update(kTick);

		const std::vector<std::string> piles = {"Hauling Flint to storage", "Hauling Shale to storage"};
		EXPECT_EQ(chainTexts(colonist, "text_pile", stock), piles);
		EXPECT_EQ(chainTexts(colonist, "text_pull", stock), std::vector<std::string>{}) << "a pull of an item only its category takes";
		EXPECT_EQ(chainTexts(carrier, "text_carry_in", stock), std::vector<std::string>{"Stocking Shale into storage"});
		for (const EvaluatedOption& option : tracedOptionsOf(colonist)) {
			EXPECT_FALSE(option.chainGoalId == stock && option.chainItem == 0) << describeOption(*world, option);
		}

		// With nothing it names, the category is all it is worked for.
		GoalTaskRegistry::Get().updateGoal(stock, [](GoalTask& wildcard) { wildcard.acceptedDefNameIds.clear(); });
		decideAtOnce(colonist);
		world->update(kTick);
		EXPECT_EQ(chainTexts(colonist, "text_pile", stock), piles);
	}

	// Work for any root serves a build site, a crafting station, or a storage container, and no other root.
	TEST_F(ChainTextTest, TheCarryInServesABuildSiteACraftOrAStorageContainerAlone) {
		const StorageRoot stock = storageRoot({30.0F, 0.0F}, 4, 0);
		// A storage container's root of a kind no work for any root serves.
		const uint64_t otherRoot = storageRoot({-30.0F, 0.0F}, 4, 0).goal;
		GoalTaskRegistry::Get().updateGoal(otherRoot, [](GoalTask& goal) { goal.type = GoalType::Build; });
		const EntityID colonist = createTester();
		addItem(inventory(colonist), "Stick", 2);
		world->update(kTick);
		EXPECT_EQ(chainTexts(colonist, "text_carry_in", stock.goal), std::vector<std::string>{"Stocking Stick into storage"});
		EXPECT_EQ(chainTexts(colonist, "text_carry_in", otherRoot), std::vector<std::string>{});
	}

	// A label naming `{}` in it is not read for a placeholder again once it is put in.
	TEST_F(ChainTextTest, ANamePutInIsNotReadForAPlaceholder) {
		registerItem("Braces", "Odd {} {item}", assets::ItemCategory::None);
		EXPECT_EQ(
			workEntryText(*world, "Cutting {source} for {item} {}", {.source = id("Braces"), .item = id("Stick"), .namesSource = true}),
			"Cutting Odd {} {item} for Stick Odd {} {item}"
		);
	}

	// Every status reads `label` when an entry gives only it; with `noRoom` too, a cut too big for the room left reads
	// `noRoom`; a `<text>` row leaving out `noRoom` reads the entry's, and a root it gives no row reads the entry's texts.
	TEST_F(ChainTextFallbackTest, EachStatusFallsBackAsTheEntrysTextsSay) {
		const Root	   site = gatheringSite("Pebble", 20, {30.0F, 0.0F});
		const uint64_t cut = harvestGoal(site.goal, "Pebble", GoalOwner::ConstructionGoalSystem);
		const EntityID offered = createTester();
		remember(offered, {2.0F, 0.0F}, "PebbleRock", assets::CapabilityType::Harvestable);
		const EntityID empty = createTester({0.0F, 5.0F});
		inventory(empty).carryCapacityKg = 0.0F;
		remember(empty, {2.0F, 5.0F}, "PebbleRock", assets::CapabilityType::Harvestable);
		const EntityID full = createTester({0.0F, 10.0F});
		world->getComponent<MovementTarget>(full)->speed = 0.0F;
		inventory(full).carryCapacityKg = 10.0F;
		gatherFor(full, site, "Pebble", 8);
		remember(full, {2.0F, 10.0F}, "PebbleRock", assets::CapabilityType::Harvestable);
		decideAtOnce(full);
		world->update(kTick);
		EXPECT_EQ(chainTexts(offered, "cut_label_only", cut), std::vector<std::string>{"Cut for Pebble"});
		EXPECT_EQ(chainTexts(empty, "cut_label_only", cut), std::vector<std::string>{"Cut for Pebble"}) << "no room to carry";
		EXPECT_EQ(chainTexts(full, "cut_label_only", cut), std::vector<std::string>{"Cut for Pebble"}) << "a cut too big";
		EXPECT_EQ(chainTexts(empty, "cut_label_and_no_room", cut), std::vector<std::string>{"No room for Pebble"});
		EXPECT_EQ(chainTexts(full, "cut_label_and_no_room", cut), std::vector<std::string>{"No room for Pebble"}) << "a cut too big";

		const EntityID waiting = createTester({0.0F, -10.0F});
		const Root	   grove = gatheringSite("Stick", 6, {20.0F, -10.0F});
		const uint64_t groveCut = harvestGoal(grove.goal, "Stick", GoalOwner::ConstructionGoalSystem);
		remember(waiting, {5.0F, -10.0F}, "StickBush", assets::CapabilityType::Harvestable);
		regrowingAt.emplace_back(5.0F, 1.0e9);
		ai->setSourceRegrowthCallback([this](uint32_t definition, world::WorldPoint where, double now) {
			return this->regrowing(definition, where, now);
		});
		world->update(kTick);
		EXPECT_EQ(chainTexts(waiting, "cut_label_only", groveCut), std::vector<std::string>{"Cut for Stick"}) << "regrowing";
		EXPECT_EQ(optionsOf(waiting, "cut_label_only", groveCut).front().status, OptionStatus::Regrowing);

		const StorageRoot stock = storageRoot({-30.0F, 0.0F}, 4, 0);
		const CraftRoot	  craft = craftRoot({0.0F, 30.0F}, "Stick", 4);
		const EntityID	  fetcher = createTester({0.0F, 20.0F});
		pileAt(fetcher, {3.0F, 20.0F}, "Stick", 4, 4);
		const EntityID loaded = createTester({0.0F, 25.0F});
		inventory(loaded).carryCapacityKg = 0.0F;
		pileAt(loaded, {3.0F, 25.0F}, "Stick", 4, 4);
		world->update(kTick);
		EXPECT_EQ(chainTexts(fetcher, "pile_rooted", stock.goal), std::vector<std::string>{"Stock Stick"});
		EXPECT_EQ(chainTexts(fetcher, "pile_rooted", craft.fetch), std::vector<std::string>{"Fetch Stick"}) << "a root it gives no row";
		EXPECT_EQ(chainTexts(loaded, "pile_rooted", stock.goal), std::vector<std::string>{"No room for Stick"}) << "the row leaves out noRoom";
	}

	// A pickup ranks on its own rung toward a storage container, and on committed work toward a crafting station.
	TEST_F(ChainTextFallbackTest, APickupRanksOnItsRungTowardAStorageContainerAndOnCommittedWorkTowardACraft) {
		const StorageRoot stock = storageRoot({-30.0F, 0.0F}, 4, 0);
		const CraftRoot	  craft = craftRoot({0.0F, 30.0F}, "Stick", 4);
		const EntityID	  colonist = createTester();
		pileAt(colonist, {3.0F, 0.0F}, "Stick", 8, 8);
		world->update(kTick);
		const auto tierOf = [&](const std::vector<EvaluatedOption>& options) {
			EXPECT_EQ(options.size(), 1U);
			return options.empty() ? kUnrankedTier : options.front().tier;
		};
		EXPECT_EQ(tierOf(optionsOf(colonist, "pile_rooted", stock.goal)), rungNamed("opportunistic_work"));
		EXPECT_EQ(tierOf(optionsOf(colonist, "pile_rooted", craft.fetch)), rungNamed("committed_work"));
	}

	// Work that brings goods is offered for a root waiting on its materials, never for a child goal waiting, nor for a goal
	// whose root has nowhere to stand.
	TEST_F(ChainPullTest, NoWorkForAWaitingChildGoalOrAGoalWhoseRootHasNowhereToStand) {
		const EntityID colonist = createTester();
		ruledContainer(colonist, {4.0F, 0.0F}, "Stick", 6, StoragePriority::Low);
		const StorageRoot high = ruledRoot(colonist, {0.0F, 8.0F}, "Stick", 0, StoragePriority::High);
		GoalTask		  child;
		child.type = GoalType::Haul;
		child.owner = GoalOwner::StorageGoalSystem;
		child.parentGoalId = high.goal;
		child.destinationEntity = high.container;
		child.destinationPosition = fromLanding(0.0F, 8.0F);
		child.acceptedDefNameIds = {id("Stick")};
		child.status = GoalStatus::Blocked;
		const uint64_t waiting = GoalTaskRegistry::Get().createGoal(std::move(child));
		world->update(kTick);
		EXPECT_TRUE(optionsOf(colonist, "pull_up", waiting).empty()) << "work brought goods to a child goal waiting";
		EXPECT_FALSE(optionsOf(colonist, "pull_up", high.goal).empty());

		GoalTaskRegistry::Get().updateGoal(waiting, [](GoalTask& goal) { goal.status = GoalStatus::Available; });
		GoalTaskRegistry::Get().updateGoal(high.goal, [](GoalTask& goal) { goal.status = GoalStatus::NowhereToStand; });
		decideAtOnce(colonist);
		world->update(kTick);
		EXPECT_TRUE(optionsOf(colonist, "pull_up", waiting).empty()) << "work offered for a goal whose root has nowhere to stand";
	}

	// --- The pull between storage containers ---

	// A pull withdraws from a storage container of strictly lower priority than the destination and deposits into the
	// destination as one chain: the source storage container's share claimed by entity, the goods inbound and in flight,
	// then, once withdrawn, inbound and in flight alone.
	TEST_F(ChainPullTest, APullWithdrawsFromALowerStorageContainerThenDepositsAsOneChain) {
		const EntityID	  colonist = createTester();
		const EntityID	  low = ruledContainer(colonist, {4.0F, 0.0F}, "Stick", 6, StoragePriority::Low);
		const StorageRoot high = ruledRoot(colonist, {0.0F, 8.0F}, "Stick", 0, StoragePriority::High);
		world->update(kTick);
		ASSERT_TRUE(running(colonist, "pull_from_container"));
		EXPECT_EQ(task(colonist).chain.source.entity(), low);
		const std::optional<Claim> source = claimOf(task(colonist), ClaimKind::SourceQuantity);
		ASSERT_TRUE(source.has_value());
		EXPECT_TRUE(std::holds_alternative<EntityID>(source->target()));
		EXPECT_EQ(source->target(), ClaimTarget::entity(low));
		EXPECT_EQ(source->quantity(), 6U);
		ASSERT_TRUE(claimOf(task(colonist), ClaimKind::Inbound).has_value());
		EXPECT_EQ(claimOf(task(colonist), ClaimKind::Inbound)->target(), ClaimTarget::entity(high.container));
		EXPECT_EQ(claimed(task(colonist), ClaimKind::Inbound), 6U);
		EXPECT_EQ(claimOf(task(colonist), ClaimKind::InFlight)->target(), ClaimTarget::goal(high.goal));
		EXPECT_EQ(claimed(task(colonist), ClaimKind::InFlight), 6U);
		EXPECT_EQ(ai->claimIndex().inFlight(high.goal, id("Stick"), {}), 6U);
		EXPECT_EQ(ai->claimIndex().sourceClaimed(ClaimTarget::entity(static_cast<uint64_t>(low)), id("Stick"), {}), 6U);
		const std::optional<EvaluatedOption> pull = offeredOf(colonist, "pull_up", high.goal);
		ASSERT_TRUE(pull.has_value());
		EXPECT_EQ(pull->gatheringRank, 0) << "a pull ranked as a leg of a gathering";

		ASSERT_TRUE(runUntil([&] { return task(colonist).chain.goodsTaken; }));
		EXPECT_FALSE(claimOf(task(colonist), ClaimKind::SourceQuantity).has_value());
		EXPECT_EQ(claimed(task(colonist), ClaimKind::Inbound), 6U);
		EXPECT_EQ(claimed(task(colonist), ClaimKind::InFlight), 6U);
		EXPECT_EQ(world->getComponent<Inventory>(low)->getQuantity("Stick"), 0U);
		EXPECT_EQ(ecs::availableQuantity(inventory(colonist), "Stick"), 6U);
		ASSERT_TRUE(runUntil([&] { return world->getComponent<Inventory>(high.container)->getQuantity("Stick") >= 6U; }));
		EXPECT_EQ(ecs::availableQuantity(inventory(colonist), "Stick"), 0U);
		EXPECT_FALSE(running(colonist, "pull_from_container"));
	}

	// A storage container short of its minimum is filled from one of its own level as it would be from a lower one: a full
	// load, down to the source's minimum. Above its minimum neither gives to the other, so nothing goes back.
	TEST_F(ChainPullTest, AStorageContainerShortOfItsMinimumIsFilledFromOneOfItsLevel) {
		const EntityID	  colonist = createTester();
		const StorageRoot bench = ruledRoot(colonist, {0.0F, 8.0F}, "Stick", 0, StoragePriority::Medium, 3);
		const StorageRoot full = ruledRoot(colonist, {4.0F, 0.0F}, "Stick", 10, StoragePriority::Medium, 2);
		world->update(kTick);
		ASSERT_TRUE(running(colonist, "pull_from_container")) << "left empty beside a full one";
		EXPECT_EQ(task(colonist).chain.goal.goalId, bench.goal);
		EXPECT_EQ(task(colonist).chain.goal.quantity, 8U) << "a full load, less the source's own minimum";
		const auto held = [&](const StorageRoot& root) { return world->getComponent<Inventory>(root.container)->getQuantity("Stick"); };
		ASSERT_TRUE(runUntil([&] { return held(bench) == 8U; }));
		run(3.0F);
		EXPECT_EQ(held(full), 2U);
		EXPECT_EQ(held(bench), 8U) << "goods went back";
	}

	// Another hauls the storage container he is filling past its minimum as he walks. It keeps its rank for him, and it is
	// nearer than his source, but he doesn't take out of it to put back in.
	TEST_F(ChainPullTest, AStorageContainerIsNeverItsOwnSource) {
		const EntityID	  colonist = createTester();
		const StorageRoot bench = ruledRoot(colonist, {4.0F, 0.0F}, "Stick", 0, StoragePriority::Medium, 3);
		const EntityID	  full = ruledContainer(colonist, {-12.0F, 0.0F}, "Stick", 10, StoragePriority::Medium);
		world->update(kTick);
		ASSERT_TRUE(running(colonist, "pull_from_container"));
		ASSERT_EQ(task(colonist).chain.source.entity(), full);
		addItem(*world->getComponent<Inventory>(bench.container), "Stick", 9);
		storageChanged(*world);
		decideAtOnce(colonist);
		world->update(kTick);
		ASSERT_TRUE(running(colonist, "pull_from_container"));
		EXPECT_EQ(task(colonist).chain.source.entity(), full);
	}

	// A storage container short of its minimum draws on one of any level, a full one of a higher level too, and takes from
	// that one its shortage alone: the higher one has room for the rest again as soon as it gives, and never takes back what
	// lies within the other's minimum.
	TEST_F(ChainPullTest, AShortStorageContainerDrawsItsShortageAloneFromAHigherOne) {
		const EntityID	  colonist = createTester();
		const StorageRoot low = ruledRoot(colonist, {0.0F, 8.0F}, "Stick", 0, StoragePriority::Low, 3);
		const StorageRoot high = ruledRoot(colonist, {4.0F, 0.0F}, "Stick", 10, StoragePriority::High, 0, 10);
		world->update(kTick);
		ASSERT_TRUE(running(colonist, "pull_from_container"));
		EXPECT_EQ(task(colonist).chain.goal.goalId, low.goal);
		EXPECT_EQ(task(colonist).chain.goal.quantity, 3U);
		const auto held = [&](const StorageRoot& root) { return world->getComponent<Inventory>(root.container)->getQuantity("Stick"); };
		ASSERT_TRUE(runUntil([&] { return task(colonist).chain.goodsTaken; }));
		world->getComponent<StorageConfiguration>(high.container)->rules.front().maxAmount = 7;
		storageChanged(*world);
		decideAtOnce(colonist);
		world->update(kTick);
		EXPECT_TRUE(optionsOf(colonist, "pull_up", low.goal).empty()) << "offered more than the shortage he carries, the higher one full";
		ASSERT_TRUE(runUntil([&] { return held(low) == 3U; }));
		run(3.0F);
		EXPECT_EQ(held(low), 3U);
		EXPECT_EQ(held(high), 7U);
	}

	// Neither of two short storage containers has anything above its minimum to give the other.
	TEST_F(ChainPullTest, TwoShortStorageContainersTakeNothingFromEachOther) {
		const EntityID	  colonist = createTester();
		const StorageRoot low = ruledRoot(colonist, {0.0F, 8.0F}, "Stick", 5, StoragePriority::Low, 10);
		const StorageRoot high = ruledRoot(colonist, {4.0F, 0.0F}, "Stick", 5, StoragePriority::High, 10);
		world->update(kTick);
		EXPECT_FALSE(offeredOf(colonist, "pull_up", low.goal).has_value());
		EXPECT_FALSE(offeredOf(colonist, "pull_up", high.goal).has_value());
	}

	// A storage container's own hauler does not count toward its minimum, so while he brings the last of it another way to
	// fill it still ranks above the rest for him; for anyone else it has all it lacks. Once it holds its minimum the rank is
	// kept for the work he is on alone: he is sent to no equal for more.
	TEST_F(ChainPullTest, HisOwnLoadDoesNotFillTheMinimumAndAnothersDoes) {
		const EntityID	  first = createTester();
		const EntityID	  second = createTester({0.0F, 1.0F});
		const StorageRoot bench = ruledRoot(first, {0.0F, 8.0F}, "Stick", 0, StoragePriority::Medium, 3);
		ruledContainer(first, {12.0F, 0.0F}, "Stick", 10, StoragePriority::Medium);
		pileAt(first, {2.0F, 0.0F}, "Stick", 3, 3);
		world->update(kTick);
		ASSERT_TRUE(running(first, "haul_from_pile"));
		decideAtOnce(first);
		decideAtOnce(second);
		world->update(kTick);
		ASSERT_TRUE(running(first, "haul_from_pile"));
		EXPECT_TRUE(offeredOf(first, "pull_up", bench.goal).has_value()) << "his own load counted as there";
		EXPECT_FALSE(offeredOf(second, "pull_up", bench.goal).has_value()) << "another's load did not count";

		addItem(*world->getComponent<Inventory>(bench.container), "Stick", 3);
		storageChanged(*world);
		decideAtOnce(first);
		world->update(kTick);
		ASSERT_TRUE(running(first, "haul_from_pile"));
		EXPECT_FALSE(offeredOf(first, "pull_up", bench.goal).has_value()) << "offered a pull nothing is short for";
	}

	// A refilling load is a full one. The storage container takes its shortage of it, and the rest goes on to a higher one that
	// takes it, by name or by its category's rule, without going in first. Where there is none (it has nowhere to stand, or is
	// full) all of it goes in.
	TEST_F(ChainPullTest, ARefillingLoadGivesTheShortageAndTheRestGoesOnToAHigherStorageContainer) {
		const EntityID	  colonist = createTester();
		const StorageRoot low = ruledRoot(colonist, {4.0F, 0.0F}, "Stick", 0, StoragePriority::Low, 3);
		const StorageRoot medium = ruledRoot(colonist, {8.0F, 0.0F}, "Stick", 0, StoragePriority::Medium, 0, 20);
		const auto held = [&](const StorageRoot& root) { return world->getComponent<Inventory>(root.container)->getQuantity("Stick"); };
		// The most the low one ever holds, and what each holds once the whole load is down.
		struct Shared {
			uint32_t mostInLow = 0;
			uint32_t low = 0;
			uint32_t medium = 0;
			bool	 operator==(const Shared&) const = default;
		};
		const auto share = [&](std::string_view higher, uint32_t inMedium) {
			SCOPED_TRACE(higher);
			for (const StorageRoot& root : {low, medium}) {
				removeItem(*world->getComponent<Inventory>(root.container), "Stick", held(root));
			}
			addItem(*world->getComponent<Inventory>(medium.container), "Stick", inMedium);
			ecs::setPosition(*world, colonist, kLanding);
			pileAt(colonist, {-2.0F, 0.0F}, "Stick", 12, 12);
			storageChanged(*world);
			decideAtOnce(colonist);
			world->update(kTick);
			EXPECT_TRUE(running(colonist, "haul_from_pile"));
			EXPECT_EQ(task(colonist).chain.goal.goalId, low.goal);
			EXPECT_EQ(task(colonist).chain.goal.quantity, 12U);
			Shared shared;
			EXPECT_TRUE(runUntil([&] {
				shared.mostInLow = std::max(shared.mostInLow, held(low));
				return held(low) + held(medium) == inMedium + 12U;
			}));
			run(3.0F);
			shared.low = held(low);
			shared.medium = held(medium);
			return shared;
		};
		EXPECT_EQ(share("room for the rest", 4), (Shared{.mostInLow = 3, .low = 3, .medium = 13}));
		EXPECT_EQ(share("full", 20), (Shared{.mostInLow = 12, .low = 12, .medium = 20}));
		GoalTaskRegistry& goals = GoalTaskRegistry::Get();
		goals.updateGoal(medium.goal, [](GoalTask& goal) { goal.status = GoalStatus::NowhereToStand; });
		EXPECT_EQ(share("nowhere to stand", 4), (Shared{.mostInLow = 12, .low = 12, .medium = 4}));
		goals.updateGoal(medium.goal, [](GoalTask& goal) {
			goal.status = GoalStatus::Available;
			goal.acceptedDefNameIds.clear();
			goal.acceptedCategories = {assets::ItemCategory::None};
		});
		world->getComponent<StorageConfiguration>(medium.container)->rules[0].defName = "*";
		EXPECT_EQ(share("a category rule", 4), (Shared{.mostInLow = 3, .low = 3, .medium = 13}));
	}

	// Others meet the shortage as he walks: he goes on for the load he set out for, and takes it all to the higher storage
	// container. Where the shortage is back before he puts it down, it takes the three and the higher one the rest.
	TEST_F(ChainPullTest, ALoadIsSharedOutByWhatIsShortWhenItIsPutDown) {
		for (const bool shortAgain : {false, true}) {
			SCOPED_TRACE(shortAgain);
			TearDown();
			SetUp();
			const EntityID	  colonist = createTester();
			const StorageRoot low = ruledRoot(colonist, {4.0F, 0.0F}, "Stick", 0, StoragePriority::Low, 3);
			const StorageRoot high = ruledRoot(colonist, {8.0F, 0.0F}, "Stick", 0, StoragePriority::Medium, 0, 20);
			pileAt(colonist, {-6.0F, 0.0F}, "Stick", 12, 12);
			world->update(kTick);
			ASSERT_TRUE(running(colonist, "haul_from_pile"));
			ASSERT_EQ(task(colonist).chain.goal.goalId, low.goal);
			const uint64_t instance = task(colonist).instanceId;
			const auto held = [&](const StorageRoot& root) { return world->getComponent<Inventory>(root.container)->getQuantity("Stick"); };
			Inventory& store = *world->getComponent<Inventory>(low.container);
			addItem(store, "Stick", 3);
			storageChanged(*world);
			decideAtOnce(colonist);
			world->update(kTick);
			EXPECT_EQ(task(colonist).instanceId, instance) << "turned round";
			EXPECT_EQ(task(colonist).chain.goal.quantity, 12U);

			ASSERT_TRUE(runUntil([&] { return task(colonist).chain.goodsTaken; }));
			ASSERT_EQ(ecs::availableQuantity(inventory(colonist), "Stick"), 12U);
			if (shortAgain) {
				removeItem(store, "Stick", 3);
				storageChanged(*world);
			}
			decideAtOnce(colonist);
			ASSERT_TRUE(runUntil([&] { return held(low) + held(high) == (shortAgain ? 12U : 15U); }));
			run(3.0F);
			EXPECT_EQ(held(low), 3U);
			EXPECT_EQ(held(high), shortAgain ? 9U : 12U);
		}
	}

	// Nothing is pulled between storage containers of the same priority, or from one of higher priority.
	TEST_F(ChainPullTest, NoPullBetweenSamePriorityStorageContainersOrFromAHigherOne) {
		const EntityID	  colonist = createTester();
		const StorageRoot same = ruledRoot(colonist, {0.0F, 8.0F}, "Stick", 0, StoragePriority::Medium);
		ruledContainer(colonist, {4.0F, 0.0F}, "Stick", 6, StoragePriority::Medium);
		const StorageRoot low = ruledRoot(colonist, {0.0F, -8.0F}, "Log", 0, StoragePriority::Low);
		ruledContainer(colonist, {-4.0F, 0.0F}, "Log", 6, StoragePriority::High);
		world->update(kTick);
		EXPECT_FALSE(offeredOf(colonist, "pull_up", same.goal).has_value()) << "pulled between storage containers of one priority";
		EXPECT_FALSE(offeredOf(colonist, "pull_up", low.goal).has_value()) << "pulled from a storage container of higher priority";
		EXPECT_FALSE(running(colonist, "pull_from_container"));
	}

	// A pull leaves the source storage container the minimum its own rules keep, and what others' pulls claim of the rest:
	// a second colonist finds the source reserved by the first.
	TEST_F(ChainPullTest, APullLeavesTheSourceItsOwnMinimumAndWhatOthersClaim) {
		const EntityID	  first = createTester();
		const EntityID	  second = createTester({0.0F, 1.0F});
		const EntityID	  low = ruledContainer(first, {4.0F, 0.0F}, "Stick", 10, StoragePriority::Low, 8);
		const StorageRoot high = ruledRoot(first, {0.0F, 8.0F}, "Stick", 0, StoragePriority::High);
		remember(second, {4.0F, 0.0F}, "StorageContainer", assets::CapabilityType::Storage);
		remember(second, {0.0F, 8.0F}, "StorageContainer", assets::CapabilityType::Storage);
		world->update(kTick);
		ASSERT_TRUE(running(first, "pull_from_container"));
		EXPECT_EQ(task(first).chain.goal.quantity, 2U) << "10 held less its minimum of 8";
		EXPECT_EQ(claimOf(task(first), ClaimKind::SourceQuantity)->quantity(), 2U);
		EXPECT_FALSE(running(second, "pull_from_container")) << "the second drained the source below its minimum";
		const std::vector<EvaluatedOption> seconds = optionsOf(second, "pull_up", high.goal);
		ASSERT_EQ(seconds.size(), 1U);
		EXPECT_EQ(seconds.front().status, OptionStatus::Reserved);
		EXPECT_EQ(seconds.front().reservedBy, first);
		ASSERT_TRUE(runUntil([&] { return world->getComponent<Inventory>(high.container)->getQuantity("Stick") >= 2U; }));
		run(2.0F);
		EXPECT_EQ(world->getComponent<Inventory>(low)->getQuantity("Stick"), 8U) << "the source went below its own minimum";
	}

	// A source storage container another's pull holds, nearer than the one he pulls from, shows as its own Reserved row
	// naming its holder.
	TEST_F(ChainPullTest, ASourceHeldAheadOfThePickShowsAsReserved) {
		const EntityID	  first = createTester();
		const EntityID	  second = createTester({0.0F, 1.0F});
		const EntityID	  near = ruledContainer(first, {3.0F, 0.0F}, "Stick", 4, StoragePriority::Low);
		const EntityID	  far = ruledContainer(first, {12.0F, 0.0F}, "Stick", 4, StoragePriority::Low);
		const StorageRoot high = ruledRoot(first, {0.0F, 30.0F}, "Stick", 0, StoragePriority::High);
		for (const glm::vec2 at : {glm::vec2{3.0F, 0.0F}, glm::vec2{12.0F, 0.0F}, glm::vec2{0.0F, 30.0F}}) {
			remember(second, at, "StorageContainer", assets::CapabilityType::Storage);
		}
		world->update(kTick);
		ASSERT_TRUE(running(first, "pull_from_container"));
		ASSERT_EQ(task(first).chain.source.entity(), near);
		ASSERT_TRUE(running(second, "pull_from_container"));
		EXPECT_EQ(task(second).chain.source.entity(), far);
		const std::vector<EvaluatedOption> seconds = optionsOf(second, "pull_up", high.goal);
		const auto reserved = std::ranges::find_if(seconds, [](const EvaluatedOption& option) { return option.status == OptionStatus::Reserved; });
		ASSERT_NE(reserved, seconds.end()) << "the source held ahead of his pick was not shown";
		EXPECT_EQ(reserved->reservedBy, first);
		ASSERT_TRUE(reserved->targetPosition.has_value());
		EXPECT_NEAR(world::offset(kLanding, *reserved->targetPosition).x, 3.0F, kPlaceRoundingMeters);
	}

	// A pull takes no more than the destination's rules still take, nor than its room.
	TEST_F(ChainPullTest, APullDoesNotOverfillTheDestination) {
		const EntityID colonist = createTester();
		ruledContainer(colonist, {4.0F, 0.0F}, "Stick", 10, StoragePriority::Low);
		const StorageRoot high = ruledRoot(colonist, {0.0F, 8.0F}, "Stick", 10, StoragePriority::High, 0, 15);
		world->update(kTick);
		ASSERT_TRUE(running(colonist, "pull_from_container"));
		EXPECT_EQ(task(colonist).chain.goal.quantity, 5U) << "its maximum of 15 less the 10 it holds";
		EXPECT_EQ(claimed(task(colonist), ClaimKind::Inbound), 5U);
		EXPECT_EQ(ai->claimIndex().inboundItems(high.container, id("Stick"), {}), 5U);
	}

	// Two destinations wanting one source: the one of higher priority is pulled to, from the source of lower priority, both
	// options on one rung, the higher destination scoring above the other.
	TEST_F(ChainPullTest, TheDestinationOfHigherPriorityWinsAPullFromOneSource) {
		const EntityID	  colonist = createTester();
		const EntityID	  low = ruledContainer(colonist, {2.0F, 0.0F}, "Stick", 10, StoragePriority::Low);
		const StorageRoot high = ruledRoot(colonist, {4.0F, 0.0F}, "Stick", 0, StoragePriority::High);
		const StorageRoot critical = ruledRoot(colonist, {6.0F, 0.0F}, "Stick", 0, StoragePriority::Critical);
		world->update(kTick);
		ASSERT_TRUE(running(colonist, "pull_from_container"));
		EXPECT_EQ(task(colonist).chain.goal.goalId, critical.goal) << "went to the nearer destination of lower priority";
		EXPECT_EQ(task(colonist).chain.source.entity(), low) << "pulled from a source other than the one of lower priority";
		const std::optional<EvaluatedOption> toHigh = offeredOf(colonist, "pull_up", high.goal);
		const std::optional<EvaluatedOption> toCritical = offeredOf(colonist, "pull_up", critical.goal);
		ASSERT_TRUE(toHigh.has_value());
		ASSERT_TRUE(toCritical.has_value());
		EXPECT_LT(toHigh->storagePriorityBias, toCritical->storagePriorityBias);
		EXPECT_EQ(toHigh->tier, toCritical->tier) << "pulls to two destinations ranked on different rungs";
		EXPECT_GT(toCritical->score, toHigh->score);
	}

	// A source storage container the colony does not know is not pulled from.
	TEST_F(ChainPullTest, APullNeedsTheColonyToKnowTheSource) {
		const EntityID	  colonist = createTester();
		ruledContainer(colonist, {4.0F, 0.0F}, "Stick", 6, StoragePriority::Low);
		const StorageRoot high = ruledRoot(colonist, {0.0F, 8.0F}, "Stick", 0, StoragePriority::High);
		memory(colonist).forgetWorldEntity(fromLanding(4.0F, 0.0F), id("StorageContainer"));
		world->update(kTick);
		EXPECT_FALSE(offeredOf(colonist, "pull_up", high.goal).has_value());
		EXPECT_FALSE(running(colonist, "pull_from_container"));
	}

	// A pull he has no room to carry shows no room and is not taken.
	TEST_F(ChainPullTest, APullWithNoRoomToCarryShowsNoRoom) {
		const EntityID colonist = createTester();
		inventory(colonist).carryCapacityKg = 0.0F;
		ruledContainer(colonist, {4.0F, 0.0F}, "Pebble", 6, StoragePriority::Low);
		const StorageRoot high = ruledRoot(colonist, {0.0F, 8.0F}, "Pebble", 0, StoragePriority::High);
		world->update(kTick);
		const std::vector<EvaluatedOption> pulls = optionsOf(colonist, "pull_up", high.goal);
		ASSERT_EQ(pulls.size(), 1U);
		EXPECT_EQ(pulls.front().status, OptionStatus::NoRoom);
		EXPECT_FALSE(running(colonist, "pull_from_container"));
	}

	// A withdraw's claims follow what it lifted, no more than the plan, and the destination's need is not read again: the
	// pull was sized to its source and destination.
	TEST_F(ChainPullTest, AWithdrawClaimsWhatItLiftedWithoutReadingTheNeedAgain) {
		const EntityID	  colonist = createTester();
		const EntityID	  low = ruledContainer(colonist, {4.0F, 0.0F}, "Stick", 6, StoragePriority::Low);
		const StorageRoot high = ruledRoot(colonist, {0.0F, 8.0F}, "Stick", 0, StoragePriority::High, 0, 6);
		world->update(kTick);
		ASSERT_TRUE(running(colonist, "pull_from_container"));
		ASSERT_EQ(task(colonist).chain.goal.quantity, 6U);
		// The destination gets four from elsewhere before he withdraws.
		addItem(*world->getComponent<Inventory>(high.container), "Stick", 4);
		ASSERT_TRUE(runUntil([&] { return task(colonist).chain.goodsTaken; }));
		EXPECT_EQ(world->getComponent<Inventory>(low)->getQuantity("Stick"), 0U);
		EXPECT_EQ(claimed(task(colonist), ClaimKind::Inbound), 6U) << "the withdraw's claims were capped at the need read again";
		EXPECT_EQ(claimed(task(colonist), ClaimKind::InFlight), 6U);
	}

	// A two-hand good pulled rides in the hands, and a fresh pull that scores above its delivery does not make him drop
	// the armful: he brings it in first.
	TEST_F(ChainPullTest, ATwoHandPullRidesInTheHandsAndHoldsAgainstAFreshPull) {
		const EntityID colonist = createTester();
		ruledContainer(colonist, {4.0F, 0.0F}, "Timber", 6, StoragePriority::Low);
		const StorageRoot high = ruledRoot(colonist, {30.0F, 0.0F}, "Timber", 0, StoragePriority::High);
		world->update(kTick);
		ASSERT_TRUE(running(colonist, "pull_from_container"));
		ASSERT_TRUE(runUntil([&] { return task(colonist).chain.goodsTaken; }));
		EXPECT_EQ(ecs::handHeldQuantity(inventory(colonist), "Timber"), 6U) << "the timber was not withdrawn into the hands";
		EXPECT_EQ(inventory(colonist).getQuantity("Timber"), 0U) << "a two-hand good went into the pack";
		const uint64_t instance = task(colonist).instanceId;

		// Another source beside him and another destination beside it: a fresh pull on his rung, on a far shorter trip.
		const glm::vec2	  beside = position(colonist) + glm::vec2{0.5F, 0.0F};
		ruledContainer(colonist, beside, "Timber", 6, StoragePriority::Low);
		const StorageRoot nearby = ruledRoot(colonist, beside + glm::vec2{1.0F, 0.0F}, "Timber", 0, StoragePriority::High);
		decideAtOnce(colonist);
		world->update(kTick);
		const EvaluatedOption* selected = world->getComponent<DecisionTrace>(colonist)->getSelected();
		ASSERT_NE(selected, nullptr);
		const std::vector<EvaluatedOption> fresh = optionsOf(colonist, "pull_up", nearby.goal);
		ASSERT_EQ(fresh.size(), 1U);
		ASSERT_GT(fresh.front().score, selected->score) << "the fresh pull was no better than the delivery";
		EXPECT_TRUE(running(colonist, "pull_from_container")) << "switched from the delivery";
		EXPECT_EQ(task(colonist).instanceId, instance);
		EXPECT_EQ(ecs::handHeldQuantity(inventory(colonist), "Timber"), 6U) << "the armful was dropped";
		EXPECT_TRUE(dropped.empty());
		ASSERT_TRUE(runUntil([&] { return world->getComponent<Inventory>(high.container)->getQuantity("Timber") >= 6U; }, 60.0F));
	}

	// Pulled goods go where they were pulled for, though the storage container they came from is at hand and scores better:
	// back in it, they would be pulled again for ever. A need met on the way changes nothing, nor does the player taking him over
	// or work on another rung. Once that one takes them no more they go to any other before the one they came from.
	TEST_F(ChainPullTest, PulledGoodsNeverGoBackWhereTheyCameFrom) {
		enum class TakenOffBy : uint8_t { Nothing, Need, Player };
		struct Case {
			const char*		name;
			StoragePriority from;
			StoragePriority to;
			glm::vec2		at;
			uint32_t		minimum;
			TakenOffBy		takenOffBy;
			bool			stopsTaking = false; // and another storage container beside it takes them
		};
		for (const Case& each : {
				 Case{"Low to Medium, far off", StoragePriority::Low, StoragePriority::Medium, {52.0F, 0.0F}, 0, TakenOffBy::Nothing},
				 Case{"the same, with a need on the way", StoragePriority::Low, StoragePriority::Medium, {52.0F, 0.0F}, 0, TakenOffBy::Need},
				 Case{"the same, and the player takes him over", StoragePriority::Low, StoragePriority::Medium, {52.0F, 0.0F}, 0, TakenOffBy::Player},
				 Case{"it stops taking them", StoragePriority::Low, StoragePriority::Medium, {52.0F, 0.0F}, 0, TakenOffBy::Nothing, true},
				 Case{"it stops taking them once the player has let him go", StoragePriority::Low, StoragePriority::Medium, {52.0F, 0.0F}, 0, TakenOffBy::Player, true},
				 Case{"Critical to a Low one short of its minimum", StoragePriority::Critical, StoragePriority::Low, {64.0F, 0.0F}, 6, TakenOffBy::Nothing},
			 }) {
			SCOPED_TRACE(each.name);
			TearDown();
			SetUp();
			const EntityID	  colonist = createTester();
			const StorageRoot from = ruledRoot(colonist, {4.0F, 0.0F}, "Stick", 6, each.from);
			const StorageRoot to = ruledRoot(colonist, each.at, "Stick", 0, each.to, each.minimum);
			const auto		  held = [&](const StorageRoot& root) { return world->getComponent<Inventory>(root.container)->getQuantity("Stick"); };
			world->update(kTick);
			ASSERT_TRUE(running(colonist, "pull_from_container"));
			ASSERT_TRUE(runUntil([&] { return task(colonist).chain.goodsTaken; }));
			ASSERT_EQ(held(from), 0U);
			if (each.takenOffBy == TakenOffBy::Need) {
				remember(colonist, {6.0F, 0.0F}, "Pond", assets::CapabilityType::Drinkable);
				setNeed(colonist, "recreation", 5.0F);
				decideAtOnce(colonist);
				world->update(kTick);
				ASSERT_TRUE(running(colonist, "unwind"));
				setNeed(colonist, "recreation", 100.0F);
			}
			if (each.takenOffBy == TakenOffBy::Player) {
				ASSERT_TRUE(runUntil([&] { return position(colonist).x >= 10.0F; }));
				ai->enterControl(colonist);
				world->update(kTick);
				ai->releaseControl(colonist);
				ASSERT_EQ(inventory(colonist).getQuantity("Stick"), 6U);
			}
			StorageRoot last = to;
			if (each.stopsTaking) {
				last = ruledRoot(colonist, each.at + glm::vec2{0.0F, 6.0F}, "Stick", 0, each.to);
				const auto category = assets::AssetRegistry::Get().getDefinition("Stick")->category;
				world->getComponent<StorageConfiguration>(to.container)->refuseItem("Stick", category);
				storageChanged(*world);
				decideAtOnce(colonist);
			}
			bool putBack = false;
			ASSERT_TRUE(runUntil([&] {
				putBack = putBack || held(from) > 0;
				return putBack || held(last) >= 6U;
			}, 200.0F));
			EXPECT_FALSE(putBack);
			EXPECT_TRUE(dropped.empty());
		}
	}

	// A full armful pulled, standing on the source, which still holds more: the pull has no room and shows so, and he
	// keeps the delivery with the whole armful in his hands.
	TEST_F(ChainPullTest, AFullTwoHandPullStandingOnItsSourceShowsNoRoomAndKeepsTheDelivery) {
		const EntityID	  colonist = createTester();
		const glm::vec2	  source{4.0F, 0.0F};
		ruledContainer(colonist, source, "Timber", 30, StoragePriority::Low);
		const StorageRoot high = ruledRoot(colonist, {30.0F, 0.0F}, "Timber", 0, StoragePriority::High, 20);
		world->update(kTick);
		ASSERT_TRUE(running(colonist, "pull_from_container"));
		ASSERT_TRUE(runUntil([&] { return task(colonist).chain.goodsTaken; }));
		const uint32_t armful = ecs::handHeldQuantity(inventory(colonist), "Timber");
		ASSERT_EQ(armful, 14U) << "the withdraw did not fill his carry";
		const uint64_t instance = task(colonist).instanceId;
		world->getComponent<MovementTarget>(colonist)->speed = 0.0F;
		decideAtOnce(colonist);
		world->update(kTick);
		const std::vector<EvaluatedOption> pulls = optionsOf(colonist, "pull_up", high.goal);
		ASSERT_EQ(pulls.size(), 1U);
		EXPECT_EQ(pulls.front().status, OptionStatus::NoRoom) << "a pull offered a full armful could not take";
		EXPECT_TRUE(running(colonist, "pull_from_container"));
		EXPECT_EQ(task(colonist).instanceId, instance);
		EXPECT_TRUE(task(colonist).deliveryChosen) << "the decision that kept the delivery did not choose it";
		EXPECT_EQ(ecs::handHeldQuantity(inventory(colonist), "Timber"), 14U) << "the armful was dropped";
		EXPECT_EQ(ai->claimIndex().inboundItems(high.container, id("Timber"), {}), 14U);
	}

	// A two-hand pull whose source falls to its own minimum mid-carry, nothing else to do: the armful's delivery is kept
	// and delivered, nothing dropped.
	TEST_F(ChainPullTest, ATwoHandPullHoldsAgainstAWanderWhenItsSourceIsDrainedMidCarry) {
		const EntityID	  colonist = createTester();
		const EntityID	  low = ruledContainer(colonist, {4.0F, 0.0F}, "Timber", 14, StoragePriority::Low);
		const StorageRoot high = ruledRoot(colonist, {30.0F, 0.0F}, "Timber", 13, StoragePriority::High, 20, 20);
		world->update(kTick);
		ASSERT_TRUE(running(colonist, "pull_from_container"));
		ASSERT_EQ(task(colonist).chain.goal.quantity, 7U) << "sized to what the destination still takes";
		ASSERT_TRUE(runUntil([&] { return task(colonist).chain.goodsTaken; }));
		setMinimum(low, 7);
		decideAtOnce(colonist);
		world->update(kTick);
		EXPECT_FALSE(offeredOf(colonist, "pull_up", high.goal).has_value()) << "a source at its minimum was offered";
		EXPECT_TRUE(running(colonist, "pull_from_container"));
		EXPECT_EQ(ecs::handHeldQuantity(inventory(colonist), "Timber"), 7U);
		ASSERT_TRUE(runUntil([&] { return world->getComponent<Inventory>(high.container)->getQuantity("Timber") >= 20U; }, 60.0F));
		EXPECT_EQ(world->getComponent<Inventory>(high.container)->getQuantity("Timber"), 20U) << "past the destination's maximum";
		EXPECT_TRUE(dropped.empty());
	}

	// A critical need outranks a two-hand pull mid-carry: he switches to it, and the armful is dropped once, whole.
	TEST_F(ChainPullTest, ATwoHandPullYieldsToACriticalNeedMidCarry) {
		const EntityID colonist = createTester({0.0F, 0.0F}, "Eater");
		addItem(inventory(colonist), "Berry", 3);
		ruledContainer(colonist, {4.0F, 0.0F}, "Timber", 8, StoragePriority::Low);
		ruledRoot(colonist, {30.0F, 0.0F}, "Timber", 0, StoragePriority::High);
		world->update(kTick);
		ASSERT_TRUE(running(colonist, "pull_from_container"));
		ASSERT_TRUE(runUntil([&] { return task(colonist).chain.goodsTaken; }));
		ASSERT_GT(ecs::handHeldQuantity(inventory(colonist), "Timber"), 0U);
		setNeed(colonist, "hunger", 5.0F);
		decideAtOnce(colonist);
		world->update(kTick);
		EXPECT_FALSE(running(colonist, "pull_from_container")) << "the critical need did not preempt the pull";
		EXPECT_TRUE(running(colonist, "human/eat_a_meal")) << "the critical hunger is not the new task";
	}

	// Food in his hands is food he carries: critically hungry on a delivery, he eats it, his cargo stays, and he goes on.
	TEST_F(ChainPullTest, FoodOnlyInHisHandsIsEatenWithCargoInHisPack) {
		const EntityID colonist = createTester({0.0F, 0.0F}, "Eater");
		ruledContainer(colonist, {4.0F, 0.0F}, "Stick", 8, StoragePriority::Low);
		const StorageRoot high = ruledRoot(colonist, {30.0F, 0.0F}, "Stick", 0, StoragePriority::High);
		world->update(kTick);
		ASSERT_TRUE(running(colonist, "pull_from_container"));
		ASSERT_TRUE(runUntil([&] { return task(colonist).chain.goodsTaken; }));
		ASSERT_EQ(inventory(colonist).getQuantity("Stick"), 8U);
		ASSERT_TRUE(pickUp(inventory(colonist), "Berry"));
		ASSERT_TRUE(pickUp(inventory(colonist), "Berry"));
		const float carriedKg = ecs::carriedCargoMassKg(inventory(colonist), assets::AssetRegistry::Get());
		setNeed(colonist, "hunger", 5.0F);
		decideAtOnce(colonist);
		EXPECT_TRUE(runUntil([&] { return ecs::availableQuantity(inventory(colonist), "Berry") == 1U; }, 10.0F)) << "no berry was eaten";
		EXPECT_EQ(inventory(colonist).freeHandCount(), 1) << "a one-hand unit frees its hand alone";
		EXPECT_TRUE(runUntil([&] { return ecs::availableQuantity(inventory(colonist), "Berry") == 0U; }, 10.0F));
		EXPECT_GT(need(colonist, "hunger"), 60.0F) << "two berries at 30 each";
		EXPECT_EQ(inventory(colonist).freeHandCount(), 2);
		EXPECT_EQ(inventory(colonist).getQuantity("Stick"), 8U);
		EXPECT_LT(ecs::carriedCargoMassKg(inventory(colonist), assets::AssetRegistry::Get()), carriedKg);
		EXPECT_TRUE(dropped.empty());
		EXPECT_TRUE(runUntil([&] { return world->getComponent<Inventory>(high.container)->getQuantity("Stick") == 8U; }, 60.0F))
			<< "the delivery was not taken up again";
	}

	// A meal split between the hands and the pack is one meal: the pack goes first, then the hands, and it stops at full.
	TEST_F(ChainsTest, AMealSplitBetweenHandsAndPackIsEatenPackFirst) {
		const EntityID colonist = createTester({0.0F, 0.0F}, "Eater");
		addItem(inventory(colonist), "Berry", 2);
		ASSERT_TRUE(pickUp(inventory(colonist), "Berry"));
		ASSERT_TRUE(pickUp(inventory(colonist), "Berry"));
		setNeed(colonist, "hunger", 30.0F);
		ASSERT_TRUE(runUntil([&] { return need(colonist, "hunger") >= 95.0F; })) << "three berries at 30 each take hunger past 95";
		EXPECT_EQ(inventory(colonist).getQuantity("Berry"), 0U);
		EXPECT_EQ(ecs::handHeldQuantity(inventory(colonist), "Berry"), 1U);
		EXPECT_EQ(finishedCount("human/eat"), 1U) << "one meal";
	}

	// A partial withdraw: five of eight, three left in the source, the goods in the pack, and the storage goal still there.
	TEST_F(ChainPullTest, APartialWithdrawTakesItsPlanAndLeavesTheRest) {
		const EntityID	  colonist = createTester();
		const EntityID	  low = ruledContainer(colonist, {4.0F, 0.0F}, "Stick", 8, StoragePriority::Low);
		const StorageRoot high = ruledRoot(colonist, {0.0F, 8.0F}, "Stick", 0, StoragePriority::High, 0, 5);
		world->update(kTick);
		ASSERT_TRUE(running(colonist, "pull_from_container"));
		ASSERT_EQ(claimOf(task(colonist), ClaimKind::SourceQuantity)->quantity(), 5U);
		ASSERT_TRUE(runUntil([&] { return task(colonist).chain.goodsTaken; }));
		EXPECT_EQ(world->getComponent<Inventory>(low)->getQuantity("Stick"), 3U);
		EXPECT_EQ(inventory(colonist).getQuantity("Stick"), 5U) << "not withdrawn into the pack";
		EXPECT_EQ(ecs::handHeldQuantity(inventory(colonist), "Stick"), 0U);
		EXPECT_EQ(claimed(task(colonist), ClaimKind::Inbound), 5U);
		EXPECT_EQ(claimed(task(colonist), ClaimKind::InFlight), 5U);
		EXPECT_EQ(ai->claimIndex().sourceClaimed(ClaimTarget::entity(static_cast<uint64_t>(low)), id("Stick"), {}), 0U);
		ASSERT_TRUE(runUntil([&] { return world->getComponent<Inventory>(high.container)->getQuantity("Stick") >= 5U; }));
		EXPECT_NE(GoalTaskRegistry::Get().getGoal(high.goal), nullptr) << "the storage goal went with one delivery";
	}

	// His own food never stands in for a fetch: the pull withdraws its whole plan and his berries stay with him.
	TEST_F(ChainPullTest, APullWithdrawsItsPlanBeyondTheFoodHeCarries) {
		const EntityID colonist = createTester();
		addItem(inventory(colonist), "Berry", 3);
		const EntityID	  low = ruledContainer(colonist, {4.0F, 0.0F}, "Berry", 6, StoragePriority::Low);
		const StorageRoot high = ruledRoot(colonist, {0.0F, 8.0F}, "Berry", 0, StoragePriority::High, 0, 2);
		world->update(kTick);
		ASSERT_TRUE(running(colonist, "pull_from_container"));
		EXPECT_EQ(task(colonist).chain.depth, 2) << "the withdraw was skipped for the berries he holds";
		ASSERT_TRUE(runUntil([&] { return world->getComponent<Inventory>(high.container)->getQuantity("Berry") >= 2U; }));
		EXPECT_EQ(world->getComponent<Inventory>(low)->getQuantity("Berry"), 4U);
		EXPECT_EQ(inventory(colonist).getQuantity("Berry"), 3U) << "his own berries went in";
	}

	// A pull's delivery is chosen at its take: a pile beside him, seen before any decision has kept it, doesn't turn him from it.
	TEST_F(ChainPullTest, APullsDeliveryIsChosenAtItsTake) {
		const EntityID	  colonist = createTester();
		ruledContainer(colonist, {2.0F, 0.0F}, "Stick", 6, StoragePriority::Low);
		const StorageRoot high = ruledRoot(colonist, {0.0F, 30.0F}, "Stick", 0, StoragePriority::High, 0, 20);
		world->update(kTick);
		ASSERT_TRUE(running(colonist, "pull_from_container"));
		ASSERT_TRUE(runUntil([&] { return task(colonist).chain.goodsTaken; }));
		const uint64_t instance = task(colonist).instanceId;
		pileAt(colonist, position(colonist) + glm::vec2{1.0F, 1.0F}, "Stick", 4, 4);
		decideAtOnce(colonist);
		world->update(kTick);
		EXPECT_TRUE(running(colonist, "pull_from_container")) << "turned back for a pile";
		EXPECT_EQ(task(colonist).instanceId, instance);
		EXPECT_EQ(ai->claimIndex().inFlight(high.goal, id("Stick"), {}), 6U);
		EXPECT_EQ(ai->claimIndex().inboundItems(high.container, id("Stick"), {}), 6U);
	}

	// A pull's delivery a decision keeps is chosen: a pile learned on the way in no longer turns it back.
	TEST_F(ChainPullTest, AKeptPullDeliveryIsChosenAndNoPileTurnsItBack) {
		const EntityID	  colonist = createTester();
		ruledContainer(colonist, {2.0F, 0.0F}, "Stick", 6, StoragePriority::Low);
		const StorageRoot high = ruledRoot(colonist, {0.0F, 30.0F}, "Stick", 0, StoragePriority::High, 0, 20);
		world->update(kTick);
		ASSERT_TRUE(runUntil([&] { return running(colonist, "pull_from_container") && task(colonist).chain.goodsTaken; }));
		const uint64_t instance = task(colonist).instanceId;
		decideAtOnce(colonist);
		world->update(kTick);
		ASSERT_TRUE(task(colonist).deliveryChosen) << "the decision that kept the pull's delivery did not choose it";
		pileAt(colonist, position(colonist) + glm::vec2{1.0F, 1.0F}, "Stick", 4, 4);
		decideAtOnce(colonist);
		world->update(kTick);
		EXPECT_TRUE(running(colonist, "pull_from_container")) << "turned back for a pile";
		EXPECT_EQ(task(colonist).instanceId, instance);
		EXPECT_EQ(claimed(task(colonist), ClaimKind::Inbound), 6U);
		EXPECT_EQ(ai->claimIndex().inFlight(high.goal, id("Stick"), {}), 6U);
	}

	// A walking pull whose source falls to its own minimum ends before it withdraws, whoever holds the source.
	TEST_F(ChainPullTest, AWalkingPullWhoseSourceFallsToItsMinimumEndsBeforeItWithdraws) {
		const EntityID	  colonist = createTester();
		const EntityID	  low = ruledContainer(colonist, {20.0F, 0.0F}, "Stick", 6, StoragePriority::Low);
		const StorageRoot high = ruledRoot(colonist, {0.0F, 8.0F}, "Stick", 0, StoragePriority::High);
		world->update(kTick);
		ASSERT_TRUE(running(colonist, "pull_from_container"));
		setMinimum(low, 6);
		ASSERT_TRUE(runUntil([&] { return !running(colonist, "pull_from_container"); }, 5.0F)) << "walked on to a source at its minimum";
		run(10.0F);
		EXPECT_EQ(world->getComponent<Inventory>(low)->getQuantity("Stick"), 6U) << "withdrew below the source's minimum";
		EXPECT_EQ(ecs::availableQuantity(inventory(colonist), "Stick"), 0U);
		EXPECT_EQ(ai->claimIndex().inFlight(high.goal, id("Stick"), {}), 0U);
	}

	// A source that keeps more by the time a pull takes from it, on the walk or during the withdraw, gives only what is above.
	TEST_F(ChainPullTest, APullKeepsAMinimumRaisedOnTheWayOrDuringTheWithdraw) {
		const EntityID	  colonist = createTester();
		const EntityID	  low = ruledContainer(colonist, {8.0F, 0.0F}, "Stick", 6, StoragePriority::Low);
		const StorageRoot high = ruledRoot(colonist, {0.0F, 8.0F}, "Stick", 0, StoragePriority::High);
		const auto		  left = [&] {
			 return world->getComponent<Inventory>(low)->getQuantity("Stick");
		};
		world->update(kTick);
		ASSERT_TRUE(running(colonist, "pull_from_container"));
		setMinimum(low, 4);
		ASSERT_TRUE(runUntil([&] { return task(colonist).chain.goodsTaken; }));
		EXPECT_EQ(left(), 4U);
		EXPECT_EQ(claimed(task(colonist), ClaimKind::Inbound), 2U);
		EXPECT_EQ(ai->claimIndex().inFlight(high.goal, id("Stick"), {}), 2U);

		setMinimum(low, 0);
		ASSERT_TRUE(runUntil([&] {
			const auto& action = *world->getComponent<Action>(colonist);
			return world->getComponent<Inventory>(high.container)->getQuantity("Stick") == 2 && action.isActive() && action.hasTakeSource();
		}));
		setMinimum(low, 3);
		run(60.0F);
		EXPECT_EQ(left(), 3U);
		EXPECT_EQ(world->getComponent<Inventory>(high.container)->getQuantity("Stick"), 3U);
	}

	// A goal naming an item twice offers one pull of it, and none of an item that cannot be carried.
	TEST_F(ChainPullTest, AGoalNamingAnItemTwiceOffersOnePullAndNoneOfWhatCannotBeCarried) {
		const EntityID colonist = createTester();
		ruledContainer(colonist, {4.0F, 0.0F}, "Stick", 6, StoragePriority::Low);
		ruledContainer(colonist, {-4.0F, 0.0F}, "Rock", 6, StoragePriority::Low);
		const StorageRoot high = ruledRoot(colonist, {0.0F, 8.0F}, "Stick", 0, StoragePriority::High);
		world->getComponent<StorageConfiguration>(high.container)
			->setRule(StorageRule{.defName = "Rock", .category = assets::ItemCategory::None, .priority = StoragePriority::High});
		GoalTaskRegistry::Get().updateGoal(high.goal, [](GoalTask& goal) {
			goal.acceptedDefNameIds = {id("Stick"), id("Stick"), id("Rock")};
		});
		world->update(kTick);
		const std::vector<EvaluatedOption> pulls = optionsOf(colonist, "pull_up", high.goal);
		ASSERT_EQ(pulls.size(), 1U) << "a repeated item, or one that cannot be carried, was offered";
		EXPECT_EQ(pulls.front().targetDefNameId, id("Stick"));
	}

	// A pull and a pile rank their sources by the whole trip, to the source and on to the destination: the nearer source,
	// on the longer trip, is not taken.
	TEST_F(ChainPullTest, APullAndAPileRankTheirSourcesByTheWholeTrip) {
		const EntityID	  puller = createTester();
		ruledContainer(puller, {0.0F, -6.0F}, "Stick", 6, StoragePriority::Low);
		const EntityID	  shorterTrip = ruledContainer(puller, {8.0F, 10.0F}, "Stick", 6, StoragePriority::Low);
		const StorageRoot high = ruledRoot(puller, {0.0F, 20.0F}, "Stick", 0, StoragePriority::High, 0, 6);
		world->update(kTick);
		ASSERT_TRUE(running(puller, "pull_from_container"));
		EXPECT_EQ(task(puller).chain.source.entity(), shorterTrip) << "pulled from the nearer source on the longer trip";

		const EntityID	  gatherer = createTester({100.0F, 0.0F});
		const StorageRoot stock = ruledRoot(gatherer, {100.0F, 20.0F}, "Pebble", 0, StoragePriority::Medium, 0, 3);
		pileAt(gatherer, {100.0F, -6.0F}, "Pebble", 3, 3);
		pileAt(gatherer, {108.0F, 10.0F}, "Pebble", 3, 3);
		world->update(kTick);
		const std::optional<EvaluatedOption> pile = offeredOf(gatherer, "stock_pile", stock.goal);
		ASSERT_TRUE(pile.has_value());
		ASSERT_TRUE(pile->targetPosition.has_value());
		EXPECT_NEAR(world::offset(kLanding, *pile->targetPosition).x, 108.0F, kPlaceRoundingMeters) << "took the nearer pile on the longer trip";
	}

	// The runner's own query of a work chain reads storage containers above their minimum, and the destination's level as the
	// decision does, one higher while it is short: a walking pull whose source falls to its minimum asks again and goes to the
	// next source above its minimum, one of the destination's own level.
	TEST_F(ChainRequeryPullTest, AWalkingPullAsksAgainForASourceAboveItsMinimum) {
		const EntityID	  colonist = createTester();
		const EntityID	  first = ruledContainer(colonist, {10.0F, 0.0F}, "Stick", 6, StoragePriority::Low);
		const EntityID	  second = ruledContainer(colonist, {-14.0F, 0.0F}, "Stick", 6, StoragePriority::Medium);
		ruledRoot(colonist, {0.0F, 8.0F}, "Stick", 0, StoragePriority::Medium, 3);
		world->update(kTick);
		ASSERT_TRUE(running(colonist, "pull_picked_on_the_way"));
		ASSERT_EQ(task(colonist).chain.stepTarget.entity(), first);
		setMinimum(first, 6);
		world->update(kTick);
		ASSERT_TRUE(running(colonist, "pull_picked_on_the_way"));
		EXPECT_EQ(task(colonist).chain.stepTarget.entity(), second) << "the walk was not sent to the next source above its minimum";
	}

	// A need that interrupts a pull keeps its goods as a chain's suspended record under the pull's instance; the carry-in
	// takes the record on, its claims counted once, and the pull is no leg of a gathering.
	TEST_F(ChainPullTest, APullsGoodsKeptAcrossANeedAreTakenOnByTheCarryIn) {
		const EntityID	  colonist = createTester();
		ruledContainer(colonist, {4.0F, 0.0F}, "Stick", 6, StoragePriority::Low);
		const StorageRoot high = ruledRoot(colonist, {0.0F, 20.0F}, "Stick", 0, StoragePriority::High);
		world->update(kTick);
		ASSERT_TRUE(running(colonist, "pull_from_container"));
		ASSERT_TRUE(runUntil([&] { return task(colonist).chain.goodsTaken; }));
		const uint64_t instance = task(colonist).instanceId;

		remember(colonist, {6.0F, 0.0F}, "Pond", assets::CapabilityType::Drinkable);
		setNeed(colonist, "recreation", 5.0F);
		world->update(kTick);
		ASSERT_TRUE(running(colonist, "unwind"));
		ASSERT_EQ(task(colonist).load.size(), 1U) << "the pulled goods were not kept across the need";
		EXPECT_EQ(task(colonist).load[0].instanceId, instance);
		EXPECT_EQ(ai->claimIndex().inFlight(high.goal, id("Stick"), {}), 6U) << "the record's goods are on their way";
		EXPECT_EQ(ai->claimIndex().inboundItems(high.container, id("Stick"), {}), 6U);

		setNeed(colonist, "recreation", 100.0F);
		ASSERT_TRUE(runUntil([&] { return running(colonist, "deliver_carried"); }));
		EXPECT_EQ(task(colonist).instanceId, instance) << "the carry-in did not take the record on";
		EXPECT_TRUE(task(colonist).load.empty());
		EXPECT_EQ(claimed(task(colonist), ClaimKind::Inbound), 6U);
		EXPECT_EQ(claimed(task(colonist), ClaimKind::InFlight), 6U);
		world->update(kTick);
		EXPECT_EQ(ai->claimIndex().inFlight(high.goal, id("Stick"), {}), 6U) << "the goods counted twice, or not at all";
		ASSERT_TRUE(runUntil([&] { return world->getComponent<Inventory>(high.container)->getQuantity("Stick") >= 6U; }, 60.0F));
	}

	// --- The gathering and the pull on real ground ---

	namespace {

		/// ChainEntryTest on real ground: a NavigationSystem over open land, wired as GameScene wires it, so a chain's walk
		/// asks a real route and an option's reach tests read the mesh. A route fails on a ring of built walls its walker
		/// knows (knownRing): walls split no component, so the option is offered and its route asked, and a colonist who
		/// does not know them routes through.
		class ChainEntryMeshTest : public ChainEntryTest {
		  protected:
			void SetUp() override {
				assets::ConstructionRegistry::Get().clear();
				ASSERT_TRUE(assets::ConstructionRegistry::Get().load((test_support::repoRoot() / "assets" / "config" / "construction").string()));
				ChainsTest::SetUp();
				nav = &world->registerSystem<NavigationSystem>();
				nav->setGround(ecs::testing::openLand());
				nav->setPlacementData(&placement.executor);
				nav->setConstructionWorld(&construction);
				ai->setNavigationSystem(nav);
				ai->setConstructionWorld(&construction);
				actionSystem->setConstructionWorld(&construction);
			}

			void TearDown() override {
				ChainsTest::TearDown();
				assets::ConstructionRegistry::Get().clear();
			}

			/// The movers made so far mesh the ground they see; colonists made after this stand on it.
			void settle() { nav->finishPendingBuilds(); }

			/// Built walls round the square of half side `halfSide` about `centre`, which `colonist` knows and nobody else.
			std::vector<construction::SegmentId> knownRing(EntityID colonist, glm::vec2 centre, float halfSide) {
				const auto millimetres = [](float metres) { return static_cast<int64_t>(std::lround(metres * 1000.0F)); };
				const geometry::Vec2i64				   low{millimetres(centre.x - halfSide), millimetres(centre.y - halfSide)};
				const geometry::Vec2i64				   high{millimetres(centre.x + halfSide), millimetres(centre.y + halfSide)};
				const std::array<geometry::Vec2i64, 4> corners{{{high.x, low.y}, high, {low.x, high.y}, low}};
				std::vector<construction::SegmentId>   ring;
				geometry::Vec2i64					   from = low;
				for (const geometry::Vec2i64 to : corners) {
					const auto commit =
						construction.commitSegment(construction::test::landingFrame(), from, to, "Wood", "Standard", construction::kInvalidFoundation, construction.version());
					EXPECT_TRUE(commit.ok());
					for (const auto segment : commit.createdSegments) {
						construction.setSegmentState(segment, construction::FoundationState::Built);
						memory(colonist).rememberSegment(static_cast<std::uint64_t>(segment));
						ring.push_back(segment);
					}
					from = to;
				}
				return ring;
			}

			/// The ring comes down, and `colonist` sees it go.
			void takeDown(EntityID colonist, const std::vector<construction::SegmentId>& ring) {
				for (const construction::SegmentId segment : ring) {
					EXPECT_TRUE(construction.removeSegment(segment));
					memory(colonist).forgetSegment(static_cast<std::uint64_t>(segment));
				}
			}

			[[nodiscard]] bool hasVerdict(EntityID colonist, PlaceKey key) {
				return world->getComponent<SourceReachMemo>(colonist)->hasVerdict(key);
			}

			/// A route verdict on `key`, as a failed route leaves one, under the mesh and belief `colonist` decides under now.
			void recordVerdict(EntityID colonist, PlaceKey key) {
				world->getComponent<SourceReachMemo>(colonist)->recordVerdict(
					key, {.connectivityEpoch = nav->connectivityEpoch(), .beliefVersion = memory(colonist).beliefVersion}, 0
				);
			}

			/// Claims the index holds for any task or record of `colonist`.
			[[nodiscard]] std::size_t claimsHeldBy(EntityID colonist) const {
				std::size_t count = 0;
				ai->claimIndex().forEachClaim([&](const Claim&, const ClaimHolder& holder) { count += holder.colonist == colonist ? 1 : 0; });
				return count;
			}

			[[nodiscard]] uint32_t carried(EntityID colonist, const char* item) { return ecs::availableQuantity(inventory(colonist), item); }

			// The base TearDown resets the world, whose NavigationSystem reads these, before they go.
			construction::ConstructionWorld construction;
			EmptyPlacement					placement;
			NavigationSystem*				nav = nullptr;
		};

		// A crate packed up against a wall covers ground beyond it, where nobody can lift it.
		TEST_F(ChainEntryMeshTest, ACrateIsNotLiftedThroughAWall) {
			actionSystem->setThingGround([](EntityID) { return GroundBox{.center = {0.0F, -0.375F}, .half = {0.5F, 0.375F}}; });
			const auto commit = construction.commitSegment(
				construction::test::landingFrame(), {3000, -350}, {9000, -350}, "Wood", "Standard", construction::kInvalidFoundation, construction.version()
			);
			ASSERT_TRUE(commit.ok());
			for (const auto segment : commit.createdSegments) {
				construction.setSegmentState(segment, construction::FoundationState::Built);
			}
			const glm::vec2 at{6.0F, 0.0F};
			const EntityID	colonist = createColonist();
			ecs::setPosition(*world, colonist, kLanding + at + glm::vec2{0.0F, -2.0F});
			world->addComponent<AgentRadius>(colonist, AgentRadius{.radiusMeters = 0.3F});
			settle();
			const EntityID crate = world->createEntity();
			ecs::setPosition(*world, crate, kLanding + at);
			world->addComponent<Appearance>(crate, Appearance{"Crate"});
			world->addComponent<Packaged>(crate, Packaged{.targetPosition = fromLanding(12.0F, 0.0F)});
			ASSERT_TRUE(startChainAt(colonist, "place", 0, entityTarget(crate, at), {.destination = placeTarget({12.0F, 0.0F})}));
			ASSERT_TRUE(runUntil([&] { return startedCount("pickup_packaged") == 1U; }));
			EXPECT_GT(world::offset(kLanding + at, world->getComponent<ecs::Location>(colonist)->point).y, -0.35F) << "across the wall from it";
		}

		/// ChainEntryMeshTest whose colony's goals offer kGatheringWork.
		class ChainMeshGatheringTest : public ChainEntryMeshTest {
		  protected:
			ChainMeshGatheringTest() { gatheringWork = true; }
		};

		/// Deliveries to real blueprints, in metres from the landing.
		class ChainDeliveryTest : public ChainMeshGatheringTest {
		  protected:
			/// The blueprint of `floor`, wanting `sticks`, its own place `centre`.
			Root foundationSite(const geometry::RegionPolygon& floor, glm::vec2 centre, uint32_t sticks) {
				return linked(
					gatheringSite("Stick", sticks, centre),
					StructureKind::Foundation,
					construction::test::placeFloor(construction, construction::test::landingFrame(), floor)
				);
			}

			/// A 12 m square one, from (6, -6) to (18, 6).
			Root squareSite(uint32_t sticks) {
				return foundationSite({construction::test::boxRing({6000, -6000}, {18000, 6000}), {}}, {12.0F, 0.0F}, sticks);
			}

			construction::SegmentId
			wall(glm::vec2 from, glm::vec2 to, construction::FoundationState state, const char* thickness = "Standard") {
				const auto commit = construction.commitSegment(
					construction::test::landingFrame(),
					geometry::quantize(from),
					geometry::quantize(to),
					"Wood",
					thickness,
					construction::kInvalidFoundation,
					construction.version()
				);
				EXPECT_TRUE(commit.ok());
				// Its own, not a half of one it splits. Its line is a structure's, so read back here it can be a hair off.
				for (const construction::SegmentId created : commit.createdSegments) {
					const auto [start, end] = construction::test::drawnLine(construction, *construction.getSegment(created));
					if (glm::distance(geometry::dequantize(start), from) < 0.01F && glm::distance(geometry::dequantize(end), to) < 0.01F) {
						construction.setSegmentState(created, state);
						return created;
					}
				}
				ADD_FAILURE() << "the wall is not in the store";
				return construction::kInvalidSegment;
			}

			Root wallSite(glm::vec2 from, glm::vec2 to, uint32_t sticks, const char* thickness = "Standard") {
				return linked(
					gatheringSite("Stick", sticks, (from + to) * 0.5F),
					StructureKind::Wall,
					wall(from, to, construction::FoundationState::Blueprint, thickness)
				);
			}

			/// `colonist` knows every wall built so far.
			void knowTheBuiltWalls(EntityID colonist) {
				for (const construction::WallSegment& segment : construction.segments()) {
					if (segment.state == construction::FoundationState::Built) {
						memory(colonist).rememberSegment(static_cast<std::uint64_t>(segment.id));
					}
				}
			}

			/// Things nobody can pass, in a square of half side `halfSide` about `centre`: unlike walls, they split the ground.
			std::vector<EntityID> shutOff(glm::vec2 centre, float halfSide) {
				const float reach = halfSide + 0.2F;
				std::vector<EntityID> things;
				const auto line = [&](const char* name, glm::vec2 halfExtents, glm::vec2 out) {
					assets::AssetDefinition def;
					def.defName = name;
					def.setCollision(0, {.type = assets::CollisionShapeType::Rect, .halfExtentsMeters = halfExtents});
					assets::AssetRegistry::Get().registerTestDefinition(std::move(def));
					for (const glm::vec2 place : {centre - out, centre + out}) {
						things.push_back(world->createEntity());
						ecs::setPosition(*world, things.back(), kLanding + place);
						world->addComponent<Appearance>(things.back(), Appearance{name});
					}
				};
				line("Test_BarrierAcross", {reach, 0.2F}, {0.0F, halfSide});
				line("Test_BarrierAlong", {0.2F, reach}, {halfSide, 0.0F});
				return things;
			}

			/// A built door in `wall`, locked.
			construction::OpeningId lockedDoorIn(construction::SegmentId wall) {
				const construction::OpeningId door = construction.addOpening(wall, 0.5F, "Door", "Wood", "Regular");
				EXPECT_NE(door, construction::kInvalidOpening);
				EXPECT_TRUE(construction.setOpeningState(door, construction::FoundationState::Built));
				EXPECT_TRUE(construction.setDoorSetting(door, construction::DoorSetting::LockedClosed));
				return door;
			}

			/// In a wall nobody knows, out of everybody's way.
			construction::OpeningId lockedDoorFarOff() {
				return lockedDoorIn(wall({-20.0F, -14.0F}, {-20.0F, -10.0F}, construction::FoundationState::Built));
			}
			/// Unlocks or locks it once a second, and each unlocking moves the connectivity epoch.
			void turnTheKeyNowAndThen(construction::OpeningId door, int update) {
				if (update % 10 == 0) {
					const auto setting = update % 20 == 0 ? construction::DoorSetting::LockedClosed : construction::DoorSetting::Ordinary;
					EXPECT_TRUE(construction.setDoorSetting(door, setting));
				}
			}

			/// Whether `hauler`'s chain sends him to within `meters` of `place`. One that has ended sends him nowhere.
			bool isSentTo(EntityID hauler, const world::WorldPoint& place, float meters) {
				const world::WorldPoint& sentTo = task(hauler).chain.stepTarget.position;
				return sentTo.isSomewhere() && world::distanceMeters(sentTo, place) < meters;
			}

			/// Where `hauler` stands as the first sticks reach `site`.
			glm::vec2 standsAsHeDelivers(EntityID hauler, const Root& site) {
				EXPECT_TRUE(runUntil([&] { return deliveredTo(site, "Stick") > 0U; }, 60.0F)) << "nothing was delivered";
				return position(hauler);
			}

		  private:
			Root linked(Root site, StructureKind kind, uint64_t graphId) {
				world->addComponent<Structure>(site.site, Structure{.kind = kind, .graphId = graphId});
				return site;
			}
		};

		/// ChainEntryMeshTest whose colony's goals offer kPullWork.
		class ChainMeshPullTest : public ChainEntryMeshTest {
		  protected:
			void SetUp() override {
				extraWork = kPullWork;
				ChainEntryMeshTest::SetUp();
			}
		};

		/// ChainEntryMeshTest whose colony's goals offer kTextWork.
		class ChainMeshTextTest : public ChainEntryMeshTest {
		  protected:
			void SetUp() override {
				extraWork = kTextWork;
				ChainEntryMeshTest::SetUp();
			}
		};

	} // namespace

	// A routed cut whose route then stands failed, its prompt decision had (as failRoute leaves it, with no verdict, so the
	// failed task stands until his next decision): while it stands the index holds nothing of it, so another colonist
	// deciding then is offered the bush and cuts it; the stranded colonist, seeing it taken, lets it go (his walk asks
	// again once another claims its target).
	TEST_F(ChainMeshGatheringTest, ACutWhoseRouteFailsHoldsNothingAndItsSourceGoesToAnother) {
		gatheringSite("Stick", 20, {0.0F, 6.0F});
		const glm::vec2	  bush{3.0F, 0.0F};
		const EntityID	  stuck = createTester({0.0F, 0.0F});
		const ChainTarget known = remember(stuck, bush, "StickBush", assets::CapabilityType::Harvestable);
		const EntityID	  other = createTester({0.5F, 0.0F});
		remember(other, bush, "StickBush", assets::CapabilityType::Harvestable);
		settle();
		ASSERT_TRUE(runUntil([&] { return running(stuck, "cut_and_deliver") && task(stuck).navState == NavState::Traveling; }, 1.0F));
		ASSERT_FALSE(running(other, "cut_and_deliver")) << "both colonists took the bush";
		const uint64_t instance = task(stuck).instanceId;
		ASSERT_FALSE(indexedClaims(instance).empty());

		Task& failed = task(stuck);
		failed.navState = NavState::CantFindWayTo;
		failed.routeFailureDecided = true;
		failed.restartDecisionTimer();
		world->getComponent<MovementTarget>(stuck)->active = false;
		world->getComponent<NavPath>(stuck)->valid = false;
		decideAtOnce(other);
		world->update(kTick);
		ASSERT_TRUE(running(other, "cut_and_deliver")) << "the failed cut held the bush while the other colonist decided";
		EXPECT_EQ(task(other).chain.source.identity, known.identity);
		EXPECT_FALSE(running(stuck, "cut_and_deliver") && task(stuck).instanceId == instance) << "the stranded colonist kept the bush another holds";
		EXPECT_TRUE(indexedClaims(instance).empty());
	}

	// The stranded colonist, nobody else wanting the bush: once the walls are down and he sees it, his route succeeds, his
	// claims are back, and another colonist sees the bush held by him.
	TEST_F(ChainMeshGatheringTest, ACutWhoseRouteSucceedsAfterFailingTakesItsClaimsBack) {
		const Root		  site = gatheringSite("Stick", 20, {0.0F, 6.0F});
		const glm::vec2	  bush{3.0F, 0.0F};
		const EntityID	  stuck = createTester({0.0F, 0.0F});
		const ChainTarget known = remember(stuck, bush, "StickBush", assets::CapabilityType::Harvestable);
		const std::vector<construction::SegmentId> ring = knownRing(stuck, bush, 1.5F);
		settle();
		ASSERT_TRUE(runUntil([&] { return running(stuck, "cut_and_deliver"); }, 1.0F));
		ASSERT_TRUE(runUntil([&] { return !running(stuck, "cut_and_deliver"); }, 10.0F)) << "his route through the walls he knows never failed";
		ASSERT_TRUE(hasVerdict(stuck, std::get<PlaceKey>(known.identity)));
		ASSERT_EQ(claimsHeldBy(stuck), 0U);

		takeDown(stuck, ring);
		ASSERT_TRUE(runUntil([&] { return running(stuck, "cut_and_deliver") && task(stuck).navState == NavState::Traveling; }, 2.0F))
			<< "once the way was open he never routed the cut again";
		EXPECT_FALSE(indexedClaims(task(stuck).instanceId).empty()) << "a routed cut holds nothing";

		const EntityID other = createTester({0.5F, 0.0F});
		remember(other, bush, "StickBush", assets::CapabilityType::Harvestable);
		world->update(kTick);
		EXPECT_FALSE(running(other, "cut_and_deliver"));
		const std::vector<EvaluatedOption> cuts = optionsOf(other, "gather_cut", site.goal);
		ASSERT_EQ(cuts.size(), 1U);
		EXPECT_EQ(cuts.front().status, OptionStatus::Reserved);
		EXPECT_EQ(cuts.front().reservedBy, stuck);
	}

	// A colonist who decides nothing (the player drives him) has his verdicts lapse all the same: another colonist, or the
	// marks, reading them sees what holds now.
	TEST_F(ChainMeshGatheringTest, AVerdictLapsesWhetherOrNotItsOwnerDecides) {
		const EntityID	  still = createTester();
		const ChainTarget known = remember(still, {4.0F, 0.0F}, "StickBush", assets::CapabilityType::Harvestable);
		settle();
		ai->enterControl(still);
		world->update(kTick);
		recordVerdict(still, std::get<PlaceKey>(known.identity));
		world->update(kTick);
		ASSERT_FALSE(ai->hasWayTo(still, known)) << "precondition: the verdict holds while his belief does";

		memory(still).rememberSegment(987654U);
		memory(still).forgetSegment(987654U);
		world->update(kTick);
		EXPECT_TRUE(ai->hasWayTo(still, known));
		EXPECT_EQ(ai->decisionCounts().total(MoverKind::Colonist).made, 0U);
	}

	// Two haulers of one 12 m foundation each put their sticks down on the side they come from.
	TEST_F(ChainDeliveryTest, AFoundationTakesADeliveryAtTheEdgeEachHaulerComesTo) {
		const Root	   site = squareSite(4);
		const EntityID west = createTester({0.0F, 2.0F});
		const EntityID east = createTester({24.0F, -3.0F});
		pileAt(west, {2.0F, 2.0F}, "Stick", 2, 2);
		pileAt(east, {22.0F, -3.0F}, "Stick", 2, 2);
		settle();
		ASSERT_TRUE(runUntil([&] { return running(west, "haul_from_pile") && running(east, "haul_from_pile"); }, 2.0F));
		glm::vec2 westStood{};
		glm::vec2 eastStood{};
		ASSERT_TRUE(runUntil(
			[&] {
				westStood = action(west).isActive() ? position(west) : westStood;
				eastStood = action(east).isActive() ? position(east) : eastStood;
				return deliveredTo(site, "Stick") == 4U;
			},
			30.0F
		));
		EXPECT_NEAR(westStood.x, 6.5F, 0.5F);
		EXPECT_NEAR(westStood.y, 2.0F, 1.0F);
		EXPECT_NEAR(eastStood.x, 17.5F, 0.5F);
		EXPECT_NEAR(eastStood.y, -3.0F, 1.0F);
	}

	// Already on the foundation with the goods, he puts them down where he is.
	TEST_F(ChainDeliveryTest, AHaulerStandingOnTheFoundationDeliversWithoutWalking) {
		const Root	   site = squareSite(2);
		const EntityID hauler = createTester({8.0F, 4.0F});
		pileAt(hauler, {8.0F, 4.0F}, "Stick", 2, 2);
		settle();
		ASSERT_TRUE(runUntil([&] { return action(hauler).hasPutReceiver(); }, 10.0F));
		EXPECT_TRUE(task(hauler).sourceChoices.empty()) << "he asks no route";
		EXPECT_LT(glm::distance(standsAsHeDelivers(hauler, site), glm::vec2{8.0F, 4.0F}), 0.1F);
	}

	// Its middle shut off by walls he knows, or by things standing round it, a foundation is still delivered to.
	TEST_F(ChainDeliveryTest, AFoundationWhoseMiddleHeCannotReachIsDeliveredToAtItsEdge) {
		const Root	   site = squareSite(2);
		const EntityID hauler = createTester({0.0F, 0.0F});
		pileAt(hauler, {2.0F, 0.0F}, "Stick", 2, 2);
		knownRing(hauler, {12.0F, 0.0F}, 2.0F);
		settle();
		EXPECT_NEAR(standsAsHeDelivers(hauler, site).x, 6.5F, 0.5F);
	}

	TEST_F(ChainDeliveryTest, AFoundationWhoseMiddleIsCutOffByWhatStandsOnItIsStillOffered) {
		const Root	   site = squareSite(2);
		const EntityID hauler = createTester({0.0F, 0.0F});
		pileAt(hauler, {2.0F, 0.0F}, "Stick", 2, 2);
		shutOff({12.0F, 0.0F}, 2.4F);
		settle();
		ASSERT_FALSE(nav->connected(kLanding, fromLanding(12.0F, 0.0F)));
		std::vector<EntityID> suppliers;
		ai->listWhoCanSupply(site.site, fromLanding(12.0F, 0.0F), suppliers);
		EXPECT_EQ(suppliers, std::vector<EntityID>{hauler}) << "he can supply what he is offered";
		EXPECT_NEAR(standsAsHeDelivers(hauler, site).x, 6.5F, 0.5F);
	}

	// The nearest edge is behind a built wall he knows: he goes round to the nearest place he can walk to, never through it.
	TEST_F(ChainDeliveryTest, AFoundationBehindAWallIsDeliveredToOnItsOwnSideOfTheWall) {
		const Root	   site = squareSite(2);
		const EntityID hauler = createTester({3.0F, 0.0F});
		pileAt(hauler, {4.0F, 0.0F}, "Stick", 2, 2);
		memory(hauler).rememberSegment(static_cast<std::uint64_t>(wall({5.8F, -4.0F}, {5.8F, 9.0F}, construction::FoundationState::Built)));
		settle();
		const glm::vec2 stood = standsAsHeDelivers(hauler, site);
		EXPECT_GT(stood.x, 5.9F);
		EXPECT_LT(stood.y, -2.0F) << "the way round is north of it";
		EXPECT_LT(stood.x, 9.0F);
	}

	// Walls round the place he set out for are learnt on the way: he goes to another rather than giving the site up.
	TEST_F(ChainDeliveryTest, AHaulerWhoFindsHisPlaceShutOffGoesToAnother) {
		const Root	   site = squareSite(2);
		const EntityID hauler = createTester({-6.0F, 0.0F});
		pileAt(hauler, {-5.0F, 0.0F}, "Stick", 2, 2);
		settle();
		ASSERT_TRUE(runUntil(
			[&] {
				return task(hauler).chain.goodsTaken && task(hauler).sourceChoices.empty() && task(hauler).navState == NavState::Traveling;
			},
			5.0F
		));
		knownRing(hauler, {6.5F, 0.0F}, 1.5F);
		const glm::vec2 stood = standsAsHeDelivers(hauler, site);
		EXPECT_GT(std::abs(stood.y), 1.5F);
		EXPECT_LT(stood.x, 9.0F);
	}

	// Held twice on the way to a place, he goes to another; held on the way to every one, he lets the site go.
	TEST_F(ChainDeliveryTest, AHaulerHeldShortOfHisPlaceGoesToAnotherAndThenLetsTheSiteGo) {
		const Root	   site = wallSite({8.0F, -1.0F}, {8.0F, 5.0F}, 2);
		const EntityID hauler = createTester({0.0F, 0.0F});
		pileAt(hauler, {2.0F, 0.0F}, "Stick", 2, 2);
		settle();
		ASSERT_TRUE(runUntil([&] { return task(hauler).chain.goodsTaken && task(hauler).navState == NavState::Traveling; }, 10.0F));
		const world::WorldPoint first = task(hauler).chain.stepTarget.position;
		const glm::vec2			held{4.0F, 0.0F};
		const auto				holdWhile = [&](const auto& isHeld) {
			 if (position(hauler).x > held.x && isHeld()) {
				 ecs::setPosition(*world, hauler, kLanding + held);
			 }
		};
		EXPECT_TRUE(runUntil(
			[&] {
				holdWhile([&] { return isSentTo(hauler, first, 0.1F); });
				return position(hauler).x > 6.0F && task(hauler).chain.stepTarget.entity() == site.site;
			},
			60.0F
		)) << "offered the same place for ever";
		EXPECT_TRUE(runUntil(
			[&] {
				holdWhile([] { return true; });
				return hasVerdict(hauler, verdictKeyOf(EntityKey{site.site}, fromLanding(8.0F, 2.0F))) && !running(hauler, "haul_from_pile") &&
					   !running(hauler, "deliver_carried");
			},
			180.0F
		)) << "the site was never given up";
		EXPECT_EQ(deliveredTo(site, "Stick"), 0U);
	}

	// Held short of the middle, where he was sent first, he still has the wall's other places.
	TEST_F(ChainDeliveryTest, AHaulerHeldShortOfTheMiddleOfASiteGoesToAnotherPlace) {
		// Well inside a place key's cell, so the spot he is sent to has the key the site's own place has.
		const auto isInsideACell = [](float aside) {
			return std::ranges::all_of(std::array{-0.01F, 0.01F}, [&](float off) {
				return placeKey(fromLanding(8.0F + aside + off, aside), 0) == placeKey(fromLanding(8.0F + aside, aside), 0) &&
					   placeKey(fromLanding(8.0F + aside, aside + off), 0) == placeKey(fromLanding(8.0F + aside, aside), 0);
			});
		};
		const std::array asides{0.0F, 0.02F, 0.04F, 0.06F, 0.08F};
		const auto		 aside = std::ranges::find_if(asides, isInsideACell);
		ASSERT_NE(aside, asides.end());
		const glm::vec2 centre{8.0F + *aside, *aside};
		const Root		site = wallSite(centre - glm::vec2{0.0F, 3.0F}, centre + glm::vec2{0.0F, 3.0F}, 2);
		const EntityID	hauler = createTester({0.0F, centre.y});
		pileAt(hauler, {2.0F, centre.y}, "Stick", 2, 2);
		settle();
		ASSERT_TRUE(runUntil([&] { return task(hauler).chain.goodsTaken && task(hauler).navState == NavState::Traveling; }, 10.0F));
		const world::WorldPoint middle = fromLanding(centre.x, centre.y);
		ASSERT_TRUE(isSentTo(hauler, middle, 0.05F));
		bool isGivenUp = false;
		EXPECT_TRUE(runUntil(
			[&] {
				if (position(hauler).x > 4.0F && isSentTo(hauler, middle, SourceReachMemo::kSamePlaceMeters)) {
					ecs::setPosition(*world, hauler, kLanding + glm::vec2{4.0F, centre.y});
				}
				isGivenUp = isGivenUp || hasVerdict(hauler, verdictKeyOf(EntityKey{site.site}, middle));
				return deliveredTo(site, "Stick") > 0U;
			},
			60.0F
		)) << "he never went to another place";
		EXPECT_FALSE(isGivenUp) << "after one place of several";
	}

	// The connectivity epoch moving every few seconds, as in a busy colony, doesn't bring back the places he tried first.
	TEST_F(ChainDeliveryTest, AHaulerHeldShortOfEveryPlaceLetsTheSiteGoWhileTheGroundKeepsChanging) {
		const Root					  site = wallSite({8.0F, -1.0F}, {8.0F, 5.0F}, 2);
		const EntityID				  hauler = createTester({0.0F, 0.0F});
		const construction::OpeningId farDoor = lockedDoorFarOff();
		pileAt(hauler, {2.0F, 0.0F}, "Stick", 2, 2);
		settle();
		std::set<std::uint64_t> epochs;
		int						update = 0;
		EXPECT_TRUE(runUntil(
			[&] {
				turnTheKeyNowAndThen(farDoor, ++update);
				epochs.insert(nav->connectivityEpoch());
				if (position(hauler).x > 4.0F) {
					ecs::setPosition(*world, hauler, kLanding + glm::vec2{4.0F, 0.0F});
				}
				return hasVerdict(hauler, verdictKeyOf(EntityKey{site.site}, fromLanding(8.0F, 2.0F)));
			},
			180.0F
		)) << "he goes between the same places for ever";
		EXPECT_GT(epochs.size(), 5U);
	}

	// On the site already he puts them down where he stands, though he was held short of a place beside it a moment ago.
	TEST_F(ChainDeliveryTest, AHaulerOnTheSiteDeliversWhereHeStandsBesideAPlaceHeTried) {
		const Root	   site = squareSite(2);
		const EntityID hauler = createTester({8.0F, 0.0F});
		pileAt(hauler, {9.0F, 0.0F}, "Stick", 2, 2);
		// Wherever he lifts them from, he tried a place within kSamePlaceMeters of it.
		for (int column = -6; column <= 6; ++column) {
			for (int row = -6; row <= 6; ++row) {
				const world::WorldPoint place = fromLanding(9.0F + 0.3F * static_cast<float>(column), 0.3F * static_cast<float>(row));
				EXPECT_TRUE(world->getComponent<SourceReachMemo>(hauler)->noteTried(site.site, place, 0));
			}
		}
		settle();
		EXPECT_LT(glm::distance(standsAsHeDelivers(hauler, site), glm::vec2{9.0F, 0.0F}), 1.0F) << "he walked off to the middle";
	}

	// A floor round a courtyard: from the courtyard he delivers at its side, and the courtyard is no part of the floor.
	TEST_F(ChainDeliveryTest, AFloorRoundACourtyardTakesADeliveryFromInsideIt) {
		const Root	   site = foundationSite(construction::test::courtyardFloor(), {2.0F, 7.0F}, 2);
		const EntityID hauler = createTester({6.0F, 8.0F});
		pileAt(hauler, {6.5F, 8.0F}, "Stick", 2, 2);
		settle();
		const glm::vec2 stood = standsAsHeDelivers(hauler, site);
		EXPECT_NEAR(stood.x, 8.5F, 0.5F);
		EXPECT_NEAR(stood.y, 8.0F, 0.5F);
	}

	// A wall blueprint is delivered to at the nearest place along it, from whichever side he comes.
	TEST_F(ChainDeliveryTest, AWallTakesADeliveryAnywhereAlongIt) {
		const Root	   site = wallSite({6.0F, 0.0F}, {18.0F, 0.0F}, 2);
		const EntityID hauler = createTester({7.0F, 6.0F});
		pileAt(hauler, {7.0F, 5.0F}, "Stick", 2, 2);
		settle();
		const glm::vec2 stood = standsAsHeDelivers(hauler, site);
		EXPECT_NEAR(stood.x, 7.0F, 0.5F);
		EXPECT_NEAR(stood.y, 0.0F, 0.5F);
	}

	// Its one end against a built wall he stands behind, he goes round that wall rather than reaching through it.
	TEST_F(ChainDeliveryTest, AWallMeetingABuiltOneIsNotDeliveredToThroughIt) {
		wall({6.0F, -4.0F}, {6.0F, 6.0F}, construction::FoundationState::Built);
		const Root	   site = wallSite({6.0F, 0.0F}, {18.0F, 0.0F}, 2);
		const EntityID hauler = createTester({3.0F, 0.0F});
		pileAt(hauler, {5.0F, 0.0F}, "Stick", 2, 2);
		knowTheBuiltWalls(hauler);
		settle();
		const glm::vec2 stood = standsAsHeDelivers(hauler, site);
		EXPECT_GT(stood.x, 6.3F);
		EXPECT_LT(stood.x, 11.0F) << "short of its middle";
	}

	// So is one so short that its middle lies inside the built wall: he puts them down past its free end.
	TEST_F(ChainDeliveryTest, AShortWallLeavingABuiltOneIsNotDeliveredToThroughIt) {
		wall({6.0F, -8.0F}, {6.0F, 8.0F}, construction::FoundationState::Built, "Heavy");
		const Root	   site = wallSite({6.0F, 0.0F}, {6.25F, 0.433F}, 2, "Light"); // 30 degrees off its line
		const EntityID hauler = createTester({3.0F, 0.0F});
		pileAt(hauler, {4.0F, 0.0F}, "Stick", 2, 2);
		knowTheBuiltWalls(hauler);
		settle();
		const glm::vec2 stood = standsAsHeDelivers(hauler, site);
		EXPECT_GT(stood.x, 6.15F) << "through the built wall";
		EXPECT_LT(glm::distance(stood, {6.25F, 0.433F}), 1.0F);
	}

	// With no place on its own side to stand, it is still delivered to, from the other side, as a site by its middle is.
	TEST_F(ChainDeliveryTest, AShortWallWithNowhereToStandOnItsOwnSideIsStillDeliveredTo) {
		wall({6.0F, -8.0F}, {6.0F, 8.0F}, construction::FoundationState::Built, "Heavy");
		const Root	   site = wallSite({6.0F, 0.0F}, {6.25F, 0.433F}, 2, "Light");
		const EntityID hauler = createTester({3.0F, 0.0F});
		pileAt(hauler, {4.0F, 0.0F}, "Stick", 2, 2);
		knowTheBuiltWalls(hauler);
		assets::AssetDefinition def;
		def.defName = "Test_Block";
		def.setCollision(0, {.type = assets::CollisionShapeType::Rect, .halfExtentsMeters = {2.0F, 9.0F}});
		assets::AssetRegistry::Get().registerTestDefinition(std::move(def));
		const EntityID block = world->createEntity();
		ecs::setPosition(*world, block, fromLanding(8.2F, 0.0F));
		world->addComponent<Appearance>(block, Appearance{"Test_Block"});
		settle();
		const glm::vec2 stood = standsAsHeDelivers(hauler, site);
		EXPECT_LT(stood.x, 6.0F);
		EXPECT_LT(glm::distance(stood, {6.0F, 0.0F}), 1.0F);
	}

	// A site nobody can get to is gone over once for the ground they stand on, not at every decision, and again once the
	// ground changes.
	TEST_F(ChainDeliveryTest, ASiteNobodyCanReachIsGoneOverOnceUntilTheGroundChanges) {
		const Root site = foundationSite({construction::test::boxRing({10000, -2000}, {14000, 2000}), {}}, {12.0F, 0.0F}, 2);
		std::vector<EntityID> haulers;
		for (const float y : {-2.0F, 0.0F, 2.0F}) {
			haulers.push_back(createTester({0.0F, y}));
			pileAt(haulers.back(), {3.0F, y}, "Stick", 2, 2);
		}
		const std::vector<EntityID> things = shutOff({12.0F, 0.0F}, 3.0F);
		settle();
		ASSERT_FALSE(nav->connected(kLanding, fromLanding(12.0F, 0.0F)));
		// Wandering, they see more ground, and each time the mesh takes it in the site is gone over again.
		uint64_t	  decisions = 0;
		uint64_t	  meshes = 0;
		std::uint64_t mesh = 0;
		for (int tick = 0; tick < static_cast<int>(5.0F / kTick); ++tick) {
			for (const EntityID hauler : haulers) {
				decideAtOnce(hauler);
				++decisions;
			}
			world->update(kTick);
			meshes += nav->navMesh().epoch() != mesh ? 1 : 0;
			mesh = nav->navMesh().epoch();
		}
		const uint64_t scans = ai->deliveryReach().scans();
		EXPECT_GT(scans, 0U) << "nobody was offered the delivery";
		EXPECT_LE(scans, meshes);
		EXPECT_LT(meshes * 10, decisions) << "the mesh moved too often to tell";
		std::vector<EntityID> suppliers;
		ai->listWhoCanSupply(site.site, fromLanding(12.0F, 0.0F), suppliers);
		EXPECT_TRUE(suppliers.empty());
		EXPECT_EQ(ai->deliveryReach().scans(), scans) << "the offer's answer is not shared";

		for (const EntityID thing : things) {
			world->destroyEntity(thing);
		}
		EXPECT_TRUE(runUntil([&] { return deliveredTo(site, "Stick") == 2U; }, 60.0F)) << "still taken as out of reach";
	}

	// In a passage too narrow to stand in, a wall is delivered to from the passage's doorway alone, far from the nearest of its
	// places to him: out of reach while the door is locked, and only so long.
	TEST_F(ChainDeliveryTest, ASiteOutOfReachBehindALockedDoorIsInReachOnceItIsUnlocked) {
		const auto built = construction::FoundationState::Built;
		const construction::SegmentId front = wall({2.0F, 0.0F}, {8.0F, 0.0F}, built);
		wall({8.0F, 0.0F}, {8.0F, 0.7F}, built);
		wall({8.0F, 0.7F}, {2.0F, 0.7F}, built);
		wall({2.0F, 0.7F}, {2.0F, 0.0F}, built);
		const construction::OpeningId door = construction.addOpening(front, 0.5F, "Door", "Wood", "Regular");
		ASSERT_NE(door, construction::kInvalidOpening);
		ASSERT_TRUE(construction.setOpeningState(door, built));
		const Root	   site = wallSite({2.3F, 0.35F}, {7.7F, 0.35F}, 2);
		const EntityID hauler = createTester({2.5F, -3.0F});
		settle();

		const auto takeUpLocks = [&] {
			nav->update(kTick);
			nav->endTick();
		};
		const world::WorldPoint from = kLanding + position(hauler);
		const Deliverer			who{.position = from, .label = nav->componentAt(from), .radiusMeters = 0.3F};
		DeliveryReach			reach;
		const auto isInReach = [&] {
			return reach.nearestStand(*world, &construction, *nav, site.site, fromLanding(5.0F, 0.35F), who).has_value();
		};
		ASSERT_TRUE(construction.setDoorSetting(door, construction::DoorSetting::LockedClosed));
		takeUpLocks();
		const std::uint64_t mesh = nav->navMesh().epoch();
		ASSERT_FALSE(isInReach());
		ASSERT_FALSE(isInReach());
		EXPECT_EQ(reach.scans(), 1U) << "gone over again with nothing changed";

		ASSERT_TRUE(construction.setDoorSetting(door, construction::DoorSetting::Ordinary));
		takeUpLocks();
		ASSERT_EQ(nav->navMesh().epoch(), mesh) << "test setup: the mesh changed";
		EXPECT_TRUE(isInReach()) << "still taken as out of reach";
	}

	// One side of it shut in by walls he knows, he delivers from the other.
	TEST_F(ChainDeliveryTest, AWallWithOneSideShutOffIsDeliveredToFromTheOther) {
		const Root	   site = wallSite({6.0F, 0.0F}, {18.0F, 0.0F}, 2);
		const EntityID hauler = createTester({7.0F, 6.0F});
		pileAt(hauler, {7.0F, 5.0F}, "Stick", 2, 2);
		memory(hauler).rememberSegment(static_cast<std::uint64_t>(wall({4.0F, 0.6F}, {20.0F, 0.6F}, construction::FoundationState::Built)));
		settle();
		EXPECT_LT(standsAsHeDelivers(hauler, site).y, 0.45F);
	}

	// Past his pickup, walled off from the storage container by walls he knows: the decision his failed route has at once
	// lets the delivery go, the goods kept and nothing claimed toward the storage container. Once the walls are down and he
	// sees it, he carries in exactly what it asks.
	TEST_F(ChainMeshPullTest, APickupWalledOffFromItsStorageContainerLetsTheDeliveryGoAndTakesItUpOnceTheWayOpens) {
		const glm::vec2	  stockPosition{8.0F, 0.0F};
		const EntityID	  hauler = createTester({-7.0F, 0.0F});
		const StorageRoot stock = ruledRoot(hauler, stockPosition, "Stick", 0, StoragePriority::Medium, 3);
		pileAt(hauler, {-6.0F, 0.0F}, "Stick", 3, 3);
		settle();
		ASSERT_TRUE(runUntil([&] { return running(hauler, "haul_from_pile") && carried(hauler, "Stick") == 3U; }, 5.0F));
		ASSERT_EQ(task(hauler).navState, NavState::Traveling);
		const auto stocked = [&] { return world->getComponent<Inventory>(stock.container)->getQuantity("Stick"); };

		const std::vector<construction::SegmentId> ring = knownRing(hauler, stockPosition, 2.0F);
		ASSERT_TRUE(runUntil([&] { return !running(hauler, "haul_from_pile"); }, 10.0F)) << "the route through the known walls never failed";

		for (int tick = 0; tick < 50; ++tick) {
			world->update(kTick);
			ASSERT_FALSE(running(hauler, "haul_from_pile") || running(hauler, "deliver_carried")) << "tick " << tick;
			ASSERT_EQ(carried(hauler, "Stick"), 3U) << "tick " << tick;
			ASSERT_EQ(claimsHeldBy(hauler), 0U) << "tick " << tick;
			ASSERT_EQ(ai->claimIndex().inFlight(stock.goal, id("Stick"), {}), 0U) << "tick " << tick;
		}

		takeDown(hauler, ring);
		ASSERT_TRUE(runUntil([&] { return running(hauler, "deliver_carried"); }, 5.0F)) << "once the way was open he never took the delivery up";
		ASSERT_TRUE(runUntil([&] { return stocked() >= 3U; }, 30.0F)) << "he never delivered once the walls were down";
		run(1.0F);
		EXPECT_EQ(stocked(), 3U);
		EXPECT_EQ(carried(hauler, "Stick"), 0U);
	}

	// Gathering, his route to the next tree fails on walls he knows. His carry-in takes the goods he has on under the
	// gathering's instance, claimed as they were (not the uncut yield); the tree is free, another colonist cuts it, and the
	// storage container gets all it asks with nothing dropped.
	TEST_F(ChainMeshPullTest, ARouteFailureMidGatheringCarriesInWhatHeHasAndFreesTheTree) {
		const glm::vec2	  next{6.0F, 0.0F};
		const EntityID	  stuck = createTester({0.0F, 0.0F});
		const StorageRoot stock = ruledRoot(stuck, {0.0F, 12.0F}, "Stick", 0, StoragePriority::Medium, 6);
		remember(stuck, {2.0F, 0.0F}, "StickTree", assets::CapabilityType::Harvestable);
		const ChainTarget nextTree = remember(stuck, next, "StickTree", assets::CapabilityType::Harvestable);
		knownRing(stuck, next, 1.5F);
		settle();
		ASSERT_TRUE(
			runUntil([&] { return running(stuck, "cut_and_deliver") && task(stuck).chain.source.identity == nextTree.identity; }, 10.0F)
		) << "the first cut never landed and handed its goods to the next";
		const uint64_t gathering = task(stuck).instanceId;
		ASSERT_TRUE(runUntil([&] { return running(stuck, "deliver_carried"); }, 10.0F)) << "his route through the walls he knows never failed";
		EXPECT_TRUE(hasVerdict(stuck, std::get<PlaceKey>(nextTree.identity)));
		EXPECT_EQ(task(stuck).instanceId, gathering) << "the carry-in did not take the goods on under the gathering's instance";
		EXPECT_EQ(ai->claimIndex().inFlight(stock.goal, id("Stick"), {}), 3U) << "what he carries, not the uncut yield";
		EXPECT_EQ(ai->claimIndex().inboundItems(stock.container, id("Stick"), {}), 3U);

		const EntityID other = createTester({5.0F, 0.0F});
		remember(other, next, "StickTree", assets::CapabilityType::Harvestable);
		ASSERT_TRUE(runUntil([&] { return running(other, "cut_and_deliver"); }, 1.0F)) << "the tree he could not reach is not offered";
		EXPECT_EQ(task(other).chain.source.identity, nextTree.identity);
		const auto stocked = [&] { return world->getComponent<Inventory>(stock.container)->getQuantity("Stick"); };
		ASSERT_TRUE(runUntil([&] { return stocked() >= 6U && carried(stuck, "Stick") + carried(other, "Stick") == 0U; }, 60.0F))
			<< "stocked " << stocked();
		EXPECT_EQ(stocked(), 6U);
		EXPECT_TRUE(dropped.empty());
	}

	// Two piles beside him whose site, 1.8 km off (within his work-distance limit) on ground no mover has meshed, is not connected to him: the pile option reads
	// NoSource, no route is asked for the site, and he goes on deciding.
	TEST_F(ChainMeshGatheringTest, APileWhoseSiteIsNotConnectedIsNotPicked) {
		const EntityID colonist = createTester({0.0F, 0.0F});
		const Root	   site = gatheringSite("Stick", 3, {1800.0F, 0.0F});
		pileAt(colonist, {10.0F, 0.0F}, "Stick", 3, 3);
		pileAt(colonist, {-10.0F, 0.0F}, "Stick", 3, 3);
		settle();
		ASSERT_TRUE(nav->connected(fromLanding(0.0F, 0.0F), fromLanding(10.0F, 0.0F)));
		ASSERT_TRUE(nav->connected(fromLanding(0.0F, 0.0F), fromLanding(-10.0F, 0.0F)));
		ASSERT_FALSE(nav->connected(fromLanding(0.0F, 0.0F), fromLanding(1800.0F, 0.0F)));
		const std::uint64_t refused = nav->routeStats().answeredAtOnce;
		auto				lastDecision = world->getComponent<DecisionTrace>(colonist)->evaluatedAt;
		int					decisions = 0;
		for (int tick = 0; tick < 100; ++tick) {
			world->update(kTick);
			EXPECT_FALSE(running(colonist, "haul_from_pile")) << "the pile was picked, tick " << tick;
			const auto decided = world->getComponent<DecisionTrace>(colonist)->evaluatedAt;
			decisions += decided != lastDecision ? 1 : 0;
			lastDecision = decided;
		}
		const std::vector<EvaluatedOption> piles = optionsOf(colonist, "gather_pile", site.goal);
		ASSERT_EQ(piles.size(), 1U);
		EXPECT_EQ(piles.front().status, OptionStatus::NoSource);
		EXPECT_EQ(deliveredTo(site, "Stick"), 0U);
		EXPECT_EQ(nav->routeStats().answeredAtOnce, refused) << "a route was asked for the site";
		EXPECT_GE(decisions, 10) << "he stopped deciding";
	}

	// The pile walk: the nearest pile not connected to him and a farther one connected, the walk passes the unconnected pile
	// over and the connected one is taken; no pile connected, a cut is taken, however much cheaper the pile looks.
	TEST_F(ChainMeshPullTest, AConnectedPileIsTakenPastAnUnconnectedOneAndNoneConnectedLeavesTheCut) {
		const glm::vec2	  unconnected{110.0F, 0.0F};
		const glm::vec2	  connected{-150.0F, 0.0F};
		const EntityID	  served = createTester({0.0F, 0.0F});
		ruledRoot(served, {0.0F, 6.0F}, "Stick", 0, StoragePriority::Medium, 3);
		pileAt(served, unconnected, "Stick", 3, 3);
		pileAt(served, connected, "Stick", 3, 3);
		meshBand(*world, {{0.0F, 0.0F}, connected});
		meshBand(*world, {unconnected});

		const EntityID	  unserved = createTester({0.0F, 300.0F});
		ruledRoot(unserved, {0.0F, 306.0F}, "Stick", 0, StoragePriority::Medium, 3);
		remember(unserved, {-140.0F, 300.0F}, "StickTree", assets::CapabilityType::Harvestable);
		pileAt(unserved, unconnected + glm::vec2{0.0F, 300.0F}, "Stick", 3, 3);
		meshBand(*world, {{0.0F, 300.0F}, {-140.0F, 300.0F}});
		meshBand(*world, {unconnected + glm::vec2{0.0F, 300.0F}});
		settle();
		ASSERT_LT(glm::distance(glm::vec2{0.0F, 0.0F}, unconnected), glm::distance(glm::vec2{0.0F, 0.0F}, connected))
			<< "the unconnected pile is not the nearer";
		ASSERT_TRUE(nav->isOnMesh(kLanding + unconnected));
		ASSERT_FALSE(nav->connected(fromLanding(0.0F, 0.0F), kLanding + unconnected));
		ASSERT_TRUE(nav->connected(fromLanding(0.0F, 0.0F), kLanding + connected));
		ASSERT_TRUE(nav->isOnMesh(fromLanding(0.0F, 300.0F)));
		ASSERT_FALSE(nav->connected(fromLanding(0.0F, 300.0F), kLanding + (unconnected + glm::vec2{0.0F, 300.0F})));
		world->update(kTick);

		ASSERT_TRUE(running(served, "haul_from_pile")) << "the connected pile was not taken";
		EXPECT_NEAR(world::offset(kLanding, task(served).chain.source.position).x, connected.x, kPlaceRoundingMeters) << "the unconnected pile was taken";
		EXPECT_TRUE(running(unserved, "cut_and_deliver")) << "a pile he is not connected to held the cut back";
	}

	// The data path's destination test (destinationReachable through resolveChainTarget): a site 0.3 m from the pile he
	// would take is reach-tested, so his route verdict on it passes the pile over; a site at the very point of the pile is
	// not tested, and the pile is offered whatever verdict the site holds.
	TEST_F(ChainMeshGatheringTest, ADestinationAStepFromTheFirstTargetIsReachTestedAndOneAtItIsNot) {
		const EntityID atPile = createTester({0.0F, 0.0F});
		const Root	   siteAtPile = gatheringSite("Stick", 3, {6.0F, 0.0F});
		pileAt(atPile, {6.0F, 0.0F}, "Stick", 3, 3);
		const EntityID besidePile = createTester({0.0F, 20.0F});
		const Root	   siteBesidePile = gatheringSite("Stick", 3, {6.0F, 20.0F});
		pileAt(besidePile, {6.3F, 20.0F}, "Stick", 3, 3);
		settle();
		recordVerdict(atPile, placeKey(fromLanding(6.0F, 0.0F), 0));
		recordVerdict(besidePile, placeKey(fromLanding(6.0F, 20.0F), 0));
		world->update(kTick);
		EXPECT_TRUE(offeredOf(atPile, "gather_pile", siteAtPile.goal).has_value()) << "a site at the pile's very point was reach-tested";
		const std::vector<EvaluatedOption> passed = optionsOf(besidePile, "gather_pile", siteBesidePile.goal);
		ASSERT_EQ(passed.size(), 1U);
		EXPECT_EQ(passed.front().status, OptionStatus::NoSource) << "a site a step from the pile was not reach-tested";
	}

	// A walking pull whose source storage container he can no longer reach (walls he knows go up round it): its route
	// fails, the pull ends before it withdraws with its claims gone, and no pull from that source is offered while the
	// verdict holds.
	TEST_F(ChainMeshPullTest, AWalkingPullWhoseSourceBecomesUnreachableEndsAndHoldsNothing) {
		const EntityID	  colonist = createTester();
		const glm::vec2	  sourcePosition{4.0F, 0.0F};
		const EntityID	  low = ruledContainer(colonist, sourcePosition, "Stick", 6, StoragePriority::Low);
		const StorageRoot high = ruledRoot(colonist, {0.0F, 8.0F}, "Stick", 0, StoragePriority::High);
		settle();
		ASSERT_TRUE(runUntil([&] { return running(colonist, "pull_from_container"); }, 1.0F));
		const uint64_t instance = task(colonist).instanceId;
		const PlaceKey sourceKey = std::get<StorageContainerKey>(task(colonist).chain.stepTarget.identity).place;
		ASSERT_EQ(task(colonist).chain.stepTarget.entity(), low);
		ASSERT_FALSE(indexedClaims(instance).empty());

		knownRing(colonist, sourcePosition, 1.5F);
		ASSERT_TRUE(runUntil([&] { return !running(colonist, "pull_from_container"); }, 10.0F)) << "his route through the walls he knows never failed";
		EXPECT_FALSE(task(colonist).chain.goodsTaken);
		EXPECT_TRUE(hasVerdict(colonist, sourceKey));
		EXPECT_TRUE(indexedClaims(instance).empty()) << "the ended pull still holds its source";
		for (int tick = 0; tick < 20; ++tick) {
			world->update(kTick);
			ASSERT_FALSE(running(colonist, "pull_from_container")) << "tick " << tick;
		}
		EXPECT_FALSE(offeredOf(colonist, "pull_up", high.goal).has_value());
		EXPECT_EQ(world->getComponent<Inventory>(low)->getQuantity("Stick"), 6U);
		EXPECT_EQ(world->getComponent<Inventory>(high.container)->getQuantity("Stick"), 0U);
	}

	// --- A failed route past a gathering's pickup, provisions and equipment, the work gates, and a suspended record ---

	// A gathering's pickup past its take whose route to the site stands failed (as failRoute leaves it, its prompt decision
	// had): the index still reads what he carries as on its way, so another colonist is not offered a fetch for it, and once
	// he routes again the site gets exactly what it needs.
	TEST_F(ChainGatheringTest, AGatheringPickupWhoseRouteFailsPastItsTakeKeepsItsCargoClaimed) {
		const EntityID hauler = createTester({0.0F, 0.0F});
		const Root	   site = gatheringSite("Stick", 3, {0.0F, 6.0F});
		pileAt(hauler, {3.0F, 0.0F}, "Stick", 3, 3);
		world->update(kTick);
		ASSERT_TRUE(running(hauler, "haul_from_pile"));
		ASSERT_TRUE(runUntil([&] { return task(hauler).chain.goodsTaken; }));
		ASSERT_EQ(ecs::availableQuantity(inventory(hauler), "Stick"), 3U);

		Task& failed = task(hauler);
		failed.navState = NavState::CantFindWayTo;
		failed.routeFailureDecided = true;
		failed.restartDecisionTimer();
		world->getComponent<MovementTarget>(hauler)->active = false;
		const EntityID other = createTester({-3.0F, 0.0F});
		pileAt(other, {-4.0F, 0.0F}, "Stick", 3, 3);
		world->update(kTick);
		ASSERT_TRUE(running(hauler, "haul_from_pile")) << "the failed pickup did not stand while the other colonist decided";
		EXPECT_FALSE(running(other, "haul_from_pile")) << "the other colonist fetched what the hauler carries";
		EXPECT_EQ(ai->claimIndex().inFlight(site.goal, id("Stick"), {}), 3U) << "the carried sticks are not on their way";
		EXPECT_EQ(ai->claimIndex().inboundItems(site.site, id("Stick"), {}), 3U);

		decideAtOnce(hauler);
		world->update(kTick);
		EXPECT_NE(task(hauler).navState, NavState::CantFindWayTo) << "with no verdict his next decision did not route the delivery again";
		EXPECT_EQ(ai->claimIndex().inFlight(site.goal, id("Stick"), {}), 3U) << "more or less than he carries";
		ASSERT_TRUE(runUntil([&] { return deliveredTo(site, "Stick") >= 3U; }, 30.0F));
		run(1.0F);
		EXPECT_EQ(deliveredTo(site, "Stick"), 3U);
	}

	// --- Whose a thing is ------------------------------------------------------------------------------------------

	/// ChainPullTest whose colonists have hatchets, some of them owned: a hatchet is an item that is its own thing.
	class ChainOwnerTest : public ChainPullTest {
	  protected:
		void SetUp() override {
			// Before the queries are compiled: a folder load gives every definition a new id.
			assets::AssetRegistry::Get().loadDefinitionsFromFolder(
				(test_support::repoRoot() / "assets" / "world" / "garments" / "Shirt").string(), assets::AssetChecks::Authoring
			);
			ASSERT_NE(assets::AssetRegistry::Get().getDefinition("Shirt"), nullptr);
			ChainPullTest::SetUp();
			followDestroyedHoldersAndOwners(*world);
			assets::AssetDefinition hatchet = *assets::AssetRegistry::Get().getDefinition("Hatchet");
			hatchet.category = assets::ItemCategory::Tool;
			hatchet.toolType = "Hatchet";
			assets::AssetRegistry::Get().registerTestDefinition(std::move(hatchet));
			ana = createWanderer({0.0F, 0.0F}, "Ana");
			bo = createWanderer({0.0F, 1.0F}, "Bo");
		}

		EntityID createWanderer(glm::vec2 at, const char* name) {
			const EntityID entity = createColonist(at);
			world->addComponent<Colonist>(entity, Colonist{name});
			return entity;
		}

		/// A hatchet of `owner`'s on the ground at `at`, which both of them remember; its id.
		EntityID hatchetAt(glm::vec2 at, EntityID owner) {
			EntityID pile = kInvalidEntity;
			pileAt(ana, at, "Hatchet", 1, 1, &pile);
			remember(bo, at, "Hatchet", assets::CapabilityType::Carryable);
			const EntityID hatchet = world->getComponent<ResourceStack>(pile)->uniqueItem;
			setOwner(*world, hatchet, owner);
			return hatchet;
		}

		/// A storage container at `at`, which both remember, holding a hatchet for each of `owners`; their ids.
		std::vector<EntityID> hatchetsStoredAt(glm::vec2 at, const std::vector<EntityID>& owners, EntityID& container) {
			container = ruledContainer(ana, at, "Hatchet", 0, StoragePriority::Low);
			remember(bo, at, "StorageContainer", assets::CapabilityType::Storage);
			std::vector<EntityID> hatchets;
			for (const EntityID owner : owners) {
				Goods hatchet = makeGoods(*world, "Hatchet", 1);
				hatchets.push_back(hatchet.uniqueItems().front());
				setOwner(*world, hatchets.back(), owner);
				EXPECT_TRUE(inventory(container).addItem(std::move(hatchet)).empty());
			}
			storageChanged(*world);
			return hatchets;
		}

		/// A hatchet of `owner`'s on the ground at `at` that `colonist` alone knows of, as the fixture's placed world has
		/// more of anything remembered; its id.
		EntityID hatchetKnownTo(EntityID colonist, glm::vec2 at, EntityID owner) {
			EntityID pile = kInvalidEntity;
			pileAt(colonist, at, "Hatchet", 1, 1, &pile);
			const EntityID hatchet = world->getComponent<ResourceStack>(pile)->uniqueItem;
			setOwner(*world, hatchet, owner);
			return hatchet;
		}

		/// What the decision has a colonist set down is kept, by id, and leaves the world.
		void keepWhatIsSetDown() {
			ai->setDropResourceCallback([this](Goods goods, world::WorldPoint, world::WorldPoint) {
				setDown.insert(setDown.end(), goods.uniqueItems().begin(), goods.uniqueItems().end());
				spend(*world, std::move(goods));
			});
		}

		/// The hatchet `colonist` ends a fetch with; kInvalidEntity for a fetch that found none for them.
		EntityID fetched(EntityID colonist) {
			if (!startChainAt(colonist, "fetch_hatchet", 0, {})) {
				return kInvalidEntity;
			}
			EXPECT_TRUE(runUntil([&] { return !running(colonist, "fetch_hatchet"); }));
			return hatchetOf(colonist);
		}

		/// The hatchet in `colonist`'s hands or pack; kInvalidEntity with none.
		[[nodiscard]] EntityID hatchetOf(EntityID colonist) {
			if (const EntityID held = inHand(colonist); held != kInvalidEntity) {
				return held;
			}
			for (const ItemStack& slot : inventory(colonist).items) {
				if (slot.defName == "Hatchet") {
					return slot.uniqueItem;
				}
			}
			return kInvalidEntity;
		}

		[[nodiscard]] EntityID inHand(EntityID colonist) {
			for (const auto& hand : {inventory(colonist).rightHand, inventory(colonist).leftHand}) {
				if (hand.has_value() && hand->defName == "Hatchet") {
					return hand->uniqueItem;
				}
			}
			return kInvalidEntity;
		}

		/// A shared hatchet, or another unique item, put in `colonist`'s pack; its id.
		EntityID stackInPack(EntityID colonist, const std::string& defName = "Hatchet") {
			Goods		   thing = makeGoods(*world, defName, 1);
			const EntityID item = thing.uniqueItems().front();
			EXPECT_TRUE(inventory(colonist).addItem(std::move(thing)).empty());
			return item;
		}

		EntityID			  ana = kInvalidEntity;
		EntityID			  bo = kInvalidEntity;
		std::vector<EntityID> setDown;
	};

	// Ana's lies past the shared one and she walks to it; Bo passes the nearer one, hers, by for the shared one. Her own is
	// worth 20 m of walking and no more.
	TEST_F(ChainOwnerTest, EachReachesForTheirOwnAndLeavesSomebodyElses) {
		const EntityID shared = hatchetAt({6.0F, 0.0F}, kInvalidEntity);
		const EntityID hers = hatchetAt({8.0F, 0.0F}, ana);
		EXPECT_EQ(fetched(ana), hers);
		EXPECT_EQ(fetched(bo), shared);

		const EntityID second = hatchetAt({3.0F, 0.0F}, ana);
		const EntityID bystander = createWanderer({0.0F, 0.0F}, "Cy");
		remember(bystander, {3.0F, 0.0F}, "Hatchet", assets::CapabilityType::Carryable);
		EXPECT_EQ(fetched(bystander), kInvalidEntity) << "the only one there is Ana's";
		EXPECT_EQ(ownerOf(*world, second), ana);

		const EntityID dee = createWanderer({0.0F, 20.0F}, "Dee");
		const EntityID atHand = hatchetKnownTo(dee, {2.0F, 20.0F}, kInvalidEntity);
		hatchetKnownTo(dee, {40.0F, 20.0F}, dee);
		EXPECT_EQ(fetched(dee), atHand) << "her own is too far to be worth it";
		EXPECT_TRUE(uniqueItemFaults(*world).empty());
	}

	// A take of her own holds that item and no share of the container, so the shared ones beside it stay open to Bo.
	TEST_F(ChainOwnerTest, HerOwnComesOutOfAContainerByItsIdWithAClaimOnItAlone) {
		EntityID					container = kInvalidEntity;
		const std::vector<EntityID> hatchets = hatchetsStoredAt({5.0F, 0.0F}, {kInvalidEntity, ana}, container);
		ASSERT_TRUE(startChainAt(ana, "fetch_hatchet", 0, {}));
		EXPECT_EQ(task(ana).chain.stepTarget.uniqueItem, hatchets[1]);
		ASSERT_EQ(task(ana).claims.size(), 1U);
		EXPECT_EQ(task(ana).claims.begin()->kind(), ClaimKind::Use);
		EXPECT_EQ(task(ana).claims.begin()->target(), ClaimTarget::entity(hatchets[1]));
		ASSERT_TRUE(startChainAt(bo, "fetch_hatchet", 0, {}));
		EXPECT_EQ(task(bo).chain.stepTarget.uniqueItem, kInvalidEntity);
		EXPECT_EQ(claimed(task(bo), ClaimKind::SourceQuantity), 1U);
		ASSERT_TRUE(runUntil([&] { return !running(ana, "fetch_hatchet") && !running(bo, "fetch_hatchet"); }));
		EXPECT_EQ(hatchetOf(ana), hatchets[1]);
		EXPECT_EQ(hatchetOf(bo), hatchets[0]);
		EXPECT_TRUE(task(ana).claims.empty());
		EXPECT_TRUE(uniqueItemFaults(*world).empty());
	}

	// Taken from her while she walks to it, or as she bends down: she ends without it.
	TEST_F(ChainOwnerTest, AThingGivenToAnotherOnTheWayIsNotTaken) {
		const EntityID shared = hatchetAt({6.0F, 0.0F}, kInvalidEntity);
		ASSERT_TRUE(startChainAt(ana, "fetch_hatchet", 0, {}));
		run(0.5F);
		ASSERT_FALSE(action(ana).isActive());
		setOwner(*world, shared, bo);
		ASSERT_TRUE(runUntil([&] { return !running(ana, "fetch_hatchet"); }));
		EXPECT_EQ(hatchetOf(ana), kInvalidEntity);

		const EntityID hers = hatchetAt({4.0F, 0.0F}, ana);
		ASSERT_TRUE(startChainAt(ana, "fetch_hatchet", 0, {}));
		ASSERT_TRUE(runUntil([&] { return action(ana).isActive(); }));
		setOwner(*world, hers, bo);
		ASSERT_TRUE(runUntil([&] { return !running(ana, "fetch_hatchet"); }));
		EXPECT_EQ(hatchetOf(ana), kInvalidEntity);

		EXPECT_EQ(fetched(bo), hers) << "the nearer of his two";
		EXPECT_EQ(ownerOf(*world, shared), bo);
		EXPECT_TRUE(uniqueItemFaults(*world).empty());
	}

	// One item by its id, wherever it is: on the ground, in a container, in his own pack, on his belt.
	TEST_F(ChainOwnerTest, OneItemIsFetchedByItsIdWhereverItLies) {
		const auto& registry = assets::AssetRegistry::Get();
		const auto	fetchItself = [&](EntityID colonist, EntityID item) {
			 const std::optional<ChainTarget> target = targetOfItem(*world, registry, colonist, item);
			 ASSERT_TRUE(target.has_value());
			 ASSERT_TRUE(startChainAt(colonist, "take_target", 0, *target));
			 ASSERT_TRUE(running(colonist, "take_target"));
			 ASSERT_EQ(task(colonist).claims.size(), 1U) << "the item, and no share of where it lies";
			 EXPECT_EQ(task(colonist).claims[0].kind(), ClaimKind::Use);
			 EXPECT_EQ(task(colonist).claims[0].target(), ClaimTarget::entity(item));
			 ASSERT_TRUE(runUntil([&] { return !running(colonist, "take_target"); }));
			 EXPECT_TRUE(holdsItem(inventory(colonist), item));
		};
		hatchetAt({3.0F, 0.0F}, kInvalidEntity);
		fetchItself(ana, hatchetAt({3.0F, 2.0F}, ana));
		EntityID					container = kInvalidEntity;
		const std::vector<EntityID> stored = hatchetsStoredAt({5.0F, 3.0F}, {kInvalidEntity, kInvalidEntity, kInvalidEntity}, container);
		fetchItself(bo, stored[1]);
		EXPECT_TRUE(holdsItem(inventory(container), stored[0])) << "that one and no other";
		EXPECT_TRUE(holdsItem(inventory(container), stored[2]));

		const EntityID				cy = createWanderer({0.0F, 5.0F}, "Cy");
		const std::vector<EntityID> packed = {stackInPack(cy), stackInPack(cy)};
		setOwner(*world, packed[0], cy);
		fetchItself(cy, packed[0]);
		EXPECT_EQ(inHand(cy), packed[0]) << "out of the pack";
		EXPECT_TRUE(holdsItem(inventory(cy), packed[1]));
		ASSERT_TRUE(inventory(cy).stowToBelt(takeItem(inventory(cy), packed[1])).empty());
		ASSERT_TRUE(inventory(cy).stowToBackpack(inventory(cy).rightHand));
		ASSERT_EQ(inHand(cy), kInvalidEntity);
		fetchItself(cy, packed[1]);
		EXPECT_EQ(inHand(cy), packed[1]) << "off the belt";

		EXPECT_FALSE(targetOfItem(*world, registry, ana, packed[1]).has_value()) << "in another colonist's hands";
		EXPECT_FALSE(targetOfItem(*world, registry, ana, packed[0]).has_value()) << "somebody else's";
		EXPECT_TRUE(uniqueItemFaults(*world).empty());
	}

	// Two hatchets in a storage container, each claimed by its id: nobody is sent for one by name. With one let go, a take
	// by name gets that one, though a take by name starts from the other.
	TEST_F(ChainOwnerTest, AnItemClaimedByItsIdIsNotTakenByName) {
		EntityID					container = kInvalidEntity;
		const std::vector<EntityID> stored = hatchetsStoredAt({5.0F, 0.0F}, {kInvalidEntity, kInvalidEntity}, container);
		const EntityID				cy = createWanderer({-20.0F, 0.0F}, "Cy");
		const auto					goFor = [&](EntityID colonist, EntityID item) {
			 return startChainAt(colonist, "take_target", 0, *targetOfItem(*world, assets::AssetRegistry::Get(), colonist, item));
		};
		ASSERT_TRUE(goFor(cy, stored[1]));
		ASSERT_TRUE(goFor(ana, stored[0]));
		world->update(kTick);
		EXPECT_FALSE(startChainAt(bo, "fetch_hatchet", 0, {}));
		task(ana).clear();
		world->update(kTick);
		EXPECT_EQ(fetched(bo), stored[0]);
		ASSERT_TRUE(runUntil([&] { return !running(cy, "take_target"); }));
		EXPECT_EQ(hatchetOf(cy), stored[1]);

		// The same on the ground: Cy, from farther off, sets out for the one Bo was walking to, and Bo goes without.
		const EntityID loose = hatchetKnownTo(bo, {12.0F, 0.0F}, kInvalidEntity);
		remember(cy, {12.0F, 0.0F}, "Hatchet", assets::CapabilityType::Carryable);
		inventory(bo) = Inventory::createForColonist();
		ASSERT_TRUE(startChainAt(bo, "fetch_hatchet", 0, {}));
		ASSERT_TRUE(goFor(cy, loose));
		ASSERT_TRUE(runUntil([&] { return !running(cy, "take_target") && !running(bo, "fetch_hatchet"); }));
		EXPECT_EQ(hatchetOf(bo), kInvalidEntity);
		EXPECT_TRUE(holdsItem(inventory(cy), loose));
	}

	// Storage that wants hatchets gets the shared ones from the ground and from a lower storage container, and none of
	// Ana's from anywhere, her pack included, until they are nobody's.
	TEST_F(ChainOwnerTest, StorageNeverPullsWhatIsSomebodys) {
		const EntityID				hauler = createTester({0.0F, 2.0F});
		const EntityID				shared = hatchetKnownTo(hauler, {3.0F, 0.0F}, kInvalidEntity);
		const EntityID				hers = hatchetKnownTo(hauler, {2.0F, 0.0F}, ana);
		const EntityID				hisLoose = hatchetKnownTo(hauler, {1.0F, 0.0F}, hauler);
		EntityID					low = kInvalidEntity;
		const std::vector<EntityID> stored = hatchetsStoredAt({5.0F, 0.0F}, {ana, kInvalidEntity, hauler}, low);
		remember(hauler, {5.0F, 0.0F}, "StorageContainer", assets::CapabilityType::Storage);
		const EntityID	  his = stackInPack(hauler);
		const StorageRoot high = ruledRoot(hauler, {0.0F, 8.0F}, "Hatchet", 0, StoragePriority::High);
		setOwner(*world, his, hauler);
		const auto stocked = [&](EntityID hatchet) { return holdsItem(inventory(high.container), hatchet); };
		ASSERT_TRUE(runUntil([&] { return stocked(shared) && stocked(stored[1]); }, 60.0F));
		run(20.0F);
		EXPECT_FALSE(stocked(hers));
		EXPECT_FALSE(stocked(stored[0]));
		EXPECT_FALSE(stocked(hisLoose)) << "his own is no stock either";
		EXPECT_FALSE(stocked(stored[2]));
		EXPECT_TRUE(holdsItem(inventory(hauler), his)) << "his spare stays in his pack";
		EXPECT_EQ(offeredToward(hauler, high.goal), 0);

		// She dies, and the two she had are anybody's to put away.
		world->destroyEntity(ana);
		EXPECT_TRUE(runUntil([&] { return stocked(hers) && stocked(stored[0]); }, 60.0F));
		EXPECT_TRUE(uniqueItemFaults(*world).empty());
	}

	// Ana's hatchet counts toward a storage container's minimum: a low one that holds hers alone is not short, and draws the
	// shared one out of a higher one only once it wants two. The higher one gives it up though hers alone keeps its minimum.
	TEST_F(ChainOwnerTest, WhatIsSomebodysMeetsAMinimumToo) {
		const EntityID hauler = createTester({0.0F, 2.0F});
		const auto	   holding = [&](glm::vec2 at, StoragePriority priority, uint32_t minimum, const std::vector<EntityID>& owners) {
			const StorageRoot root = ruledRoot(hauler, at, "Hatchet", 0, priority, minimum);
			for (const EntityID owner : owners) {
				setOwner(*world, stackInPack(root.container), owner);
			}
			return root;
		};
		const StorageRoot low = holding({0.0F, 8.0F}, StoragePriority::Low, 1, {ana});
		const StorageRoot high = holding({4.0F, 0.0F}, StoragePriority::High, 1, {kInvalidEntity, ana});
		storageChanged(*world);
		run(5.0F);
		EXPECT_EQ(sharedQuantity(*world, inventory(high.container), "Hatchet"), 1U) << "the low one has its minimum";
		setMinimum(low.container, 2);
		ASSERT_TRUE(runUntil([&] { return sharedQuantity(*world, inventory(low.container), "Hatchet") == 1U; }, 60.0F));
		EXPECT_EQ(inventory(low.container).getQuantity("Hatchet"), 2U);
		EXPECT_EQ(inventory(high.container).getQuantity("Hatchet"), 1U) << "Ana's";
		EXPECT_TRUE(uniqueItemFaults(*world).empty());
	}

	// Fetched by its id for another storage container, a shared hatchet leaves the minimum as one fetched by name does, as
	// he sets out and as he lifts it. Ana's own counts toward the minimum.
	TEST_F(ChainOwnerTest, ATakeByIdForStorageLeavesTheMinimum) {
		EntityID					container = kInvalidEntity;
		const std::vector<EntityID> stored = hatchetsStoredAt({5.0F, 0.0F}, {kInvalidEntity, kInvalidEntity, ana}, container);
		const StorageRoot			high = ruledRoot(bo, {0.0F, 8.0F}, "Hatchet", 0, StoragePriority::High);
		const auto&					registry = assets::AssetRegistry::Get();
		const auto					takeable = [&](EntityID colonist, EntityID item, bool keepsMinimum) {
			 return takeableUnits(*world, actionSystem->loosePiles(), registry, *targetOfItem(*world, registry, colonist, item), keepsMinimum);
		};
		const auto goFor = [&](EntityID colonist, EntityID item) {
			const ChainGoal goal{.goalId = high.goal, .rootGoalId = high.goal, .item = id("Hatchet")};
			return startChainAt(colonist, "take_target", 0, *targetOfItem(*world, registry, colonist, item), {.goal = goal});
		};
		setMinimum(container, 2);
		EXPECT_EQ(takeable(bo, stored[0], true), 1U);
		setMinimum(container, 3);
		EXPECT_EQ(takeable(bo, stored[0], true), 0U);
		EXPECT_EQ(takeable(bo, stored[0], false), 1U);
		EXPECT_EQ(takeable(ana, stored[2], true), 0U);

		ASSERT_TRUE(goFor(bo, stored[0]));
		ASSERT_TRUE(runUntil([&] { return !running(bo, "take_target"); }));
		EXPECT_TRUE(holdsItem(inventory(container), stored[0])) << "the minimum was three when he got there";
		setMinimum(container, 2);
		ASSERT_TRUE(goFor(bo, stored[0]));
		ASSERT_TRUE(runUntil([&] { return action(bo).isActive(); }));
		setMinimum(container, 3);
		ASSERT_TRUE(runUntil([&] { return !running(bo, "take_target"); }));
		EXPECT_TRUE(holdsItem(inventory(container), stored[0])) << "raised as he bent down";
		setMinimum(container, 0);
		ASSERT_TRUE(goFor(ana, stored[2]));
		ASSERT_TRUE(runUntil([&] { return !running(ana, "take_target"); }));
		EXPECT_TRUE(holdsItem(inventory(ana), stored[2]));
		EXPECT_TRUE(uniqueItemFaults(*world).empty());
	}

	// Of two shirts in his pack the shared one goes to a storage container that takes shirts, and his own stays with him.
	TEST_F(ChainOwnerTest, HisOwnShirtStaysInHisPackWhenStorageTakesClothes) {
		const EntityID shared = stackInPack(bo, "Shirt");
		const EntityID his = stackInPack(bo, "Shirt");
		setOwner(*world, his, bo);
		const StorageRoot box = ruledRoot(bo, {0.0F, 8.0F}, "Shirt", 0, StoragePriority::High);
		ASSERT_TRUE(runUntil([&] { return holdsItem(inventory(box.container), shared); }, 60.0F));
		run(20.0F);
		EXPECT_TRUE(holdsItem(inventory(bo), his));
		EXPECT_EQ(offeredToward(bo, box.goal), 0);
		EXPECT_TRUE(uniqueItemFaults(*world).empty());
	}

	// Clothes given away stay on whoever wears them, and nobody is sent for them. Off, they are set down like anything else.
	TEST_F(ChainOwnerTest, NobodyTakesOffAShirtBecauseItWasGivenAway) {
		keepWhatIsSetDown();
		Goods		   goods = makeGoods(*world, "Shirt", 1);
		const EntityID shirt = goods.uniqueItems().front();
		ASSERT_TRUE(putOn(*world, bo, std::move(goods)).empty());
		const auto& registry = assets::AssetRegistry::Get();
		EXPECT_FALSE(targetOfItem(*world, registry, bo, shirt).has_value()) << "he has it on: there is nothing to fetch";
		setOwner(*world, shirt, ana);
		run(2.0F);
		EXPECT_EQ(wornItems(inventory(bo)), std::vector<EntityID>{shirt});
		EXPECT_EQ(ownerOf(*world, shirt), ana);
		EXPECT_FALSE(targetOfItem(*world, registry, ana, shirt).has_value());

		ASSERT_TRUE(inventory(bo).addItem(takeOff(*world, bo, shirt)).empty());
		ASSERT_TRUE(runUntil([&] { return !setDown.empty(); }));
		EXPECT_EQ(setDown, std::vector<EntityID>{shirt});
	}

	// Two shared ones to haul: one is given away while he walks to it, and Ana, who owns one where he goes next, dies as he
	// walks there. He leaves the first and takes the second, one at a time.
	TEST_F(ChainOwnerTest, AHaulFollowsWhoOwnsWhatWhileHeWalks) {
		const EntityID	  hauler = bo;
		const EntityID	  loose = hatchetKnownTo(hauler, {8.0F, 0.0F}, kInvalidEntity);
		const StorageRoot high = ruledRoot(hauler, {0.0F, 8.0F}, "Hatchet", 0, StoragePriority::High);
		const auto		  stocked = [&](EntityID hatchet) { return holdsItem(inventory(high.container), hatchet); };
		ASSERT_TRUE(runUntil([&] { return running(hauler, "haul_from_pile"); }));
		run(0.5F);
		ASSERT_FALSE(action(hauler).isActive());
		setOwner(*world, loose, createWanderer({0.0F, -10.0F}, "Cy"));
		run(15.0F);
		EXPECT_EQ(hatchetOf(hauler), kInvalidEntity);
		EXPECT_FALSE(stocked(loose));

		EntityID					low = kInvalidEntity;
		const std::vector<EntityID> stored = hatchetsStoredAt({8.0F, 4.0F}, {kInvalidEntity, ana}, low);
		ASSERT_TRUE(startChainAt(ana, "fetch_hatchet", 0, {}));
		ASSERT_EQ(task(ana).chain.stepTarget.uniqueItem, stored[1]);
		decideAtOnce(hauler);
		ASSERT_TRUE(runUntil([&] { return running(hauler, "withdraw_from_container"); }));
		ASSERT_TRUE(running(ana, "fetch_hatchet"));
		world->destroyEntity(ana);
		EXPECT_EQ(ownerOf(*world, stored[1]), kInvalidEntity);
		ASSERT_TRUE(runUntil([&] { return hatchetOf(hauler) != kInvalidEntity; }));
		EXPECT_EQ(sharedQuantity(*world, inventory(hauler), "Hatchet"), 1U) << "what he set out for and no more";
		EXPECT_TRUE(runUntil([&] { return stocked(stored[0]) && stocked(stored[1]); }, 60.0F));
		EXPECT_TRUE(uniqueItemFaults(*world).empty());
	}

	// Of two hatchets he has, one is his own kit and one is on its way to storage. Given the one he hauls, he sets it down,
	// his haul is over, and his kit stays his; given the kit instead, the haul goes on.
	TEST_F(ChainOwnerTest, GivingAwayWhatAHaulerCarriesEndsOnlyThatHaul) {
		keepWhatIsSetDown();
		for (const bool kitGiven : {false, true}) {
			SCOPED_TRACE(kitGiven ? "his kit is given away" : "what he hauls is given away");
			setDown.clear();
			const float		  south = kitGiven ? 40.0F : 0.0F;
			const EntityID	  hauler = createTester({0.0F, south});
			Goods			  hatchet = makeGoods(*world, "Hatchet", 1);
			const EntityID	  kit = hatchet.uniqueItems().front();
			ASSERT_TRUE(inventory(hauler).pickUp(std::move(hatchet)).empty());
			const EntityID	  hauled = hatchetKnownTo(hauler, {3.0F, south}, kInvalidEntity);
			const StorageRoot high = ruledRoot(hauler, {0.0F, south + 8.0F}, "Hatchet", 0, StoragePriority::High);
			ASSERT_TRUE(runUntil([&] { return holdsItem(inventory(hauler), hauled) && !action(hauler).isActive(); }));
			ASSERT_EQ(ai->claimIndex().inFlight(high.goal, id("Hatchet"), {}), 1U);
			setOwner(*world, kitGiven ? kit : hauled, ana);
			world->update(kTick);
			EXPECT_EQ(setDown, (std::vector<EntityID>{kitGiven ? kit : hauled}));
			EXPECT_EQ(ai->claimIndex().inFlight(high.goal, id("Hatchet"), {}), kitGiven ? 1U : 0U);
			EXPECT_EQ(running(hauler, "haul_from_pile"), kitGiven) << "nobody walks to the container with nothing for it";
			run(20.0F);
			EXPECT_EQ(holdsItem(inventory(hauler), kit), !kitGiven);
			EXPECT_EQ(holdsItem(inventory(high.container), hauled), kitGiven);
			EXPECT_FALSE(holdsItem(inventory(high.container), kit));
		}
	}

	// Given to Ana while Bo has it: it is hers at once, and he sets it down where he stands once he is awake and between
	// actions. Until then nobody is sent to him for it.
	TEST_F(ChainOwnerTest, WhoeverHoldsAThingGivenToAnotherSetsItDownBetweenActions) {
		keepWhatIsSetDown();
		const EntityID kept = stackInPack(bo);
		const EntityID given = stackInPack(bo);
		run(1.0F);
		EXPECT_TRUE(setDown.empty());
		ASSERT_TRUE(startChainAt(bo, "slumber", 0, {}));
		ASSERT_TRUE(runUntil([&] { return action(bo).asleep(); }));
		setOwner(*world, given, ana);
		setOwner(*world, kept, bo);
		world->update(kTick);
		ASSERT_TRUE(action(bo).asleep());
		EXPECT_TRUE(setDown.empty()) << "not in his sleep";
		EXPECT_EQ(ownerOf(*world, given), ana);
		EXPECT_FALSE(targetOfItem(*world, assets::AssetRegistry::Get(), ana, given).has_value());
		EXPECT_FALSE(startChainAt(ana, "fetch_hatchet", 0, {}));

		ASSERT_TRUE(runUntil([&] { return !action(bo).isActive(); }, 600.0F));
		world->update(kTick);
		EXPECT_EQ(setDown, (std::vector<EntityID>{given}));
		EXPECT_TRUE(holdsItem(inventory(bo), kept));
	}

	// The hatchet a craft needs is given away while he works: it makes nothing, the hatchet stays, and the job keeps its work.
	TEST_F(ChainOwnerTest, ACraftWhoseInputIsGivenAwayMakesNothing) {
		assets::RecipeDef recipe;
		recipe.defName = "Recipe_FromHatchet";
		recipe.inputs = {{.defName = "Hatchet", .count = 1}};
		recipe.outputs = {{.defName = "Stick", .count = 1}};
		recipe.workAmount = 500.0F;
		assets::RecipeRegistry::Get().registerTestRecipe(recipe);
		const EntityID station = world->createEntity();
		ecs::setPosition(*world, station, fromLanding(1.0F, 0.0F));
		world->addComponent<Inventory>(station, Inventory::createForStorage());
		const EntityID input = stackInPack(station);
		world->addComponent<WorkQueue>(station).addJob(recipe.defName, 1);
		ASSERT_TRUE(startChainAt(bo, "craft", 0, {}, {.destination = entityTarget(station, {1.0F, 0.0F})}));
		ASSERT_TRUE(runUntil([&] { return action(bo).isActive(); }));
		run(1.0F);
		ASSERT_TRUE(action(bo).isActive());
		setOwner(*world, input, ana);
		ASSERT_TRUE(runUntil([&] { return !running(bo, "craft"); }, 60.0F));
		EXPECT_EQ(availableQuantity(inventory(bo), "Stick"), 0U);
		EXPECT_TRUE(holdsItem(inventory(station), input));
		ASSERT_NE(world->getComponent<WorkQueue>(station)->getNextJob(), nullptr);
		EXPECT_EQ(world->getComponent<WorkQueue>(station)->getNextJob()->completed, 0U);
		EXPECT_FLOAT_EQ(world->getComponent<WorkQueue>(station)->getNextJob()->workDone, 500.0F);
	}

	// With no room to carry anything, a colonist who knows only of Ana's hatchet has nothing to say of fetching it; one who
	// knows of a shared one says there is no room.
	TEST_F(ChainOwnerTest, NoRoomIsSaidOnlyOfAPileThatIsShared) {
		const EntityID hauler = createTester({0.0F, 2.0F});
		inventory(hauler).maxCapacity = 0;
		const EntityID	  hers = hatchetKnownTo(hauler, {3.0F, 0.0F}, ana);
		const StorageRoot high = ruledRoot(hauler, {0.0F, 8.0F}, "Hatchet", 0, StoragePriority::High);
		world->update(kTick);
		EXPECT_TRUE(optionsOf(hauler, "stock_pile", high.goal).empty());
		setOwner(*world, hers, kInvalidEntity);
		decideAtOnce(hauler);
		world->update(kTick);
		const std::vector<EvaluatedOption> options = optionsOf(hauler, "stock_pile", high.goal);
		ASSERT_EQ(options.size(), 1U);
		EXPECT_EQ(options.front().status, OptionStatus::NoRoom);
	}

	// A colonist's own food and tool are never cargo: no carry-in is offered for them toward storage containers that want
	// them, and a cut for the berries' container claims none of his berries, carrying in only what it landed. Goods that are
	// neither food nor a tool, carried toward a storage container that wants them, are its cargo.
	TEST_F(ChainPullTest, HisOwnFoodAndToolAreNeitherCarriedInNorClaimedAsCargo) {
		assets::AssetDefinition axe;
		axe.defName = "Axe";
		axe.label = "Axe";
		axe.category = assets::ItemCategory::Tool;
		axe.itemProperties = assets::ItemProperties{};
		axe.itemProperties->stackSize = 1;
		axe.itemProperties->massKg = 1.0F;
		axe.capabilities.carryable = assets::CarryableCapability{.quantity = 1};
		assets::AssetRegistry::Get().registerTestDefinition(std::move(axe));

		const EntityID colonist = createTester();
		addItem(inventory(colonist), "Berry", 2);
		addItem(*world, inventory(colonist), "Axe", 1);
		const StorageRoot berries = ruledRoot(colonist, {0.0F, 10.0F}, "Berry", 0, StoragePriority::Medium, 6);
		const StorageRoot tools = ruledRoot(colonist, {0.0F, -10.0F}, "Axe", 0, StoragePriority::Medium, 1);
		remember(colonist, {3.0F, 0.0F}, "BerryBush", assets::CapabilityType::Harvestable);
		// Cut once, the bush regrows for the rest of the test.
		ai->setSourceRegrowthCallback([this, colonist, cut = false](uint32_t, world::WorldPoint, double) mutable {
			cut = cut || inventory(colonist).getQuantity("Berry") > 2U;
			return cut ? std::optional<double>{1.0e9} : std::nullopt;
		});
		const EntityID	  carrier = createTester({0.0F, 40.0F});
		addItem(inventory(carrier), "Stick", 2);
		const StorageRoot sticks = ruledRoot(carrier, {0.0F, 50.0F}, "Stick", 0, StoragePriority::Medium, 6);
		world->update(kTick);
		EXPECT_FALSE(offeredOf(colonist, "carry_up", berries.goal).has_value()) << "his berries were offered as cargo";
		EXPECT_FALSE(offeredOf(colonist, "carry_up", tools.goal).has_value()) << "his axe was offered as cargo";
		ASSERT_TRUE(running(colonist, "cut_and_deliver"));
		EXPECT_EQ(task(colonist).chain.goal.cargo, 0U);
		EXPECT_EQ(ai->claimIndex().inboundItems(berries.container, id("Berry"), {}), 0U) << "his berries were claimed as the cut's cargo";
		EXPECT_EQ(ai->claimIndex().inFlight(berries.goal, id("Berry"), {}), task(colonist).chain.goal.expectedYield)
			<< "more than the cut's yield is on its way";
		EXPECT_EQ(ai->claimIndex().inFlight(tools.goal, id("Axe"), {}), 0U) << "his axe was claimed as cargo";
		ASSERT_TRUE(running(carrier, "deliver_carried")) << "goods that are not his own were not offered as cargo";
		EXPECT_EQ(ai->claimIndex().inboundItems(sticks.container, id("Stick"), {}), 2U);
		EXPECT_EQ(ai->claimIndex().inFlight(sticks.goal, id("Stick"), {}), 2U);

		ASSERT_TRUE(runUntil([&] { return world->getComponent<Inventory>(berries.container)->getQuantity("Berry") >= 3U; }, 30.0F));
		run(2.0F);
		EXPECT_EQ(world->getComponent<Inventory>(berries.container)->getQuantity("Berry"), 3U) << "more than the cut landed went in";
		EXPECT_EQ(inventory(colonist).getQuantity("Berry"), 2U);
		EXPECT_EQ(world->getComponent<Inventory>(tools.container)->getQuantity("Axe"), 0U);
	}

	// The gates come before the sources: a full storage container, a pack that cannot lift a unit, and cuts he has no tool
	// for (with room to carry, so the tool alone settles them) each leave every remembered pile and tree unwalked, and the
	// full storage container has no source query kept for it.
	TEST_F(ChainGatheringTest, WorkGatesComeBeforeTheSourcesAndNoSourceIsWalked) {
		const StorageRoot full = storageRoot({0.0F, 6.0F}, 1, 20);
		gatheringSite("Stick", 6, {0.0F, -6.0F});
		const EntityID laden = createTester();
		inventory(laden).carryCapacityKg = 0.0F;
		for (int index = 0; index < 20; ++index) {
			pileAt(laden, {3.0F + static_cast<float>(index), 0.0F}, "Stick", 4, 4);
			remember(laden, {-3.0F - static_cast<float>(index), 0.0F}, "IronTree", assets::CapabilityType::Harvestable);
		}
		const Root	   toolSite = gatheringSite("Stick", 6, {0.0F, 44.0F});
		const EntityID toolless = createTester({0.0F, 50.0F});
		for (int index = 0; index < 20; ++index) {
			remember(toolless, {-3.0F - static_cast<float>(index), 50.0F}, "IronTree", assets::CapabilityType::Harvestable);
		}
#ifdef DEVELOPMENT_BUILD
		const uint64_t	  walksBefore = wired.evaluator->memoryWalks;
		const std::size_t fullRecords = wired.evaluator->recordCount(full.goal);
#endif
		world->update(kTick);
		EXPECT_EQ(offeredToward(laden, full.goal), 0) << "the full storage container was offered work";
		EXPECT_FALSE(offeredOf(toolless, "gather_cut", toolSite.goal).has_value()) << "a cut was offered with no tool for it";
#ifdef DEVELOPMENT_BUILD
		EXPECT_EQ(wired.evaluator->memoryWalks, walksBefore) << "a remembered pile or tree was walked";
		EXPECT_EQ(wired.evaluator->recordCount(full.goal), fullRecords);
#endif
	}

	// A gathering's goods kept across a need as its suspended record: once the storage container no longer wants them, his
	// next pick is the idle stroll, and the record and its claims go in that update.
	TEST_F(ChainPullTest, AnySelectionButANeedOrTheCarryInDiscardsAChainsRecord) {
		const EntityID	  colonist = createTester();
		const StorageRoot stock = ruledRoot(colonist, {20.0F, 0.0F}, "Stick", 0, StoragePriority::Medium, 6);
		remember(colonist, {2.0F, 0.0F}, "StickTree", assets::CapabilityType::Harvestable);
		ASSERT_TRUE(runUntil([&] { return running(colonist, "cut_and_deliver") && task(colonist).chain.goodsTaken; }));
		const uint64_t instance = task(colonist).instanceId;
		memory(colonist).forgetWorldEntity(fromLanding(2.0F, 0.0F), id("StickTree"));
		remember(colonist, {0.0F, 6.0F}, "Pond", assets::CapabilityType::Drinkable);
		setNeed(colonist, "recreation", 5.0F);
		world->update(kTick);
		ASSERT_TRUE(running(colonist, "unwind"));
		ASSERT_EQ(task(colonist).load.size(), 1U);
		ASSERT_EQ(ai->claimIndex().inFlight(stock.goal, id("Stick"), {}), 3U) << "the record's goods are not on their way";

		// The storage container no longer takes the goods, and his need is met: the next pick is the idle stroll.
		GoalTaskRegistry::Get().updateGoal(stock.goal, [](GoalTask& goal) { goal.acceptedDefNameIds.clear(); });
		world->getComponent<StorageConfiguration>(stock.container)->rules.clear();
		storageChanged(*world);
		setNeed(colonist, "recreation", 100.0F);
		task(colonist).clear();
		world->update(kTick);
		ASSERT_TRUE(running(colonist, "stroll"));
		EXPECT_TRUE(task(colonist).load.empty());
		EXPECT_EQ(ai->claimIndex().inFlight(stock.goal, id("Stick"), {}), 0U) << "gone from the index in the same update";
		EXPECT_TRUE(indexedClaims(instance).empty());
	}

	// A cut whose one known source he has no way to is a no-source row naming that source.
	TEST_F(ChainMeshTextTest, ACutPassedOverForNoWayToItsSourceNamesThatSource) {
		const EntityID colonist = createTester({0.0F, 0.0F});
		const Root	   site = gatheringSite("Stick", 6, {12.0F, 0.0F});
		GoalTask	   harvest;
		harvest.type = GoalType::Harvest;
		harvest.owner = GoalOwner::ConstructionGoalSystem;
		harvest.destinationEntity = site.site;
		harvest.destinationPosition = fromLanding(12.0F, 0.0F);
		harvest.acceptedDefNameIds = {id("Stick")};
		harvest.yieldDefNameId = id("Stick");
		harvest.parentGoalId = site.goal;
		const uint64_t cut = GoalTaskRegistry::Get().createGoal(std::move(harvest));
		remember(colonist, {6.0F, 0.0F}, "StickTree", assets::CapabilityType::Harvestable);
		settle();
		recordVerdict(colonist, placeKey(fromLanding(6.0F, 0.0F), 0));
		recordVerdict(colonist, placeKey(fromLanding(6.0F, 0.0F), id("StickTree")));
		decideAtOnce(colonist);
		world->update(kTick);
		const std::vector<EvaluatedOption> cuts = optionsOf(colonist, "text_cut", cut);
		ASSERT_EQ(cuts.size(), 1U);
		EXPECT_EQ(cuts.front().status, OptionStatus::NoSource);
		EXPECT_EQ(describeOption(*world, cuts.front()), "Cutting StickTree for Stick");
	}

	// Two colonists who remember the same berry bushes decide, claim, walk to, and take from them, one to eat and one
	// gathering, and a second run does just the same. Two bushes are as near as each other to the eater.
	TEST_F(ChainsTest, TwoWhoRememberTheSameBushesTakeFromTheirOwnAndTheSameWayEachRun) {
		const std::vector<glm::vec2> kBushes{{-5.0F, 0.0F}, {5.0F, 0.0F}, {0.0F, -9.0F}, {-12.0F, 4.0F}};
		constexpr glm::vec2			 kEaterAt{0.0F, 0.0F};
		constexpr glm::vec2			 kGathererAt{-3.0F, 7.0F};
		constexpr int				 kTicks = 900;

		struct Trace {
			std::vector<std::uint64_t> bits;
			std::vector<glm::dvec2>	   eaterTargets;
			std::vector<glm::dvec2>	   gathererTargets;
			float					   eaterHunger = 0.0F;
			uint32_t				   gathered = 0;
		};
		const auto runScenario = [&] {
			const auto point = [](glm::vec2 meters) { return kLanding + meters; };
			world.reset();
			started.clear();
			finished.clear();
			dropped.clear();
			droppedAt.clear();
			buildWorld();

			const EntityID eater = createColonist(point(kEaterAt));
			world->addComponent<Appearance>(eater, Appearance{"Eater"});
			setNeed(eater, "hunger", 20.0F);
			const EntityID gatherer = createColonist(point(kGathererAt));
			world->addComponent<Appearance>(gatherer, Appearance{"Eater"});
			const uint16_t harvestable = static_cast<uint16_t>(1U << static_cast<unsigned>(assets::CapabilityType::Harvestable));
			for (const EntityID colonist : {eater, gatherer}) {
				for (const glm::vec2 bush : kBushes) {
					memory(colonist).rememberWorldEntity(point(bush), id("BerryBush"), harvestable);
				}
				// A field of farther bushes in more than 32 memory cells, so the walk goes out in rings rather than opening every cell at once.
				for (int column = -6; column < 6; ++column) {
					for (int row = 0; row < 3; ++row) {
						memory(colonist).rememberWorldEntity(point({column * 16.0F + 3.0F, row * 16.0F + 40.0F}), id("BerryBush"), harvestable);
					}
				}
			}

			Trace trace;
			const auto record = [&](world::WorldPoint where) {
				const glm::dvec2 offset = world::offsetExact(kLanding, where);
				trace.bits.push_back(std::bit_cast<std::uint64_t>(offset.x));
				trace.bits.push_back(std::bit_cast<std::uint64_t>(offset.y));
			};
			for (int tick = 0; tick < kTicks; ++tick) {
				world->update(kTick);
				for (const EntityID colonist : {eater, gatherer}) {
					record(world->getComponent<Location>(colonist)->point);
					const Task& work = task(colonist);
					trace.bits.push_back(work.isActive() ? 1U : 0U);
					if (work.isActive()) {
						record(work.targetPosition);
						auto& targets = colonist == eater ? trace.eaterTargets : trace.gathererTargets;
						const glm::dvec2 target = world::offsetExact(kLanding, work.targetPosition);
						if (targets.empty() || targets.back() != target) {
							targets.push_back(target);
						}
					}
					trace.bits.push_back(std::bit_cast<uint32_t>(need(colonist, "hunger")));
					trace.bits.push_back(inventory(colonist).getQuantity("Berry"));
				}
			}
			trace.eaterHunger = need(eater, "hunger");
			trace.gathered = inventory(gatherer).getQuantity("Berry");
			return trace;
		};

		const Trace base = runScenario();
		// The scenario did what it is here for: the eater went to the nearer of the tied bushes and ate, the gatherer
		// went to a bush of its own and took from it.
		EXPECT_GT(base.eaterHunger, 20.0F) << "the eater never ate";
		EXPECT_GT(base.gathered, 0U) << "the gatherer took nothing";
		ASSERT_FALSE(base.eaterTargets.empty());
		ASSERT_FALSE(base.gathererTargets.empty());
		EXPECT_NE(base.eaterTargets.front(), base.gathererTargets.front()) << "both claimed one bush";
		EXPECT_NEAR(glm::length(base.eaterTargets.front()), 5.0, ecs::test::kPlaceRoundingMeters) << "neither of the two nearest";

		const Trace again = runScenario();
		EXPECT_EQ(again.eaterTargets, base.eaterTargets);
		EXPECT_EQ(again.gathererTargets, base.gathererTargets);
		EXPECT_EQ(again.bits, base.bits);
	}

	// --- The strips of a field ---

	namespace {

		/// Colonists beside a field whose rows run east from the landing, each strip 10 m along them and 1 m across, with seed
		/// for any size of field in a storage container far off. What is taken on the field is the test's to set.
		class ChainStripTest : public ChainDeliveryTest {
		  protected:
			void SetUp() override {
				extraWork = tillWork;
				ChainDeliveryTest::SetUp();
				ground.clear();
				store.emplace(fields::test::kRules);
				strips = &world->registerSystem<StripSystem>();
				strips->setFields(&*store, &worked);
				strips->setGroundTaken([this](EntityID) { return std::span<const TileGround>(ground); });
				meshBand(*world, {{-5.0F, -12.0F}, {45.0F, -12.0F}});
				crop = defineCrop();
				seedStore = seedStoreAt(*world, kLanding + glm::vec2{0.0F, 200.0F}, 100'000);
			}

			/// `length` metres along the rows and `width` across, its strips cut. Returns its till goal.
			uint64_t drawField(std::int64_t length, std::int64_t width) {
				return drawOutline(metersRectangle(0, 0, length, width), static_cast<std::size_t>(length / 10 * width));
			}
			uint64_t drawOutline(const geometry::Ring& outline, std::size_t stripCount) {
				const EntityID field = addField(outline, 0);
				EXPECT_TRUE(runUntil([&] { return strips->openStrips(field).size() == stripCount; }, 10.0F));
				const std::vector<const GoalTask*> goals = GoalTaskRegistry::Get().getGoalsOfType(GoalType::Till);
				EXPECT_EQ(goals.size(), 1U);
				return goals.empty() ? 0 : goals.front()->id;
			}
			EntityID addField(const geometry::Ring& outline, std::int32_t rowMillidegrees) {
				const fields::FieldStore::Added added = store->add(frame, outline, rowMillidegrees);
				EXPECT_EQ(added.refusal, "");
				EXPECT_EQ(store->setCrop(added.id, crop), "");
				const EntityID field = world->createEntity();
				store->setEntity(added.id, field);
				GoalTask root;
				root.type = GoalType::Field;
				root.owner = GoalOwner::ConstructionGoalSystem;
				root.destinationEntity = field;
				root.destinationPosition = kLanding;
				root.status = GoalStatus::Blocked;
				GoalTaskRegistry::Get().createGoal(std::move(root));
				ground = {{.corners = frame.ring(outline), .known = true}};
				return field;
			}

			struct Meters {
				std::int64_t lowX = 0;
				std::int64_t lowY = 0;
				std::int64_t highX = 0;
				std::int64_t highY = 0;
			};
			/// Something lies on the ground in each of `places`, just short of its edges, and on nothing else.
			void lieOver(const std::vector<Meters>& places) {
				constexpr std::int64_t kShortMm = 100;
				std::vector<GroundTaken>& taken = ground.front().taken;
				taken.clear();
				for (const Meters& place : places) {
					const geometry::Vec2i64 low{(place.lowX * 1000) + kShortMm, (place.lowY * 1000) + kShortMm};
					const geometry::Vec2i64 high{(place.highX * 1000) - kShortMm, (place.highY * 1000) - kShortMm};
					taken.push_back({.position = kLanding, .outline = frame.ring({low, {high.x, low.y}, high, {low.x, high.y}})});
				}
				std::ranges::sort(taken);
				++ground.front().revision;
				run(1.0F);
			}
			void clearGround() { lieOver({}); }

			EntityID createFieldhand(glm::vec2 at) { return createTester(at, "Fieldhand"); }

			/// Ground to walk on all round a field as big as 50 m square.
			void meshAllRound() {
				meshBand(*world, {{-8.0F, -8.0F}, {58.0F, -8.0F}, {58.0F, 25.0F}, {-8.0F, 25.0F}, {-8.0F, 58.0F}, {58.0F, 58.0F}});
			}

			/// Walls round a field 20 m square that leave out its corner past 11 m along and 10 m across, known to `colonist`.
			void wallInAllButACorner(EntityID colonist) {
				constexpr std::array<glm::vec2, 6> kCorners{
					{{-2.0F, -2.0F}, {11.0F, -2.0F}, {11.0F, 10.0F}, {22.0F, 10.0F}, {22.0F, 22.0F}, {-2.0F, 22.0F}}
				};
				for (std::size_t corner = 0; corner < kCorners.size(); ++corner) {
					wall(kCorners[corner], kCorners[(corner + 1) % kCorners.size()], construction::FoundationState::Built);
				}
				knowTheBuiltWalls(colonist);
			}

			/// How long what was found of a field stands at the least, as runUntil counts: an AI update is kTick of it.
			static constexpr float kFindingSeconds = static_cast<float>(SourceReachMemo::kVerdictMinTicks) * kTick;

			/// What became of a colonist's tries at the one field, by the updates look() was called after.
			struct Tries {
				std::optional<fields::StripKey> strip;
				std::uint64_t					tick = 0;
				bool							isPutOff = false;
				std::size_t						strips = 0;	  // he set out for
				std::size_t						searches = 0; // for the ends he has no way to
				std::size_t						putOffs = 0;
			};
			void look(EntityID colonist, Tries& tries) {
				const std::optional<fields::StripKey> strip = stripOf(colonist);
				tries.strips += strip.has_value() && strip != tries.strip ? 1 : 0;
				tries.strip = strip;
				for (const SourceReachMemo::FieldEnds& field : world->getComponent<SourceReachMemo>(colonist)->fieldsLookedOver()) {
					tries.searches += !field.isPutOff && field.tick != tries.tick ? 1 : 0;
					tries.putOffs += field.isPutOff && !tries.isPutOff ? 1 : 0;
					tries.tick = field.tick;
					tries.isPutOff = field.isPutOff;
				}
			}
			/// The ends of the one field's strips he was last found to have no way to, in metres from the landing.
			std::vector<glm::vec2> noWayTo(EntityID colonist) {
				std::vector<glm::vec2> ends;
				for (const SourceReachMemo::FieldEnds& field : world->getComponent<SourceReachMemo>(colonist)->fieldsLookedOver()) {
					for (const world::WorldPoint& end : field.noWayTo) {
						ends.push_back(world::offset(kLanding, end));
					}
				}
				return ends;
			}

			[[nodiscard]] bool walksToAStrip(EntityID colonist) {
				return stripOf(colonist).has_value() && task(colonist).navState == NavState::Traveling;
			}

			/// Found to have no way to the one field, `colonist` is set down at `to` past the walls, and goes to work there. Neither
			/// what he knows nor the ground moves.
			void expectHeWorksOnceSetDownAt(EntityID colonist, glm::vec2 to) {
				ASSERT_TRUE(runUntil([&] { return !noWayTo(colonist).empty(); }, 10.0F));
				EXPECT_FALSE(walksToAStrip(colonist));
				const std::uint64_t belief = memory(colonist).beliefVersion;
				const std::uint64_t epoch = nav->connectivityEpoch();
				ecs::setPosition(*world, colonist, kLanding + to);
				EXPECT_TRUE(runUntil([&] { return walksToAStrip(colonist); }, kFindingSeconds + 10.0F));
				EXPECT_EQ(memory(colonist).beliefVersion, belief);
				EXPECT_EQ(nav->connectivityEpoch(), epoch);
			}

			/// The strip `colonist` has a claim on.
			[[nodiscard]] std::optional<fields::StripKey> stripOf(EntityID colonist) {
				for (const Claim& claim : task(colonist).claims) {
					if (const fields::StripKey* strip = claim.target().stripKey()) {
						return *strip;
					}
				}
				return std::nullopt;
			}

			/// One field of 1,000 strips, and ground beside it that somebody could stand on.
			EntityID drawLargeField() {
				strips->setStripsCutPerUpdate(100'000);
				drawField(100, 100);
				settle();
				return store->all().front().entity;
			}
			/// How many ends of the field's strips have been asked about.
			[[nodiscard]] std::size_t endsAsked(EntityID field) {
				std::size_t asked = 0;
				for (const OpenStrips::Ends& ends : strips->stripsToChoose(field)->grounds()) {
					asked += static_cast<std::size_t>(std::ranges::count_if(ends, [](const auto& ground) { return ground.has_value(); }));
				}
				return asked;
			}

			[[nodiscard]] std::size_t jobsHeld() const {
				std::size_t held = 0;
				ai->visitHeldJobs([&held](EntityID, const Task&) { ++held; });
				return held;
			}

			static geometry::Ring metersRectangle(std::int64_t lowX, std::int64_t lowY, std::int64_t highX, std::int64_t highY) {
				return {{lowX * 1000, lowY * 1000}, {highX * 1000, lowY * 1000}, {highX * 1000, highY * 1000}, {lowX * 1000, highY * 1000}};
			}

			const char*						  tillWork = kTillWork;
			world::Frame					  frame = construction::test::landingFrame();
			std::optional<fields::FieldStore> store;
			fields::WorkedGround			  worked;
			std::vector<TileGround>			  ground;
			StripSystem*					  strips = nullptr;
			std::uint32_t					  crop = 0;
			EntityID						  seedStore = kInvalidEntity;
		};

		/// A field of 20 square metres with no seed in storage, which wants ten units. What is cut for it lies in piles the cutter
		/// remembers.
		class ChainSeedTest : public ChainStripTest {
		  protected:
			void SetUp() override {
				tillWork = kSeedWork;
				ChainStripTest::SetUp();
				const GoalTask* till = GoalTaskRegistry::Get().getGoal(drawField(20, 1));
				ASSERT_NE(till, nullptr);
				ASSERT_TRUE(till->parentGoalId.has_value());
				seedGoal = wantSeed(till->destinationEntity, *till->parentGoalId);
				setSeedIn(*world, seedStore, 0);
				actionSystem->setDropResourceCallback(
					countedDrops([this](const std::string& defName, world::WorldPoint at, uint32_t quantity, world::WorldPoint) {
						dropped.emplace_back(defName, quantity);
						droppedAt.push_back(world::offset(kLanding, at));
						pileAt(cutter, droppedAt.back(), defName, quantity, quantity);
					})
				);
			}

			uint64_t wantSeed(EntityID field, uint64_t root) {
				GoalTask goal;
				goal.type = GoalType::Seed;
				goal.owner = GoalOwner::ConstructionGoalSystem;
				goal.destinationEntity = field;
				goal.destinationPosition = kLanding;
				goal.parentGoalId = root;
				goal.acceptedDefNameIds = {id(kSeed)};
				goal.yieldDefNameId = id(kSeed);
				goal.status = GoalStatus::Available;
				return GoalTaskRegistry::Get().createGoal(std::move(goal));
			}

			/// Somebody who remembers six plants in a row off the field, three units on each.
			void addCutter() {
				cutter = createFieldhand({-3.0F, -3.0F});
				for (int plant = 0; plant < 6; ++plant) {
					remember(cutter, {2.0F * static_cast<float>(plant), -4.0F}, kCrop, assets::CapabilityType::Harvestable);
				}
			}

			uint64_t seedGoal = 0;
			EntityID cutter = kInvalidEntity;
		};

		class ChainDoomedStripTest : public ChainStripTest {
		  protected:
			void SetUp() override {
				tillWork = kDoomedTillWork;
				ChainStripTest::SetUp();
			}
		};

		/// The strips are tilled, by the action itself.
		class ChainTillingTest : public ChainStripTest {
		  protected:
			ChainTillingTest() { tillWork = kRealTillWork; }
			void SetUp() override {
				worked = {};
				construction = {};
				ChainStripTest::SetUp();
			}

			[[nodiscard]] const fields::Stretch* stretchOf(EntityID colonist) {
				const std::optional<fields::StripKey> strip = stripOf(colonist);
				return strip.has_value() ? strips->stretchOf(colonist, *strip) : nullptr;
			}
			/// He has got to the start, and the work goes on.
			[[nodiscard]] bool isTilling(EntityID colonist) {
				const WorkedStrip* till = action(colonist).workedStrip();
				return action(colonist).isActive() && till != nullptr && till->isAtStart && stretchOf(colonist) != nullptr;
			}
			/// Whether his work on a strip has come to `millimeters` along the row.
			[[nodiscard]] bool hasReached(EntityID colonist, std::int64_t millimeters) {
				return isTilling(colonist) && stretchOf(colonist)->reached() >= millimeters;
			}
			/// Movers are pushed apart, and out of walls, as in the game.
			void registerCollisions() {
				world->registerSystem<CollisionSystem>();
				world->registerSystem<WallCollisionSystem>().setConstructionWorld(&construction);
			}
			/// A trunk 0.4 m across, `at` its middle.
			void trunkAt(glm::vec2 at) {
				assets::AssetDefinition trunk;
				trunk.defName = "Test_Trunk";
				trunk.setCollision(0, {.type = assets::CollisionShapeType::Rect, .halfExtentsMeters = {0.2F, 0.2F}});
				assets::AssetRegistry::Get().registerTestDefinition(std::move(trunk));
				const EntityID standing = world->createEntity();
				ecs::setPosition(*world, standing, kLanding + at);
				world->addComponent<Appearance>(standing, Appearance{"Test_Trunk"});
			}
			/// The ground tilled, but for what is still being worked.
			[[nodiscard]] double tilledSquareMeters() const {
				double squareMeters = 0.0;
				for (const fields::GroundPatch& patch : worked.patches()) {
					for (const geometry::RegionPolygon& polygon : patch.ground) {
						squareMeters += geometry::regionAreaSquareMeters(polygon);
					}
				}
				return squareMeters;
			}
		};

		/// The strips are sown, half a unit of seed to the square metre, on ground a test has tilled.
		class ChainSowingTest : public ChainTillingTest {
		  protected:
			ChainSowingTest() { tillWork = kSowWork; }
			void SetUp() override {
				ChainTillingTest::SetUp();
				world->registerSystem<WeatherSystem>(test::planetAt(120, swing));
				crops = &world->registerSystem<CropSystem>();
				crops->setFields(&*store, &worked);
				dropped.clear();
				ai->setDropResourceCallback(
					countedDrops([this](const std::string& defName, world::WorldPoint, uint32_t quantity, world::WorldPoint) {
						dropped.emplace_back(defName, quantity);
					})
				);
			}

			void till(std::int64_t lowX, std::int64_t highX, std::int64_t width) {
				worked.join(fields::axesOf(store->all().front()), {{metersRectangle(lowX, 0, highX, width), {}}});
			}
			/// A field tilled as far as `tilled` metres along, and no seed in storage yet.
			void drawTilled(std::int64_t length, std::int64_t width, std::int64_t tilled) {
				drawField(length, width);
				till(0, tilled, width);
				setSeedIn(*world, seedStore, 0);
			}
			EntityID seedFor(EntityID colonist, uint32_t units) {
				return ruledContainer(colonist, {-3.0F, -6.0F}, kSeed, units, StoragePriority::Medium);
			}
			void putSeedIn(EntityID container, uint32_t units) {
				setSeedIn(*world, container, units);
				ecs::storageChanged(*world);
			}

			[[nodiscard]] double squareMeters(fields::GroundState state) const {
				double area = 0.0;
				for (const fields::GroundPatch& patch : worked.patches()) {
					for (const geometry::RegionPolygon& polygon : patch.ground) {
						area += patch.use.state == state ? geometry::regionAreaSquareMeters(polygon) : 0.0;
					}
				}
				return area;
			}
			[[nodiscard]] double sown() const { return squareMeters(fields::GroundState::Sown); }
			[[nodiscard]] uint32_t seedIn(EntityID holder) { return ecs::availableQuantity(inventory(holder), kSeed); }

			CropSystem*	 crops = nullptr;
			std::int16_t swing = 0; // of the year's warmth about 12 C, in tenths of a degree
		};

		/// What stands ripe is reaped, and none of a field is left to till. Each pile that is set down is kept with its place.
		class ChainReapingTest : public ChainSowingTest {
		  protected:
			struct Pile {
				uint32_t  units = 0;
				glm::vec2 at{0.0F};
			};
			ChainReapingTest() { tillWork = kReapAndTillWork; }
			void SetUp() override {
				ChainSowingTest::SetUp();
				reaped.clear();
				strips->setDropResourceCallback(countedDrops([this](const std::string&, world::WorldPoint at, uint32_t units, world::WorldPoint) {
					reaped.push_back({.units = units, .at = world::offset(kLanding, at)});
				}));
			}

			/// Sown today, all of it or from one place along the rows to another.
			fields::PlantingId sowGround(std::int64_t lowX, std::int64_t highX, std::int64_t width) {
				return crops->sow(store->all().front(), {{metersRectangle(lowX, 0, highX, width), {}}});
			}
			void ripen(fields::PlantingId planting, double daysSinceRipe = 0.0) {
				crops->setGrowth(planting, {.degreeDays = kRipeDegreeDays, .daysSinceRipe = daysSinceRipe});
			}
			fields::PlantingId drawRipe(std::int64_t length, std::int64_t width, double daysSinceRipe = 0.0) {
				drawTilled(length, width, length);
				const fields::PlantingId planting = sowGround(0, length, width);
				ripen(planting, daysSinceRipe);
				return planting;
			}
			[[nodiscard]] uint32_t unitsReaped() const {
				return std::accumulate(reaped.begin(), reaped.end(), 0U, [](uint32_t sum, const Pile& pile) { return sum + pile.units; });
			}

			std::vector<Pile> reaped;
		};

		/// One who tills a long field, a storage container and a pile for it near by.
		class ChainFieldAndBoxTest : public ChainTillingTest {
		  protected:
			ChainFieldAndBoxTest() {
				gatheringWork = false;
				tillWork = kTillAndStockWork;
			}
			void SetUp() override {
				ChainTillingTest::SetUp();
				world->registerSystem<StorageGoalSystem>();
			}
			[[nodiscard]] uint32_t stored(EntityID box) { return ecs::availableQuantity(inventory(box), "Pebble"); }
		};

	} // namespace

	// A big field takes one person very long, and nobody would fill the container until it was done.
	TEST_F(ChainFieldAndBoxTest, AShortContainerIsFilledFromTheFieldAndHeGoesBackToIt) {
		drawField(40, 2);
		const EntityID colonist = createFieldhand({-3.0F, 0.5F});
		settle();
		ASSERT_TRUE(runUntil([&] { return isTilling(colonist); }));
		const EntityID box = ruledContainer(colonist, {-3.0F, 6.0F}, "Pebble", 0, StoragePriority::Medium, 4);
		pileAt(colonist, {-3.0F, 3.0F}, "Pebble", 12, 12);
		ASSERT_TRUE(runUntil([&] { return stored(box) >= 4; }, 60.0F));
		ASSERT_FALSE(GoalTaskRegistry::Get().getGoalsOfType(GoalType::Till).empty()) << "the field was done first";
		ASSERT_TRUE(runUntil([&] { return isTilling(colonist); }, 60.0F));

		// One taken out is less than a quarter of what it is to keep.
		ASSERT_GT(stored(box), 4U);
		pileAt(colonist, {-3.0F, 4.0F}, "Pebble", 12, 12);
		world->getComponent<StorageConfiguration>(box)->rules[0].minAmount = stored(box);
		removeItem(inventory(box), "Pebble", 1);
		storageChanged(*world);
		const uint32_t left = stored(box);
		run(3.0F);
		EXPECT_TRUE(isTilling(colonist));
		EXPECT_EQ(stored(box), left);
	}

	TEST_F(ChainFieldAndBoxTest, OrdinaryStockingWaitsForTheField) {
		drawField(40, 2);
		const EntityID colonist = createFieldhand({-3.0F, 0.5F});
		settle();
		ASSERT_TRUE(runUntil([&] { return isTilling(colonist); }));
		const EntityID box = ruledContainer(colonist, {-3.0F, 6.0F}, "Pebble", 0, StoragePriority::Critical);
		pileAt(colonist, {-3.0F, 3.0F}, "Pebble", 12, 12);
		run(5.0F);
		EXPECT_EQ(stored(box), 0U);
		EXPECT_TRUE(stripOf(colonist).has_value());
	}

	// Without it whoever lifts the last wood off a field, which makes it clear, puts it down there again to till.
	TEST_F(ChainFieldAndBoxTest, TheFieldsLastWoodIsBroughtInBeforeWhoeverHoldsItTills) {
		struct LastWood {
			const char* item;
			uint32_t	units;
			bool		isCut; // from a marked tree, so no claim takes it anywhere yet, or hauled from a pile
		};
		for (const LastWood& wood : {LastWood{"Timber", 5, false}, LastWood{"Log", 3, true}}) {
			SCOPED_TRACE(wood.item);
			TearDown();
			SetUp();
			uint32_t putDown = 0;
			ai->setDropResourceCallback(countedDrops([&putDown](const std::string&, world::WorldPoint, uint32_t units, world::WorldPoint) {
				putDown += units;
			}));
			const GoalTask* till = GoalTaskRegistry::Get().getGoal(drawField(10, 1));
			ASSERT_NE(till, nullptr);
			ASSERT_TRUE(till->parentGoalId.has_value());
			const EntityID field = till->destinationEntity;
			const uint64_t root = *till->parentGoalId;
			const EntityID colonist = createFieldhand({1.0F, 0.5F});
			const auto	   isHeld = [&] { return ecs::availableQuantity(inventory(colonist), wood.item) == wood.units; };
			bool		   isLifted = false;
			strips->setIsClear([&](EntityID) {
				isLifted = isLifted || isHeld();
				return isLifted && putDown == 0 && dropped.empty();
			});
			const EntityID box = ruledContainer(colonist, {-3.0F, 6.0F}, wood.item, 0, StoragePriority::Medium);
			settle();
			ASSERT_TRUE(runUntil([&] { return GoalTaskRegistry::Get().getGoalByDestination(box) != nullptr; })) << "no goal stocks it";
			if (wood.isCut) {
				auto&			  marks = world->registerSystem<MarkSystem>();
				const ChainTarget tree = remember(colonist, {2.0F, 0.5F}, "Tree", assets::CapabilityType::Harvestable);
				const auto		  kind = ecs::testing::shippedEntries().findMark("harvest");
				ASSERT_TRUE(kind.valid());
				const RegionThing things[]{{.kind = kind, .defNameId = id("Tree"), .position = tree.position}};
				marks.registry().keepRegion(
					{.owner = field, .rootGoalId = root, .footprint = rectangleFootprint({0.0F, 0.0F}, {10.0F, 1.0F})}, things, 0.0
				);
				const uint64_t markGoal = marks.registry().find(*tree.thing())->goalId;
				ASSERT_TRUE(startChainAt(colonist, "cut_marked", 0, {}, {.source = tree, .goal = {.goalId = markGoal, .rootGoalId = root}}));
			} else {
				pileAt(colonist, {2.0F, 0.5F}, wood.item, wood.units, wood.units);
			}
			ASSERT_TRUE(runUntil(isHeld));
			ASSERT_EQ(carriesLoad(task(colonist)), !wood.isCut);
			decideAtOnce(colonist);
			EXPECT_TRUE(runUntil([&] {
				const bool isIn = ecs::availableQuantity(inventory(box), wood.item) == wood.units;
				EXPECT_TRUE(isIn || !stripOf(colonist).has_value());
				return isIn || stripOf(colonist).has_value();
			}));
			EXPECT_EQ(putDown, 0U);
			EXPECT_TRUE(dropped.empty());
			EXPECT_TRUE(runUntil([&] { return isTilling(colonist); }));
		}
	}

	// Without it two colonists walk to one strip, or the second stands by while others are open.
	TEST_F(ChainStripTest, OneStripGoesToOneOfTwoColonistsAndTwoStripsToBoth) {
		drawField(10, 2);
		lieOver({{.lowX = -1, .lowY = 1, .highX = 11, .highY = 3}});
		const EntityID first = createFieldhand({-3.0F, 0.0F});
		const EntityID second = createFieldhand({-3.0F, 1.0F});
		settle();
		ASSERT_TRUE(runUntil([&] { return stripOf(first).has_value() || stripOf(second).has_value(); }));
		for (const EntityID colonist : {first, second}) {
			decideAtOnce(colonist);
		}
		run(1.0F);
		EXPECT_NE(stripOf(first).has_value(), stripOf(second).has_value());

		clearGround();
		ASSERT_TRUE(runUntil([&] { return stripOf(first).has_value() && stripOf(second).has_value(); }));
		EXPECT_NE(*stripOf(first), *stripOf(second));
	}

	// Without it a colonist turns back each time something nearer is cleared, and never gets to any strip.
	TEST_F(ChainStripTest, HeKeepsHisStripWhenANearerOneOpens) {
		drawField(40, 1);
		lieOver({{.lowX = -1, .lowY = -1, .highX = 30, .highY = 2}});
		const EntityID colonist = createFieldhand({-3.0F, 0.5F});
		settle();
		ASSERT_TRUE(runUntil([&] { return stripOf(colonist).has_value(); }));
		const fields::StripKey strip = *stripOf(colonist);
		const uint64_t		   instance = task(colonist).instanceId;
		EXPECT_EQ(strip.segment, 3);

		clearGround();
		ASSERT_EQ(strips->openStrips(strip.field).size(), 4U);
		ASSERT_GT(glm::distance(position(colonist), glm::vec2(30.0F, 0.5F)), 20.0F) << "the nearer ones opened too late to tell";
		decideAtOnce(colonist);
		run(1.0F);
		EXPECT_EQ(stripOf(colonist), strip);
		EXPECT_EQ(task(colonist).instanceId, instance) << "he began it again";
	}

	// Without it a strip nobody is working stays closed to everybody else.
	TEST_F(ChainStripTest, AStripIsFreeOnceWhoeverHeldItIsCalledAway) {
		enum class Away : uint8_t { Dead, Controlled, Asleep, Drinking };
		for (const Away away : {Away::Dead, Away::Controlled, Away::Asleep, Away::Drinking}) {
			SCOPED_TRACE(static_cast<int>(away));
			TearDown();
			SetUp();
			drawField(10, 1);
			const EntityID holder = createFieldhand({-6.0F, 0.0F});
			remember(holder, {-12.0F, 0.0F}, "Pond", assets::CapabilityType::Drinkable);
			settle();
			ASSERT_TRUE(runUntil([&] { return stripOf(holder).has_value(); }));
			const ClaimTarget strip = ClaimTarget::strip(*stripOf(holder));
			const EntityID	  waiting = createFieldhand({-6.0F, 2.0F});
			settle();
			run(1.0F);
			ASSERT_FALSE(stripOf(waiting).has_value());

			switch (away) {
				case Away::Dead:
					world->destroyEntity(holder);
					break;
				case Away::Controlled:
					ai->enterControl(holder);
					break;
				case Away::Asleep:
					setNeed(holder, "energy", 5.0F);
					decideAtOnce(holder);
					break;
				case Away::Drinking:
					setNeed(holder, "thirst", 5.0F);
					decideAtOnce(holder);
					break;
			}
			world->update(kTick);
			const std::optional<ClaimHolder> now = ai->claimIndex().useHolder(strip, {});
			EXPECT_TRUE(!now.has_value() || now->colonist == waiting);
			EXPECT_TRUE(runUntil([&] { return stripOf(waiting).has_value(); }, 3.0F));
		}
	}

	// Without it the strip he changes for is another's by the time he is ready.
	TEST_F(ChainStripTest, AStripIsKeptForWhoeverIsChangingForIt) {
		assets::AssetDefinition coatDefinition;
		coatDefinition.defName = "Coat";
		coatDefinition.label = "Coat";
		coatDefinition.handsRequired = 1;
		coatDefinition.category = assets::ItemCategory::Clothing;
		coatDefinition.capabilities.carryable = assets::CarryableCapability{1};
		coatDefinition.itemProperties = assets::ItemProperties{};
		coatDefinition.itemProperties->stackSize = 1;
		coatDefinition.itemProperties->massKg = 1.0F;
		auto garment = std::make_shared<assets::GarmentDef>();
		garment->wornIn = {assets::ClothingSlot::Outerwear};
		coatDefinition.garment = std::move(garment);
		assets::AssetRegistry::Get().registerTestDefinition(std::move(coatDefinition));

		drawField(10, 1);
		const EntityID changing = createFieldhand({-6.0F, 0.0F});
		world->addComponent<Colonist>(changing, Colonist{"Ada"});
		Goods		   goods = makeGoods(*world, "Coat", 1);
		const EntityID coat = goods.uniqueItems().front();
		ASSERT_TRUE(putOn(*world, changing, std::move(goods)).empty());
		ASSERT_TRUE(changeClothes(*world, changing, std::array{ClothesStep{.kind = ClothesStep::Kind::TakeOff, .item = coat}}).empty());
		// A job is held for somebody who would otherwise lie down.
		setNeed(changing, "energy", 25.0F);
		settle();
		ASSERT_TRUE(runUntil([&] { return jobsHeld() == 1; }, 3.0F));

		const EntityID other = createFieldhand({-1.0F, 0.5F});
		const auto before = world->getComponent<DecisionTrace>(other)->evaluatedAt;
		world->update(kTick);
		ASSERT_NE(world->getComponent<DecisionTrace>(other)->evaluatedAt, before);
		ASSERT_EQ(jobsHeld(), 1U) << "the change was over too soon to tell";
		bool wasTaken = stripOf(other).has_value();
		EXPECT_TRUE(runUntil([&] {
			wasTaken = wasTaken || stripOf(other).has_value();
			return stripOf(changing).has_value();
		}));
		EXPECT_FALSE(wasTaken);
		EXPECT_FALSE(isChanging(*world, changing));
	}

	// Without it a colonist starts the strip that failed him over and over, or gives up the whole field for it.
	TEST_F(ChainDoomedStripTest, ARefusedStripGivesWayToTheNext) {
		const uint64_t goal = drawField(10, 2);
		const EntityID colonist = createFieldhand({-3.0F, 0.0F});
		settle();
		const auto till = [&]() -> std::optional<EvaluatedOption> {
			const std::vector<EvaluatedOption> options = tracedOptionsOf(colonist);
			const auto						   found = std::ranges::find(options, goal, &EvaluatedOption::chainGoalId);
			return found != options.end() ? std::optional(*found) : std::nullopt;
		};
		const auto isOfferedAt = [&](float across) {
			const std::optional<EvaluatedOption> option = till();
			return option.has_value() && option->status == OptionStatus::Selected && option->targetPosition.has_value() &&
				   glm::distance(world::offset(kLanding, *option->targetPosition), glm::vec2(0.0F, across)) < 0.4F;
		};
		ASSERT_TRUE(runUntil([&] { return isOfferedAt(0.5F); }, 3.0F));
		EXPECT_FALSE(task(colonist).isActive()) << "it began";
		EXPECT_TRUE(runUntil([&] { return isOfferedAt(1.5F); }, 3.0F));
		EXPECT_TRUE(runUntil([&] { return !till().has_value() || till()->status != OptionStatus::Selected; }, 3.0F));
	}

	// Without it a narrow strip takes as long as a whole one, skill does nothing, ground that was reaped is as slow as any, or work
	// goes at another pace in long updates.
	TEST_F(ChainTillingTest, AStripTakesTheTimeItsAreaSays) {
		struct Case {
			std::int64_t widthMm;
			float		 level;
			int			 updates; // for the same 300 game seconds
			double		 millimeters;
			std::int64_t reapedMm = 0; // of the width, where a crop has been cut
		};
		for (const Case& each : std::initializer_list<Case>{
				 {1000, 10.0F, 50, 3000.0},
				 {1000, 10.0F, 1, 3000.0},
				 {600, 10.0F, 50, 5000.0},
				 {1000, 0.0F, 50, 3000.0 / 1.8},
				 {1000, 0.0F, 50, 12'000.0 / 1.8, 1000},
				 {1000, 10.0F, 50, 4800.0, 500},
			 }) {
			SCOPED_TRACE(each.millimeters);
			TearDown();
			SetUp();
			drawOutline({{0, 0}, {10'000, 0}, {10'000, each.widthMm}, {0, each.widthMm}}, 1);
			if (each.reapedMm > 0) {
				const fields::RowAxes						rows = fields::axesOf(store->all().front());
				const std::vector<geometry::RegionPolygon> stubble{{{{0, 0}, {10'000, 0}, {10'000, each.reapedMm}, {0, each.reapedMm}}, {}}};
				worked.join(rows, stubble);
				worked.move(rows, stubble, {.state = fields::GroundState::Tilled}, {.state = fields::GroundState::Worked});
			}
			const EntityID colonist = createFieldhand({-3.0F, 0.3F});
			world->addComponent<Skills>(colonist).setLevel("Farming", each.level);
			settle();
			ASSERT_TRUE(runUntil([&] { return isTilling(colonist); }));
			const double before = stretchOf(colonist)->workedMm;
			for (int update = 0; update < each.updates; ++update) {
				world->update(5.0F / static_cast<float>(each.updates));
			}
			ASSERT_TRUE(isTilling(colonist));
			EXPECT_NEAR(stretchOf(colonist)->workedMm - before, each.millimeters, 1.0);
			EXPECT_NEAR(position(colonist).x, static_cast<float>(stretchOf(colonist)->reached()) / 1000.0F, 0.3F)
				<< "he goes along with it";
		}
	}

	// Without it he tills under what lies there when an update is long, or the grass goes before he comes to it.
	TEST_F(ChainTillingTest, NoHalfMetreIsPassedUnlookedAtHoweverLongTheUpdate) {
		drawField(10, 1);
		std::vector<std::int64_t> looked;
		std::int64_t			  bareTo = 0;
		strips->setTakenNow([&](EntityID, const world::PointRing& about) {
			looked.push_back(std::llround(static_cast<double>(frame.millimeters(about).front().x) / 500.0));
			return std::vector<GroundTaken>{};
		});
		strips->setTurnUnder([&](const world::PointRing& about, const auto& /*isWorked*/) {
			for (const geometry::Vec2i64& corner : frame.millimeters(about)) {
				bareTo = std::max(bareTo, corner.x);
			}
		});
		const EntityID colonist = createFieldhand({-3.0F, 0.5F});
		settle();
		ASSERT_TRUE(runUntil([&] {
			if (const fields::Stretch* stretch = stretchOf(colonist); stretch != nullptr && isTilling(colonist)) {
				EXPECT_GE(bareTo + 2, stretch->reached()); // what is measured back from a place may be a millimetre off
				EXPECT_LE(bareTo, stretch->reached() + 502);
			}
			return hasReached(colonist, 1200);
		}));
		world->update(40.0F);
		run(1.0F);
		std::vector<std::int64_t> all(20);
		std::iota(all.begin(), all.end(), 0);
		EXPECT_EQ(looked, all);
		EXPECT_NEAR(tilledSquareMeters(), 10.0, 0.01);
	}

	// Without it he leaves his strip for the next one, or for a pile beside him, at one of the decisions he makes as he works.
	TEST_F(ChainTillingTest, HeStaysOnHisStripToItsEndWithNearerWorkAbout) {
		for (const std::int64_t width : {1, 3}) { // the one strip is the field's last
			SCOPED_TRACE(width);
			TearDown();
			SetUp();
			drawField(10, width);
			gatheringSite("Stick", 20, {5.0F, 6.0F});
			const EntityID colonist = createFieldhand({-3.0F, 0.5F});
			settle();
			ASSERT_TRUE(runUntil([&] { return hasReached(colonist, 3000); }));
			pileAt(colonist, {3.0F, static_cast<float>(width) + 0.5F}, "Stick", 6, 2);
			const std::uint64_t instance = task(colonist).instanceId;
			ASSERT_TRUE(runUntil([&] { return task(colonist).instanceId != instance || stretchOf(colonist) == nullptr; }, 60.0F));
			run(0.3F);
			EXPECT_NEAR(tilledSquareMeters(), 10.0, 0.01) << "he left before its end";
		}
	}

	// Without it what somebody called away has done is lost, or the next begins at the other end, which is nearer to him.
	TEST_F(ChainTillingTest, AnotherGoesOnFromWhereSomebodyCalledAwayStopped) {
		drawField(10, 1);
		const EntityID first = createFieldhand({-3.0F, 0.5F});
		remember(first, {-12.0F, 0.0F}, "Pond", assets::CapabilityType::Drinkable);
		settle();
		ASSERT_TRUE(runUntil([&] { return hasReached(first, 3000); }));
		setNeed(first, "thirst", 5.0F);
		decideAtOnce(first);
		ASSERT_TRUE(runUntil([&] { return !stripOf(first).has_value(); }, 1.0F));
		run(0.3F);
		ASSERT_EQ(worked.patches().size(), 1U);
		const auto stoppedAt = std::llround(fields::boxOf(worked.patches().front().ground.front().outer).highX);
		EXPECT_GE(stoppedAt, 3000);

		const EntityID second = createFieldhand({9.0F, 3.0F});
		settle();
		ASSERT_TRUE(runUntil([&] { return isTilling(second); }, 10.0F));
		EXPECT_EQ(stretchOf(second)->from, stoppedAt);
		EXPECT_EQ(stretchOf(second)->to, 10'000);
	}

	// Without it he is sent to a pile laid in his way over and over, or the rest is never tilled once it is gone.
	TEST_F(ChainTillingTest, APileLaidInHisWayEndsHisStripAndTheRestIsTilledOnceItIsGone) {
		drawField(10, 1);
		std::vector<GroundTaken> lying{{.position = kLanding + glm::vec2{5.2F, 0.5F}, .outline = {}}};
		strips->setTakenNow([&lying](EntityID, const world::PointRing&) { return lying; });
		bool isCounted = false;
		strips->setIsClear([&](EntityID) { return !isCounted || lying.empty(); });
		const EntityID colonist = createFieldhand({-3.0F, 0.5F});
		settle();
		std::set<std::uint64_t> tries;
		const auto				noteTry = [&] {
			 if (action(colonist).workedStrip() != nullptr) {
				 tries.insert(task(colonist).instanceId);
			 }
		};
		ASSERT_TRUE(runUntil([&] {
			noteTry();
			return hasReached(colonist, 3000);
		}));
		isCounted = true;
		ASSERT_TRUE(runUntil(
			[&] {
				noteTry();
				return tilledSquareMeters() > 4.99;
			},
			60.0F
		)) << "he goes on up to it";
		runUntil(
			[&] {
				noteTry();
				return false;
			},
			5.0F
		);
		EXPECT_EQ(tries.size(), 1U);
		EXPECT_NEAR(tilledSquareMeters(), 5.0, 0.01);
		EXPECT_FALSE(stripOf(colonist).has_value());

		lying.clear();
		EXPECT_TRUE(runUntil([&] { return tilledSquareMeters() > 9.99; }, 60.0F));
	}

	// Without it he stops where he arrives beside a strip's end that he can't stand on, over and over.
	TEST_F(ChainTillingTest, HeBeginsBesideAWallAndBesideATrunk) {
		for (const bool isWall : {false, true}) {
			SCOPED_TRACE(isWall);
			TearDown();
			SetUp();
			drawField(10, 1);
			if (isWall) {
				wall({-0.2F, -2.0F}, {-0.2F, 3.0F}, construction::FoundationState::Built);
			} else {
				trunkAt({-0.25F, 0.5F});
			}
			run(1.0F);
			const EntityID colonist = createFieldhand({3.0F, 3.0F});
			knowTheBuiltWalls(colonist);
			settle();
			ASSERT_TRUE(runUntil([&] { return action(colonist).workedStrip() != nullptr; }));
			ASSERT_EQ(stretchOf(colonist)->from, 0);
			const std::uint64_t instance = task(colonist).instanceId;
			EXPECT_TRUE(runUntil([&] { return hasReached(colonist, 2000); }));
			EXPECT_EQ(task(colonist).instanceId, instance);
		}
	}

	// Without it he is set down in a trunk or a pond, or on the far side of a wall, by one long step or by many short ones.
	TEST_F(ChainTillingTest, HeNeverStandsInATrunkOrInWaterNorGoesThroughAWall) {
		static world::globe::test_support::MadeUpGround land(world::WorldGrid::active().planet());
		static const bool isLaid = [] {
			// Over the near third of the field's one band, from a metre before it to a metre past it.
			land.addLake({.shore = fromLanding(5.0F, 0.35F).place(), .shoreMeters = 12.0, .acrossMeters = 4.0});
			land.stand(kLanding.place(), 250.0);
			placeEveryChunk(land.keeper());
			return true;
		}();
		ASSERT_TRUE(isLaid);
		for (const float longUpdate : {0.0F, 20.0F}) {
			SCOPED_TRACE(longUpdate);
			TearDown();
			SetUp();
			registerCollisions();
			nav->setGround(&land.keeper());
			drawField(10, 1);
			trunkAt({5.25F, 0.5F});
			wall({-0.5F, -2.0F}, {-0.5F, 3.0F}, construction::FoundationState::Built);
			const std::vector<GroundTaken> trunk{{.position = kLanding + glm::vec2{5.25F, 0.5F}, .outline = {}}};
			strips->setTakenNow([&trunk](EntityID, const world::PointRing&) { return trunk; });
			const EntityID colonist = createFieldhand({3.0F, 3.0F});
			knowTheBuiltWalls(colonist);
			settle();
			const auto expectHeStandsClear = [&] {
				ASSERT_TRUE(nav->isValidPosition(world->getComponent<Location>(colonist)->point))
					<< position(colonist).x << ", " << position(colonist).y;
				ASSERT_GT(position(colonist).x, -0.5F);
			};
			ASSERT_TRUE(runUntil([&] { return isTilling(colonist); }));
			ASSERT_EQ(stretchOf(colonist)->from, 0);
			if (longUpdate > 0.0F) {
				world->update(longUpdate); // more than takes him to the trunk
				ASSERT_NO_FATAL_FAILURE(expectHeStandsClear());
				EXPECT_LT(position(colonist).x, 5.05F);
			}
			EXPECT_TRUE(runUntil(
				[&] {
					expectHeStandsClear();
					return HasFatalFailure() || tilledSquareMeters() > 9.49;
				},
				90.0F
			));
		}
	}

	// Without it he begins a strip he can't get near to, works a little of it from afar, and is sent back to it for good.
	TEST_F(ChainTillingTest, AnEndHeCannotGetNearToIsPassedByForTheOther) {
		registerCollisions();
		drawField(10, 1);
		const EntityID colonist = createFieldhand({-3.0F, 0.5F});
		settle();
		ASSERT_TRUE(runUntil([&] {
			const WorkedStrip* till = action(colonist).workedStrip();
			return till != nullptr && !till->isAtStart;
		}));
		const std::uint64_t first = task(colonist).instanceId;
		wall({-0.9F, -1.0F}, {-0.9F, 2.0F}, construction::FoundationState::Built);
		knowTheBuiltWalls(colonist);
		ecs::setPosition(*world, colonist, kLanding + glm::vec2{-1.5F, 0.5F});
		// Each is a step past the wall, so he can't take it; a short one only brings him up against the wall.
		world->update(2.0F);
		world->update(2.0F);

		std::set<std::uint64_t> begun{first};
		ASSERT_TRUE(runUntil([&] {
			if (action(colonist).workedStrip() != nullptr) {
				begun.insert(task(colonist).instanceId);
			}
			return hasReached(colonist, 0) && task(colonist).instanceId != first;
		}));
		EXPECT_EQ(begun.size(), 2U);
		EXPECT_EQ(stretchOf(colonist)->from, 10'000);
		EXPECT_TRUE(worked.patches().empty()) << "he worked at the end he couldn't get to";
	}

	// Without it two side by side push each other off their work, or a second run of it goes another way.
	TEST_F(ChainTillingTest, TwoOnNeighbouringStripsFinishBothAndTheSameWayEachRun) {
		const auto tillBoth = [this] {
			TearDown();
			SetUp();
			registerCollisions();
			drawField(10, 2);
			createFieldhand({-3.0F, 0.5F});
			createFieldhand({-3.0F, 1.5F});
			settle();
			EXPECT_TRUE(runUntil([&] { return worked.stretches().size() == 2; }));
			run(10.0F);
			const SimulationChecksum midway = checksumOf(*world, &construction, &*store, &worked);
			EXPECT_TRUE(runUntil([&] { return tilledSquareMeters() > 19.99; }, 40.0F));
			return std::pair(midway, checksumOf(*world, &construction, &*store, &worked));
		};
		const auto first = tillBoth();
		const auto second = tillBoth();
		EXPECT_EQ(first.first.partsUnlike(second.first), std::vector<ChecksumPart>{});
		EXPECT_EQ(first.second.partsUnlike(second.second), std::vector<ChecksumPart>{});
	}

	// Without it work goes on in a field that is gone or whose rows run another way, or what was done of it is lost.
	TEST_F(ChainTillingTest, WhatIsDoneStaysWhenTheFieldGoesOrItsRowsAreTurned) {
		for (const bool isRemoved : {true, false}) {
			SCOPED_TRACE(isRemoved);
			TearDown();
			SetUp();
			drawField(10, 1);
			const EntityID colonist = createFieldhand({-3.0F, 0.5F});
			settle();
			ASSERT_TRUE(runUntil([&] { return hasReached(colonist, 2000); }));
			const double		  done = static_cast<double>(stretchOf(colonist)->reached()) / 1000.0;
			const fields::FieldId field = store->all().front().id;
			ASSERT_EQ(isRemoved ? store->remove(field) : store->setRows(field, 90'000), "");
			world->update(kTick);
			EXPECT_EQ(action(colonist).workedStrip(), nullptr);
			run(0.3F);
			EXPECT_NEAR(tilledSquareMeters(), done, 0.01);
			if (!isRemoved) {
				EXPECT_TRUE(runUntil([&] { return tilledSquareMeters() > 9.95; }, 90.0F)) << "the rest, along the new rows";
			}
		}
	}

	// Without it he works over the feet of somebody the player has put there, or keeps the strip when the player takes him.
	TEST_F(ChainTillingTest, HeWaitsForSomebodyThePlayerControlsAndTakenOverLetsGo) {
		drawField(10, 1);
		const EntityID colonist = createFieldhand({-3.0F, 0.5F});
		settle();
		ASSERT_TRUE(runUntil([&] { return hasReached(colonist, 1000); }));
		const EntityID inTheWay = createFieldhand({5.45F, 0.5F});
		ai->enterControl(inTheWay);
		ASSERT_TRUE(runUntil([&] { return hasReached(colonist, 4999); }));
		run(2.0F);
		ASSERT_TRUE(isTilling(colonist));
		EXPECT_EQ(stretchOf(colonist)->reached(), 5000);
		const glm::vec2 waitsAt = position(colonist);
		run(1.0F);
		EXPECT_EQ(position(colonist), waitsAt);
		ecs::setPosition(*world, inTheWay, kLanding + glm::vec2{5.45F, 3.0F});
		EXPECT_TRUE(runUntil([&] { return hasReached(colonist, 5300); }, 5.0F));

		const double done = static_cast<double>(stretchOf(colonist)->reached()) / 1000.0;
		ai->enterControl(colonist);
		run(0.3F);
		EXPECT_FALSE(stripOf(colonist).has_value());
		EXPECT_FALSE(action(colonist).isActive());
		EXPECT_TRUE(worked.stretches().empty());
		EXPECT_NEAR(tilledSquareMeters(), done, 0.01);
	}

	// Without it ground is tilled that there is nothing to sow on, or work stops halfway along a strip or for good.
	TEST_F(ChainTillingTest, TillingStopsWithinAStripAWorkerOfWhatTheSeedCoversAndGoesOnWithMore) {
		drawField(20, 4);
		setSeedIn(*world, seedStore, 4); // for 8 square metres
		const std::array<EntityID, 2> workers{createFieldhand({-3.0F, 0.5F}), createFieldhand({-3.0F, 2.5F})};
		for (const EntityID worker : workers) {
			world->addComponent<Skills>(worker).setLevel("Farming", 10.0F);
		}
		settle();
		ASSERT_TRUE(runUntil([&] { return std::ranges::all_of(workers, [this](EntityID worker) { return isTilling(worker); }); }, 10.0F));
		run(40.0F);
		EXPECT_NEAR(tilledSquareMeters(), 20.0, 0.01) << "the strip each had begun, to its end";
		EXPECT_EQ(GoalTaskRegistry::Get().goalCount(GoalType::Till), 0U);

		setSeedIn(*world, seedStore, 11); // for 22
		ASSERT_TRUE(runUntil([&] { return tilledSquareMeters() > 29.9; }, 60.0F));
		run(40.0F);
		EXPECT_LE(tilledSquareMeters(), 40.01);
		EXPECT_EQ(GoalTaskRegistry::Get().goalCount(GoalType::Till), 0U);
	}

	// Without it a field's first seed is never gathered, is carried about, or is cut for as long as any plant stands.
	TEST_F(ChainSeedTest, SeedIsCutAndLeftThereUntilThereIsEnough) {
		addCutter();
		const EntityID knowsNone = createFieldhand({-3.0F, -5.0F});
		settle();
		world->update(kTick);
		EXPECT_TRUE(offeredOf(cutter, "gather_seed", seedGoal).has_value());
		run(60.0F);
		EXPECT_FALSE(offeredOf(knowsNone, "gather_seed", seedGoal).has_value()) << "he remembers no plant that gives it";
		EXPECT_EQ(dropped, (std::vector<std::pair<std::string, uint32_t>>(4, {kSeed, 3U}))) << "nine are too few, and twelve enough";
		for (const glm::vec2 at : droppedAt) {
			EXPECT_NEAR(at.y, -4.0F, 2.0F) << "beside the plant";
		}
		EXPECT_EQ(ecs::availableQuantity(inventory(cutter), kSeed), 0U);
		EXPECT_EQ(GoalTaskRegistry::Get().goalCount(GoalType::Till), 0U) << "none of it is in storage";
	}

	// Without it seed is cut for a field that storage already holds enough for.
	TEST_F(ChainSeedTest, NoSeedIsCutWhileStorageHoldsEnough) {
		addCutter();
		const EntityID container = ruledContainer(cutter, {12.0F, -8.0F}, kSeed, 10, StoragePriority::High);
		settle();
		run(5.0F);
		EXPECT_TRUE(dropped.empty());
		setSeedIn(*world, container, 9);
		EXPECT_TRUE(runUntil([&] { return !dropped.empty(); })) << "one short";
	}

	// Without it a second field gets no seed once there is enough for the first.
	TEST_F(ChainSeedTest, WithSeedForOneFieldMoreIsCutForTheNext) {
		addCutter();
		ruledContainer(cutter, {12.0F, -8.0F}, kSeed, 10, StoragePriority::High);
		settle();
		run(5.0F);
		ASSERT_TRUE(dropped.empty());
		const fields::FieldStore::Added added = store->add(frame, metersRectangle(0, 5, 20, 6), 0);
		ASSERT_EQ(added.refusal, "");
		ASSERT_EQ(store->setCrop(added.id, crop), "");
		const EntityID field = world->createEntity();
		store->setEntity(added.id, field);
		GoalTask root;
		root.type = GoalType::Field;
		root.owner = GoalOwner::ConstructionGoalSystem;
		root.destinationEntity = field;
		root.destinationPosition = kLanding;
		root.status = GoalStatus::Blocked;
		wantSeed(field, GoalTaskRegistry::Get().createGoal(std::move(root)));
		run(60.0F);
		EXPECT_EQ(dropped, (std::vector<std::pair<std::string, uint32_t>>(4, {kSeed, 3U}))) << "ten more";
	}

	// Without it seed is cut beside a pile that is enough, where the middle of the pile's key cell falls in another cell.
	TEST_F(ChainSeedTest, SeedCountsWhereverInItsKeysCellItLies) {
		addCutter();
		std::optional<glm::vec2> askew;
		for (int step = 0; step < 400 && !askew.has_value(); ++step) {
			const glm::vec2 at{1.0F + 0.02F * static_cast<float>(step), -4.0F};
			const PlaceKey	key = placeKey(kLanding + at, id(kSeed));
			if (placeKey(placeKeyCentre(key), id(kSeed)) != key) {
				askew = at;
			}
		}
		if (!askew.has_value()) {
			GTEST_SKIP() << "the ground cuts the cells here so that every middle keeps its key";
		}
		EntityID pile = kInvalidEntity;
		pileAt(cutter, *askew, kSeed, 10, 10, &pile);
		settle();
		run(5.0F);
		EXPECT_TRUE(dropped.empty());
		world->getComponent<ResourceStack>(pile)->quantity = 9;
		EXPECT_TRUE(runUntil([&] { return !dropped.empty(); })) << "one short";
	}

	// Without it a field takes more or less seed than its area does, a strip stops when the last seed has left storage, or too
	// little seed leaves ground that nobody goes on with.
	TEST_F(ChainSowingTest, AFieldTakesTheSeedOfItsAreaAndWhatThatFallsShortOfStaysTilled) {
		drawTilled(20, 1, 20);
		const EntityID colonist = createFieldhand({-3.0F, 0.5F});
		const EntityID container = seedFor(colonist, 7);
		settle();
		ASSERT_TRUE(runUntil([&] { return seedIn(colonist) > 0; }));
		EXPECT_EQ(seedIn(colonist), 5U) << "for one strip";
		ASSERT_TRUE(runUntil([&] { return sown() > 13.9; }, 120.0F));
		run(5.0F);
		EXPECT_NEAR(sown(), 14.0, 0.01);
		EXPECT_NEAR(squareMeters(fields::GroundState::Tilled), 6.0, 0.01);
		EXPECT_EQ(seedIn(colonist) + seedIn(container), 0U);
		EXPECT_EQ(GoalTaskRegistry::Get().goalCount(GoalType::Sow), 0U);

		putSeedIn(container, 3);
		ASSERT_TRUE(runUntil([&] { return sown() > 19.99; }, 90.0F));
		EXPECT_EQ(seedIn(colonist) + seedIn(container), 0U);
		EXPECT_EQ(crops->plantings().all().size(), 1U) << "all sown in one day";
		EXPECT_TRUE(dropped.empty());
	}

	// Without it each stretch rounds its seed up, and a field's last corner waits for a unit it has had already.
	TEST_F(ChainSowingTest, TheLastCornerIsSownOnWhatTheFieldIsOwed) {
		drawOutline(metersRectangle(0, 0, 1, 5), 5);
		const auto tillBand = [this](std::int64_t band) {
			worked.join(fields::axesOf(store->all().front()), {{metersRectangle(0, band, 1, band + 1), {}}});
		};
		tillBand(0);
		setSeedIn(*world, seedStore, 0);
		const EntityID colonist = createFieldhand({-3.0F, 0.5F});
		const EntityID container = seedFor(colonist, 1);
		settle();
		ASSERT_TRUE(runUntil([&] { return sown() > 0.99; }));
		EXPECT_EQ(seedIn(colonist) + seedIn(container), 0U);
		run(1.0F);
		EXPECT_FALSE(strips->mayBeginStrip(store->all().front().entity)) << "a strip would be tilled for what is left of a unit";
		tillBand(1);
		ASSERT_TRUE(runUntil([&] { return sown() > 1.99; }));
		tillBand(2);
		run(5.0F);
		EXPECT_NEAR(sown(), 2.0, 0.01) << "the unit is used up";
	}

	// Without it the last of a field lies untilled for good once what was taken for the rest covers it, seed in storage or not.
	TEST_F(ChainSowingTest, TheLastOfAFieldIsTilledOnWhatItIsOwed) {
		for (const uint32_t left : {0U, 5U}) {
			SCOPED_TRACE(left);
			TearDown();
			SetUp();
			drawOutline(metersRectangle(0, 0, 1, 6), 6);
			const EntityID field = store->all().front().entity;
			const auto	   tillBands = [this](std::int64_t from, std::int64_t to) {
				worked.join(fields::axesOf(store->all().front()), {{metersRectangle(0, from, 1, to), {}}});
			};
			tillBands(0, 5);
			setSeedIn(*world, seedStore, 0);
			const EntityID colonist = createFieldhand({-3.0F, 0.5F});
			const EntityID container = seedFor(colonist, 3);
			settle();
			ASSERT_TRUE(runUntil([&] { return sown() > 4.99; }, 120.0F));
			putSeedIn(container, left);
			run(1.0F);
			EXPECT_TRUE(strips->mayBeginStrip(field));
			tillBands(5, 6);
			ASSERT_TRUE(runUntil([&] { return sown() > 5.99; }));
			EXPECT_EQ(seedIn(colonist) + seedIn(container), left) << "the third unit covers it";
			run(1.0F);
			EXPECT_FALSE(strips->mayBeginStrip(field));
		}
	}

	// Without it what a field is owed lies idle for as long as more is open than it covers, and there is no seed.
	TEST_F(ChainSowingTest, WhatTheFieldIsOwedIsSownThoughMoreIsOpen) {
		crop = defineCrop(0.3F);
		drawOutline({{0, 0}, {1000, 0}, {1000, 3000}, {10'000, 3000}, {10'000, 4000}, {0, 4000}}, 4);
		const EntityID field = store->all().front().entity;
		till(0, 1, 3);
		setSeedIn(*world, seedStore, 0);
		const std::array<EntityID, 3> sowers{
			createFieldhand({-3.0F, 0.5F}), createFieldhand({-3.0F, 1.5F}), createFieldhand({-3.0F, 2.5F})
		};
		const EntityID container = seedFor(sowers[0], 3);
		remember(sowers[1], {-3.0F, -6.0F}, "StorageContainer", assets::CapabilityType::Storage);
		remember(sowers[2], {-3.0F, -6.0F}, "StorageContainer", assets::CapabilityType::Storage);
		settle();
		ASSERT_TRUE(runUntil([&] { return sown() > 2.99; }, 60.0F));
		ASSERT_EQ(seedIn(container) + seedIn(sowers[0]) + seedIn(sowers[1]) + seedIn(sowers[2]), 0U) << "each brought one for 0.3";

		putSeedIn(seedStore, 1); // which none of them knows of
		worked.join(fields::axesOf(store->all().front()), {{metersRectangle(0, 3, 10, 4), {}}});
		ASSERT_TRUE(runUntil([&] { return sown() > 9.9; }, 60.0F));
		putSeedIn(seedStore, 0);
		run(5.0F);
		EXPECT_NEAR(sown(), 10.0, 0.05) << "three units' ground, and no more";
		EXPECT_FALSE(strips->mayBeginStrip(field, fields::StripWork::Sow));
		EXPECT_EQ(GoalTaskRegistry::Get().goalCount(GoalType::Sow), 0U);
	}

	// Without it grain is made or lost where a strip gives part of a unit, where somebody is called away or the rows are turned under
	// them, or between several.
	TEST_F(ChainReapingTest, APlantingGivesTheSameHoweverItIsCutUp) {
		enum class Broken : std::uint8_t { Never, EachTime, ByTurnedRows };
		struct Case {
			int			reapers;
			Broken		broken;
			std::size_t leastPiles;
		};
		for (const Case& each :
			 {Case{1, Broken::Never, 3}, Case{1, Broken::EachTime, 8}, Case{1, Broken::ByTurnedRows, 3}, Case{4, Broken::Never, 3}}) {
			SCOPED_TRACE(each.reapers * 10 + static_cast<int>(each.broken));
			TearDown();
			SetUp();
			crop = defineCrop(0.5F, 1.05F);
			drawRipe(10, 3);
			std::vector<EntityID> reapers;
			for (int reaper = 0; reaper < each.reapers; ++reaper) {
				reapers.push_back(createFieldhand({-3.0F, 0.5F + static_cast<float>(reaper)}));
			}
			settle();
			bool isTurned = false;
			ASSERT_TRUE(runUntil(
				[&] {
					if (each.broken != Broken::Never && !isTurned && isTilling(reapers.front()) &&
						stretchOf(reapers.front())->workedMm > 1700.0) {
						if (each.broken == Broken::EachTime) {
							ecs::setPosition(*world, reapers.front(), kLanding + glm::vec2{-3.0F, 0.5F}); // too far from his work
						} else {
							EXPECT_EQ(store->setRows(store->all().front().id, 90'000), "");
							isTurned = true;
						}
					}
					return crops->plantings().all().empty();
				},
				900.0F
			));
			EXPECT_EQ(unitsReaped(), 30U);
			EXPECT_GE(reaped.size(), each.leastPiles);
			EXPECT_NEAR(squareMeters(fields::GroundState::Worked), 30.0, 0.01);
			run(1.0F);
			EXPECT_EQ(GoalTaskRegistry::Get().goalCount(GoalType::Reap), 0U);
		}
	}

	// Without it a harvest waits for the field to be cleared of its own grain, a stretch is strewn in many piles, or what has stood
	// too long gives as much as ever.
	TEST_F(ChainReapingTest, EachStretchLeavesOnePileWhateverLiesOnTheField) {
		for (const double daysSinceRipe : {0.0, 6.0}) {
			SCOPED_TRACE(daysSinceRipe);
			TearDown();
			SetUp();
			const fields::PlantingId planting = drawRipe(20, 1, daysSinceRipe);
			const double			 rate = crops->unitsPerSquareMeter(planting);
			ASSERT_TRUE(daysSinceRipe == 0.0 ? rate == 1.0 : rate > 0.1 && rate < 0.9) << rate;
			strips->setIsClear([](EntityID) { return false; });
			createFieldhand({-3.0F, 0.5F});
			settle();
			ASSERT_TRUE(runUntil([&] { return crops->plantings().all().empty(); }, 200.0F));
			ASSERT_EQ(reaped.size(), 2U);
			EXPECT_EQ(unitsReaped(), static_cast<uint32_t>(20.0 * rate + 0.001));
			for (const Pile& pile : reaped) {
				EXPECT_NEAR(std::remainder(pile.at.x, 10.0F), 0.0F, 0.1F) << "where the stretch ended";
				EXPECT_NEAR(pile.at.y, 0.5F, 0.1F);
			}
		}
	}

	// Without it what is not ripe yet is cut with what is.
	TEST_F(ChainReapingTest, OnlyTheRipePlantingOfAFieldIsReaped) {
		drawTilled(10, 2, 10);
		ripen(sowGround(0, 5, 2));
		auto& time = world->getSystem<TimeSystem>();
		time.skipTime(time.gameDaySeconds());
		world->update(kTick);
		const fields::PlantingId green = sowGround(5, 10, 2);
		createFieldhand({-3.0F, 0.5F});
		settle();
		ASSERT_TRUE(runUntil([&] { return crops->plantings().all().size() == 1; }, 120.0F));
		run(5.0F);
		EXPECT_EQ(unitsReaped(), 10U);
		EXPECT_NEAR(sown(), 10.0, 0.01);
		EXPECT_NE(crops->plantings().get(green), nullptr);
	}

	// Without it a strip of one planting is taken for that of the other beside it, and its grain is counted at the other's yield.
	TEST_F(ChainReapingTest, TwoRipePlantingsSideBySideEachGiveTheirOwn) {
		drawTilled(10, 2, 10);
		const fields::PlantingId older = sowGround(0, 5, 2);
		auto&					 time = world->getSystem<TimeSystem>();
		time.skipTime(time.gameDaySeconds());
		world->update(kTick);
		const fields::PlantingId newer = sowGround(5, 10, 2);
		ASSERT_NE(older, newer);
		ripen(older, 6.0);
		ripen(newer);
		const double rate = crops->unitsPerSquareMeter(older);
		ASSERT_TRUE(rate > 0.1 && rate < 0.9) << rate;
		createFieldhand({-3.0F, 0.5F});
		settle();
		ASSERT_TRUE(runUntil([&] { return crops->plantings().all().empty(); }, 200.0F));
		EXPECT_EQ(reaped.size(), 4U);
		EXPECT_EQ(unitsReaped(), 10U + static_cast<uint32_t>(10.0 * rate + 0.001));
	}

	// Without it what somebody has cut is lost when the rest of the planting dies back under them, or they go on at nothing.
	TEST_F(ChainReapingTest, WhatWasCutIsKeptWhenThePlantingDiesBack) {
		const fields::PlantingId planting = drawRipe(10, 1);
		const EntityID			 colonist = createFieldhand({-3.0F, 0.5F});
		settle();
		ASSERT_TRUE(runUntil([&] { return hasReached(colonist, 3200); }, 60.0F));
		const auto cut = static_cast<uint32_t>(stretchOf(colonist)->workedMm / 1000.0);
		ripen(planting, 1000.0);
		run(1.0F);
		EXPECT_EQ(action(colonist).workedStrip(), nullptr);
		EXPECT_TRUE(worked.stretches().empty());
		EXPECT_TRUE(crops->plantings().all().empty());
		EXPECT_NEAR(squareMeters(fields::GroundState::Worked), 10.0, 0.01);
		ASSERT_EQ(reaped.size(), 1U);
		EXPECT_EQ(reaped.front().units, cut);
	}

	// Without it a crop goes with its field, or a field drawn over it in other rows leaves it standing.
	TEST_F(ChainReapingTest, WhatOutlivedItsFieldIsReapedFromTheNextDrawnOverIt) {
		drawRipe(10, 2);
		const EntityID colonist = createFieldhand({-3.0F, 0.5F});
		settle();
		ASSERT_EQ(store->remove(store->all().front().id), "");
		run(5.0F);
		EXPECT_NEAR(sown(), 20.0, 0.01);
		EXPECT_FALSE(stripOf(colonist).has_value()) << "it is nobody's work";

		addField(metersRectangle(0, 0, 10, 2), 30'000);
		ASSERT_TRUE(runUntil([&] { return crops->plantings().all().empty(); }, 180.0F));
		EXPECT_EQ(unitsReaped(), 20U);
	}

	// Without it somebody tills beside what still stands, which leaves slivers, or over the grain that lies there.
	TEST_F(ChainReapingTest, TheGroundIsTilledOnceAllIsReapedAndCarriedOff) {
		crop = defineCrop(0.5F, 1.05F);
		drawRipe(10, 2);
		putSeedIn(seedStore, 1000);
		bool isCarriedOff = false;
		strips->setIsClear([&](EntityID) { return sown() > 0.0 || isCarriedOff; });
		createFieldhand({-3.0F, 0.5F});
		createFieldhand({-3.0F, 1.5F});
		settle();
		run(kTick);
		ASSERT_TRUE(runUntil(
			[&] {
				EXPECT_EQ(GoalTaskRegistry::Get().goalCount(GoalType::Till), 0U);
				return crops->plantings().all().empty() || HasFailure();
			},
			120.0F
		));
		run(5.0F);
		EXPECT_EQ(GoalTaskRegistry::Get().goalCount(GoalType::Till), 0U);
		isCarriedOff = true;
		EXPECT_TRUE(runUntil([&] { return squareMeters(fields::GroundState::Tilled) > 19.99; }, 60.0F));
		EXPECT_NEAR(squareMeters(fields::GroundState::Worked), 0.0, 0.01);
	}

	// Without it what was tilled before waits beside ground nobody may till yet, until the last of a ripe planting is gone.
	TEST_F(ChainReapingTest, TilledGroundIsSownWhileWhatIsRipeHoldsUpTheTilling) {
		crop = defineCrop(0.5F, 1.05F);
		drawField(10, 3);
		const EntityID field = store->all().front().entity;
		till(0, 10, 1);
		run(2.0F);
		ASSERT_TRUE(strips->mayBeginStrip(field));
		ASSERT_TRUE(strips->openStrips(field, fields::StripWork::Sow).empty()) << "5 cm of it is still to be tilled";
		ripen(sowGround(0, 5, 1));
		run(2.0F);
		EXPECT_FALSE(strips->mayBeginStrip(field));
		EXPECT_FALSE(strips->openStrips(field, fields::StripWork::Sow).empty());
		EXPECT_TRUE(strips->mayBeginStrip(field, fields::StripWork::Sow));
	}

	// Without it whoever has no room for seed walks to the container for none, over and over, and holds a strip all the while.
	TEST_F(ChainSowingTest, NobodyWithAFullPackSetsOutToSow) {
		drawTilled(10, 1, 10);
		const EntityID colonist = createFieldhand({-3.0F, 0.5F});
		const uint32_t slots = std::exchange(inventory(colonist).maxCapacity, 0U);
		seedFor(colonist, 5);
		settle();
		run(3.0F);
		const std::vector<const GoalTask*> goals = GoalTaskRegistry::Get().getGoalsOfType(GoalType::Sow);
		ASSERT_EQ(goals.size(), 1U);
		const std::vector<EvaluatedOption> sowing = optionsOf(colonist, "sow", goals.front()->id);
		ASSERT_EQ(sowing.size(), 1U);
		EXPECT_EQ(sowing.front().status, OptionStatus::NoRoom);
		EXPECT_FALSE(stripOf(colonist).has_value());
		inventory(colonist).maxCapacity = slots;
		decideAtOnce(colonist);
		EXPECT_TRUE(runUntil([&] { return seedIn(colonist) == 5; }));
	}

	// Without it a strip is sown with ground in it still to be tilled, which is then a sliver left for a trip of its own, or
	// what was tilled waits for good beside ground there is no seed for. Or he fetches seed for the edge of a strip that was
	// tilled first, and not for what has been tilled since.
	TEST_F(ChainSowingTest, SowingKeepsBehindTillingAndStopsAtNothingTilled) {
		struct Case {
			uint32_t	seed = 0;
			double		squareMeters = 0.0;
			std::size_t stretches = 0;
		};
		for (const Case& each : {Case{30, 30.0, 3}, Case{10, 20.0, 2}}) {
			SCOPED_TRACE(each.seed);
			TearDown();
			tillWork = kTillAndSowWork;
			SetUp();
			crop = defineCrop(0.5F, 1.05F);
			drawField(10, 3);
			const EntityID field = store->all().front().entity;
			till(0, 10, 1);
			run(2.0F);
			EXPECT_TRUE(strips->mayBeginStrip(field));
			EXPECT_TRUE(strips->openStrips(field, fields::StripWork::Sow).empty()) << "5 cm of the first is still to be tilled";

			setSeedIn(*world, seedStore, 0);
			const EntityID colonist = createFieldhand({-3.0F, 0.5F});
			seedFor(colonist, each.seed);
			settle();
			std::size_t						begun = 0;
			uint32_t						fetchedFirst = 0;
			std::optional<fields::StripKey> last;
			ASSERT_TRUE(runUntil(
				[&] {
					fetchedFirst = begun == 0 ? std::max(fetchedFirst, seedIn(colonist)) : fetchedFirst;
					const fields::Stretch*				  stretch = stretchOf(colonist);
					const std::optional<fields::StripKey> now =
						stretch != nullptr && stretch->strip.work == fields::StripWork::Sow ? std::optional(stretch->strip) : std::nullopt;
					begun += now.has_value() && now != last ? 1U : 0U;
					last = now;
					return sown() > each.squareMeters - 0.01;
				},
				300.0F
			));
			EXPECT_EQ(begun, each.stretches);
			if (each.seed == 30) {
				EXPECT_EQ(fetchedFirst, 6U) << "for 10.5 square metres, the one strip on offer";
			}
			run(1.0F);
			EXPECT_NEAR(sown(), each.squareMeters, 0.01);
			EXPECT_NEAR(squareMeters(fields::GroundState::Tilled), 0.0, 0.01);
			EXPECT_EQ(strips->seedWanted(field, id(kSeed)), each.squareMeters < 30.0 ? 5U : 0U);
		}
	}

	// Without it work goes on for a crop nobody wants any more, or in a field that is gone, or what was done or carried is lost.
	TEST_F(ChainSowingTest, WhatIsSownAndTheSeedLeftAreKeptWhenTheCropOrTheFieldGoes) {
		for (const bool isRemoved : {true, false}) {
			SCOPED_TRACE(isRemoved);
			TearDown();
			SetUp();
			drawTilled(10, 1, 10);
			const EntityID colonist = createFieldhand({-3.0F, 0.5F});
			seedFor(colonist, 5);
			settle();
			ASSERT_TRUE(runUntil([&] { return hasReached(colonist, 3000); }, 60.0F));
			const double		  done = static_cast<double>(stretchOf(colonist)->reached()) / 1000.0;
			const fields::FieldId field = store->all().front().id;
			ASSERT_EQ(isRemoved ? store->remove(field) : store->setCrop(field, 0), "");
			world->update(kTick);
			EXPECT_EQ(action(colonist).workedStrip(), nullptr);
			run(3.0F);
			EXPECT_NEAR(sown(), done, 0.01);
			EXPECT_NEAR(squareMeters(fields::GroundState::Tilled), 10.0 - done, 0.01);
			ASSERT_EQ(crops->plantings().all().size(), 1U);
			EXPECT_EQ(crops->plantings().all().front().sowing.crop, crop) << "it grows on";
			uint32_t seed = seedIn(colonist);
			for (const auto& [item, units] : dropped) {
				seed += item == kSeed ? units : 0U;
			}
			EXPECT_EQ(seed, 3U);
			EXPECT_TRUE(worked.stretches().empty());
			EXPECT_FALSE(stripOf(colonist).has_value());
			EXPECT_EQ(GoalTaskRegistry::Get().goalCount(GoalType::Sow), 0U);
		}
	}

	// Without it two sowers fetch for the same ground, or each rounds his strip's seed up time after time, or a replay parts from
	// the game it is of.
	TEST_F(ChainSowingTest, TwoSowersTakeWhatTheirFieldWantsAndTheSameWayEachRun) {
		const auto sowBoth = [this] {
			TearDown();
			SetUp();
			registerCollisions();
			crop = defineCrop(0.5F, 1.05F);
			drawTilled(10, 4, 10);
			const std::array<EntityID, 2> sowers{createFieldhand({-3.0F, 0.5F}), createFieldhand({-3.0F, 1.5F})};
			const EntityID				  container = seedFor(sowers[0], 24);
			remember(sowers[1], {-3.0F, -6.0F}, "StorageContainer", assets::CapabilityType::Storage);
			settle();
			EXPECT_TRUE(runUntil([&] { return worked.stretches().size() == 2; }));
			run(10.0F);
			const SimulationChecksum midway = checksumOf(*world, &construction, &*store, &worked);
			EXPECT_TRUE(runUntil([&] { return sown() > 39.99; }, 180.0F));
			EXPECT_GE(seedIn(container), 3U) << "20 for 40 square metres, and at most one over";
			EXPECT_LE(seedIn(container), 4U);
			EXPECT_EQ(seedIn(sowers[0]) + seedIn(sowers[1]), 0U);
			return std::pair(midway, checksumOf(*world, &construction, &*store, &worked));
		};
		const auto first = sowBoth();
		const auto second = sowBoth();
		EXPECT_EQ(first.first.partsUnlike(second.first), std::vector<ChecksumPart>{});
		EXPECT_EQ(first.second.partsUnlike(second.second), std::vector<ChecksumPart>{});
	}

	// Without it whoever stops partway loses the seed he still has, or what he had sown.
	TEST_F(ChainSowingTest, CalledAwayHeKeepsTheSeedLeftAsFoodOrSetsItDown) {
		for (const bool isFood : {true, false}) {
			SCOPED_TRACE(isFood);
			TearDown();
			SetUp();
			if (isFood) {
				assets::AssetDefinition grain = *assets::AssetRegistry::Get().getDefinition(kSeed);
				grain.itemProperties->edible = assets::EdibleCapability{0.3F, 50.0F, true};
				assets::AssetRegistry::Get().registerTestDefinition(std::move(grain));
			}
			drawTilled(10, 1, 10);
			const EntityID colonist = createFieldhand({-3.0F, 0.5F});
			remember(colonist, {-12.0F, 0.0F}, "Pond", assets::CapabilityType::Drinkable);
			const EntityID container = seedFor(colonist, 5);
			settle();
			ASSERT_TRUE(runUntil([&] { return hasReached(colonist, 3000); }, 60.0F));
			EXPECT_EQ(seedIn(colonist), 3U) << "two are in the ground";
			setNeed(colonist, "thirst", 5.0F);
			decideAtOnce(colonist);
			ASSERT_TRUE(runUntil([&] { return !stripOf(colonist).has_value(); }, 1.0F));
			run(0.3F);
			EXPECT_GE(sown(), 3.0);
			EXPECT_LT(sown(), 4.0);
			EXPECT_TRUE(task(colonist).load.empty()) << "seed is no delivery to take up again";
			ClaimIndex scratch;
			EXPECT_EQ(ai->claimIndex().findViolation(*world, scratch), std::nullopt);
			if (isFood) {
				run(3.0F);
				EXPECT_EQ(seedIn(colonist), 3U);
				EXPECT_TRUE(dropped.empty());
			} else {
				EXPECT_TRUE(runUntil([&] { return !dropped.empty(); }, 60.0F));
				EXPECT_EQ(dropped, (std::vector<std::pair<std::string, uint32_t>>{{kSeed, 3U}}));
				EXPECT_EQ(seedIn(colonist), 0U);
			}

			putSeedIn(container, 3);
			EXPECT_TRUE(runUntil([&] { return sown() > 9.99; }, 90.0F));
			EXPECT_EQ(seedIn(container), 0U) << "and no more than the rest takes";
		}
	}

	// Without it seed goes into cold ground, or never into any once a field has been too cold.
	TEST_F(ChainSowingTest, NobodySowsUntilADayIsWarmEnough) {
		TearDown();
		swing = 150;
		SetUp();
		auto&		 time = world->getSystem<TimeSystem>();
		const auto&	 weather = world->getSystem<WeatherSystem>();
		const auto	 meanOf = [&](std::int64_t day) { return weather.dailyMeanTemperature(kLanding, time.middayOf(day)); };
		// The landing may be on the warmest day of the year, as it is in the south of this planet.
		const auto	 landed = time.gameDay();
		std::int64_t coldest = landed;
		for (std::int64_t day = landed; day < landed + 400; ++day) {
			coldest = meanOf(day) < meanOf(coldest) ? day : coldest;
		}
		std::int64_t warmer = coldest;
		while (warmer < coldest + 400 && meanOf(warmer) < meanOf(coldest) + 0.2) {
			++warmer;
		}
		ASSERT_LT(warmer, coldest + 400) << "every day is as warm here";
		assets::AssetDefinition plant = *assets::AssetRegistry::Get().getDefinition(kCrop);
		plant.cultivation->sowAtLeastC = static_cast<float>(meanOf(coldest) + 0.1);
		assets::AssetRegistry::Get().registerTestDefinition(std::move(plant));

		time.skipTime(static_cast<double>(coldest - landed) * time.gameDaySeconds());
		drawTilled(10, 1, 10);
		setSeedIn(*world, seedStore, 5);
		run(3.0F);
		EXPECT_FALSE(strips->openStrips(store->all().front().entity, fields::StripWork::Sow).empty());
		EXPECT_EQ(GoalTaskRegistry::Get().goalCount(GoalType::Sow), 0U);
		time.skipTime(static_cast<double>(warmer - coldest) * time.gameDaySeconds());
		run(3.0F);
		EXPECT_EQ(GoalTaskRegistry::Get().goalCount(GoalType::Sow), 1U);
	}

	// Without it a field partly behind walls is left alone for the strips he can't get to, or for what lies between them: the
	// walls leave out its one corner, which every outline round the rest takes in.
	TEST_F(ChainStripTest, AFieldPartlyWalledInIsTilledInTheCornerLeftOut) {
		drawField(20, 20);
		meshAllRound();
		const EntityID colonist = createFieldhand({-6.0F, 15.0F});
		wallInAllButACorner(colonist);
		settle();
		ASSERT_TRUE(runUntil([&] { return !noWayTo(colonist).empty(); }, 10.0F));
		const std::vector<glm::vec2> shut = noWayTo(colonist);
		EXPECT_EQ(shut.size(), 50U) << "the ends of the 30 strips behind the walls, and the near ones of the corner's 10";
		EXPECT_TRUE(std::ranges::none_of(shut, [](glm::vec2 end) { return end.x > 11.5F && end.y < 9.0F; })) << "nothing bars these";
		ASSERT_TRUE(runUntil([&] { return walksToAStrip(colonist); }, 10.0F));
		const glm::vec2 end = world::offset(kLanding, task(colonist).targetPosition);
		EXPECT_GT(end.x, 11.0F);
		EXPECT_LT(end.y, 10.0F);
	}

	// Without it one shut out of a field keeps others off it, or never comes back to it. The other knows of no wall, which
	// stands for anybody with a way in.
	TEST_F(ChainStripTest, AFieldIsWorkedWhileAnotherIsShutOutAndByHimOnceTheWallsAreDown) {
		drawField(10, 4);
		const EntityID shutOut = createFieldhand({-6.0F, 0.0F});
		const EntityID other = createFieldhand({-6.0F, 3.0F});
		const std::vector<construction::SegmentId> ring = knownRing(shutOut, {5.0F, 2.0F}, 8.0F);
		settle();
		ASSERT_TRUE(runUntil([&] { return !noWayTo(shutOut).empty() && stripOf(other).has_value() && position(other).x > -1.0F; }));
		EXPECT_FALSE(stripOf(shutOut).has_value());

		takeDown(shutOut, ring);
		EXPECT_TRUE(runUntil([&] { return walksToAStrip(shutOut); }, 10.0F));
		EXPECT_TRUE(stripOf(other).has_value());
	}

	// Without it somebody let out of a room he was shut in, far from the field, never works it.
	TEST_F(ChainStripTest, ShutInThenSetOutsideHeGoesToTheField) {
		drawField(10, 4);
		meshBand(*world, {{-9.0F, 2.0F}, {-4.0F, -5.0F}}); // so his going moves no ground
		const EntityID colonist = createFieldhand({-9.0F, 2.0F});
		knownRing(colonist, {-9.0F, 2.0F}, 3.0F);
		settle();
		expectHeWorksOnceSetDownAt(colonist, {-4.0F, -5.0F});
	}

	// Without it somebody let into a yard larger than the field, and not in among its strips, never works it.
	TEST_F(ChainStripTest, ShutOutThenSetInsideTheWallsHeGoesToTheField) {
		drawField(10, 4);
		meshBand(*world, {{-8.0F, 2.0F}, {-3.0F, 9.0F}}); // so his going moves no ground
		const EntityID colonist = createFieldhand({-8.0F, 2.0F});
		knownRing(colonist, {5.0F, 2.0F}, 11.0F);
		settle();
		expectHeWorksOnceSetDownAt(colonist, {-3.0F, 9.0F});
	}

	// Without it somebody who stood between the shut strips as they were looked for never works them once let in.
	TEST_F(ChainStripTest, ShutOutInTheCornerLeftOutThenSetInsideHeGoesToTheField) {
		drawField(20, 20);
		lieOver({{.lowX = 10, .lowY = -1, .highX = 21, .highY = 10}});
		meshAllRound();
		meshBand(*world, {{15.0F, 5.0F}, {5.0F, 15.0F}}); // so his going moves no ground
		const EntityID colonist = createFieldhand({15.0F, 5.0F});
		wallInAllButACorner(colonist);
		settle();
		expectHeWorksOnceSetDownAt(colonist, {5.0F, 15.0F});
	}

	// Without it a colony where doors are locked and unlocked all the time, or ground changes, has him forever trying a field he
	// can't get to and never at the work below it.
	TEST_F(ChainStripTest, HeDoesLowerWorkBetweenTriesAtAFieldWhileTheGroundKeepsChanging) {
		drawField(10, 4);
		const Root	   site = gatheringSite("Stick", 20, {-12.0F, 4.0F});
		const EntityID colonist = createFieldhand({-6.0F, 0.0F});
		pileAt(colonist, {-9.0F, 2.0F}, "Stick", 6, 2);
		knownRing(colonist, {5.0F, 2.0F}, 8.0F);
		const construction::OpeningId farDoor = lockedDoorFarOff();
		settle();
		Tries					  tries;
		std::set<std::uint64_t> epochs;
		int						  update = 0;
		ASSERT_TRUE(runUntil(
			[&] {
				look(colonist, tries);
				epochs.insert(nav->connectivityEpoch());
				turnTheKeyNowAndThen(farDoor, ++update);
				return tries.searches >= 2;
			},
			kFindingSeconds + 20.0F
		));
		EXPECT_GT(epochs.size(), 5U);
		EXPECT_EQ(tries.strips, tries.searches) << "one refusal and he is past the field";
		EXPECT_EQ(tries.putOffs, tries.searches) << "put off until he is looked for, and never again";
		EXPECT_EQ(deliveredTo(site, "Stick"), 6U);
	}

	// Without it everybody shut out of part of a field at once walks over the ground in the same update, or only the first
	// of them does and the others leave the whole field alone, while the ground keeps changing for good.
	TEST_F(ChainStripTest, SeveralShutOutTogetherLookForAWayOneAnUpdateAndEachWorksThePartOpenToHim) {
		drawField(40, 4);
		std::array<EntityID, 4> colonists{};
		std::array<Tries, 4>	tries;
		for (std::size_t index = 0; index < colonists.size(); ++index) {
			colonists[index] = createFieldhand({-4.0F, 0.5F + static_cast<float>(index)});
		}
		knownRing(colonists.front(), {10.0F, 2.0F}, 12.0F);
		for (const EntityID colonist : colonists) {
			knowTheBuiltWalls(colonist);
		}
		const construction::OpeningId farDoor = lockedDoorFarOff();
		settle();
		const auto total = [&tries](std::size_t Tries::*count) {
			std::size_t sum = 0;
			for (const Tries& his : tries) {
				sum += his.*count;
			}
			return sum;
		};
		std::size_t				most = 0;
		std::ptrdiff_t			mostWaiting = 0;
		int						update = 0;
		std::set<std::uint64_t> epochs;
		ASSERT_TRUE(runUntil(
			[&] {
				turnTheKeyNowAndThen(farDoor, ++update);
				epochs.insert(nav->connectivityEpoch());
				const std::size_t before = total(&Tries::searches);
				for (std::size_t index = 0; index < colonists.size(); ++index) {
					look(colonists[index], tries[index]);
				}
				most = std::max(most, total(&Tries::searches) - before);
				mostWaiting = std::max(mostWaiting, std::ranges::count_if(tries, &Tries::isPutOff));
				// Past when what the first of them found goes again, the ground having changed.
				const bool isLater = update > static_cast<int>(SourceReachMemo::kVerdictMinTicks) + 20;
				return isLater && std::ranges::all_of(colonists, [&](EntityID colonist) {
					const std::optional<fields::StripKey> strip = stripOf(colonist);
					return strip.has_value() && strip->segment >= 2;
				});
			},
			kFindingSeconds + 20.0F
		));
		EXPECT_EQ(most, 1U);
		EXPECT_GT(epochs.size(), 1U);
		EXPECT_GT(mostWaiting, 1) << "no two waited at once, so this showed nothing";
		for (const Tries& his : tries) {
			EXPECT_EQ(his.strips, 2U) << "the one he was refused, and the one he works";
		}
	}

	// Without it one who dies while ways are looked for him keeps everybody else waiting, or stays in the checksum.
	TEST_F(ChainStripTest, WhoeverIsNextIsLookedForAtOnceWhenTheOneBeforeIsGone) {
		drawField(50, 50);
		meshAllRound();
		ai->setLookStepsAnUpdate(100); // more ends than that, so no look is over in an update
		const EntityID first = createFieldhand({-6.0F, -6.0F});
		const EntityID second = createFieldhand({-6.0F, -4.0F});
		knownRing(first, {25.0F, 25.0F}, 27.0F);
		knowTheBuiltWalls(second);
		settle();
		ASSERT_TRUE(runUntil([&] { return ai->fieldLook().has_value(); }, 10.0F));
		const EntityID gone = ai->fieldLook()->colonist;
		const EntityID next = gone == first ? second : first;
		world->getComponent<SourceReachMemo>(next)->putOffField(store->all().front().entity, 0);
		world->destroyEntity(gone);
		world->update(kTick);
		ASSERT_TRUE(ai->fieldLook().has_value());
		EXPECT_EQ(ai->fieldLook()->colonist, next);

		const auto checksum = [&] {
			return checksumOf(*world, &construction, &*store, &worked);
		};
		const SimulationChecksum looking = checksum();
		ai->setNavigationSystem(nav);
		EXPECT_FALSE(ai->fieldLook().has_value());
		EXPECT_EQ(looking.partsUnlike(checksum()), std::vector{ChecksumPart::Routes});

		ASSERT_TRUE(runUntil([&] { return ai->fieldLook().has_value(); }, 1.0F));
		world->destroyEntity(next);
		world->update(kTick);
		EXPECT_FALSE(ai->fieldLook().has_value());
	}

	// Without it a field whose look is begun again and again keeps him and everybody after him waiting for good.
	TEST_F(ChainStripTest, ALookThatNeverEndsIsGivenUpForAWhile) {
		drawField(50, 50);
		meshAllRound();
		ai->setLookStepsAnUpdate(100); // more ends than that, so no look is over in an update
		const EntityID colonist = createFieldhand({-6.0F, -6.0F});
		knownRing(colonist, {25.0F, 25.0F}, 27.0F);
		const construction::OpeningId farDoor = lockedDoorFarOff();
		settle();
		bool	   isLocked = true;
		const auto turnTheKey = [&] {
			isLocked = !isLocked;
			EXPECT_TRUE(construction.setDoorSetting(
				farDoor, isLocked ? construction::DoorSetting::LockedClosed : construction::DoorSetting::Ordinary
			));
		};
		ASSERT_TRUE(runUntil([&] { return ai->fieldLook().has_value(); }, 10.0F));
		EXPECT_TRUE(runUntil(
			[&] {
				turnTheKey();
				return !ai->fieldLook().has_value();
			},
			static_cast<float>(AIDecisionSystem::kMostUpdatesAField + 10) * kTick
		));
		EXPECT_TRUE(noWayTo(colonist).empty()) << "it was done in spite of the key, which hides what this is for";
		EXPECT_TRUE(world->getComponent<SourceReachMemo>(colonist)->isPutOff(store->all().front().entity));
		ai->setLookStepsAnUpdate(AIDecisionSystem::kLookStepsAnUpdate);
		EXPECT_TRUE(runUntil([&] { return !noWayTo(colonist).empty(); }, kFindingSeconds + 10.0F)) << "nor is it looked for again";
	}

	// Without it a field too large to be looked over in that many updates is passed by for good, its open part too.
	TEST_F(ChainStripTest, ALookThatIsOnlyLongGoesOnToItsEnd) {
		drawField(50, 50);
		meshAllRound();
		const EntityID colonist = createFieldhand({-6.0F, -6.0F});
		knownRing(colonist, {25.0F, 25.0F}, 27.0F);
		ai->setLookStepsAnUpdate(1); // an end an update at the most, beside the walk, and there are 300 ends
		settle();
		ASSERT_TRUE(runUntil([&] { return ai->fieldLook().has_value(); }, 10.0F));
		for (std::uint64_t update = 0; update < AIDecisionSystem::kMostUpdatesAField + 10; ++update) {
			world->update(kTick);
			ASSERT_TRUE(ai->fieldLook().has_value()) << "after " << update << " updates";
		}
		ASSERT_TRUE(noWayTo(colonist).empty()) << "it was done already, which hides what this is for";
		ai->setLookStepsAnUpdate(AIDecisionSystem::kLookStepsAnUpdate);
		EXPECT_TRUE(runUntil([&] { return !noWayTo(colonist).empty(); }, 10.0F));
	}

	// Without it each of the fields he has behind him takes an update of its own, and many on the move wait for them all.
	TEST_F(ChainStripTest, WhetherHeStillStandsThereIsAskedAtOnceForAllFieldsLookedOverFromOnePlace) {
		const EntityID colonist = createFieldhand({-4.0F, -12.0F});
		settle();
		run(1.0F); // what he remembers is kept from his first decision on
		const std::array<EntityID, 3> fields{world->createEntity(), world->createEntity(), world->createEntity()};
		const auto					  lookedOverIn = [&](std::uint64_t tick) {
			   for (const EntityID field : fields) {
				   world->getComponent<SourceReachMemo>(colonist)->recordFieldEnds(
					   field, fromLanding(0.0F, -12.0F), tick, {fromLanding(5.0F, 5.0F)}
				   );
			   }
		};
		lookedOverIn(0);
		// Late enough not to be forgotten for what changed before.
		lookedOverIn(world->getComponent<SourceReachMemo>(colonist)->forgetsBefore().value_or(0));
		const auto dueAt = [&](EntityID field) {
			const SourceReachMemo::FieldEnds* const record = world->getComponent<SourceReachMemo>(colonist)->fieldLookedOver(field);
			return record != nullptr ? record->dueAt : 0;
		};
		const std::uint64_t before = dueAt(fields.front());
		ASSERT_TRUE(runUntil(
			[&] { return std::ranges::any_of(fields, [&](EntityID field) { return dueAt(field) != before; }); }, kFindingSeconds + 10.0F
		));
		EXPECT_GT(dueAt(fields.front()), before);
		for (const EntityID field : fields) {
			EXPECT_EQ(dueAt(field), dueAt(fields.front()));
		}
	}

	// Without it what was learned of one strip's ground is read as another's once a strip opens before it.
	TEST_F(ChainStripTest, AStripThatOpensIsNotTakenForTheOneWhosePlaceInTheListItHas) {
		drawField(40, 1);
		shutOff({15.0F, 0.5F}, 7.0F);
		lieOver({{.lowX = -1, .lowY = -1, .highX = 10, .highY = 2}, {.lowX = 20, .lowY = -1, .highX = 30, .highY = 2}});
		const EntityID colonist = createFieldhand({-3.0F, 0.5F});
		world->getComponent<MovementTarget>(colonist)->speed = 0.0F;
		settle();
		ASSERT_FALSE(nav->connected(fromLanding(-3.0F, 0.5F), fromLanding(10.0F, 0.5F)));
		ASSERT_TRUE(runUntil([&] { return stripOf(colonist).has_value(); }));
		ASSERT_EQ(stripOf(colonist)->segment, 3) << "the second is shut off";
		const auto epoch = nav->connectivityEpoch();

		lieOver({{.lowX = 20, .lowY = -1, .highX = 41, .highY = 2}});
		ASSERT_EQ(strips->openStrips(store->all().front().entity).size(), 2U);
		decideAtOnce(colonist);
		EXPECT_TRUE(runUntil([&] { return stripOf(colonist).has_value() && stripOf(colonist)->segment == 0; }, 3.0F));
		EXPECT_EQ(nav->connectivityEpoch(), epoch) << "the ground changed too, which hides what this is for";
	}

	// Without it a field whose nearest strips nobody can get to is given up for good, more of them than one decision asks about.
	TEST_F(ChainStripTest, AStripPastManyHeCannotGetToIsFoundAndWorked) {
		if (world::test::isAtPlace({6})) {
			GTEST_SKIP() << "this near the pole east turns so much over 35 m that the barriers do not meet";
		}
		drawField(10, 40);
		meshAllRound();
		shutOff({15.0F, 15.0F}, 17.5F);
		run(1.0F);
		const EntityID colonist = createFieldhand({-6.0F, -6.0F});
		settle();
		ASSERT_FALSE(nav->connected(fromLanding(-6.0F, -6.0F), fromLanding(0.0F, 20.5F)));
		ASSERT_TRUE(nav->connected(fromLanding(-6.0F, -6.0F), fromLanding(0.0F, 35.5F)));
		ASSERT_TRUE(runUntil([&] { return stripOf(colonist).has_value(); }, 10.0F));
		EXPECT_GE(stripOf(colonist)->band, 32);
	}

	// Without it one large field keeps every other from being looked at for as long as the ground keeps changing.
	TEST_F(ChainStripTest, AFieldTooLargeToLookOverBetweenTwoChangesHoldsNoOtherUp) {
		std::map<EntityID, std::vector<TileGround>> tiles;
		strips->setGroundTaken([&tiles](EntityID field) { return std::span<const TileGround>(tiles[field]); });
		strips->setStripsCutPerUpdate(100'000);
		const auto draw = [&](const geometry::Ring& outline) {
			const fields::FieldStore::Added added = store->add(frame, outline, 0);
			EXPECT_EQ(added.refusal, "");
			const EntityID field = world->createEntity();
			store->setEntity(added.id, field);
			tiles[field] = {{.corners = frame.ring(outline), .known = true}};
			return field;
		};
		const EntityID large = draw(metersRectangle(0, 0, 100, 100));
		const EntityID small = draw(metersRectangle(0, 101, 10, 105));
		shutOff({20.0F, -12.0F}, 2.0F);
		run(1.0F);
		settle();
		ASSERT_EQ(strips->openStrips(large).size(), 1000U);
		ASSERT_EQ(strips->openStrips(small).size(), 4U);
		const geometry::nav::ComponentLabel his = nav->componentAt(fromLanding(-5.0F, -12.0F));
		ASSERT_NE(his, geometry::nav::kNoComponent);

		strips->stripsToChoose(large)->awaitLook(his);
		strips->stripsToChoose(small)->awaitLook(his);
		EntityID				barrier = kInvalidEntity;
		int						update = 0;
		std::set<std::uint64_t> epochs;
		EXPECT_TRUE(runUntil(
			[&] {
				epochs.insert(nav->labelsEpoch());
				if (update % 6 == 0) {
					barrier = world->createEntity();
					ecs::setPosition(*world, barrier, kLanding + glm::vec2{5.0F, -12.0F});
					world->addComponent<Appearance>(barrier, Appearance{"Test_BarrierAcross"});
				} else if (update % 6 == 3) {
					world->destroyEntity(barrier);
				}
				++update;
				return !strips->stripsToChoose(small)->isAwaited();
			},
			10.0F
		));
		EXPECT_GT(epochs.size(), 1U);
		EXPECT_TRUE(strips->stripsToChoose(large)->isAwaited()) << "the large one was looked over, which hides what this is for";
	}

	// Without it a field is never looked over in a colony where doors are locked and unlocked all the time.
	TEST_F(ChainStripTest, ADoorUnlockedWhileAFieldIsLookedOverLeavesTheLookStanding) {
		const EntityID				  field = drawLargeField();
		const construction::OpeningId farDoor = lockedDoorFarOff();
		run(1.0F);
		settle();
		const geometry::nav::ComponentLabel his = nav->componentAt(fromLanding(-5.0F, -12.0F));
		ASSERT_NE(his, geometry::nav::kNoComponent);
		strips->stripsToChoose(field)->awaitLook(his);
		ASSERT_TRUE(runUntil([&] { return endsAsked(field) >= 400; }, 10.0F));
		ASSERT_TRUE(strips->stripsToChoose(field)->isAwaited());

		const std::size_t	asked = endsAsked(field);
		const std::uint64_t labels = nav->labelsEpoch();
		const std::uint64_t connectivity = nav->connectivityEpoch();
		ASSERT_TRUE(construction.setDoorSetting(farDoor, construction::DoorSetting::Ordinary));
		world->update(kTick);
		ASSERT_NE(nav->connectivityEpoch(), connectivity) << "the lock hasn't turned yet, which hides what this is for";
		EXPECT_EQ(nav->labelsEpoch(), labels);
		EXPECT_GT(endsAsked(field), asked);
		EXPECT_TRUE(runUntil([&] { return !strips->stripsToChoose(field)->isAwaited(); }, 10.0F));
	}

	// Without it an update takes as long as the largest field needs, or what one asked too many is never made up for.
	TEST_F(ChainStripTest, AnUpdateAsksAboutNoMoreEndsThanItMay) {
		const EntityID field = drawLargeField();
		strips->stripsToChoose(field)->awaitLook(nav->componentAt(fromLanding(-5.0F, -12.0F)));
		constexpr std::int32_t kOwed = 50;
		strips->groundAsks().left = -kOwed;
		std::vector<std::size_t> asked;
		std::size_t				 before = endsAsked(field);
		ASSERT_EQ(before, 0U);
		for (int update = 0; update < 4; ++update) {
			world->update(kTick);
			const std::size_t now = endsAsked(field);
			asked.push_back(now - before);
			before = now;
		}
		constexpr auto kMost = static_cast<std::size_t>(GroundAsks::kAnUpdate);
		EXPECT_EQ(asked, (std::vector<std::size_t>{0, kMost - kOwed, kMost, kMost}));
	}

	// Without it two runs that wait for different looks, or have come to different ends, read as alike until somebody chooses.
	TEST_F(ChainStripTest, TheChecksumTellsWhichFieldsAreAwaitedAndWhichEndsAskedAbout) {
		drawField(10, 4);
		settle();
		OpenStrips& open = *strips->stripsToChoose(store->all().front().entity);
		const auto	checksum = [&] {
			 return checksumOf(*world, &construction, &*store, &worked);
		};
		const auto expectFieldsAloneMove = [&](const auto& change) {
			const SimulationChecksum before = checksum();
			change();
			EXPECT_EQ(before.partsUnlike(checksum()), std::vector{ChecksumPart::Fields});
		};
		const geometry::nav::ComponentLabel his = nav->componentAt(fromLanding(-5.0F, -12.0F));
		expectFieldsAloneMove([&] { open.awaitLook(his); });
		expectFieldsAloneMove([&] { open.awaitLook(his + 1); });
		GroundAsks apart; // the system's own count is in the checksum as well
		expectFieldsAloneMove([&] { open.askGround(1, 0, *nav, apart); });
		expectFieldsAloneMove([&] { open.askGround(1, 1, *nav, apart); });
	}

#ifdef DEVELOPMENT_BUILD
	// Without it every decision asks about every strip of a field he can't get to.
	TEST_F(ChainStripTest, AFieldNobodyCanGetToIsOneWaitUntilTheGroundChanges) {
		const uint64_t goal = drawField(10, 4);
		const std::vector<EntityID> things = shutOff({5.0F, 2.0F}, 8.0F);
		run(1.0F);
		const EntityID colonist = createFieldhand({-8.0F, 0.0F});
		settle();
		ASSERT_FALSE(nav->connected(fromLanding(-8.0F, 0.0F), fromLanding(5.0F, 2.0F)));
		ASSERT_TRUE(runUntil([&] { return wired.evaluator->waits(colonist); }, 3.0F));
		for (int decision = 0; decision < 10; ++decision) {
			decideAtOnce(colonist);
			world->update(kTick);
			EXPECT_FALSE(task(colonist).chain.active());
			EXPECT_TRUE(wired.evaluator->waits(colonist));
		}
		EXPECT_EQ(wired.evaluator->recordCount(goal), 1U);

		for (const EntityID thing : things) {
			world->destroyEntity(thing);
		}
		EXPECT_TRUE(runUntil([&] { return stripOf(colonist).has_value(); }, 60.0F));
	}

	// Without it he tries one strip after another, forgets the first once more than the memo's verdicts have failed, and never
	// gets to the work below.
	TEST_F(ChainStripTest, ALargeFieldBehindWallsIsOneRefusalAndOneWaitUntilItsDoorIsUnlocked) {
		const uint64_t goal = drawField(50, 50);
		meshAllRound();
		const Root	   site = gatheringSite("Stick", 20, {-14.0F, -6.0F});
		const EntityID colonist = createFieldhand({-6.0F, -6.0F});
		pileAt(colonist, {-10.0F, -6.0F}, "Stick", 6, 2);
		const construction::OpeningId door = lockedDoorIn(knownRing(colonist, {25.0F, 25.0F}, 27.0F).front());
		knowTheBuiltWalls(colonist);
		memory(colonist).rememberOpening(static_cast<std::uint64_t>(door));
		settle();
		Tries tries;
		ASSERT_TRUE(runUntil(
			[&] {
				look(colonist, tries);
				return deliveredTo(site, "Stick") == 6U && !noWayTo(colonist).empty() && wired.evaluator->waits(colonist);
			},
			60.0F
		));
		EXPECT_GT(noWayTo(colonist).size(), SourceReachMemo::kMaxVerdicts);
		for (int decision = 0; decision < 10; ++decision) {
			decideAtOnce(colonist);
			world->update(kTick);
			look(colonist, tries);
		}
		EXPECT_EQ(tries.strips, 1U);
		EXPECT_EQ(tries.searches, 1U);
		EXPECT_EQ(tries.putOffs, 1U);
		EXPECT_EQ(wired.evaluator->recordCount(goal), 1U);

		ASSERT_TRUE(construction.setDoorSetting(door, construction::DoorSetting::Ordinary));
		EXPECT_TRUE(runUntil([&] { return walksToAStrip(colonist); }, kFindingSeconds + 10.0F));
	}

	// Without it every colony pays for fields it has none of.
	TEST_F(ChainStripTest, AnEntryForStripsCostsAColonyWithNoFieldNothing) {
		const auto workDone = [&] {
			gatheringSite("Stick", 6, {8.0F, 0.0F});
			const EntityID colonist = createTester();
			pileAt(colonist, {3.0F, 0.0F}, "Stick", 5, 2);
			remember(colonist, {4.0F, 2.0F}, "StickBush", assets::CapabilityType::Harvestable);
			settle();
			world->update(kTick);
			EXPECT_TRUE(task(colonist).chain.active());
			return std::array<uint64_t, 5>{
				wired.evaluator->evaluations,
				wired.evaluator->memoryWalks,
				wired.evaluator->recordCount(),
				tracedOptionsOf(colonist).size(),
				ai->decisionCounts().total(MoverKind::Colonist).made,
			};
		};
		const std::array<uint64_t, 5> withTilling = workDone();
		TearDown();
		tillWork = nullptr;
		SetUp();
		EXPECT_EQ(withTilling, workDone());
		EXPECT_GT(withTilling[0], 0U);
	}
#endif

} // namespace ecs::test
