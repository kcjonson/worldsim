#pragma once

// Per-colonist AI state: the targets a route found no known way to, and how far a need's rounds are widened.

#include "../PlaceKey.h"
#include "../PlaceKeyChangeLog.h"
#include "../TargetIdentity.h"

#include <globe/GroundExtent.h>
#include <ticks/Tick.h>
#include <world/coordinates/WorldPoint.h>

#include <glm/vec2.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <utility>
#include <vector>

namespace ecs {

	/// What a colonist's routes have found about the targets he picks, by target key (a Memory key, or a
	/// point's own key for a spot with none).
	///
	/// A route answer of "no known way" is the truth for this colonist (his width, the walls he believes
	/// in), so the target it was for is a verdict: not asked about again until it may no longer hold. His
	/// belief (Memory::beliefVersion) moving forgets every verdict at once. The mesh's connectivity epoch
	/// (NavigationSystem::connectivityEpoch) moving forgets only the verdicts at least kVerdictMinTicks old:
	/// in a busy colony the epoch moves every few ticks (ground landing for another mover, an obstacle
	/// felled anywhere), so a way that opens is noticed up to that late, and a verdict always outlives the
	/// round that found it.
	struct SourceReachMemo {
		struct Key {
			std::uint64_t connectivityEpoch = 0;
			std::uint64_t beliefVersion = 0;
			bool		  operator==(const Key&) const = default;
		};

		/// More verdicts than this and they are forgotten, so the memo stays bounded however many targets
		/// fail before the mesh or his belief moves.
		static constexpr std::size_t kMaxVerdicts = 256;

		/// The youngest a verdict is forgotten at when the connectivity epoch moves. A count of AI updates, so when
		/// one is forgotten never depends on the machine.
		static constexpr std::uint64_t kVerdictMinTicks = ticks::updatesFor(5.0);

		/// A creature this far from where its verdict was found has walked out of the place there was no way to.
		static constexpr double kCreatureMovedMeters = 5.0;

		/// Brings the verdicts up to `now` at AI update `tick`: every one goes when the belief moved; when
		/// the epoch moved, those recorded before it moved go once they are kVerdictMinTicks old, however
		/// many times it moves meanwhile.
		void keep(const Key& now, std::uint64_t tick) {
			std::erase_if(tried, [tick](const TriedPlaces& site) { return tick - site.tick >= kTriedTicks; });
			if (!key.has_value() || key->beliefVersion != now.beliefVersion) {
				forgetAll();
				key			 = now;
				staleBefore	 = 0;
				sweepPending = false;
				refusals	 = 0;
				forgetGround();
				forgetFields([](const FieldEnds&) { return true; });
				return;
			}
			if (key->connectivityEpoch != now.connectivityEpoch) {
				key->connectivityEpoch = now.connectivityEpoch;
				staleBefore			   = tick;
				sweepPending		   = !verdicts.empty();
			}
			if (ground.has_value() && ground->tick < staleBefore && tick - ground->tick >= kVerdictMinTicks) {
				forgetGround();
			}
			forgetFields([&](const FieldEnds& field) {
				return !field.isPutOff && field.tick < staleBefore && tick - field.tick >= kVerdictMinTicks;
			});
			if (!sweepPending) {
				return;
			}
			sweepPending = false;
			std::erase_if(verdicts, [&](const Verdict& verdict) {
				if (verdict.tick >= staleBefore) {
					return false;
				}
				if (tick - verdict.tick >= kVerdictMinTicks) {
					changes.record(verdict.target);
					return true;
				}
				sweepPending = true;
				return false;
			});
		}

		/// No known way to `target`, found under his current belief: held from AI update `tick`, under the
		/// key `now`, whatever epoch the route that found it was searched under.
		void recordVerdict(PlaceKey target, const Key& now, std::uint64_t tick) { record(target, now, tick, {}); }

		/// No known way to `creature`, standing at `at`: held under its own key (creatureVerdictKey) until it walks
		/// kCreatureMovedMeters from there (forgetMovedCreatures), as well as as recordVerdict's are.
		void recordCreatureVerdict(EntityID creature, world::WorldPoint at, const Key& now, std::uint64_t tick) {
			record(creatureVerdictKey(creature), now, tick, at);
		}

		/// Forget each creature verdict whose creature `whereNow(entity)` (an optional point, none when it no longer exists)
		/// puts kCreatureMovedMeters or more from where the verdict was found.
		template <typename WhereNow>
		void forgetMovedCreatures(WhereNow&& whereNow) {
			std::erase_if(verdicts, [&](const Verdict& verdict) {
				const EntityID creature = creatureOfVerdictKey(verdict.target);
				if (creature == kInvalidEntity) {
					return false;
				}
				const std::optional<world::WorldPoint> now = whereNow(creature);
				const bool moved = !now.has_value() || world::distanceMeters(*now, verdict.at) >= kCreatureMovedMeters;
				if (moved) {
					changes.record(verdict.target);
				}
				return moved;
			});
		}

		/// A stroll from `at` found no known way to its point on ground joined to his, so walls or his width part them.
		void recordShutIn(world::WorldPoint at, const Key& now, std::uint64_t tick) { shutIn = ShutIn{.at = at, .key = now, .tick = tick}; }

		/// Where he stood when a stroll last found no known way, while that holds: until his belief moves, or the epoch does,
		/// kVerdictMinTicks after it was found at the soonest.
		[[nodiscard]] std::optional<world::WorldPoint> shutInAt(const Key& now, std::uint64_t tick) const {
			const bool holds = shutIn.has_value() && shutIn->key.beliefVersion == now.beliefVersion &&
							   (shutIn->key.connectivityEpoch == now.connectivityEpoch || tick - shutIn->tick < kVerdictMinTicks);
			return holds ? std::optional(shutIn->at) : std::nullopt;
		}

		/// How far the ground he can get to reaches from `at`, walked over from his side at AI update `tick`; no extent when
		/// that found no end to it, so he is not known to be shut in.
		struct Ground {
			world::WorldPoint							 at;
			std::uint64_t								 tick = 0;
			float										 radius = 0.0F; ///< his, which it was walked over with
			std::optional<geometry::globe::GroundExtent> extent;
		};

		/// So many routes in a row with no known way, and his ground is walked over. They never say themselves he is shut in.
		static constexpr std::uint8_t kRefusalsToMeasure = 3;

		/// A route's search found no known way to what he was after. Whether to walk over his ground now (recordGround): a door
		/// locked on him since moves no epoch, so what was found kVerdictMinTicks ago is found afresh.
		[[nodiscard]] bool noteRefusal(const Key& now, std::uint64_t tick) {
			keep(now, tick);
			refusals = std::min<std::uint8_t>(static_cast<std::uint8_t>(refusals + 1), kRefusalsToMeasure);
			return refusals == kRefusalsToMeasure && (!ground.has_value() || tick - ground->tick >= kVerdictMinTicks);
		}

		/// Held as a verdict is, until noteRefusal asks for another.
		void recordGround(Ground found) {
			forgetGround();
			ground = std::move(found);
			if (isShutIn()) {
				changes.recordAll();
			}
		}

		[[nodiscard]] bool isShutIn() const { return ground.has_value() && ground->extent.has_value(); }

		/// A route goes to `end`; `wanted` when it is to something he was after, not to a point drawn for a walk.
		void noteWay(world::WorldPoint end, bool wanted) {
			refusals = wanted ? std::uint8_t{0} : refusals;
			if (isShutIn() && ground->extent->isPast(world::offsetExact(ground->at, end), kPastGroundMeters)) {
				forgetGround();
			}
		}

		/// Whether somebody at `stand` is off all the ground he can get to, as of the last keep. Within a radius he may only have
		/// been pushed into a wall's band.
		[[nodiscard]] bool isOffHisGround(world::WorldPoint stand) const {
			return isShutIn() && ground->extent->isPast(world::offsetExact(ground->at, stand), ground->radius);
		}

		/// He stands at `stand`, which no route need have taken him to: a push through a door held open, or the player, does too.
		void noteStand(world::WorldPoint stand) {
			if (isOffHisGround(stand)) {
				forgetGround();
			}
		}

		/// The ends of a field's open strips he has no way to. They are one record and no verdicts: a field can have more than
		/// kMaxVerdicts of them.
		struct FieldEnds {
			EntityID					   field = kInvalidEntity;
			world::WorldPoint			   at;		  ///< where they were looked for from
			std::uint64_t				   tick = 0;  ///< the AI update they were looked for in
			std::vector<world::WorldPoint> noWayTo;	  ///< sorted
			bool						   isPutOff = false; ///< refused since: he passes by every end until they have been looked for, from `dueAt` on
			std::uint64_t				   dueAt = 0; ///< from when on they are looked for, or whether he still stands on that ground
			world::WorldPoint			   stoodAt;	  ///< where he last was seen to stand on it

			[[nodiscard]] bool isDue(world::WorldPoint stand, std::uint64_t now) const {
				return now >= dueAt && (isPutOff || (!noWayTo.empty() && stand != stoodAt));
			}
		};

		/// The first AI update the field's ends may be looked for in: not twice in kVerdictMinTicks, however many open meanwhile.
		[[nodiscard]] std::uint64_t looksForFieldFrom(EntityID field) const {
			const FieldEnds* const found = fieldLookedOver(field);
			if (found == nullptr) {
				return 0;
			}
			return found->isPutOff ? found->dueAt : found->tick + kVerdictMinTicks;
		}

		/// He has no way to `ends` of the field's, sorted, looked for from `at`. Held as a verdict is.
		void recordFieldEnds(EntityID field, world::WorldPoint at, std::uint64_t tick, std::vector<world::WorldPoint> ends) {
			recordOf(field) = {.field = field, .at = at, .tick = tick, .noWayTo = std::move(ends), .dueAt = tick + kVerdictMinTicks, .stoodAt = at};
			++fieldChanges;
		}

		/// He was refused a way to the field, and the ends can't be looked for before AI update `dueAt`.
		void putOffField(EntityID field, std::uint64_t dueAt) {
			FieldEnds& record = recordOf(field);
			record.isPutOff = true;
			record.dueAt = dueAt;
			++fieldChanges;
		}

		/// At `stand` he is on the ground its ends were looked for from.
		void noteOnFieldsGround(EntityID field, world::WorldPoint stand, std::uint64_t tick) {
			FieldEnds& record = recordOf(field);
			record.stoodAt = stand;
			record.dueAt = tick + kVerdictMinTicks;
		}

		void forgetField(EntityID field) {
			forgetFields([field](const FieldEnds& record) { return record.field == field; });
		}

		/// Null for a field nothing is known of.
		[[nodiscard]] const FieldEnds* fieldLookedOver(EntityID field) const {
			const auto found = std::ranges::find(fields, field, &FieldEnds::field);
			return found != fields.end() ? &*found : nullptr;
		}

		/// He passes by every end of `field`'s strips, as of the last keep.
		[[nodiscard]] bool isPutOff(EntityID field) const {
			const FieldEnds* const found = fieldLookedOver(field);
			return found != nullptr && found->isPutOff;
		}

		/// Whether `end`, of a strip of `field`, is one he has no way to, as of the last keep.
		[[nodiscard]] bool hasNoWayToEnd(EntityID field, world::WorldPoint end) const {
			const FieldEnds* const found = fieldLookedOver(field);
			return found != nullptr && (found->isPutOff || std::ranges::binary_search(found->noWayTo, end));
		}

		static constexpr double kArmMeters = 0.4; ///< ActionSystem::kActionReachMeters

		/// Whether `target` lies past all the ground he can get to, as of the last keep, by more than an arm's length and a step
		/// aside from where he would stand, `beside` metres from it.
		[[nodiscard]] bool isPastHisGround(world::WorldPoint target, double beside = 0.0) const {
			return isShutIn() &&
				   ground->extent->isPast(world::offsetExact(ground->at, target), beside + 2.0 * ground->radius + kArmMeters);
		}

		/// The changes to the set of verdicts and to what his ground rules out: a reader that keeps its log (MarkSystem) is told
		/// which. Not to the fields' ends, which only a field's strips are asked about by.
		[[nodiscard]] const PlaceKeyChangeLog& verdictChanges() const { return changes; }
		void								   keepVerdictChanges() { changes.keep(); }

		/// The places at a building site he couldn't get to or was held short of lately. Kept apart from the
		/// verdicts: in a busy colony those on the first places go before he has tried the last, and he would go between them for
		/// ever. For the same reason neither the epoch nor his belief moving forgets them.
		struct TriedPlaces {
			EntityID					   site = kInvalidEntity;
			std::uint64_t				   tick = 0; ///< the AI update the last was added in
			std::vector<world::WorldPoint> places;
		};

		/// How long after the last they are kept, in AI updates: time to walk to the far side of the site and be held there too.
		static constexpr std::uint64_t kTriedTicks = ticks::updatesFor(120.0);

		/// Nearer than this to one he tried is that place again: the nearest to him is worked out from where he stands, so it
		/// moves a little with him. A site's other places lie half a metre apart or more.
		static constexpr double kSamePlaceMeters = 0.25;

		[[nodiscard]] bool hasTried(EntityID site, world::WorldPoint place) const {
			const auto found = std::ranges::find(tried, site, &TriedPlaces::site);
			return found != tried.end() && std::ranges::any_of(found->places, [&](const world::WorldPoint& each) {
				return world::distanceMeters(each, place) < kSamePlaceMeters;
			});
		}

		/// He got no nearer to `place` at `site`. False when he had tried it already: he is sent to one again only with no other
		/// left, so the site is to be given up, and its places are forgotten here.
		[[nodiscard]] bool noteTried(EntityID site, world::WorldPoint place, std::uint64_t tick) {
			if (hasTried(site, place)) {
				forgetTried(site);
				return false;
			}
			auto at = std::ranges::lower_bound(tried, site, {}, &TriedPlaces::site);
			if (at == tried.end() || at->site != site) {
				at = tried.insert(at, TriedPlaces{.site = site});
			}
			at->tick = tick;
			at->places.push_back(place);
			return true;
		}

		/// The site is given up, or there is no way to any place left.
		void forgetTried(EntityID site) {
			std::erase_if(tried, [site](const TriedPlaces& each) { return each.site == site; });
		}

		/// By site.
		[[nodiscard]] std::span<const TriedPlaces> placesTried() const { return tried; }

		/// Moves with each of those changes and each to the fields' ends, so a query's recorded wait can tell by one compare.
		[[nodiscard]] std::uint64_t rulingsVersion() const { return changes.version() + fieldChanges; }

		/// A route found no known way to `target`, and the verdict still holds as of the last keep. Ask knowsNoWayTo (UseRoom.h)
		/// for whether he has a way to it.
		[[nodiscard]] bool hasVerdict(PlaceKey target) const {
			const auto at = std::lower_bound(verdicts.begin(), verdicts.end(), target, [](const Verdict& v, PlaceKey t) { return v.target < t; });
			return at != verdicts.end() && at->target == target;
		}

		[[nodiscard]] std::size_t verdictCount() const { return verdicts.size(); }

		/// Where work that lifts a thing first found no way, whether or not the verdict still holds: the packaged things and spots
		/// of a placement, and the storage containers somebody's own thing was hauled to. Gone once a route finds a way
		/// (AIDecisionSystem::chainRouteEnd), or its storage container no longer stands there.
		struct WayToProve {
			PlaceKey		  target;
			EntityID		  container = kInvalidEntity; ///< none for a placement's
			world::WorldPoint at;						  ///< where that stood
			std::uint64_t	  ticket = 0;				  ///< of the route asked since
			std::uint64_t	  beliefVersion = 0;		  ///< it was asked under
			world::WorldPoint askedFrom;				  ///< where he stood then
		};
		std::vector<WayToProve> waysToProve;

		[[nodiscard]] bool hasWayToProve(PlaceKey target) const {
			return std::ranges::find(waysToProve, target, &WayToProve::target) != waysToProve.end();
		}

		/// How many times a need's next nearest-of round is doubled, kept by the query its first `go` asks: each round of
		/// a need that found no known way names twice the last (kNearestOfCount, then 2x, then 4x, kWidestRound), so the
		/// next sources are reached whether or not the verdicts on the nearer ones still hold. A round that is routed
		/// starts it over.
		struct QueryWidening {
			std::uint32_t query = 0; // the query entry's index in the behavior library
			std::uint8_t  times = 0;
		};
		std::vector<QueryWidening> queryRoundWidening;

		/// How many times the round of the query at `query` (its entry's index) is doubled; 0 for one never widened.
		[[nodiscard]] std::uint8_t queryWidening(std::uint32_t query) const {
			const auto found = std::ranges::find(queryRoundWidening, query, &QueryWidening::query);
			return found != queryRoundWidening.end() ? found->times : std::uint8_t{0};
		}

		[[nodiscard]] std::uint8_t& queryWideningOf(std::uint32_t query) {
			const auto found = std::ranges::find(queryRoundWidening, query, &QueryWidening::query);
			return found != queryRoundWidening.end() ? found->times : queryRoundWidening.emplace_back(QueryWidening{.query = query}).times;
		}

		struct Verdict {
			PlaceKey		  target;
			std::uint64_t	  tick = 0; // the AI update it was recorded in
			world::WorldPoint at;		// where a creature stood when its verdict was found; unused for a place
		};
		struct ShutIn {
			world::WorldPoint at;
			Key				  key;
			std::uint64_t	  tick = 0;
		};

		// The memo as it stands, for a checksum of the simulation.

		/// Sorted by target.
		[[nodiscard]] std::span<const Verdict>	   held() const { return verdicts; }
		[[nodiscard]] const std::optional<ShutIn>& lastShutIn() const { return shutIn; }
		[[nodiscard]] const std::optional<Ground>& hisGround() const { return ground; }
		[[nodiscard]] std::uint8_t				   refusalsInARow() const { return refusals; }
		/// By field.
		[[nodiscard]] std::span<const FieldEnds> fieldsLookedOver() const { return fields; }
		/// Verdicts, his ground, and the fields' ends from before this AI update go as each grows old enough; none while none is
		/// to go.
		[[nodiscard]] std::optional<std::uint64_t> forgetsBefore() const {
			const bool isAnyStale = sweepPending || (ground.has_value() && ground->tick < staleBefore) ||
									std::ranges::any_of(fields, [this](const FieldEnds& field) { return !field.isPutOff && field.tick < staleBefore; });
			return isAnyStale ? std::optional(staleBefore) : std::nullopt;
		}

	  private:
		/// A route's end may be rounded this far off the ground it stands on.
		static constexpr double kPastGroundMeters = 0.02;

		/// Any target it ruled out may be asked about again, so every wait on the verdicts ends.
		void forgetGround() {
			if (isShutIn()) {
				changes.recordAll();
			}
			ground.reset();
		}

		template <typename IsToGo>
		void forgetFields(const IsToGo& isToGo) {
			fieldChanges += std::erase_if(fields, isToGo) > 0 ? 1 : 0;
		}

		/// Made when there is none.
		[[nodiscard]] FieldEnds& recordOf(EntityID field) {
			const auto at = std::ranges::lower_bound(fields, field, {}, &FieldEnds::field);
			return at != fields.end() && at->field == field ? *at : *fields.insert(at, FieldEnds{.field = field});
		}

		void forgetAll() {
			for (const Verdict& verdict : verdicts) {
				changes.record(verdict.target);
			}
			verdicts.clear();
		}

		void record(PlaceKey target, const Key& now, std::uint64_t tick, world::WorldPoint at) {
			keep(now, tick);
			if (verdicts.size() >= kMaxVerdicts) {
				forgetAll();
			}
			const auto found =
				std::lower_bound(verdicts.begin(), verdicts.end(), target, [](const Verdict& v, PlaceKey t) { return v.target < t; });
			if (found != verdicts.end() && found->target == target) {
				found->tick = tick;
				found->at = at;
			} else {
				verdicts.insert(found, Verdict{.target = target, .tick = tick, .at = at});
				changes.record(target);
			}
		}

		std::optional<ShutIn> shutIn;
		std::optional<Ground> ground;
		std::uint8_t		  refusals = 0; // in a row, up to kRefusalsToMeasure
		std::vector<FieldEnds> fields;		// by field
		std::uint64_t		  fieldChanges = 0;
		std::vector<TriedPlaces> tried; // by site
		std::optional<Key>	 key;
		std::vector<Verdict> verdicts; // sorted by target
		PlaceKeyChangeLog	 changes;
		std::uint64_t		 staleBefore  = 0;	   // the AI update the epoch last moved in
		bool				 sweepPending = false; // a verdict from before that move is still held
	};

} // namespace ecs
