#pragma once

// What fetching goods from one source costs, in game seconds: the one sum a source query scores its candidates by (the
// fact `trip_seconds`) and the decision compares a cut, a loose pile, and stored goods by. See
// /docs/technical/queries-and-chains.md (What a source costs).

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>

namespace queries {

	/// What a source gives, and how long taking it takes.
	struct SupplySource {
		/// Units it can still give in all.
		float holds = std::numeric_limits<float>::infinity();
		/// Units one take brings: a cut's mean yield, no limit for a pile or a storage container.
		float perTake = std::numeric_limits<float>::infinity();
		/// Game seconds one take takes.
		float takeSeconds = 0.0F;
		/// Goods somebody already harvested (a pile, a storage container's), which the lean favours over a cut.
		bool harvested = true;
		/// Of one take's game seconds, what somebody has already put into this very source: a cut put down part-way.
		float secondsDone = 0.0F;
	};

	/// What the asker brings to every source of one item: his walk, his hands, and how much the trip is for.
	struct SupplyReading {
		/// Game seconds he takes to walk a metre.
		float secondsPerMeter = 0.0F;
		/// Units the trip is for: what is still needed, no more than he can carry or the storage container has room for.
		uint32_t wanted = 1;
		/// Game seconds a pickup or a withdraw takes.
		float takeSeconds = 0.0F;
		/// Durability he cuts through in a game second.
		float cutRate = 1.0F;
		/// How much less harvested goods cost than their time, from 0 to below 1 (PriorityConfig::getHarvestedLean).
		float harvestedLean = 0.0F;
		/// He already carries goods for the same destination, so a source costs what it adds to walking them in.
		bool carriesSome = false;
		/// With goods in hand, the most game seconds of walking a source may add to walking them in and still be one he adds
		/// from (joinsLoad); one past that is ranked only when none does.
		float mostAddedSeconds = std::numeric_limits<float>::infinity();
		/// How much more than that the source he is already on his way to may add: goods others take on for the destination
		/// after he set out must not turn him back.
		float keptMarginSeconds = 0.0F;
		/// With that limit, the most units a pile or a storage container may have for him and still be one he adds from: he comes
		/// back for more than he can lift beside his load.
		uint32_t mostLifted = std::numeric_limits<uint32_t>::max();
	};

	/// A trip to one source and on to where the goods go.
	struct SupplyTrip {
		SupplySource source;
		/// The walk to the tool the source takes, when he goes for one first; he makes it once, however many sources fill
		/// the trip. The walk to the source is then from where the tool lies.
		float		 walkToToolSeconds = 0.0F;
		float		 walkToSourceSeconds = 0.0F;
		float		 walkInSeconds = 0.0F;
		/// The walk straight in with what he already carries; 0 when he carries nothing for it.
		float straightInSeconds = 0.0F;
		float wanted = 1.0F;
		float harvestedLean = 0.0F;
		/// What makes the source worth more to him than its trip says (a player's mark, the player's priority for the work), in
		/// seconds of trip. It weighs one source against another (weighedCostPerUnit); it is no time he saves.
		float favoredSeconds = 0.0F;
		/// SupplyReading::mostAddedSeconds.
		float mostAddedSeconds = std::numeric_limits<float>::infinity();
	};

	/// The units of `wanted` the source gives.
	[[nodiscard]] inline float unitsGiven(const SupplySource& source, float wanted) {
		return std::min(wanted, source.holds);
	}

	/// Game seconds at the source to take what it gives of `wanted`.
	[[nodiscard]] inline float secondsAtSource(const SupplySource& source, float wanted) {
		return std::max(1.0F, std::ceil(unitsGiven(source, wanted) / source.perTake)) * source.takeSeconds;
	}

	/// How many sources like this one fill the trip: a source with too little is charged as if the rest took more like it.
	[[nodiscard]] inline float sourcesToFill(const SupplySource& source, float wanted) {
		return wanted / unitsGiven(source, wanted);
	}

	/// What a game second spent on the source counts for: less than one on goods already harvested.
	[[nodiscard]] inline float leanedShare(const SupplySource& source, float harvestedLean) {
		return source.harvested ? 1.0F - harvestedLean : 1.0F;
	}

	/// What the trip costs: the walk for a tool, the walk out and the time there for as many such sources as fill it, one
	/// shared walk in, less the work already done on this one and the walk he makes anyway with goods in hand, leaned toward
	/// harvested goods. `marginSeconds` comes off the walk to the source he is already on his way to, as if it were that much
	/// nearer.
	[[nodiscard]] inline float tripCostSeconds(const SupplyTrip& trip, float marginSeconds = 0.0F) {
		const float out = trip.walkToSourceSeconds - marginSeconds + secondsAtSource(trip.source, trip.wanted);
		const float whole = (out * sourcesToFill(trip.source, trip.wanted)) + trip.walkInSeconds + trip.walkToToolSeconds;
		return (whole - trip.source.secondsDone - trip.straightInSeconds) * leanedShare(trip.source, trip.harvestedLean);
	}

	/// tripCostSeconds for each unit wanted, which compares trips for different amounts.
	[[nodiscard]] inline float tripCostPerUnit(const SupplyTrip& trip, float marginSeconds = 0.0F) {
		return tripCostSeconds(trip, marginSeconds) / trip.wanted;
	}

	/// What a source ranks by against the others for the same goods: `costPerUnit`, its trip's own, less what it is favored
	/// by, spread over `mostWanted`, the most any trip ranked with it is for. One divisor for them all, so sources favored
	/// alike rank by their costs though their trips are for different amounts.
	[[nodiscard]] inline float weighedCostPerUnit(const SupplyTrip& trip, float costPerUnit, float mostWanted) {
		return costPerUnit - (trip.favoredSeconds / mostWanted);
	}

	/// Whether the trip is short enough to add its source to the goods in hand: no more walking than mostAddedSeconds past
	/// walking them straight in. `marginSeconds` as in tripCostSeconds.
	[[nodiscard]] inline bool joinsLoad(const SupplyTrip& trip, float marginSeconds = 0.0F) {
		const float added = trip.walkToToolSeconds + trip.walkToSourceSeconds + trip.walkInSeconds - trip.straightInSeconds;
		return added - marginSeconds <= trip.mostAddedSeconds;
	}

	/// Whether a source taken now costs no more a unit than coming back for one later. The two are equal wherever going now
	/// saves no walk, and are summed in another order, so the slack takes up their rounding.
	[[nodiscard]] inline bool costsNoMore(float nowPerUnit, float laterPerUnit) {
		constexpr float kSlack = 1.0e-3F;
		return nowPerUnit <= laterPerUnit + (kSlack * std::abs(laterPerUnit));
	}

	/// The trip to the source of `trip` for one who first walks in what he carries and comes back for `wanted`: from the
	/// destination and back to it, empty-handed. The walk for a tool is left out, so goods in hand are walked in before he
	/// goes for one rather than carried about.
	[[nodiscard]] inline SupplyTrip returnTrip(const SupplyTrip& trip, float wanted) {
		return {
			.source = trip.source,
			.walkToSourceSeconds = trip.walkInSeconds,
			.walkInSeconds = trip.walkInSeconds,
			.wanted = wanted,
			.harvestedLean = trip.harvestedLean,
			.favoredSeconds = trip.favoredSeconds,
		};
	}

} // namespace queries
