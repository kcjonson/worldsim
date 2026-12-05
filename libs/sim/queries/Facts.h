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

	struct FactSpec {
		std::string_view name;
		FactScope		 scope;
		float			 low;
		float			 high;
		/// False for a fact whose input no system holds: a `weigh` row on it reads 0 for every candidate, an
		/// `exclude` or `prefer` row on it makes the query answer FactNotAnswered, and the load logs each row.
		bool answered;
		/// A fact about a human candidate (a mover): a query row reads 0 on any other candidate, and the fact as a term on
		/// `target` reads Unknown there.
		bool humansOnly = false;
	};

	inline constexpr float kUnbounded = std::numeric_limits<float>::infinity();

	inline constexpr std::array<FactSpec, assets::kFacts.size()> kFactSpecs = {{
		{.name = "distance", .scope = FactScope::Item, .low = 0.0F, .high = kUnbounded, .answered = true},
		{.name = "held", .scope = FactScope::Item, .low = 0.0F, .high = 1.0F, .answered = true},
		{.name = "on_shore", .scope = FactScope::Item, .low = 0.0F, .high = 1.0F, .answered = true},
		{.name = "waste_nearby", .scope = FactScope::Item, .low = 0.0F, .high = kUnbounded, .answered = true},
		{.name = "food_nearby", .scope = FactScope::Item, .low = 0.0F, .high = kUnbounded, .answered = true},
		{.name = "is_place", .scope = FactScope::Item, .low = 0.0F, .high = 1.0F, .answered = true},
		{.name = "sleep_quality", .scope = FactScope::Item, .low = 0.0F, .high = 1.0F, .answered = true},
		{.name = "below_destination", .scope = FactScope::Item, .low = 0.0F, .high = 1.0F, .answered = true},
		{.name = "quality", .scope = FactScope::Definition, .low = 0.0F, .high = 1.0F, .answered = true},
		{.name = "liking", .scope = FactScope::Definition, .low = -1.0F, .high = 1.0F, .answered = false},
		{.name = "against_diet", .scope = FactScope::Definition, .low = 0.0F, .high = 1.0F, .answered = false},
		{.name = "contains", .scope = FactScope::Definition, .low = 0.0F, .high = 1.0F, .answered = false},
		{.name = "eaten_recently", .scope = FactScope::Definition, .low = 0.0F, .high = 1.0F, .answered = false},
		{.name = "freshness", .scope = FactScope::Item, .low = 0.0F, .high = 1.0F, .answered = false},
		{.name = "maker_opinion", .scope = FactScope::Item, .low = -1.0F, .high = 1.0F, .answered = false},
		{.name = "fits_meal_time", .scope = FactScope::Definition, .low = 0.0F, .high = 1.0F, .answered = false},
		{.name = "comfort", .scope = FactScope::Definition, .low = 0.0F, .high = 1.0F, .answered = false},
		{.name = "opinion", .scope = FactScope::Item, .low = -1.0F, .high = 1.0F, .answered = false, .humansOnly = true},
		{.name = "mood_source", .scope = FactScope::Item, .low = -1.0F, .high = 1.0F, .answered = true, .humansOnly = true},
		{.name = "human_mood", .scope = FactScope::Item, .low = 0.0F, .high = 1.0F, .answered = true, .humansOnly = true},
		{.name = "owner_opinion", .scope = FactScope::Item, .low = -1.0F, .high = 1.0F, .answered = false},
		{.name = "has_owner", .scope = FactScope::Item, .low = 0.0F, .high = 1.0F, .answered = false},
		{.name = "owned_by_self", .scope = FactScope::Item, .low = 0.0F, .high = 1.0F, .answered = false},
		{.name = "owner_present", .scope = FactScope::Item, .low = 0.0F, .high = 1.0F, .answered = false},
		{.name = "built_by_self", .scope = FactScope::Item, .low = 0.0F, .high = 1.0F, .answered = false},
		{.name = "flammable", .scope = FactScope::Definition, .low = 0.0F, .high = 1.0F, .answered = false},
		{.name = "colony_stock", .scope = FactScope::Definition, .low = 0.0F, .high = kUnbounded, .answered = true},
		{.name = "destination_distance", .scope = FactScope::Item, .low = 0.0F, .high = kUnbounded, .answered = true},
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
		inline constexpr uint16_t kMoodSource = factIndex("mood_source");
		inline constexpr uint16_t kHumanMood = factIndex("human_mood");
		inline constexpr uint16_t kColonyStock = factIndex("colony_stock");
		inline constexpr uint16_t kDestinationDistance = factIndex("destination_distance");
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

	/// The load's check of the facts a `<lowMood>`'s weight and requirement rows read of its drawn target, one error each
	/// naming the file, the behavior, and the row: an answered fact applied to anything but `target` (a fact is of a
	/// candidate of the behavior's target query), and a fact only a human candidate answers (FactSpec::humansOnly) when no
	/// `<from>` row of the target query draws movers. A target query with some rows that draw movers loads, and the fact reads
	/// Unknown on any other target it draws. `kinds` are the condition vocabulary's `<Kind>` declarations, which `<from kind>`
	/// rows name; `rowConditions` and `vocabulary` are what compiled `library`'s rows.
	[[nodiscard]] std::vector<std::string> targetFactErrors(
		const assets::EntryLibrary&				  library,
		const conditions::RowConditions&		  rowConditions,
		const conditions::ConditionVocabulary&	  vocabulary,
		std::span<const assets::ConditionKindDef> kinds
	);

} // namespace queries
