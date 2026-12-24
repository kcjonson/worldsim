#include "ChooseClothes.h"

#include <algorithm>
#include <cassert>
#include <iterator>
#include <limits>
#include <map>
#include <utility>

namespace outfits {

	namespace {

		/// Better by less than this is no better: rounding.
		constexpr double kSameScore = 0.01;

		/// Against putting anything on, in metres, so nobody puts on what makes no difference.
		constexpr double kPuttingOn = 1.0;

		/// Short by less than this is enough: rounding.
		constexpr float kSameAmount = 0.001F;

		using SlotMask = uint32_t;

		constexpr SlotMask maskOf(assets::ClothingSlot slot) {
			return SlotMask{1} << static_cast<size_t>(slot);
		}

		/// No change leaves one of these bare when it was covered, unless the player asked for that.
		constexpr SlotMask kNeverBared = maskOf(assets::ClothingSlot::Tops) | maskOf(assets::ClothingSlot::Bottoms);

		/// What one thing the player set up asks for in a slot.
		struct Wish {
			std::vector<const TypeTicks*> ticked; ///< any of these: a condition can have several outfits
			bool						  everydayWillDo = false; ///< everyday wear within reach meets it

			[[nodiscard]] bool isEmpty() const { return ticked.empty(); }
			[[nodiscard]] bool isMetBare() const { return std::ranges::any_of(ticked, &TypeTicks::nothing); }
			[[nodiscard]] bool isMetBy(const Candidate& candidate) const {
				return std::ranges::any_of(ticked, [&](const TypeTicks* ticks) { return ticks->includes(candidate.garment->type, candidate.defName); });
			}
		};

		struct Ask {
			AskedBy		 by;
			float		 worth = 0.0F;
			bool		 isLimit = false; ///< where it can't be met, a slot that may be bare is left bare
			bool		 staysOn = false; ///< ClothingCondition::staysOn, of its condition
			BySlot<Wish> slots;
		};

		/// By what holds now: the one that comes first, first.
		using Asks = std::vector<Ask>;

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

		bool anyCallsFor(const Asks& asks, const Candidate& candidate) {
			return std::ranges::any_of(asks, [&](const Ask& ask) { return callsFor(ask, candidate); });
		}

		/// Whether one of `asks` is a reason to wear `candidate`, which isn't everyday wear: it is ticked, with Nothing beside it
		/// or not, where nothing everyday will do.
		bool isWanted(const Asks& asks, const Candidate& candidate) {
			return std::ranges::any_of(asks, [&](const Ask& ask) {
				return std::ranges::any_of(candidate.garment->wornIn, [&](assets::ClothingSlot slot) {
					const Wish& wish = ask.slots[static_cast<size_t>(slot)];
					return !wish.everydayWillDo && wish.isMetBy(candidate);
				});
			});
		}

		/// How many of the slots `candidate` goes in count against them when bare.
		auto slotsKeptCovered(const Candidate& candidate, const OutfitWeights& weights) {
			return std::ranges::count_if(candidate.garment->wornIn, [&](assets::ClothingSlot slot) {
				return weights.bare[static_cast<size_t>(slot)] > 0.0F;
			});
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

		/// Whether what was set by hand for somebody, in a slot `candidate` goes in, rules it out.
		bool isRuledOut(const Candidate& candidate, const Asks& asks, const ChooseClothesArgs& args) {
			return std::ranges::any_of(candidate.garment->wornIn, [&](assets::ClothingSlot slot) {
				return std::ranges::any_of(args.colony.clothingOf(args.colonist).told, [&](const ToldToWear& told) {
						   return told.item != candidate.item && std::ranges::find(told.slots, slot) != told.slots.end();
					   }) ||
					   std::ranges::any_of(asks, [&](const Ask& ask) {
						   const Wish& wish = ask.slots[static_cast<size_t>(slot)];
						   return ask.by.from == AskedFrom::Hand && !wish.isEmpty() && !wish.isMetBy(candidate);
					   });
			});
		}

		/// Marks the wishes that everyday wear will do for. It goes by what is within reach and not by what is on, so it is the
		/// same however often they choose.
		void findEveryday(Asks& asks, const ChooseClothesArgs& args) {
			for (const Candidate& candidate : args.candidates) {
				if (!candidate.garment->everyday || !mayWear(candidate, args) || isTooFar(candidate, args) || isRuledOut(candidate, asks, args)) {
					continue;
				}
				for (Ask& ask : asks) {
					for (const assets::ClothingSlot slot : candidate.garment->wornIn) {
						Wish& wish = ask.slots[static_cast<size_t>(slot)];
						wish.everydayWillDo = wish.everydayWillDo || wish.isMetBy(candidate);
					}
				}
			}
		}

		Asks whatIsAsked(const ChooseClothesArgs& args) {
			const ColonyOutfits&	colony = args.colony;
			const ColonistClothing& clothing = colony.clothingOf(args.colonist);
			Asks					asks;

			Ask byHand{.by = {.from = AskedFrom::Hand}, .worth = args.weights.askedOfThem, .isLimit = true, .slots = {}};
			for (size_t slot = 0; slot < byHand.slots.size(); ++slot) {
				if (clothing.slots[slot].has_value()) {
					byHand.slots[slot].ticked.push_back(&*clothing.slots[slot]);
				}
			}
			asks.push_back(std::move(byHand));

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
				asks.push_back(std::move(assigned));
			}
			for (const ColonistCondition& each : colony.conditionsOf(args.colonist)) {
				const ClothingCondition* definition = colony.definitions().find(each.condition->definition);
				if (definition == nullptr || !holdsIn(*each.condition, colony.definitions(), args.moment)) {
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
				asks.push_back(std::move(ask));
			}
			findEveryday(asks, args);
			return asks;
		}

		/// Whether `candidate` is on only for something that is over: nothing asks for it now, and what it went on for was a
		/// condition's outfit, or an amount whose definition doesn't hold or is gone.
		bool isOver(const Candidate& candidate, const Asks& asks, const ChooseClothesArgs& args) {
			if (!hasOn(candidate, args) || anyCallsFor(asks, candidate)) {
				return false;
			}
			const ClothingConditions& definitions = args.colony.definitions();
			const ClothingCondition*  definition = definitions.find(candidate.putOnFor.definition);
			const bool				  holds = definition != nullptr && args.moment.holds[static_cast<size_t>(definition - definitions.all.data())];
			return candidate.putOnFor.condition != ConditionId{} || (!candidate.putOnFor.definition.empty() && !holds);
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
				for (const bool isTurnOfTold : {true, false}) {
					for (size_t index = 0; index < args.candidates.size(); ++index) {
						const Candidate& candidate = args.candidates[index];
						assert(candidate.garment != nullptr);
						if (!candidate.garment->wornIn.empty() && isTold(candidate, args) == isTurnOfTold && mayWear(candidate, args) &&
							!isTooFar(candidate, args)) {
							add(index);
						}
					}
				}
			}

			/// As indices of candidates.
			std::vector<size_t> choose() {
				covered = notToBeBared(on);
				std::vector<size_t> chosen;
				for (const size_t option : bestFrom(on)) {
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
				bool			   isFixed = false; ///< told to wear it
				double			   worth = 0.0;	   ///< by itself
				double			   asIsAsked = 0.0; ///< for what was granted in its slots
				std::vector<float> effects;		   ///< by `amounts`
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
				Option			 option{
							 .index = index,
							 .candidate = &candidate,
							 .isShared = whoseIs(candidate, args.colony) == ecs::kInvalidEntity,
							 .isFixed = isTold(candidate, args),
							 .effects = {}
				};
				for (const assets::ClothingSlot slot : candidate.garment->wornIn) {
					option.slots |= maskOf(slot);
				}
				if ((option.slots & fixed) != 0) {
					return;
				}
				for (const Wanted& wanted : amounts) {
					option.effects.push_back(effectOf(*candidate.garment, candidate.material, wanted.effect));
				}
				if (option.isFixed) {
					fixed |= option.slots;
				} else {
					weigh(option);
				}
				if ((option.isFixed || hasOn(candidate, args)) && (slotsOf(on) & option.slots) == 0) {
					on.push_back(options.size());
				}
				options.push_back(std::move(option));
			}

			/// What `option` is worth by itself.
			///
			/// What isn't everyday wear, with nothing asking for it, counts the same on as off. So does what is on for something
			/// that is over, while an amount holds: if it cost more on, it would come off, cost less, and go on again.
			void weigh(Option& option) const {
				const Candidate& candidate = *option.candidate;
				const bool		 isUnasked = !candidate.garment->everyday && !isWanted(asks, candidate);
				const bool		 over = isOver(candidate, asks, args);
				if (hasOn(candidate, args) && !over && !isUnasked) {
					option.worth = weights.alreadyOn;
					return;
				}
				option.worth = -kPuttingOn - candidate.distance - (option.isShared ? weights.notTheirs : 0.0F);
				const auto keptCovered = static_cast<double>(slotsKeptCovered(candidate, weights));
				if (isUnasked) {
					// Less than one slot left bare, however many it goes in.
					const float leastBare = std::ranges::min(weights.bare, {}, [](float bare) {
						return bare > 0.0F ? bare : std::numeric_limits<float>::max();
					});
					option.worth -= std::min(weights.notEveryday * keptCovered, leastBare - kPuttingOn);
				} else if (over && amounts.empty()) {
					option.worth -= weights.noLongerAskedFor * keptCovered;
				}
			}

			[[nodiscard]] static bool fills(SlotMask slots, size_t slot) { return (slots >> slot & 1U) != 0; }

			/// Those of kNeverBared that `worn` covers, but for the ones something asks to have bare, whether or not it is granted.
			[[nodiscard]] SlotMask notToBeBared(const std::vector<size_t>& worn) const {
				SlotMask slots = slotsOf(worn) & kNeverBared;
				for (size_t slot = 0; slot < granted.size(); ++slot) {
					if (std::ranges::any_of(asks, [&](const Ask& ask) { return ask.slots[slot].isMetBare(); })) {
						slots &= ~maskOf(static_cast<assets::ClothingSlot>(slot));
					}
				}
				return slots;
			}

			/// The best they could have on without baring what is `covered`, which `worn` doesn't.
			std::vector<size_t> bestFrom(const std::vector<size_t>& worn) {
				grantAsks();
				weighSlots();
				std::vector<size_t> best = improved(improved(worn, true), false);
				if (!meetsAllGranted(best)) {
					if (std::vector<size_t> other = improved(withAllGrantedMet(best), false); scoreOf(other) > scoreOf(best) + kSameScore) {
						best = std::move(other);
					}
				}
				return best;
			}

			/// Goes down the asks and grants each one that can be met along with everything granted above it. So an ask nobody
			/// can meet takes up no place, and a garment never outbids what ranks above it in any of its slots.
			void grantAsks() {
				granted = {};
				for (const Ask& ask : asks) {
					for (size_t slot = 0; slot < ask.slots.size(); ++slot) {
						const Wish& wish = ask.slots[slot];
						if (wish.isEmpty() || fills(fixed, slot)) {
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
				if (meetingAllGranted(fixed).has_value()) {
					return true;
				}
				granted[slot].pop_back();
				return false;
			}

			/// Whether everything granted in `slot` is met with nothing on there.
			[[nodiscard]] bool isAskedBare(size_t slot) const {
				return !granted[slot].empty() && std::ranges::all_of(granted[slot], &Granted::isMetBare);
			}

			/// Some garments in reach, no two of them in one slot, that meet everything granted, with `filled` taken. None when
			/// none do.
			[[nodiscard]] std::optional<std::vector<size_t>> meetingAllGranted(SlotMask filled) const {
				size_t slot = 0;
				while (slot < granted.size() &&
					   (fills(filled, slot) || (!fills(covered, slot) && std::ranges::all_of(granted[slot], &Granted::isMetBare)))) {
					++slot;
				}
				if (slot == granted.size()) {
					return std::vector<size_t>{};
				}
				std::vector<SlotMask> tried;
				for (size_t index = 0; index < options.size(); ++index) {
					const Option& option = options[index];
					if (!fills(option.slots, slot) || (option.slots & filled) != 0 || std::ranges::find(tried, option.slots) != tried.end() ||
						!meetsAllGranted(option)) {
						continue;
					}
					tried.push_back(option.slots);
					if (std::optional<std::vector<size_t>> rest = meetingAllGranted(filled | option.slots)) {
						rest->push_back(index);
						return rest;
					}
				}
				return std::nullopt;
			}

			/// Garments that meet everything granted, with those of `worn` that go with them.
			[[nodiscard]] std::vector<size_t> withAllGrantedMet(const std::vector<size_t>& worn) const {
				std::vector<size_t> meeting = meetingAllGranted(fixed).value_or(std::vector<size_t>{});
				for (const size_t option : worn) {
					if ((slotsOf(meeting) & options[option].slots) == 0 && meetsAllGranted(options[option])) {
						meeting.push_back(option);
					}
				}
				return meeting;
			}

			[[nodiscard]] bool meetsAllGranted(const std::vector<size_t>& worn) const {
				const SlotMask slots = slotsOf(worn);
				for (size_t slot = 0; slot < granted.size(); ++slot) {
					if (!fills(slots, slot) && !std::ranges::all_of(granted[slot], &Granted::isMetBare)) {
						return false;
					}
				}
				return std::ranges::all_of(worn, [&](size_t option) { return meetsAllGranted(options[option]); });
			}

			[[nodiscard]] bool meetsAllGranted(const Option& option) const {
				for (size_t slot = 0; slot < granted.size(); ++slot) {
					if (fills(option.slots, slot) && !option.isFixed &&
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
				for (Option& option : options) {
					option.asIsAsked = 0.0;
				}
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
						option.asIsAsked += fills(option.slots, slot) ? ranks.at(metBy(&option)) : 0.0;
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

			/// `worn` after the one change that helps most, over and over, until none does. A change puts a garment on or takes one
			/// off. What it clashes with comes off, and a slot that leaves bare is filled again as well as it can be before the
			/// change is judged: a dress makes way for a shirt only with trousers to go with it.
			[[nodiscard]] std::vector<size_t> improved(std::vector<size_t> worn, bool onlyTheirs) const {
				double score = scoreOf(worn);
				for (bool changed = true; changed;) {
					changed = false;
					std::vector<size_t> best = worn;
					for (size_t option = 0; option < options.size(); ++option) {
						if (options[option].isFixed || (onlyTheirs && options[option].isShared)) {
							continue;
						}
						std::vector<size_t> trial = refilled(changedBy(worn, option), slotsOf(worn), onlyTheirs);
						if ((covered & ~slotsOf(trial)) != 0) {
							continue;
						}
						if (const double trialScore = scoreOf(trial); trialScore > score + kSameScore) {
							score = trialScore;
							best = std::move(trial);
							changed = true;
						}
					}
					worn = std::move(best);
				}
				return worn;
			}

			[[nodiscard]] SlotMask slotsOf(const std::vector<size_t>& worn) const {
				SlotMask slots = 0;
				for (const size_t option : worn) {
					slots |= options[option].slots;
				}
				return slots;
			}

			[[nodiscard]] double scoreOf(const std::vector<size_t>& worn) const {
				double score = 0.0;
				for (const size_t option : worn) {
					score += options[option].worth + options[option].asIsAsked;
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
					score -= costOf(amounts[index], together);
				}
				return score;
			}

			/// Of clothes that come to `together`: too little, or too much.
			[[nodiscard]] float costOf(const Wanted& wanted, float together) const {
				if (wanted.atMost) {
					return std::max(together - wanted.amount, 0.0F) * weights.eachShort;
				}
				const float enough = wanted.amount * (1.0F + weights.margin);
				const float missing = std::max(enough - together, 0.0F);
				return (together < wanted.amount - kSameAmount ? weights.anyShort : 0.0F) + missing * weights.eachShort +
					   std::max(missing - weights.extreme, 0.0F) * (weights.eachExtreme - weights.eachShort) +
					   std::max(together - enough, 0.0F) * weights.eachPast;
			}

			/// `worn` with `option` off if it was on, and on in place of what it clashes with if not.
			[[nodiscard]] std::vector<size_t> changedBy(std::vector<size_t> worn, size_t option) const {
				if (std::erase(worn, option) == 0) {
					std::erase_if(worn, [&](size_t other) { return (options[other].slots & options[option].slots) != 0; });
					worn.push_back(option);
				}
				return worn;
			}

			/// `worn` with those of `slots` it leaves bare filled where that helps.
			[[nodiscard]] std::vector<size_t> refilled(std::vector<size_t> worn, SlotMask slots, bool onlyTheirs) const {
				double score = scoreOf(worn);
				while (const SlotMask bared = slots & ~slotsOf(worn)) {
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
			std::vector<size_t>			 on;		  ///< into options: what they have on, with what they were told to wear in place of what clashes
			SlotMask					 fixed = 0;	  ///< filled by what they were told to wear
			SlotMask					 covered = 0; ///< may not be bared
		};

		/// What `candidate`, which goes on now, goes on for: the first condition that calls for it, or else an amount it helps
		/// with. Not an amount in the slots that count when bare: what went on there is just what they wear.
		PutOnFor reasonFor(const Candidate& candidate, const Asks& asks, const ChooseClothesArgs& args) {
			for (const Ask& ask : asks) {
				if (ask.by.from == AskedFrom::Condition && !ask.staysOn && callsFor(ask, candidate)) {
					return {.definition = {}, .condition = ask.by.condition};
				}
			}
			if (slotsKeptCovered(candidate, args.weights) > 0) {
				return {};
			}
			for (const AmountNow& amount : args.moment.amounts) {
				const ClothingCondition& definition = args.colony.definitions().all[amount.definition];
				if (!definition.staysOn() &&
					(definition.amount->atMost || effectOf(*candidate.garment, candidate.material, definition.amount->effect) > 0.0F)) {
					return {.definition = definition.id, .condition = {}};
				}
			}
			return {};
		}

		/// What they'd change into from what they have on.
		std::vector<Worn> chosenOnce(const ChooseClothesArgs& args, const Asks& asks) {
			std::vector<Worn> wear;
			for (const size_t index : Chooser(args, asks).choose()) {
				const Candidate& candidate = args.candidates[index];
				wear.push_back(
					{.candidate = index, .putOnFor = hasOn(candidate, args) ? candidate.putOnFor : reasonFor(candidate, asks, args)}
				);
			}
			return wear;
		}

		bool isWhatIsOn(const std::vector<Worn>& wear, const ChooseClothesArgs& args) {
			const auto isClothingOn = [&](const Candidate& candidate) { return hasOn(candidate, args) && !candidate.garment->wornIn.empty(); };
			return std::ranges::all_of(wear, [&](const Worn& each) { return isClothingOn(args.candidates[each.candidate]); }) &&
				   std::ranges::count_if(args.candidates, isClothingOn) == std::ssize(wear);
		}

		/// `args.candidates` once they have changed into `wear`.
		std::vector<Candidate> afterChanging(const std::vector<Worn>& wear, const ChooseClothesArgs& args) {
			std::vector<Candidate> changed(args.candidates.begin(), args.candidates.end());
			for (Candidate& candidate : changed) {
				candidate.worn = candidate.worn && !hasOn(candidate, args);
			}
			for (const Worn& each : wear) {
				Candidate& candidate = changed[each.candidate];
				candidate.owner = args.colonist;
				candidate.distance = 0.0F;
				candidate.worn = true;
				candidate.putOnFor = each.putOnFor;
			}
			return changed;
		}

		/// What they'd choose again once it is on. A garment that is on for something that is over costs less once it is off, so
		/// they might change out of it and straight back. The first choice, when it doesn't settle.
		std::vector<Worn> settled(const ChooseClothesArgs& args, const Asks& asks) {
			constexpr int kMostLooks = 4;

			const std::vector<Worn> first = chosenOnce(args, asks);
			if (isWhatIsOn(first, args)) {
				return first;
			}
			std::vector<Worn> wear = first;
			for (int look = 2; look <= kMostLooks; ++look) {
				const std::vector<Candidate> changed = afterChanging(wear, args);

				const ChooseClothesArgs next{
					.colony = args.colony, .colonist = args.colonist, .moment = args.moment, .candidates = changed, .weights = args.weights
				};
				wear = chosenOnce(next, asks);
				if (isWhatIsOn(wear, next)) {
					return wear;
				}
			}
			return first;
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
				} else if (isRuledOut(candidate, args.asks, args.choice)) {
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
			if (worn != nullptr && isTold(*worn, args)) {
				answer.metFor = AskedBy{.from = AskedFrom::Hand};
				return answer;
			}
			for (const Ask& ask : asks) {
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
		ClothesChoice choice{.wear = settled(args, asks), .slots = {}};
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
			case WhyNot::Unseen:
				return none + " they have seen";
			case WhyNot::OutOfReach:
				return none + " they can get to";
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
