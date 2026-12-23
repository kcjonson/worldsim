#include "ChooseClothes.h"

#include <algorithm>
#include <cassert>
#include <utility>

namespace outfits {

	namespace {

		/// Better by less than this is no better: rounding.
		constexpr float kSameScore = 0.01F;

		/// Against putting anything on, in metres, so nobody puts on what makes no difference.
		constexpr float kPuttingOn = 1.0F;

		using SlotMask = uint32_t;

		constexpr SlotMask maskOf(assets::ClothingSlot slot) {
			return SlotMask{1} << static_cast<size_t>(slot);
		}

		/// No change leaves one of these bare when it was covered.
		constexpr SlotMask kNeverBared = maskOf(assets::ClothingSlot::Tops) | maskOf(assets::ClothingSlot::Bottoms);

		/// The types ticked in one slot, any of them: more than one for a condition with several outfits.
		using Ticked = std::vector<const TypeTicks*>;

		/// What one thing the player set up says about each slot. Empty where it says nothing.
		struct Ask {
			AskedBy		   by;
			float		   worth = 0.0F;
			BySlot<Ticked> slots;
		};

		struct Asks {
			std::vector<Ask> now;			 ///< the one that comes first, first
			BySlot<Ticked>	 forAnotherTime; ///< by conditions that don't hold now
		};

		bool includes(const Ticked& ticked, const Candidate& candidate) {
			return std::ranges::any_of(ticked, [&](const TypeTicks* ticks) { return ticks->includes(candidate.garment->type, candidate.defName); });
		}

		bool nothingTicked(const Ticked& ticked) {
			return std::ranges::all_of(ticked, &TypeTicks::nothingTicked);
		}

		/// Whether they'd go and get one. A whole slot ticked only rules out what is unticked in it.
		bool asksFor(const Ticked& ticked) {
			return !nothingTicked(ticked) && std::ranges::none_of(ticked, &TypeTicks::wholeSlotTicked);
		}

		bool isWornIn(const Candidate& candidate, size_t slot) {
			return std::ranges::find(candidate.garment->wornIn, static_cast<assets::ClothingSlot>(slot)) != candidate.garment->wornIn.end();
		}

		bool mayWear(const Candidate& candidate, ecs::EntityID colonist) {
			return candidate.owner == colonist || candidate.owner == ecs::kInvalidEntity;
		}

		bool staysOnAfter(const ClothingCondition& definition) {
			return definition.amount.has_value() && definition.amount->staysOn;
		}

		Asks whatIsAsked(const ColonyOutfits& colony, ecs::EntityID colonist, const Moment& moment, const OutfitWeights& weights) {
			const ColonistClothing& clothing = colony.clothingOf(colonist);
			Asks					asks;

			Ask byHand{.by = {.from = AskedFrom::Hand}, .worth = weights.askedOfThem, .slots = {}};
			for (size_t slot = 0; slot < byHand.slots.size(); ++slot) {
				if (clothing.slots[slot].has_value()) {
					byHand.slots[slot].push_back(&*clothing.slots[slot]);
				}
			}
			asks.now.push_back(std::move(byHand));

			const auto addOutfit = [&](BySlot<Ticked>& slots, OutfitId id) {
				const Outfit* outfit = colony.outfit(id);
				for (size_t slot = 0; outfit != nullptr && slot < slots.size(); ++slot) {
					if (!outfit->slots[slot].nothingTicked()) {
						slots[slot].push_back(&outfit->slots[slot]);
					}
				}
			};
			if (clothing.assigned.has_value()) {
				Ask assigned{.by = {.from = AskedFrom::Assigned}, .worth = weights.askedOfThem, .slots = {}};
				addOutfit(assigned.slots, *clothing.assigned);
				asks.now.push_back(std::move(assigned));
			}
			for (const ColonistCondition& each : colony.conditionsOf(colonist)) {
				Ask ask{.by = {.from = AskedFrom::Condition, .condition = each.condition->id}, .worth = weights.askedByCondition, .slots = {}};
				for (const OutfitId id : each.outfits) {
					addOutfit(ask.slots, id);
				}
				if (holdsIn(*each.condition, colony.definitions(), moment)) {
					asks.now.push_back(std::move(ask));
					continue;
				}
				const ClothingCondition* definition = colony.definitions().find(each.condition->definition);
				if (definition == nullptr || staysOnAfter(*definition)) {
					continue;
				}
				for (size_t slot = 0; slot < ask.slots.size(); ++slot) {
					if (asksFor(ask.slots[slot])) {
						asks.forAnotherTime[slot].insert(asks.forAnotherTime[slot].end(), ask.slots[slot].begin(), ask.slots[slot].end());
					}
				}
			}
			return asks;
		}

		/// Whether `candidate` is only for a time that isn't now: nothing asks for it, and it is on for a condition that is
		/// over, or a condition that isn't so asks for it.
		bool isForAnotherTime(const Candidate& candidate, const Asks& asks, const ClothingConditions& definitions, const Moment& moment) {
			const auto askedFor = [&](const BySlot<Ticked>& slots) {
				return std::ranges::any_of(candidate.garment->wornIn, [&](assets::ClothingSlot slot) {
					const Ticked& ticked = slots[static_cast<size_t>(slot)];
					return asksFor(ticked) && includes(ticked, candidate);
				});
			};
			if (std::ranges::any_of(asks.now, [&](const Ask& ask) { return askedFor(ask.slots); })) {
				return false;
			}
			if (const ClothingCondition* putOnFor = definitions.find(candidate.putOnFor)) {
				return !staysOnAfter(*putOnFor) && !moment.holds[static_cast<size_t>(putOnFor - definitions.all.data())];
			}
			return askedFor(asks.forAnotherTime);
		}

		class Chooser {
		  public:
			Chooser(const Asks& newAsks, const ClothingConditions& newDefinitions, const Moment& newMoment, const OutfitWeights& newWeights)
				: asks(newAsks),
				  definitions(newDefinitions),
				  moment(newMoment),
				  weights(newWeights) {
				for (const AmountNow& now : moment.amounts) {
					addAmount(*definitions.all[now.definition].amount, now.amount);
				}
			}

			void add(size_t index, const Candidate& candidate) {
				Option option{.index = index, .candidate = &candidate};
				for (const assets::ClothingSlot slot : candidate.garment->wornIn) {
					option.slots |= maskOf(slot);
				}
				option.worth = (candidate.worn ? weights.alreadyOn : -kPuttingOn) - candidate.distance;
				option.worth -= candidate.owner == ecs::kInvalidEntity ? weights.notTheirs : 0.0F;
				if (isForAnotherTime(candidate, asks, definitions, moment)) {
					option.worth -= weights.forAnotherTime * static_cast<float>(candidate.garment->wornIn.size());
				}
				for (const Wanted& wanted : amounts) {
					option.effects.push_back(effectOf(*candidate.garment, candidate.material, wanted.effect));
				}
				if (candidate.worn && (slotsOf(on) & option.slots) == 0) {
					on.push_back(options.size());
				}
				options.push_back(std::move(option));
			}

			/// As indices of candidates.
			std::vector<size_t> choose() {
				grantAsks();
				covered = slotsOf(on) & kNeverBared;
				improve(true);
				improve(false);
				std::vector<size_t> chosen;
				for (const size_t option : on) {
					chosen.push_back(options[option].index);
				}
				return chosen;
			}

		  private:
			struct Option {
				size_t			   index = 0;
				const Candidate*   candidate = nullptr;
				SlotMask		   slots = 0;
				SlotMask		   meets = 0; ///< the slots where it is what was granted
				float			   worth = 0.0F;
				std::vector<float> effects; ///< by `amounts`
			};
			struct Rule {
				const Ticked* ticked = nullptr;
				float		  worth = 0.0F;
			};
			struct SlotRules {
				std::optional<Rule> granted; ///< they go and get one of these
				std::vector<Rule>	limits;	 ///< and what they have there is one of these, if anything
			};
			struct Wanted {
				std::string_view effect;
				float			 amount = 0.0F;
				bool			 atMost = false;
			};

			/// Two conditions that ask the same of one effect count once, as the stricter.
			void addAmount(const ConditionAmount& definition, float amount) {
				for (Wanted& known : amounts) {
					if (known.effect == definition.effect && known.atMost == definition.atMost) {
						known.amount = known.atMost ? std::min(known.amount, amount) : std::max(known.amount, amount);
						return;
					}
				}
				amounts.push_back({.effect = definition.effect, .amount = amount, .atMost = definition.atMost});
			}

			/// Goes down the asks and grants each one that something in reach meets along with everything granted above it. So
			/// an ask nobody can meet takes up no place, and a garment never outbids what ranks above it in any of its slots.
			void grantAsks() {
				for (const Ask& ask : asks.now) {
					for (size_t slot = 0; slot < ask.slots.size(); ++slot) {
						const Ticked& ticked = ask.slots[slot];
						if (ticked.empty() || rules[slot].granted.has_value()) {
							continue;
						}
						const Rule rule{.ticked = &ticked, .worth = ask.worth};
						const bool pulls = asksFor(ticked);
						if (pulls) {
							rules[slot].granted = rule;
							if (canAllBeMet(0)) {
								continue;
							}
							rules[slot].granted.reset();
						}
						// Nobody goes barefoot because the boots they were limited to don't exist.
						const bool isCovered = weights.bare[slot] > 0.0F;
						const bool leavesNone = pulls || (!nothingTicked(ticked) && std::ranges::none_of(options, [&](const Option& option) {
															  return (option.slots >> slot & 1U) != 0 && includes(ticked, *option.candidate);
														  }));
						if ((pulls && ask.by.from != AskedFrom::Hand) || (isCovered && leavesNone)) {
							continue;
						}
						rules[slot].limits.push_back(rule);
						if (!canAllBeMet(0)) {
							rules[slot].limits.pop_back();
						}
					}
				}
				for (Option& option : options) {
					for (size_t slot = 0; slot < rules.size(); ++slot) {
						if ((option.slots >> slot & 1U) == 0) {
							continue;
						}
						const SlotRules& there = rules[slot];
						if (there.granted.has_value() && includes(*there.granted->ticked, *option.candidate)) {
							option.meets |= SlotMask{1} << slot;
						}
						for (const Rule& limit : there.limits) {
							option.worth -= includes(*limit.ticked, *option.candidate) ? 0.0F : limit.worth;
						}
					}
				}
			}

			/// Whether some garments in reach, no two of them in one slot, are what every rule says, with `filled` taken.
			[[nodiscard]] bool canAllBeMet(SlotMask filled) const {
				size_t slot = 0;
				while (slot < rules.size() && (!rules[slot].granted.has_value() || (filled >> slot & 1U) != 0)) {
					++slot;
				}
				if (slot == rules.size()) {
					return true;
				}
				std::vector<SlotMask> tried;
				for (const Option& option : options) {
					if ((option.slots >> slot & 1U) == 0 || (option.slots & filled) != 0 || std::ranges::find(tried, option.slots) != tried.end() ||
						!keepsRules(option)) {
						continue;
					}
					tried.push_back(option.slots);
					if (canAllBeMet(filled | option.slots)) {
						return true;
					}
				}
				return false;
			}

			[[nodiscard]] bool keepsRules(const Option& option) const {
				for (size_t slot = 0; slot < rules.size(); ++slot) {
					const auto keeps = [&](const Rule& rule) { return includes(*rule.ticked, *option.candidate); };
					if ((option.slots >> slot & 1U) != 0 &&
						((rules[slot].granted.has_value() && !keeps(*rules[slot].granted)) || !std::ranges::all_of(rules[slot].limits, keeps))) {
						return false;
					}
				}
				return true;
			}

			/// Makes the one change that helps most, over and over, until none does. A change puts a garment on or takes one
			/// off. What it clashes with comes off, and a slot that leaves bare is filled again as well as it can be before the
			/// change is judged: a dress makes way for a shirt only with trousers to go with it.
			void improve(bool onlyTheirs) {
				float score = scoreOf(on);
				for (bool changed = true; changed;) {
					changed = false;
					std::vector<size_t> best = on;
					for (size_t option = 0; option < options.size(); ++option) {
						if (onlyTheirs && isShared(option)) {
							continue;
						}
						std::vector<size_t> trial = refilled(changedBy(option), onlyTheirs);
						if ((covered & ~slotsOf(trial)) != 0) {
							continue;
						}
						if (const float trialScore = scoreOf(trial); trialScore > score + kSameScore) {
							score = trialScore;
							best = std::move(trial);
							changed = true;
						}
					}
					on = std::move(best);
				}
			}

			[[nodiscard]] bool isShared(size_t option) const { return options[option].candidate->owner == ecs::kInvalidEntity; }

			[[nodiscard]] SlotMask slotsOf(const std::vector<size_t>& worn) const {
				SlotMask slots = 0;
				for (const size_t option : worn) {
					slots |= options[option].slots;
				}
				return slots;
			}

			[[nodiscard]] float scoreOf(const std::vector<size_t>& worn) const {
				float	 score = 0.0F;
				SlotMask met = 0;
				for (const size_t option : worn) {
					score += options[option].worth;
					met |= options[option].meets;
				}
				const SlotMask slots = slotsOf(worn);
				for (size_t slot = 0; slot < rules.size(); ++slot) {
					score -= (slots >> slot & 1U) == 0 ? weights.bare[slot] : 0.0F;
					score -= rules[slot].granted.has_value() && (met >> slot & 1U) == 0 ? rules[slot].granted->worth : 0.0F;
				}
				for (size_t index = 0; index < amounts.size(); ++index) {
					float together = 0.0F;
					for (const size_t option : worn) {
						together += options[option].effects[index];
					}
					const Wanted& wanted = amounts[index];
					if (wanted.atMost) {
						score -= costOfMissingBy(together - wanted.amount);
					} else {
						const float enough = wanted.amount * (1.0F + weights.margin);
						score -= costOfMissingBy(enough - together) + std::max(together - enough, 0.0F) * weights.eachPast;
					}
				}
				return score;
			}

			[[nodiscard]] float costOfMissingBy(float amount) const {
				return std::max(amount, 0.0F) * weights.eachShort + std::max(amount - weights.extreme, 0.0F) * (weights.eachExtreme - weights.eachShort);
			}

			/// What is on, with `option` off if it was on, and on in place of what it clashes with if not.
			[[nodiscard]] std::vector<size_t> changedBy(size_t option) const {
				std::vector<size_t> worn = on;
				if (std::erase(worn, option) == 0) {
					std::erase_if(worn, [&](size_t other) { return (options[other].slots & options[option].slots) != 0; });
					worn.push_back(option);
				}
				return worn;
			}

			/// `worn` with the slots it left bare, against what is on, filled where that helps.
			[[nodiscard]] std::vector<size_t> refilled(std::vector<size_t> worn, bool onlyTheirs) const {
				float score = scoreOf(worn);
				while (const SlotMask bared = slotsOf(on) & ~slotsOf(worn)) {
					std::optional<size_t> best;
					for (size_t option = 0; option < options.size(); ++option) {
						if ((onlyTheirs && isShared(option)) || (options[option].slots & bared) == 0 || (options[option].slots & slotsOf(worn)) != 0) {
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

			const Asks&				  asks;
			const ClothingConditions& definitions;
			const Moment&			  moment;
			const OutfitWeights&	  weights;
			std::vector<Wanted>		  amounts;
			std::vector<Option>		  options;
			BySlot<SlotRules>		  rules;
			std::vector<size_t>		  on;		   ///< into options
			SlotMask				  covered = 0; ///< of kNeverBared, when they started
		};

		std::vector<size_t> whatTheyWear(
			const Asks&				   asks,
			const ColonyOutfits&	   colony,
			ecs::EntityID			   colonist,
			const Moment&			   moment,
			std::span<const Candidate> candidates,
			const OutfitWeights&	   weights
		) {
			Chooser chooser(asks, colony.definitions(), moment, weights);
			for (size_t index = 0; index < candidates.size(); ++index) {
				const Candidate& candidate = candidates[index];
				assert(candidate.garment != nullptr);
				if (!candidate.garment->wornIn.empty() && mayWear(candidate, colonist) && candidate.distance <= weights.farthest) {
					chooser.add(index, candidate);
				}
			}
			return chooser.choose();
		}

		Moment without(const Moment& moment, size_t definition) {
			Moment other = moment;
			other.holds[definition] = false;
			std::erase_if(other.amounts, [&](const AmountNow& each) { return each.definition == definition; });
			return other;
		}

		/// Why nothing `asked` for in `slot` is among what they'd wear.
		NotWorn whyNot(
			const Ask& ask, size_t slot, bool isBare, ecs::EntityID colonist, std::span<const Candidate> candidates, float farthest
		) {
			const Candidate* nearestOfSomebody = nullptr;
			bool			 tooFar = false;
			for (const Candidate& candidate : candidates) {
				if (!isWornIn(candidate, slot) || !includes(ask.slots[slot], candidate)) {
					continue;
				}
				if (!mayWear(candidate, colonist)) {
					if (nearestOfSomebody == nullptr || candidate.distance < nearestOfSomebody->distance) {
						nearestOfSomebody = &candidate;
					}
				} else if (candidate.distance > farthest) {
					tooFar = true;
				} else {
					return {.askedBy = ask.by, .why = isBare ? WhyNot::RatherWithout : WhyNot::RatherAnother};
				}
			}
			if (tooFar) {
				return {.askedBy = ask.by, .why = WhyNot::TooFar};
			}
			if (nearestOfSomebody != nullptr) {
				return {.askedBy = ask.by, .why = WhyNot::SomebodyElses, .owner = nearestOfSomebody->owner};
			}
			return {.askedBy = ask.by, .why = WhyNot::NoneInColony};
		}

		SlotAnswer answerFor(
			size_t					   slot,
			const Asks&				   asks,
			const std::vector<Worn>&   wear,
			ecs::EntityID			   colonist,
			std::span<const Candidate> candidates,
			float					   farthest
		) {
			const auto		 there = std::ranges::find_if(wear, [&](const Worn& each) { return isWornIn(candidates[each.candidate], slot); });
			const Candidate* worn = there == wear.end() ? nullptr : &candidates[there->candidate];
			SlotAnswer		 answer;
			bool			 isFirst = true;
			for (const Ask& ask : asks.now) {
				const Ticked& ticked = ask.slots[slot];
				if (ask.by.from == AskedFrom::Hand && !ticked.empty() && nothingTicked(ticked)) {
					break; // The player wants nothing there, so nothing is missing.
				}
				if (!asksFor(ticked)) {
					continue;
				}
				if (worn != nullptr && includes(ticked, *worn)) {
					answer.wornFor = ask.by;
					break;
				}
				if (isFirst) {
					answer.notWorn = whyNot(ask, slot, worn == nullptr, colonist, candidates, farthest);
				}
				isFirst = false;
			}
			return answer;
		}

	} // namespace

	ClothesChoice chooseClothes(
		const ColonyOutfits&	   colony,
		ecs::EntityID			   colonist,
		const Moment&			   moment,
		std::span<const Candidate> candidates,
		const OutfitWeights&	   weights
	) {
		const auto wearIn = [&](const Asks& asks, const Moment& when) {
			return whatTheyWear(asks, colony, colonist, when, candidates, weights);
		};
		const Asks	  asks = whatIsAsked(colony, colonist, moment, weights);
		ClothesChoice choice;
		for (const size_t index : wearIn(asks, moment)) {
			choice.wear.push_back({.candidate = index, .putOnFor = candidates[index].worn ? candidates[index].putOnFor : std::string_view{}});
		}

		// What they'd not have on if a condition with an amount weren't so is on for that condition.
		for (const AmountNow& amount : moment.amounts) {
			const Moment			  other = without(moment, amount.definition);
			const std::vector<size_t> otherwise = wearIn(whatIsAsked(colony, colonist, other, weights), other);
			for (Worn& each : choice.wear) {
				if (each.putOnFor.empty() && std::ranges::find(otherwise, each.candidate) == otherwise.end()) {
					each.putOnFor = colony.definitions().all[amount.definition].id;
				}
			}
		}
		for (size_t slot = 0; slot < choice.slots.size(); ++slot) {
			choice.slots[slot] = answerFor(slot, asks, choice.wear, colonist, candidates, weights.farthest);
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
			case WhyNot::RatherAnother:
				return "would rather wear something else";
			case WhyNot::RatherWithout:
				return "would rather go without";
		}
		return {};
	}

} // namespace outfits
