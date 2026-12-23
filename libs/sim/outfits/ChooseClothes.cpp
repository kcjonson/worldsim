#include "ChooseClothes.h"

#include <algorithm>
#include <cassert>
#include <functional>
#include <iterator>
#include <map>
#include <utility>

namespace outfits {

	namespace {

		/// Better by less than this is no better: rounding.
		constexpr double kSameScore = 0.01;

		/// Against putting anything on, in metres, so nobody puts on what makes no difference.
		constexpr double kPuttingOn = 1.0;

		using SlotMask = uint32_t;

		constexpr SlotMask maskOf(assets::ClothingSlot slot) {
			return SlotMask{1} << static_cast<size_t>(slot);
		}

		/// No change leaves one of these bare when it was covered, unless the player asked for that.
		constexpr SlotMask kNeverBared = maskOf(assets::ClothingSlot::Tops) | maskOf(assets::ClothingSlot::Bottoms);

		/// What one thing the player set up asks for in a slot.
		struct Wish {
			std::vector<const TypeTicks*> ticked;						  ///< any of these: a condition can have several outfits
			ecs::EntityID				  garment = ecs::kInvalidEntity; ///< or the one garment they were told to wear

			[[nodiscard]] bool isEmpty() const { return ticked.empty() && garment == ecs::kInvalidEntity; }
			[[nodiscard]] bool isMetBare() const { return std::ranges::any_of(ticked, &TypeTicks::nothing); }
			[[nodiscard]] bool isMetBy(const Candidate& candidate) const {
				return (garment != ecs::kInvalidEntity && candidate.item == garment) ||
					   std::ranges::any_of(ticked, [&](const TypeTicks* ticks) { return ticks->includes(candidate.garment->type, candidate.defName); });
			}
		};

		struct Ask {
			AskedBy		 by;
			float		 worth = 0.0F;
			bool		 isLimit = false; ///< where it can't be met, a slot that may be bare is left bare
			bool		 staysOn = false; ///< ConditionAmount::staysOn, of its condition
			BySlot<Wish> slots;
		};

		struct Asks {
			std::vector<Ask> now;			 ///< the one that comes first, first
			std::vector<Ask> forAnotherTime; ///< by conditions that don't hold now
		};

		bool isWornIn(const Candidate& candidate, size_t slot) {
			return std::ranges::find(candidate.garment->wornIn, static_cast<assets::ClothingSlot>(slot)) != candidate.garment->wornIn.end();
		}

		/// Whether `ask` wants `candidate` on. One that is met as well by a bare slot doesn't.
		bool callsFor(const Ask& ask, const Candidate& candidate) {
			return std::ranges::any_of(candidate.garment->wornIn, [&](assets::ClothingSlot slot) {
				const Wish& wish = ask.slots[static_cast<size_t>(slot)];
				return !wish.isMetBare() && wish.isMetBy(candidate);
			});
		}

		/// The first of `asks` that wants `candidate` on; null when none does.
		const Ask* firstCallingFor(const std::vector<Ask>& asks, const Candidate& candidate) {
			const auto found = std::ranges::find_if(asks, [&](const Ask& ask) { return callsFor(ask, candidate); });
			return found == asks.end() ? nullptr : &*found;
		}

		/// Whoever was told to wear it, before its owner.
		ecs::EntityID whoseIs(const Candidate& candidate, const ColonyOutfits& colony) {
			const ecs::EntityID told = colony.toldToWear(candidate.item);
			return told == ecs::kInvalidEntity ? candidate.owner : told;
		}

		bool isTold(const Candidate& candidate, const ChooseClothesArgs& args) {
			return args.colony.toldToWear(candidate.item) == args.colonist;
		}

		bool mayWear(const Candidate& candidate, const ChooseClothesArgs& args) {
			const ecs::EntityID whose = whoseIs(candidate, args.colony);
			return whose == args.colonist || whose == ecs::kInvalidEntity;
		}

		bool hasOn(const Candidate& candidate, const ChooseClothesArgs& args) {
			return candidate.worn && candidate.owner == args.colonist;
		}

		bool isTooFar(const Candidate& candidate, const ChooseClothesArgs& args) {
			return candidate.distance > args.weights.farthest && !isTold(candidate, args);
		}

		Asks whatIsAsked(const ChooseClothesArgs& args) {
			const ColonyOutfits&	colony = args.colony;
			const ColonistClothing& clothing = colony.clothingOf(args.colonist);
			Asks					asks;

			Ask told{.by = {.from = AskedFrom::Hand}, .worth = args.weights.askedOfThem, .slots = {}};
			for (const ToldToWear& each : clothing.told) {
				for (const assets::ClothingSlot slot : each.slots) {
					told.slots[static_cast<size_t>(slot)].garment = each.item;
				}
			}
			asks.now.push_back(std::move(told));

			Ask byHand{.by = {.from = AskedFrom::Hand}, .worth = args.weights.askedOfThem, .isLimit = true, .slots = {}};
			for (size_t slot = 0; slot < byHand.slots.size(); ++slot) {
				if (clothing.slots[slot].has_value()) {
					byHand.slots[slot].ticked.push_back(&*clothing.slots[slot]);
				}
			}
			asks.now.push_back(std::move(byHand));

			const auto addOutfit = [&](Ask& ask, OutfitId id) {
				const Outfit* outfit = colony.outfit(id);
				for (size_t slot = 0; outfit != nullptr && slot < ask.slots.size(); ++slot) {
					if (!outfit->slots[slot].noneTicked()) {
						ask.slots[slot].ticked.push_back(&outfit->slots[slot]);
					}
				}
			};
			if (clothing.assigned.has_value()) {
				Ask assigned{.by = {.from = AskedFrom::Assigned}, .worth = args.weights.askedOfThem, .slots = {}};
				addOutfit(assigned, *clothing.assigned);
				asks.now.push_back(std::move(assigned));
			}
			for (const ColonistCondition& each : colony.conditionsOf(args.colonist)) {
				const ClothingCondition* definition = colony.definitions().find(each.condition->definition);
				if (definition == nullptr) {
					continue;
				}
				Ask ask{
					.by = {.from = AskedFrom::Condition, .condition = each.condition->id},
					.worth = args.weights.askedByCondition,
					.staysOn = definition->staysOn(),
					.slots = {}
				};
				for (const OutfitId id : each.outfits) {
					addOutfit(ask, id);
				}
				if (holdsIn(*each.condition, colony.definitions(), args.moment)) {
					asks.now.push_back(std::move(ask));
				} else if (!ask.staysOn) {
					asks.forAnotherTime.push_back(std::move(ask));
				}
			}
			return asks;
		}

		/// Whether what a garment went on for is over, or deleted.
		bool isOver(const PutOnFor& putOnFor, const ChooseClothesArgs& args) {
			const ClothingConditions& definitions = args.colony.definitions();
			if (putOnFor.condition != ConditionId{}) {
				return std::ranges::none_of(args.colony.conditionsOf(args.colonist), [&](const ColonistCondition& each) {
					return each.condition->id == putOnFor.condition && holdsIn(*each.condition, definitions, args.moment);
				});
			}
			const ClothingCondition* definition = definitions.find(putOnFor.definition);
			return !putOnFor.definition.empty() &&
				   (definition == nullptr || !args.moment.holds[static_cast<size_t>(definition - definitions.all.data())]);
		}

		/// Whether `candidate` is only for a time that isn't now.
		bool isForAnotherTime(const Candidate& candidate, const Asks& asks, const ChooseClothesArgs& args) {
			if (firstCallingFor(asks.now, candidate) != nullptr) {
				return false;
			}
			return hasOn(candidate, args) ? isOver(candidate.putOnFor, args) : firstCallingFor(asks.forAnotherTime, candidate) != nullptr;
		}

		class Chooser {
		  public:
			Chooser(const ChooseClothesArgs& newArgs, const Asks& newAsks)
				: args(newArgs),
				  weights(newArgs.weights),
				  asks(newAsks) {
				for (const AmountNow& now : args.moment.amounts) {
					addAmount(*args.colony.definitions().all[now.definition].amount, now.amount);
				}
				for (size_t index = 0; index < args.candidates.size(); ++index) {
					const Candidate& candidate = args.candidates[index];
					assert(candidate.garment != nullptr);
					if (!candidate.garment->wornIn.empty() && mayWear(candidate, args) && !isTooFar(candidate, args)) {
						add(index);
					}
				}
			}

			/// As indices of candidates.
			std::vector<size_t> choose() {
				covered = slotsOf(on) & kNeverBared;
				grantAsks();
				weighSlots();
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
				bool			   isShared = false;
				double			   worth = 0.0;
				std::vector<float> effects; ///< by `amounts`
			};
			struct Granted {
				const Wish* wish = nullptr;
				float		worth = 0.0F;
				bool		isMetBare = false;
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

			void add(size_t index) {
				const Candidate& candidate = args.candidates[index];
				Option			 option{.index = index, .candidate = &candidate, .isShared = whoseIs(candidate, args.colony) == ecs::kInvalidEntity};
				for (const assets::ClothingSlot slot : candidate.garment->wornIn) {
					option.slots |= maskOf(slot);
				}
				option.worth = (hasOn(candidate, args) ? weights.alreadyOn : -kPuttingOn) - (isTold(candidate, args) ? 0.0F : candidate.distance);
				option.worth -= option.isShared ? weights.notTheirs : 0.0F;
				if (isForAnotherTime(candidate, asks, args)) {
					option.worth -= weights.forAnotherTime * static_cast<float>(candidate.garment->wornIn.size());
				}
				for (const Wanted& wanted : amounts) {
					option.effects.push_back(effectOf(*candidate.garment, candidate.material, wanted.effect));
				}
				if (hasOn(candidate, args) && (slotsOf(on) & option.slots) == 0) {
					on.push_back(options.size());
				}
				options.push_back(std::move(option));
			}

			[[nodiscard]] static bool fills(SlotMask slots, size_t slot) { return (slots >> slot & 1U) != 0; }

			/// Goes down the asks and grants each one that can be met along with everything granted above it. So an ask nobody
			/// can meet takes up no place, and a garment never outbids what ranks above it in any of its slots.
			void grantAsks() {
				for (const Ask& ask : asks.now) {
					for (size_t slot = 0; slot < ask.slots.size(); ++slot) {
						const Wish& wish = ask.slots[slot];
						if (wish.isEmpty()) {
							continue;
						}
						Granted rule{.wish = &wish, .worth = ask.worth, .isMetBare = wish.isMetBare()};
						if (!grant(slot, rule) && ask.isLimit && weights.bare[slot] == 0.0F) {
							rule.isMetBare = true;
							grant(slot, rule);
						}
					}
				}
			}

			bool grant(size_t slot, const Granted& rule) {
				granted[slot].push_back(rule);
				if (canAllBeMet(0)) {
					return true;
				}
				granted[slot].pop_back();
				return false;
			}

			/// Whether everything granted in `slot` is met with nothing on there.
			[[nodiscard]] bool isAskedBare(size_t slot) const {
				return !granted[slot].empty() && std::ranges::all_of(granted[slot], &Granted::isMetBare);
			}

			/// Whether some garments in reach, no two of them in one slot, meet everything granted, with `filled` taken.
			[[nodiscard]] bool canAllBeMet(SlotMask filled) const {
				const auto mayStayBare = [&](size_t slot) { return granted[slot].empty() ? !fills(covered, slot) : isAskedBare(slot); };
				size_t	   slot = 0;
				while (slot < granted.size() && (fills(filled, slot) || mayStayBare(slot))) {
					++slot;
				}
				if (slot == granted.size()) {
					return true;
				}
				std::vector<SlotMask> tried;
				for (const Option& option : options) {
					if (!fills(option.slots, slot) || (option.slots & filled) != 0 || std::ranges::find(tried, option.slots) != tried.end() ||
						!meetsAllGranted(option)) {
						continue;
					}
					tried.push_back(option.slots);
					if (canAllBeMet(filled | option.slots)) {
						return true;
					}
				}
				return false;
			}

			[[nodiscard]] bool meetsAllGranted(const Option& option) const {
				for (size_t slot = 0; slot < granted.size(); ++slot) {
					if (fills(option.slots, slot) &&
						!std::ranges::all_of(granted[slot], [&](const Granted& rule) { return rule.wish->isMetBy(*option.candidate); })) {
						return false;
					}
				}
				return true;
			}

			/// What each option, and leaving the slot bare, is worth for what was asked there. They are ranked by which asks they
			/// meet, the highest ask first, and each rank is worth more than the next by the ask that tells the two apart. So
			/// two asks for the same thing hold no longer than one, and a lower ask never costs a higher one.
			///
			/// Going against an ask, or baring a slot, has to be worse than any heat, so it also counts as much as all the heat
			/// that could be spared by it.
			void weighSlots() {
				BySlot<double> heat{};
				double		   allHeat = 0.0;
				for (size_t slot = 0; slot < heat.size(); ++slot) {
					heat[slot] = mostHeatIn(slot);
					allHeat += heat[slot];
				}
				for (size_t slot = 0; slot < granted.size(); ++slot) {
					const auto metBy = [&](const Option* option) {
						std::vector<bool> met;
						for (const Granted& rule : granted[slot]) {
							met.push_back(option == nullptr ? rule.isMetBare : rule.wish->isMetBy(*option->candidate));
						}
						return met;
					};
					std::map<std::vector<bool>, double> ranks{{metBy(nullptr), 0.0}}; // The worst first.
					for (const Option& option : options) {
						if (fills(option.slots, slot)) {
							ranks.emplace(metBy(&option), 0.0);
						}
					}
					for (auto better = std::next(ranks.begin()); better != ranks.end(); ++better) {
						const auto	 worse = std::prev(better);
						const size_t apart = static_cast<size_t>(std::ranges::mismatch(better->first, worse->first).in1 - better->first.begin());
						better->second = worse->second + granted[slot][apart].worth + 2.0 * allHeat;
					}
					for (Option& option : options) {
						option.worth += fills(option.slots, slot) ? ranks.at(metBy(&option)) : 0.0;
					}
					const bool isLeftBare = weights.bare[slot] == 0.0F || isAskedBare(slot);
					bareWorth[slot] = ranks.at(metBy(nullptr)) - (isLeftBare ? 0.0 : weights.bare[slot] + heat[slot]);
				}
			}

			/// The most that what is worn in `slot` could count against them for being too much of something.
			[[nodiscard]] double mostHeatIn(size_t slot) const {
				double heat = 0.0;
				for (size_t index = 0; index < amounts.size(); ++index) {
					float most = 0.0F;
					float least = 0.0F;
					for (const Option& option : options) {
						if (amounts[index].atMost && fills(option.slots, slot)) {
							most = std::max(most, option.effects[index]);
							least = std::min(least, option.effects[index]);
						}
					}
					heat += (most - least) * weights.eachShort;
				}
				return heat;
			}

			/// Makes the one change that helps most, over and over, until none does. A change puts a garment on or takes one
			/// off. What it clashes with comes off, and a slot that leaves bare is filled again as well as it can be before the
			/// change is judged: a dress makes way for a shirt only with trousers to go with it.
			void improve(bool onlyTheirs) {
				double score = scoreOf(on);
				for (bool changed = true; changed;) {
					changed = false;
					std::vector<size_t> best = on;
					for (size_t option = 0; option < options.size(); ++option) {
						if (onlyTheirs && options[option].isShared) {
							continue;
						}
						std::vector<size_t> trial = refilled(changedBy(option), onlyTheirs);
						if (baresWhatWasCovered(trial)) {
							continue;
						}
						if (const double trialScore = scoreOf(trial); trialScore > score + kSameScore) {
							score = trialScore;
							best = std::move(trial);
							changed = true;
						}
					}
					on = std::move(best);
				}
			}

			[[nodiscard]] SlotMask slotsOf(const std::vector<size_t>& worn) const {
				SlotMask slots = 0;
				for (const size_t option : worn) {
					slots |= options[option].slots;
				}
				return slots;
			}

			[[nodiscard]] bool baresWhatWasCovered(const std::vector<size_t>& worn) const {
				const SlotMask bared = covered & ~slotsOf(worn);
				for (size_t slot = 0; slot < granted.size(); ++slot) {
					if (fills(bared, slot) && !isAskedBare(slot)) {
						return true;
					}
				}
				return false;
			}

			[[nodiscard]] double scoreOf(const std::vector<size_t>& worn) const {
				double score = 0.0;
				for (const size_t option : worn) {
					score += options[option].worth;
				}
				const SlotMask slots = slotsOf(worn);
				for (size_t slot = 0; slot < bareWorth.size(); ++slot) {
					score += fills(slots, slot) ? 0.0 : bareWorth[slot];
				}
				for (size_t index = 0; index < amounts.size(); ++index) {
					float together = 0.0F;
					for (const size_t option : worn) {
						together += options[option].effects[index];
					}
					const Wanted& wanted = amounts[index];
					if (wanted.atMost) {
						score -= std::max(together - wanted.amount, 0.0F) * weights.eachShort;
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
				double score = scoreOf(worn);
				while (const SlotMask bared = slotsOf(on) & ~slotsOf(worn)) {
					std::optional<size_t> best;
					for (size_t option = 0; option < options.size(); ++option) {
						if ((onlyTheirs && options[option].isShared) || (options[option].slots & bared) == 0 ||
							(options[option].slots & slotsOf(worn)) != 0) {
							continue;
						}
						worn.push_back(option);
						if (const double with = scoreOf(worn); with > score + kSameScore) {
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

			const ChooseClothesArgs&	 args;
			const OutfitWeights&		 weights;
			const Asks&					 asks;
			std::vector<Wanted>			 amounts;
			std::vector<Option>			 options;
			BySlot<std::vector<Granted>> granted;	  ///< the highest first
			BySlot<double>				 bareWorth{}; ///< of nothing on there
			std::vector<size_t>			 on;		  ///< into options
			SlotMask					 covered = 0; ///< of kNeverBared, when they started
		};

		/// What they would wear, as indices of candidates, if only the conditions that `mayHold` allows were so.
		template <typename MayHold>
		std::vector<size_t> wornIfOnly(const ChooseClothesArgs& args, const MayHold& mayHold) {
			const std::vector<ClothingCondition>& definitions = args.colony.definitions().all;
			Moment								  moment = args.moment;
			for (size_t definition = 0; definition < definitions.size(); ++definition) {
				moment.holds[definition] = moment.holds[definition] && std::invoke(mayHold, definitions[definition]);
			}
			std::erase_if(moment.amounts, [&](const AmountNow& each) { return !moment.holds[each.definition]; });
			const ChooseClothesArgs other{
				.colony = args.colony, .colonist = args.colonist, .moment = moment, .candidates = args.candidates, .weights = args.weights
			};
			const Asks asks = whatIsAsked(other);
			return Chooser(other, asks).choose();
		}

		/// Fills in what each garment that isn't on yet goes on for: the condition that calls for it, unless the cold or
		/// another one whose clothes stay on would have put it on as well.
		void sayWhatFor(std::vector<Worn>& wear, const Asks& asks, const ChooseClothesArgs& args) {
			const std::vector<size_t> inTheCold = wornIfOnly(args, &ClothingCondition::staysOn);
			const std::vector<size_t> inNothing = wornIfOnly(args, [](const ClothingCondition&) { return false; });
			for (Worn& each : wear) {
				const Candidate& candidate = args.candidates[each.candidate];
				if (hasOn(candidate, args)) {
					continue;
				}
				const bool isIn = std::ranges::find(inTheCold, each.candidate) != inTheCold.end();
				const bool isForTheCold = isIn && std::ranges::find(inNothing, each.candidate) == inNothing.end();
				const Ask* callsForIt = firstCallingFor(asks.now, candidate);
				callsForIt = callsForIt == nullptr ? firstCallingFor(asks.forAnotherTime, candidate) : callsForIt;
				if (callsForIt != nullptr) {
					if (callsForIt->by.from == AskedFrom::Condition && !callsForIt->staysOn && !isForTheCold) {
						each.putOnFor.condition = callsForIt->by.condition;
					}
					continue;
				}
				for (const AmountNow& amount : args.moment.amounts) {
					const ClothingCondition& definition = args.colony.definitions().all[amount.definition];
					const bool helps = definition.amount->atMost || effectOf(*candidate.garment, candidate.material, definition.amount->effect) > 0.0F;
					if (!isIn && !definition.staysOn() && helps) {
						each.putOnFor.definition = definition.id;
						break;
					}
				}
			}
		}

		/// Whether a slot of somebody's own, set by hand, rules `candidate` out.
		bool isRuledOut(const Candidate& candidate, const Asks& asks) {
			return std::ranges::any_of(asks.now, [&](const Ask& ask) {
				return ask.by.from == AskedFrom::Hand && std::ranges::any_of(candidate.garment->wornIn, [&](assets::ClothingSlot slot) {
						   const Wish& wish = ask.slots[static_cast<size_t>(slot)];
						   return !wish.isEmpty() && !wish.isMetBy(candidate);
					   });
			});
		}

		struct WhyNotArgs {
			const ChooseClothesArgs& choice;
			const Asks&				 asks;
			const Ask&				 ask;
			size_t					 slot = 0;
			const Candidate*		 worn = nullptr; ///< there, if anything
		};

		/// Why `slot` isn't as `ask` would have it.
		NotWorn whyNot(const WhyNotArgs& args) {
			const AskedBy	 askedBy = args.ask.by;
			const Wish&		 wish = args.ask.slots[args.slot];
			const Candidate* nearestOfSomebody = nullptr;
			bool			 tooFar = false;
			bool			 ruledOut = false;
			bool			 couldBeMet = wish.isMetBare();
			for (const Candidate& candidate : args.choice.candidates) {
				if (!isWornIn(candidate, args.slot) || !wish.isMetBy(candidate)) {
					continue;
				}
				if (!mayWear(candidate, args.choice)) {
					if (nearestOfSomebody == nullptr || candidate.distance < nearestOfSomebody->distance) {
						nearestOfSomebody = &candidate;
					}
				} else if (isTooFar(candidate, args.choice)) {
					tooFar = true;
				} else if (isRuledOut(candidate, args.asks)) {
					ruledOut = true;
				} else {
					couldBeMet = true;
				}
			}
			if (couldBeMet) {
				return {.askedBy = askedBy, .why = args.worn == nullptr ? WhyNot::RatherWithout : WhyNot::RatherAnother};
			}
			if (ruledOut) {
				return {.askedBy = askedBy, .why = WhyNot::RuledOut};
			}
			if (tooFar) {
				return {.askedBy = askedBy, .why = WhyNot::TooFar};
			}
			if (nearestOfSomebody != nullptr) {
				return {.askedBy = askedBy, .why = WhyNot::SomebodyElses, .owner = whoseIs(*nearestOfSomebody, args.choice.colony)};
			}
			return {.askedBy = askedBy, .why = WhyNot::NoneInColony};
		}

		SlotAnswer answerFor(const ChooseClothesArgs& args, const Asks& asks, const std::vector<Worn>& wear, size_t slot) {
			const auto		 there = std::ranges::find_if(wear, [&](const Worn& each) { return isWornIn(args.candidates[each.candidate], slot); });
			const Candidate* worn = there == wear.end() ? nullptr : &args.candidates[there->candidate];
			SlotAnswer		 answer;
			for (const Ask& ask : asks.now) {
				const Wish& wish = ask.slots[slot];
				if (wish.isEmpty()) {
					continue;
				}
				if (worn == nullptr ? wish.isMetBare() : wish.isMetBy(*worn)) {
					answer.metFor = answer.metFor.value_or(ask.by);
					if (worn != nullptr) {
						break;
					}
				} else if (!answer.notWorn.has_value()) {
					answer.notWorn = whyNot({.choice = args, .asks = asks, .ask = ask, .slot = slot, .worn = worn});
				}
			}
			return answer;
		}

	} // namespace

	ClothesChoice chooseClothes(const ChooseClothesArgs& args) {
		const Asks	  asks = whatIsAsked(args);
		ClothesChoice choice;
		bool		  isSomethingNew = false;
		for (const size_t index : Chooser(args, asks).choose()) {
			const Candidate& candidate = args.candidates[index];
			choice.wear.push_back({.candidate = index, .putOnFor = hasOn(candidate, args) ? candidate.putOnFor : PutOnFor{}});
			isSomethingNew = isSomethingNew || !hasOn(candidate, args);
		}
		if (isSomethingNew) {
			sayWhatFor(choice.wear, asks, args);
		}
		for (size_t slot = 0; slot < choice.slots.size(); ++slot) {
			choice.slots[slot] = answerFor(args, asks, choice.wear, slot);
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
			case WhyNot::RuledOut:
				return "ruled out by their own slots";
			case WhyNot::RatherAnother:
				return "would rather wear something else";
			case WhyNot::RatherWithout:
				return "would rather go without";
		}
		return {};
	}

} // namespace outfits
