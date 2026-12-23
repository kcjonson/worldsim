#include "OutfitResolver.h"

#include <assets/figure/FigureGarments.h>

#include <algorithm>
#include <cassert>
#include <cstddef>
#include <iterator>
#include <limits>
#include <optional>
#include <ranges>
#include <tuple>
#include <utility>
#include <variant>

namespace outfits {

	namespace {

		bool contains(const std::vector<ecs::EntityID>& garments, ecs::EntityID garment) {
			return std::ranges::find(garments, garment) != garments.end();
		}

		/// Gear is never bared for an only set: the back and the belt hold what is carried, not what is worn.
		bool isGear(const Spot& spot) {
			return !assets::hasLayers(spot.place);
		}

		bool comesOffToSleep(const Spot& spot) {
			return spot.layer == assets::GarmentLayer::Armour || spot.place == assets::GarmentPlace::Back;
		}

		/// Asked before the rest of its set, so that a loose entry never takes the spot of one that says exactly what goes
		/// there.
		bool isFirm(const Entry& entry) {
			return !std::holds_alternative<WearAnyOf>(entry.wear);
		}

		bool fits(const Choice& choice, const Garment& garment) {
			return (choice.kind.empty() || choice.kind == garment.def->kind) && (choice.garment.empty() || choice.garment == garment.defName) &&
				   (choice.material.empty() || choice.material == garment.material) && (choice.color.empty() || choice.color == garment.color);
		}

		bool wouldDo(const Entry& entry, const Garment& garment) {
			if (garment.def == nullptr || !covers(*garment.def, entry.spot)) {
				return false;
			}
			if (const auto* exact = std::get_if<WearThisOne>(&entry.wear)) {
				return exact->garment == garment.id;
			}
			const auto* anyOf = std::get_if<WearAnyOf>(&entry.wear);
			return anyOf != nullptr && std::ranges::any_of(anyOf->choices, [&](const Choice& choice) { return fits(choice, garment); });
		}

		class Resolver {
		  public:
			explicit Resolver(const Question& asked)
				: question(asked),
				  sets(asked.outfits.setsFor(asked.colonist)),
				  bare(allSpots().size()),
				  named(allSpots().size(), false) {
				for (const Garment& garment : asked.garments) {
					if (garment.wornBy == asked.colonist) {
						worn.push_back(&garment);
					}
				}
				// In an order of its own, so the order they were listed in decides nothing.
				std::ranges::sort(worn, {}, &Garment::id);
			}

			Answer resolve() {
				answer.stamp.outfits = question.outfits.revision();
				answer.stamp.clothes = question.clothes;
				answer.stamp.sleeping = question.circumstances.sleeping;
				std::ranges::transform(worn, std::back_inserter(answer.stamp.wearing), &Garment::id);

				if (question.circumstances.sleeping) {
					for (size_t index = 0; index < allSpots().size(); ++index) {
						if (comesOffToSleep(allSpots()[index])) {
							bare[index] = Reason{.why = Why::Asleep};
						}
					}
				}
				for (const OutfitSet& set : sets) {
					if (holds(set.condition, question.circumstances)) {
						answer.stamp.applying.push_back(set.id);
						fillFrom(set);
					}
				}
				keepWhatStays();
				putBackOn();
				takeSteps();
				answerSpots();
				return std::move(answer);
			}

		  private:
			struct Chosen {
				const Garment* garment = nullptr;
				SetId		   set = kNoSet; ///< kNoSet for one that goes back on
				Spot		   spot;
			};

			/// A garment they are done with for good, and what took its entry.
			struct Replaced {
				const Garment* former = nullptr;
				const Garment* by = nullptr;
			};

			static size_t indexOf(const Spot& spot) {
				return static_cast<size_t>(std::ranges::lower_bound(allSpots(), spot) - allSpots().begin());
			}

			// ─── Who may wear it, and how far it is ──────────────────────────────────────────────────────

			[[nodiscard]] bool wears(const Garment& garment) const { return garment.wornBy == question.colonist; }

			/// Whoever else it is spoken for by; kInvalidEntity when this colonist may wear it.
			[[nodiscard]] ecs::EntityID spokenForBy(const Garment& garment) const {
				for (const ecs::EntityID other : {garment.owner, garment.wornBy, question.outfits.keptFor(garment.id)}) {
					if (other != ecs::kInvalidEntity && other != question.colonist) {
						return other;
					}
				}
				return ecs::kInvalidEntity;
			}

			/// How much too far it is; 0 or less is within reach.
			[[nodiscard]] float tooFarBy(const Garment& garment, float farthest) const {
				return wears(garment) ? 0.0F : garment.distance - farthest;
			}

			/// What it takes to have it on for an entry, in metres; what they wear already is always less.
			[[nodiscard]] float costOf(const Garment& garment, const OutfitSet& set, const Entry& entry) const {
				float cost = garment.distance;
				if (garment.owner != question.colonist) {
					cost += question.choosing.ownWorth;
				}
				if (garment.id != question.dressing.usualFor(set.id, entry.spot)) {
					cost += question.choosing.changeWorth;
				}
				return cost;
			}

			[[nodiscard]] bool applies(SetId set) const {
				return std::ranges::find(answer.stamp.applying, set) != answer.stamp.applying.end();
			}

			/// Whether a set had them put it on and no longer applies.
			[[nodiscard]] bool isDoneWith(const Garment& garment) const {
				const SetId behind = question.dressing.setBehind(garment.id);
				return behind != kNoSet && !applies(behind);
			}

			// ─── What fits beside what is chosen ─────────────────────────────────────────────────────────

			[[nodiscard]] static bool clash(const Garment& first, const Garment& second) {
				return first.def != nullptr && second.def != nullptr && assets::clashingPlace(*first.def, *second.def).has_value();
			}

			[[nodiscard]] bool coversBare(const Garment& garment) const {
				for (size_t index = 0; garment.def != nullptr && index < bare.size(); ++index) {
					if (bare[index].has_value() && covers(*garment.def, allSpots()[index])) {
						return true;
					}
				}
				return false;
			}

			[[nodiscard]] bool hasRoom(const Garment& garment) const {
				return !coversBare(garment) && std::ranges::none_of(chosen, [&](const Chosen& other) { return clash(garment, *other.garment); }) &&
					   std::ranges::none_of(kept, [&](const Garment* other) { return clash(garment, *other); });
			}

			/// Whether an only set leaves out every spot the garment covers.
			[[nodiscard]] bool isLeftOut(const Garment& garment) const {
				if (!onlySet.has_value() || garment.def == nullptr) {
					return false;
				}
				for (size_t index = 0; index < named.size(); ++index) {
					if (covers(*garment.def, allSpots()[index]) && (named[index] || isGear(allSpots()[index]))) {
						return false;
					}
				}
				return true;
			}

			[[nodiscard]] const Chosen* chosenOver(const Spot& spot) const {
				const auto found =
					std::ranges::find_if(chosen, [&](const Chosen& other) { return other.garment->def != nullptr && covers(*other.garment->def, spot); });
				return found != chosen.end() ? &*found : nullptr;
			}

			// ─── The sets ────────────────────────────────────────────────────────────────────────────────

			void fillFrom(const OutfitSet& set) {
				const std::vector<bool> namedAbove = named;
				for (const bool firm : {true, false}) {
					for (const Entry& entry : set.entries) {
						if (isFirm(entry) == firm && (!onlySet.has_value() || namedAbove[indexOf(entry.spot)])) {
							fill(set, entry);
						}
					}
				}
				if (onlySet.has_value()) {
					return;
				}
				for (const Entry& entry : set.entries) {
					named[indexOf(entry.spot)] = true;
				}
				if (set.only) {
					onlySet = set.id;
				}
			}

			void fill(const OutfitSet& set, const Entry& entry) {
				EntryAnswer filled{.set = set.id, .spot = entry.spot, .worn = entry.worn, .garment = ecs::kInvalidEntity, .reason = {}};
				std::optional<Reason>& bared = bare[indexOf(entry.spot)];
				if (const Chosen* over = chosenOver(entry.spot)) {
					filled.reason = {.why = over->spot == entry.spot ? Why::Outranked : Why::Covered, .set = over->set, .garment = over->garment->id};
				} else if (bared.has_value()) {
					filled.reason = {.why = bared->why == Why::AskedBare ? Why::Outranked : bared->why, .set = bared->set};
				} else if (std::holds_alternative<WearNothing>(entry.wear)) {
					filled.reason = {.why = Why::AskedBare, .set = set.id};
					bared = filled.reason;
				} else if (const Garment* best = choose(set, entry, filled.reason)) {
					filled.garment = best->id;
					filled.reason = {.why = Why::Fills, .set = set.id, .garment = best->id};
					chosen.push_back({.garment = best, .set = set.id, .spot = entry.spot});
				}
				answer.entries.push_back(filled);
			}

			/// The garment for an entry whose spot is free, or none, with the reason in `missing`.
			const Garment* choose(const OutfitSet& set, const Entry& entry, Reason& missing) {
				// Of each lot, the one to name and how many there are.
				struct Lot {
					const Garment* best = nullptr;
					float		   cost = 0.0F;
					size_t		   count = 0;

					void add(const Garment& garment, float itsCost) {
						++count;
						if (best == nullptr || std::tie(itsCost, garment.id) < std::tie(cost, best->id)) {
							best = &garment;
							cost = itsCost;
						}
					}
				};
				Lot			free;
				Lot			inTheWay;
				Lot			outOfReach;
				Lot			someoneElses;
				const float farthest = entry.worn == WornWhen::IfToHand ? question.choosing.toHand : question.choosing.farthest;
				float		nearestBy = std::numeric_limits<float>::infinity();
				for (const Garment& garment : question.garments) {
					if (!wouldDo(entry, garment)) {
						continue;
					}
					if (spokenForBy(garment) != ecs::kInvalidEntity) {
						someoneElses.add(garment, garment.distance);
						continue;
					}
					const bool	room = hasRoom(garment);
					const float farBy = tooFarBy(garment, farthest);
					if (room && wears(garment)) {
						return &garment; // Two garments worn at once never cover one spot, so there is no other.
					}
					if (farBy > 0.0F) {
						outOfReach.add(garment, garment.distance);
						if (room) {
							nearestBy = std::min(nearestBy, farBy);
						}
					} else {
						(room ? free : inTheWay).add(garment, costOf(garment, set, entry));
					}
				}
				if (entry.worn != WornWhen::AsNeeded) {
					if (free.best != nullptr) {
						return free.best;
					}
					answer.outOfReachBy = std::min(answer.outOfReachBy, nearestBy);
				}

				missing.set = set.id;
				if (free.best != nullptr) {
					missing.why = Why::NotNeeded;
					missing.garment = free.best->id;
				} else if (inTheWay.best != nullptr) {
					missing.why = Why::InTheWay;
					missing.garment = inTheWay.best->id;
				} else if (outOfReach.best != nullptr) {
					missing.why = Why::OutOfReach;
					missing.garment = outOfReach.best->id;
					missing.distance = outOfReach.best->distance;
					missing.howMany = outOfReach.count;
				} else if (someoneElses.best != nullptr) {
					missing.why = Why::SomeoneElses;
					missing.garment = someoneElses.best->id;
					missing.colonist = spokenForBy(*someoneElses.best);
					missing.howMany = someoneElses.count;
				} else {
					missing.why = Why::NoneInColony;
				}
				return nullptr;
			}

			// ─── What no entry chose ─────────────────────────────────────────────────────────────────────

			[[nodiscard]] bool isChosen(const Garment& garment) const {
				return std::ranges::find(chosen, &garment, &Chosen::garment) != chosen.end();
			}

			void keepWhatStays() {
				for (const Garment* garment : worn) {
					if (!isChosen(*garment) && !isDoneWith(*garment) && !isLeftOut(*garment) && hasRoom(*garment) &&
						spokenForBy(*garment) == ecs::kInvalidEntity) {
						kept.push_back(garment);
					}
				}
			}

			void putBackOn() {
				for (const ecs::EntityID id : question.dressing.goesBackOn | std::views::reverse) {
					const auto found = std::ranges::find(question.garments, id, &Garment::id);
					if (found == question.garments.end() || found->def == nullptr || wears(*found) || isChosen(*found) || isDoneWith(*found) ||
						isLeftOut(*found) || spokenForBy(*found) != ecs::kInvalidEntity || !hasRoom(*found)) {
						continue;
					}
					const float farBy = tooFarBy(*found, question.choosing.farthest);
					if (farBy > 0.0F) {
						answer.outOfReachBy = std::min(answer.outOfReachBy, farBy);
						continue;
					}
					chosen.push_back({.garment = &*found, .set = kNoSet, .spot = {}});
				}
			}

			// ─── Getting there ───────────────────────────────────────────────────────────────────────────

			/// What a set that is over had them put on doesn't go back on, nor does what is no longer theirs to wear.
			void takeOff(Step& step, const Garment& garment, const std::vector<Replaced>& replaced) const {
				step.takesOff.push_back(garment.id);
				if (!isDoneWith(garment) && spokenForBy(garment) == ecs::kInvalidEntity && 
					std::ranges::find(replaced, &garment, &Replaced::former) == replaced.end()) {
					step.goesBackLater.push_back(garment.id);
				}
			}

			[[nodiscard]] bool isAskedForByName(ecs::EntityID garment) const {
				return std::ranges::any_of(sets, [&](const OutfitSet& set) {
					return std::ranges::any_of(set.entries, [&](const Entry& entry) {
						const auto* exact = std::get_if<WearThisOne>(&entry.wear);
						return exact != nullptr && exact->garment == garment;
					});
				});
			}

			/// The garment `taking` replaces for good: the one its entry had last, unless that would have done as well and
			/// only had no room for now.
			[[nodiscard]] const Garment* replacedBy(const Chosen& taking) const {
				const ecs::EntityID usual = question.dressing.usualFor(taking.set, taking.spot);
				const auto			found = std::ranges::find(question.garments, usual, &Garment::id);
				if (usual == ecs::kInvalidEntity || usual == taking.garment->id || found == question.garments.end() ||
					found->owner != question.colonist || isAskedForByName(usual) || isChosen(*found) || std::ranges::find(kept, &*found) != kept.end()) {
					return nullptr;
				}
				const OutfitSet& set = *std::ranges::find(sets, taking.set, &OutfitSet::id);
				const bool		 noRoom = wouldDo(*set.entryFor(taking.spot), *found) && !fitsBeside(*found, taking);
				return noRoom ? nullptr : &*found;
			}

			/// Whether `garment` would have had room in the place of `replaced`.
			[[nodiscard]] bool fitsBeside(const Garment& garment, const Chosen& replaced) const {
				return !coversBare(garment) && std::ranges::none_of(chosen, [&](const Chosen& other) {
					return other.garment != replaced.garment && clash(garment, *other.garment);
				});
			}

			void takeSteps() {
				std::vector<Replaced> replaced;
				for (const Chosen& taking : chosen) {
					const Garment* former = taking.set != kNoSet && !wears(*taking.garment) ? replacedBy(taking) : nullptr;
					if (former != nullptr && std::ranges::find(replaced, former, &Replaced::former) == replaced.end()) {
						replaced.push_back({.former = former, .by = taking.garment});
					}
				}
				std::vector<const Garment*> on;
				Step						bareStep;
				for (const Garment* garment : worn) {
					const bool makesWay = std::ranges::any_of(chosen, [&](const Chosen& other) { return clash(*garment, *other.garment); });
					if (isChosen(*garment) || std::ranges::find(kept, garment) != kept.end() || (makesWay && !isDoneWith(*garment))) {
						dress(on, *garment);
					} else {
						takeOff(bareStep, *garment, replaced);
					}
				}
				if (!bareStep.takesOff.empty()) {
					answer.steps.push_back(std::move(bareStep));
				}
				std::vector<const Chosen*> puttingOn;
				for (const Chosen& taking : chosen) {
					if (!wears(*taking.garment)) {
						puttingOn.push_back(&taking);
					}
				}
				std::ranges::stable_sort(puttingOn, [](const Chosen* first, const Chosen* second) {
					return assets::wornInside(*first->garment->def, *second->garment->def);
				});
				for (const Chosen* taking : puttingOn) {
					Step step{.putOn = taking->garment->id, .set = taking->set, .spot = taking->spot, .takesOff = {}, .goesBackLater = {}, .letsGo = {}};
					for (const Garment* cameOff : dress(on, *taking->garment)) {
						takeOff(step, *cameOff, replaced);
					}
					// Let go once it is off and what replaces it is on, whichever is later.
					for (const Replaced& pair : replaced) {
						const bool done = std::ranges::find(on, pair.former) == on.end() && std::ranges::find(on, pair.by) != on.end();
						if (done && std::ranges::none_of(answer.steps, [&](const Step& before) { return contains(before.letsGo, pair.former->id); })) {
							step.letsGo.push_back(pair.former->id);
						}
					}
					answer.steps.push_back(std::move(step));
				}
				std::ranges::transform(on, std::back_inserter(answer.wearing), &Garment::id);
			}

			static std::vector<const Garment*> dress(std::vector<const Garment*>& on, const Garment& garment) {
				return assets::putOn(on, &garment, [](const Garment* other) { return other->def; });
			}

			void answerSpots() {
				for (size_t index = 0; index < allSpots().size(); ++index) {
					const Spot&	   spot = allSpots()[index];
					SpotAnswer	   result{.spot = spot, .garment = ecs::kInvalidEntity, .reason = {}};
					const Chosen*  over = chosenOver(spot);
					const auto	   stays = std::ranges::find_if(kept, [&](const Garment* garment) { return garment->def != nullptr && covers(*garment->def, spot); });
					const auto	   unfilled = std::ranges::find(answer.entries, spot, &EntryAnswer::spot);
					if (over != nullptr) {
						const Why why = over->set == kNoSet ? Why::BackOn : over->spot == spot ? Why::Fills : Why::Covered;
						result.garment = over->garment->id;
						result.reason = {.why = why, .set = over->set, .garment = over->garment->id};
					} else {
						if (stays != kept.end()) {
							result.garment = (*stays)->id;
						}
						if (bare[index].has_value()) {
							result.reason = *bare[index];
						} else if (unfilled != answer.entries.end()) {
							result.reason = unfilled->reason;
						} else if (onlySet.has_value() && !named[index] && !isGear(spot) && stays == kept.end()) {
							result.reason = {.why = Why::LeftOut, .set = *onlySet};
						} else {
							result.reason = {.why = Why::LeftAsItIs, .garment = result.garment};
						}
					}
					answer.spots.push_back(result);
				}
			}

			const Question&					   question;
			std::vector<OutfitSet>			   sets;
			std::vector<const Garment*>		   worn; ///< what they have on now
			std::vector<std::optional<Reason>> bare; ///< by spot: why it is to be bare
			std::vector<bool>				   named; ///< by spot: whether a set that counts names it
			std::optional<SetId>			   onlySet; ///< the only set that ended the list
			std::vector<Chosen>				   chosen;
			std::vector<const Garment*>		   kept; ///< worn, and nothing says to take it off
			Answer							   answer;
		};

	} // namespace

	// ─── Dressing ────────────────────────────────────────────────────────────────────────────────────────

	ecs::EntityID Dressing::usualFor(SetId set, const Spot& spot) const {
		const auto found = std::ranges::find_if(usual, [&](const Usual& other) { return other.set == set && other.spot == spot; });
		return found != usual.end() ? found->garment : ecs::kInvalidEntity;
	}

	SetId Dressing::setBehind(ecs::EntityID garment) const {
		const auto found = std::ranges::find(putOnFor, garment, &PutOnFor::garment);
		return found != putOnFor.end() ? found->set : kNoSet;
	}

	namespace {

		void noteUsual(Dressing& dressing, SetId set, const Spot& spot, ecs::EntityID garment) {
			std::erase_if(dressing.usual, [&](const Dressing::Usual& other) { return other.set == set && other.spot == spot; });
			dressing.usual.push_back({.set = set, .spot = spot, .garment = garment});
		}

	} // namespace

	void settle(Dressing& dressing, const Answer& answer) {
		for (const EntryAnswer& entry : answer.entries) {
			const bool on = std::ranges::binary_search(answer.stamp.wearing, entry.garment);
			// Work gloves the everyday set would accept are still the work's, and the everyday pair is still the usual one.
			const SetId behind = dressing.setBehind(entry.garment);
			if (on && (behind == kNoSet || behind == entry.set)) {
				noteUsual(dressing, entry.set, entry.spot, entry.garment);
			}
		}
	}

	void taken(Dressing& dressing, const Step& step) {
		if (step.putOn != ecs::kInvalidEntity) {
			std::erase(dressing.goesBackOn, step.putOn);
			if (step.set != kNoSet) {
				std::erase_if(dressing.putOnFor, [&](const Dressing::PutOnFor& other) { return other.garment == step.putOn; });
				dressing.putOnFor.push_back({.garment = step.putOn, .set = step.set});
				noteUsual(dressing, step.set, step.spot, step.putOn);
			}
		}
		for (const ecs::EntityID garment : step.takesOff) {
			std::erase(dressing.goesBackOn, garment);
			if (contains(step.goesBackLater, garment)) {
				dressing.goesBackOn.push_back(garment);
			} else {
				std::erase_if(dressing.putOnFor, [&](const Dressing::PutOnFor& other) { return other.garment == garment; });
			}
		}
		for (const ecs::EntityID garment : step.letsGo) {
			forget(dressing, garment);
		}
	}

	void forget(Dressing& dressing, ecs::EntityID garment) {
		std::erase_if(dressing.usual, [&](const Dressing::Usual& other) { return other.garment == garment; });
		std::erase_if(dressing.putOnFor, [&](const Dressing::PutOnFor& other) { return other.garment == garment; });
		std::erase(dressing.goesBackOn, garment);
	}

	// ─── Asking ──────────────────────────────────────────────────────────────────────────────────────────

	const SpotAnswer& Answer::at(const Spot& spot) const {
		const auto found = std::ranges::find(spots, spot, &SpotAnswer::spot);
		assert(found != spots.end() && "a layer for a place that has them, and none for one that hasn't");
		return *found;
	}

	const EntryAnswer* Answer::entry(SetId set, const Spot& spot) const {
		const auto found = std::ranges::find_if(entries, [&](const EntryAnswer& other) { return other.set == set && other.spot == spot; });
		return found != entries.end() ? &*found : nullptr;
	}

	Answer resolve(const Question& question) {
		return Resolver(question).resolve();
	}

	Stamp stampOf(const StampArgs& args) {
		Stamp stamp{.outfits = args.outfits.revision(), .clothes = args.clothes, .applying = {}, .sleeping = args.circumstances.sleeping, .wearing = {}};
		for (const OutfitSet& set : args.outfits.followedBy(args.colonist).sets) {
			if (holds(set.condition, args.circumstances)) {
				stamp.applying.push_back(set.id);
			}
		}
		stamp.wearing.assign(args.wearing.begin(), args.wearing.end());
		std::ranges::sort(stamp.wearing);
		return stamp;
	}

	bool stillGood(const Answer& answer, const Stamp& now, float metersMoved) {
		return answer.stamp == now && metersMoved < answer.outOfReachBy;
	}

} // namespace outfits
