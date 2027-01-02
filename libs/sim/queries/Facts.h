#pragma once

// The facts a query weighs: each one's scope, its range, and whether the sim answers it. Indexed like
// assets::kFacts, the names the loaders accept. See /docs/technical/queries-and-chains.md (Facts).

#include <conditions/QueryTerms.h>

#include <assets/ConditionConfig.h>
#include <assets/Entries.h>

#include <array>
#include <cstdint>
#include <limits>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace conditions {
	class ConditionVocabulary;
	class RowConditions;
} // namespace conditions

namespace queries {

	/// Definition when a fact depends only on the candidate's asset definition and the creature, item when it
	/// depends on the one thing.
	enum class FactScope : uint8_t { Definition, Item };

	/// The kinds of candidate a fact describes, as bits. A query row reads a fact's defined value (often 0) on any
	/// candidate; read as a term on `target`, a fact of a kind it does not describe is Unknown.
	namespace describes {
		inline constexpr uint8_t kThing = 1U << 0U;
		inline constexpr uint8_t kStorageContainer = 1U << 1U;
		inline constexpr uint8_t kMover = 1U << 2U;
		inline constexpr uint8_t kPlace = 1U << 3U;
		inline constexpr uint8_t kItems = kThing | kStorageContainer;
		inline constexpr uint8_t kAny = kThing | kStorageContainer | kMover | kPlace;
	} // namespace describes

	struct FactSpec {
		std::string_view name;
		FactScope		 scope;
		float			 low;
		float			 high;
		/// False for a fact whose input no system holds: a `weigh` row on it reads 0 for every candidate, an
		/// `exclude` or `prefer` row on it makes the query answer FactNotAnswered, and the load logs each row.
		bool answered;
		/// The kinds of candidate it describes (describes::), which the load checks a fact on a drawn target against.
		uint8_t describes = describes::kAny;
		/// It reads the goal a work option serves, so with none it describes nothing.
		bool readsGoal = false;
		/// It reads the colony's storage containers, which a query world must list for it.
		bool readsStorageContainers = false;
		/// It measures metres to the candidate or from it, so it is no part of how good the candidate is.
		bool measuresDistance = false;
	};

	inline constexpr float kUnbounded = std::numeric_limits<float>::infinity();

	inline constexpr std::array<FactSpec, assets::kFacts.size()> kFactSpecs = {{
		{.name = "distance", .scope = FactScope::Item, .low = 0.0F, .high = kUnbounded, .answered = true, .measuresDistance = true},
		{.name = "held", .scope = FactScope::Item, .low = 0.0F, .high = 1.0F, .answered = true},
		{.name = "on_shore", .scope = FactScope::Item, .low = 0.0F, .high = 1.0F, .answered = true, .describes = describes::kPlace},
		{.name = "waste_nearby", .scope = FactScope::Item, .low = 0.0F, .high = 1.0F, .answered = true, .describes = describes::kPlace},
		{.name = "food_nearby", .scope = FactScope::Item, .low = 0.0F, .high = 1.0F, .answered = true, .describes = describes::kPlace},
		{.name = "is_place", .scope = FactScope::Item, .low = 0.0F, .high = 1.0F, .answered = true},
		{.name = "sleep_quality",
		 .scope = FactScope::Item,
		 .low = 0.0F,
		 .high = 1.0F,
		 .answered = true,
		 .describes = describes::kThing | describes::kPlace},
		{.name = "below_destination",
		 .scope = FactScope::Item,
		 .low = 0.0F,
		 .high = 1.0F,
		 .answered = true,
		 .describes = describes::kStorageContainer,
		 .readsGoal = true,
		 .readsStorageContainers = true},
		{.name = "quality", .scope = FactScope::Definition, .low = 0.0F, .high = 1.0F, .answered = true, .describes = describes::kItems},
		{.name = "liking", .scope = FactScope::Definition, .low = -1.0F, .high = 1.0F, .answered = false, .describes = describes::kItems},
		{.name = "against_diet", .scope = FactScope::Definition, .low = 0.0F, .high = 1.0F, .answered = false, .describes = describes::kItems},
		{.name = "contains", .scope = FactScope::Definition, .low = 0.0F, .high = 1.0F, .answered = false, .describes = describes::kItems},
		{.name = "eaten_recently", .scope = FactScope::Definition, .low = 0.0F, .high = 1.0F, .answered = false, .describes = describes::kItems},
		{.name = "freshness", .scope = FactScope::Item, .low = 0.0F, .high = 1.0F, .answered = false, .describes = describes::kItems},
		{.name = "maker_opinion", .scope = FactScope::Item, .low = -1.0F, .high = 1.0F, .answered = false, .describes = describes::kItems},
		{.name = "fits_meal_time", .scope = FactScope::Definition, .low = 0.0F, .high = 1.0F, .answered = false, .describes = describes::kItems},
		{.name = "comfort", .scope = FactScope::Definition, .low = 0.0F, .high = 1.0F, .answered = true, .describes = describes::kThing},
		{.name = "opinion", .scope = FactScope::Item, .low = -1.0F, .high = 1.0F, .answered = false, .describes = describes::kMover},
		{.name = "mood_source", .scope = FactScope::Item, .low = -1.0F, .high = 1.0F, .answered = true, .describes = describes::kMover},
		{.name = "human_mood", .scope = FactScope::Item, .low = 0.0F, .high = 1.0F, .answered = true, .describes = describes::kMover},
		{.name = "owner_opinion", .scope = FactScope::Item, .low = -1.0F, .high = 1.0F, .answered = false, .describes = describes::kItems},
		{.name = "has_owner", .scope = FactScope::Item, .low = 0.0F, .high = 1.0F, .answered = true, .describes = describes::kItems},
		{.name = "owned_by_self", .scope = FactScope::Item, .low = 0.0F, .high = 1.0F, .answered = true, .describes = describes::kItems},
		{.name = "owner_present", .scope = FactScope::Item, .low = 0.0F, .high = 1.0F, .answered = false, .describes = describes::kItems},
		{.name = "built_by_self", .scope = FactScope::Item, .low = 0.0F, .high = 1.0F, .answered = false, .describes = describes::kItems},
		{.name = "flammable", .scope = FactScope::Definition, .low = 0.0F, .high = 1.0F, .answered = false, .describes = describes::kItems},
		{.name = "colony_stock",
		 .scope = FactScope::Definition,
		 .low = 0.0F,
		 .high = kUnbounded,
		 .answered = true,
		 .describes = describes::kItems,
		 .readsStorageContainers = true},
		{.name = "destination_distance",
		 .scope = FactScope::Item,
		 .low = 0.0F,
		 .high = kUnbounded,
		 .answered = true,
		 .readsGoal = true,
		 .measuresDistance = true},
		{.name = "sleeping", .scope = FactScope::Item, .low = 0.0F, .high = 1.0F, .answered = true, .describes = describes::kMover},
		{.name = "went_to", .scope = FactScope::Item, .low = 0.0F, .high = kUnbounded, .answered = true, .describes = describes::kMover},
		{.name = "latest_target", .scope = FactScope::Item, .low = 0.0F, .high = 1.0F, .answered = true, .describes = describes::kMover},
		{.name = "gave_up_on", .scope = FactScope::Item, .low = 0.0F, .high = 1.0F, .answered = true, .describes = describes::kMover},
		{.name = "marked", .scope = FactScope::Item, .low = 0.0F, .high = 1.0F, .answered = true, .describes = describes::kThing},
		{.name = "trip_seconds",
		 .scope = FactScope::Item,
		 .low = 0.0F,
		 .high = kUnbounded,
		 .answered = true,
		 .describes = describes::kItems,
		 .readsGoal = true,
		 .measuresDistance = true},
		{.name = "idle_place_distance", .scope = FactScope::Item, .low = 0.0F, .high = kUnbounded, .answered = true, .measuresDistance = true},
		{.name = "storage_distance",
		 .scope = FactScope::Item,
		 .low = 0.0F,
		 .high = kUnbounded,
		 .answered = true,
		 .describes = describes::kPlace,
		 .readsGoal = true,
		 .measuresDistance = true},
		{.name = "on_blueprint", .scope = FactScope::Item, .low = 0.0F, .high = 1.0F, .answered = true, .describes = describes::kPlace},
		{.name = "past_ripe",
		 .scope = FactScope::Item,
		 .low = 0.0F,
		 .high = 1.0F,
		 .answered = true,
		 .describes = describes::kPlace,
		 .readsGoal = true},
	}};

	/// The index of the fact named `name` in kFactSpecs (and assets::kFacts); kFactSpecs.size() for none.
	[[nodiscard]] constexpr uint16_t factIndex(std::string_view name) {
		for (uint16_t index = 0; index < kFactSpecs.size(); ++index) {
			if (kFactSpecs[index].name == name) {
				return index;
			}
		}
		return static_cast<uint16_t>(kFactSpecs.size());
	}

	namespace fact {
		inline constexpr uint16_t kDistance = factIndex("distance");
		inline constexpr uint16_t kHeld = factIndex("held");
		inline constexpr uint16_t kOnShore = factIndex("on_shore");
		inline constexpr uint16_t kWasteNearby = factIndex("waste_nearby");
		inline constexpr uint16_t kFoodNearby = factIndex("food_nearby");
		inline constexpr uint16_t kIsPlace = factIndex("is_place");
		inline constexpr uint16_t kSleepQuality = factIndex("sleep_quality");
		inline constexpr uint16_t kBelowDestination = factIndex("below_destination");
		inline constexpr uint16_t kQuality = factIndex("quality");
		inline constexpr uint16_t kComfort = factIndex("comfort");
		inline constexpr uint16_t kMoodSource = factIndex("mood_source");
		inline constexpr uint16_t kHumanMood = factIndex("human_mood");
		inline constexpr uint16_t kHasOwner = factIndex("has_owner");
		inline constexpr uint16_t kOwnedBySelf = factIndex("owned_by_self");
		inline constexpr uint16_t kColonyStock = factIndex("colony_stock");
		inline constexpr uint16_t kDestinationDistance = factIndex("destination_distance");
		inline constexpr uint16_t kSleeping = factIndex("sleeping");
		inline constexpr uint16_t kWentTo = factIndex("went_to");
		inline constexpr uint16_t kLatestTarget = factIndex("latest_target");
		inline constexpr uint16_t kGaveUpOn = factIndex("gave_up_on");
		inline constexpr uint16_t kMarked = factIndex("marked");
		inline constexpr uint16_t kTripSeconds = factIndex("trip_seconds");
		inline constexpr uint16_t kIdlePlaceDistance = factIndex("idle_place_distance");
		inline constexpr uint16_t kStorageDistance = factIndex("storage_distance");
		inline constexpr uint16_t kOnBlueprint = factIndex("on_blueprint");
		inline constexpr uint16_t kPastRipe = factIndex("past_ripe");
	} // namespace fact

	/// `on_shore` at a measured distance to water: a place exactly the tuned distance away is on the shore, as
	/// the toilet finder keeps a spot only when it is strictly farther.
	[[nodiscard]] inline bool onShoreAtDistance(double distanceToWaterMm, float withinMeters) {
		return !(distanceToWaterMm > static_cast<double>(withinMeters) * 1000.0);
	}

	/// One line per query row in `library` that reads a fact nothing answers, naming the file, the query,
	/// the row, and the fact, for the load to log once.
	[[nodiscard]] std::vector<std::string> unansweredFactUses(const assets::EntryLibrary& library);

	/// Every fact as the condition vocabulary names it, each a term on `target` (conditions::provideQueryTerms).
	[[nodiscard]] std::vector<conditions::FactTerm> factTerms();

	/// The load's check of the facts a `<lowMood>`'s weight, `per`, and requirement rows read of its drawn target, one error
	/// each naming the file, the behavior, and the row: an answered fact that describes no kind of candidate the target
	/// query's `<from>` rows draw (FactSpec::describes), and one that reads a work option's goal. A target query with some
	/// rows that draw a kind the fact describes loads, and the fact reads Unknown on any other target it draws. A fact on
	/// anything but `target`, and a fact or `count_of` outside a `<lowMood>`, are compileRowConditions' errors. `kinds` are
	/// the condition vocabulary's `<Kind>` declarations, which `<from kind>` rows name; `rowConditions` and `vocabulary` are
	/// what compiled `library`'s rows.
	[[nodiscard]] std::vector<std::string> targetFactErrors(
		const assets::EntryLibrary&				  library,
		const conditions::RowConditions&		  rowConditions,
		const conditions::ConditionVocabulary&	  vocabulary,
		std::span<const assets::ConditionKindDef> kinds
	);

} // namespace queries
