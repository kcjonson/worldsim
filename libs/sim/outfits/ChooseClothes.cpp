#include "ChooseClothes.h"

#include <algorithm>
#include <cassert>
#include <utility>

namespace outfits {

	namespace {

		/// Better by less than this is no better: rounding.
		constexpr float kSameScore = 0.01F;

		using SlotMask = uint32_t;

		/// The types one thing asks for in one slot, any of them: more than one for a condition with several outfits.
		using Asked = std::vector<const TypeTicks*>;

		struct SlotSay {
			std::vector<Asked> asks;		   ///< the one that counts most first
			bool			   byHand = false; ///< the first is the slot's own ticks, which are a limit too
			Asked			   forAnotherTime; ///< by conditions that don't hold now
		};

		bool anyIncludes(const Asked& asked, const Candidate& candidate) {
			return std::ranges::any_of(asked, [&](const TypeTicks* ticks) { return ticks->includes(candidate.garment->type, candidate.defName); });
		}

		BySlot<SlotSay> whatIsAsked(const ColonyOutfits& colony, ecs::EntityID colonist, const Moment& moment) {
			const ColonistClothing&				 clothing = colony.clothingOf(colonist);
			const Outfit*						 assigned = clothing.assigned.has_value() ? colony.outfit(*clothing.assigned) : nullptr;
			const std::vector<ColonistCondition> conditions = colony.conditionsOf(colonist);
			std::vector<bool>					 holds;
			for (const ColonistCondition& each : conditions) {
				holds.push_back(holdsIn(*each.condition, colony.definitions(), moment));
			}

			BySlot<SlotSay> says;
			for (size_t slot = 0; slot < says.size(); ++slot) {
				SlotSay& say = says[slot];
				if (clothing.slots[slot].has_value()) {
					say.byHand = true;
					say.asks.push_back({&*clothing.slots[slot]});
				}
				if (assigned != nullptr && !assigned->slots[slot].nothingTicked()) {
					say.asks.push_back({&assigned->slots[slot]});
				}
				for (size_t index = 0; index < conditions.size(); ++index) {
					Asked asked;
					for (const OutfitId id : conditions[index].outfits) {
						const Outfit* outfit = colony.outfit(id);
						if (outfit != nullptr && !outfit->slots[slot].nothingTicked()) {
							asked.push_back(&outfit->slots[slot]);
						}
					}
					if (asked.empty()) {
						continue;
					}
					if (holds[index]) {
						say.asks.push_back(std::move(asked));
						continue;
					}
					// What somebody put on against the cold stays on once they're warm, so it is never only for another time.
					const ClothingCondition* definition = colony.definitions().find(conditions[index].condition->definition);
					if (definition != nullptr && !definition->amount.has_value()) {
						say.forAnotherTime.insert(say.forAnotherTime.end(), asked.begin(), asked.end());
					}
				}
			}
			return says;
		}

		class Chooser {
		  public:
			Chooser(const BySlot<SlotSay>& newSays, const Moment& newMoment, const OutfitWeights& newWeights)
				: says(newSays),
				  moment(newMoment),
				  weights(newWeights) {}

			void add(size_t index, const Candidate& candidate) {
				Option option{.index = index, .slots = 0, .worth = -candidate.distance, .effects = {}};
				option.worth -= candidate.owner == ecs::kInvalidEntity ? weights.notTheirs : 0.0F;
				option.worth += candidate.worn ? weights.alreadyOn : 0.0F;
				for (const assets::ClothingSlot slot : candidate.garment->wornIn) {
					option.slots |= SlotMask{1} << static_cast<size_t>(slot);
					option.worth += saidFor(says[static_cast<size_t>(slot)], candidate);
				}
				for (const AmountNow& wanted : moment.amounts) {
					option.effects.push_back(effectOf(*candidate.garment, candidate.material, wanted.effect));
				}
				if (candidate.worn) {
					on.push_back(options.size());
				}
				options.push_back(std::move(option));
			}

			/// From what is on, makes the one change that helps most, over and over, until none does. A change puts a garment
			/// on or takes one off. What it clashes with comes off, and a slot that leaves bare is filled again as well as it
			/// can be before the change is judged: a dress makes way for a shirt only with trousers to go with it.
			std::vector<size_t> choose() {
				float score = scoreOf(on);
				for (bool changed = true; changed;) {
					changed = false;
					std::vector<size_t> best = on;
					for (size_t option = 0; option < options.size(); ++option) {
						std::vector<size_t> trial = std::ranges::find(on, option) == on.end() ? withOn(option) : withOff(option);
						if (const float trialScore = scoreOf(trial); trialScore > score + kSameScore) {
							score = trialScore;
							best = std::move(trial);
							changed = true;
						}
					}
					on = std::move(best);
				}
				std::vector<size_t> chosen;
				for (const size_t option : on) {
					chosen.push_back(options[option].index);
				}
				return chosen;
			}

		  private:
			struct Option {
				size_t			   index = 0; ///< of the candidate
				SlotMask		   slots = 0;
				float			   worth = 0.0F;
				std::vector<float> effects; ///< by Moment::amounts
			};

			[[nodiscard]] float saidFor(const SlotSay& say, const Candidate& candidate) const {
				float said = 0.0F;
				float weight = weights.askedFor;
				bool  asked = false;
				for (size_t ask = 0; ask < say.asks.size(); ++ask) {
					if (anyIncludes(say.asks[ask], candidate)) {
						said += weight;
						asked = true;
					} else if (ask == 0 && say.byHand) {
						said -= weight;
					}
					weight *= weights.nextAsk;
				}
				return !asked && anyIncludes(say.forAnotherTime, candidate) ? said - weights.forAnotherTime : said;
			}

			[[nodiscard]] SlotMask slotsOf(const std::vector<size_t>& worn) const {
				SlotMask slots = 0;
				for (const size_t option : worn) {
					slots |= options[option].slots;
				}
				return slots;
			}

			[[nodiscard]] float scoreOf(const std::vector<size_t>& worn) const {
				float score = 0.0F;
				for (const size_t option : worn) {
					score += options[option].worth;
				}
				const SlotMask slots = slotsOf(worn);
				for (size_t slot = 0; slot < weights.bare.size(); ++slot) {
					score -= (slots >> slot & 1U) == 0 ? weights.bare[slot] : 0.0F;
				}
				for (size_t index = 0; index < moment.amounts.size(); ++index) {
					float together = 0.0F;
					for (const size_t option : worn) {
						together += options[option].effects[index];
					}
					const AmountNow& wanted = moment.amounts[index];
					if (wanted.atMost) {
						score -= std::max(together - wanted.amount, 0.0F) * weights.eachShort;
					} else {
						const float enough = wanted.amount * (1.0F + weights.margin);
						score -= together < enough ? (enough - together) * weights.eachShort : (together - enough) * weights.eachPast;
					}
				}
				return score;
			}

			[[nodiscard]] std::vector<size_t> withOn(size_t added) const {
				std::vector<size_t> worn = on;
				std::erase_if(worn, [&](size_t option) { return (options[option].slots & options[added].slots) != 0; });
				worn.push_back(added);
				return refilled(std::move(worn));
			}

			[[nodiscard]] std::vector<size_t> withOff(size_t removed) const {
				std::vector<size_t> worn = on;
				std::erase(worn, removed);
				return refilled(std::move(worn));
			}

			/// `worn` with the slots it left bare, against what is on, filled where that helps.
			[[nodiscard]] std::vector<size_t> refilled(std::vector<size_t> worn) const {
				float score = scoreOf(worn);
				while (const SlotMask bared = slotsOf(on) & ~slotsOf(worn)) {
					std::optional<size_t> best;
					for (size_t option = 0; option < options.size(); ++option) {
						if ((options[option].slots & bared) == 0 || (options[option].slots & slotsOf(worn)) != 0) {
							continue;
						}
						worn.push_back(option);
						if (const float with = scoreOf(worn); with > score + kSameScore) {
							score = with;
							best = option;
						}
						worn.pop_back();
					}
					if (!best.has_value()) {
						break;
					}
					worn.push_back(*best);
				}
				return worn;
			}

			const BySlot<SlotSay>& says;
			const Moment&		   moment;
			const OutfitWeights&   weights;
			std::vector<Option>	   options;
			std::vector<size_t>	   on; ///< into options
		};

		bool mayWear(const Candidate& candidate, ecs::EntityID colonist) {
			return candidate.owner == colonist || candidate.owner == ecs::kInvalidEntity;
		}

		bool isWornIn(const Candidate& candidate, size_t slot) {
			return std::ranges::find(candidate.garment->wornIn, static_cast<assets::ClothingSlot>(slot)) != candidate.garment->wornIn.end();
		}

		/// Why nothing `asked` for in `slot` is among what `colonist` would wear.
		NotWorn whyNot(const Asked& asked, size_t slot, ecs::EntityID colonist, std::span<const Candidate> candidates, float farthest) {
			const Candidate* nearestOfSomebody = nullptr;
			bool			 tooFar = false;
			for (const Candidate& candidate : candidates) {
				if (!isWornIn(candidate, slot) || !anyIncludes(asked, candidate)) {
					continue;
				}
				if (!mayWear(candidate, colonist)) {
					if (nearestOfSomebody == nullptr || candidate.distance < nearestOfSomebody->distance) {
						nearestOfSomebody = &candidate;
					}
				} else if (candidate.distance > farthest) {
					tooFar = true;
				} else {
					return {.why = WhyNot::RatherNot, .owner = ecs::kInvalidEntity};
				}
			}
			if (tooFar) {
				return {.why = WhyNot::TooFar, .owner = ecs::kInvalidEntity};
			}
			return nearestOfSomebody == nullptr ? NotWorn{} : NotWorn{.why = WhyNot::SomebodyElses, .owner = nearestOfSomebody->owner};
		}

	} // namespace

	ClothesChoice chooseClothes(
		const ColonyOutfits&	   colony,
		ecs::EntityID			   colonist,
		const Moment&			   moment,
		std::span<const Candidate> candidates,
		const OutfitWeights&	   weights
	) {
		const BySlot<SlotSay> says = whatIsAsked(colony, colonist, moment);
		Chooser				  chooser(says, moment, weights);
		for (size_t index = 0; index < candidates.size(); ++index) {
			const Candidate& candidate = candidates[index];
			assert(candidate.garment != nullptr);
			if (!candidate.garment->wornIn.empty() && mayWear(candidate, colonist) && candidate.distance <= weights.farthest) {
				chooser.add(index, candidate);
			}
		}

		ClothesChoice choice{.wear = chooser.choose(), .notWorn = {}};
		for (size_t slot = 0; slot < says.size(); ++slot) {
			if (says[slot].asks.empty()) {
				continue;
			}
			const Asked& asked = says[slot].asks.front();
			const bool	 nothingAsked = std::ranges::all_of(asked, &TypeTicks::nothingTicked);
			const bool	 worn = std::ranges::any_of(choice.wear, [&](size_t index) {
				  return isWornIn(candidates[index], slot) && anyIncludes(asked, candidates[index]);
			  });
			if (!nothingAsked && !worn) {
				choice.notWorn[slot] = whyNot(asked, slot, colonist, candidates, weights.farthest);
			}
		}
		return choice;
	}

	float effectOf(const assets::GarmentDef& garment, const assets::ItemProperties* material, std::string_view effect) {
		const auto found = std::ranges::find(garment.effects, effect, &assets::GarmentEffectDef::name);
		if (found == garment.effects.end()) {
			return 0.0F;
		}
		if (material != nullptr) {
			const auto factor = std::ranges::find(material->effectFactors, effect, &assets::ItemProperties::EffectFactor::name);
			if (factor != material->effectFactors.end()) {
				return found->value * factor->factor;
			}
		}
		return found->value;
	}

	std::string describe(const NotWorn& notWorn, std::string_view asked, std::string_view ownerName) {
		const std::string none = "no " + std::string(asked);
		switch (notWorn.why) {
			case WhyNot::NoneInColony:
				return none + " in the colony";
			case WhyNot::SomebodyElses:
				return none + " but " + std::string(ownerName) + "'s";
			case WhyNot::TooFar:
				return none + " close enough";
			case WhyNot::RatherNot:
				return "would rather wear something else";
		}
		return {};
	}

} // namespace outfits
