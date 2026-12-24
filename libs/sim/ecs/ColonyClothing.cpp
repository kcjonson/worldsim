#include "ColonyClothing.h"

#include "ClothesChange.h"
#include "Ownership.h"
#include "UniqueItems.h"
#include "World.h"
#include "components/ChosenClothes.h"
#include "components/ClothesChange.h"
#include "components/Colonist.h"
#include "components/LaidByPack.h"
#include "components/Location.h"
#include "components/UniqueItem.h"

#include <assets/AssetRegistry.h>
#include <assets/figure/FigureGarments.h>

#include <world/coordinates/WorldPoint.h>

#include <algorithm>
#include <array>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <optional>
#include <string_view>
#include <utility>
#include <vector>

namespace ecs {

	namespace {
		struct Clothing {
			outfits::ColonyOutfits outfits;
			GarmentMoves		   moves;
		};

		/// On the one entity that holds them. By pointer, so they stay where they are whatever else the world holds.
		struct ClothingOfColony {
			std::unique_ptr<Clothing> clothing;
		};

		/// On a colonist who has chosen.
		struct LastSlotAnswers {
			outfits::BySlot<outfits::SlotAnswer>		 slots;
			uint64_t									 revision = 0; ///< ColonyOutfits::revisionOf them, as they chose
			mutable outfits::BySlot<outfits::SlotAnswer> asRead;	   ///< with the reasons as they are now
		};

		Clothing* find(const World& world) {
			Clothing* found = nullptr;
			world.visitEach<ClothingOfColony>([&](EntityID, const ClothingOfColony& each) {
				found = each.clothing.get();
				return false;
			});
			return found;
		}

		/// Whether the ticks `asked`, a setting of `colonist`'s, has for `slot` are some `holds` is true of.
		template <typename Holds>
		bool hasTicks(
			const outfits::ColonyOutfits& colony, EntityID colonist, const outfits::AskedBy& asked, assets::ClothingSlot slot, Holds&& holds
		) {
			const outfits::ColonistClothing& theirs = colony.clothingOf(colonist);
			const auto						 index = static_cast<std::size_t>(slot);
			const auto						 hasOutfit = [&](outfits::OutfitId id) {
				  const outfits::Outfit* outfit = colony.outfit(id);
				  return outfit != nullptr && holds(outfit->slots[index]);
			};
			switch (asked.from) {
				case outfits::AskedFrom::Hand:
					return theirs.slots[index].has_value() && holds(*theirs.slots[index]);
				case outfits::AskedFrom::Assigned:
					return theirs.assigned.has_value() && hasOutfit(*theirs.assigned);
				case outfits::AskedFrom::Condition:
					return std::ranges::any_of(colony.conditionsOf(colonist), [&](const outfits::ColonistCondition& each) {
						return each.condition->id == asked.condition && std::ranges::any_of(each.outfits, hasOutfit);
					});
			}
			return false;
		}

		/// What there is of a garment asked for in one slot.
		struct Findings {
			bool	 couldHaveHad = false; ///< one they could have had as they last chose, and still can
			bool	 canHave = false;	   ///< one that has turned up since
			bool	 tooFar = false;
			bool	 unseen = false;
			bool	 outOfReach = false;
			EntityID nearestOwner = kInvalidEntity;
			double	 ownersMeters = std::numeric_limits<double>::max();
		};

		/// `last` as it is now, by what there is; none while there is one they could have and haven't looked at.
		std::optional<outfits::NotWorn> whyNow(const outfits::NotWorn& last, const Findings& findings) {
			using outfits::WhyNot;
			const bool byChoice = last.why == WhyNot::RuledOut || last.why == WhyNot::RatherAnother || last.why == WhyNot::RatherWithout;
			outfits::NotWorn now{.askedBy = last.askedBy};
			if (findings.canHave || findings.couldHaveHad) {
				return byChoice && findings.couldHaveHad ? std::optional(last) : std::nullopt;
			}
			const int kinds = (findings.tooFar ? 1 : 0) + (findings.unseen ? 1 : 0) + (findings.outOfReach ? 1 : 0);
			if (kinds > 1 || findings.outOfReach) {
				now.why = WhyNot::OutOfReach;
			} else if (kinds == 1) {
				now.why = findings.tooFar ? WhyNot::TooFar : WhyNot::Unseen;
			} else if (findings.nearestOwner != kInvalidEntity) {
				now.why = WhyNot::SomebodyElses;
				now.owner = findings.nearestOwner;
			}
			return now;
		}

		void readReasons(
			const World& world, const outfits::ColonyOutfits& colony, EntityID colonist, const ChosenClothes& chosen,
			outfits::BySlot<outfits::SlotAnswer>& slots
		) {
			// Where a bare slot would do as well, what there is changes nothing.
			std::vector<std::size_t> asked;
			for (std::size_t slot = 0; slot < slots.size(); ++slot) {
				const std::optional<outfits::NotWorn>& notWorn = slots[slot].notWorn;
				if (notWorn.has_value() &&
					!hasTicks(colony, colonist, notWorn->askedBy, static_cast<assets::ClothingSlot>(slot), [](const outfits::TypeTicks& ticks) { return ticks.nothing(); })) {
					asked.push_back(slot);
				}
			}
			const auto* here = world.getComponent<Location>(colonist);
			if (asked.empty() || here == nullptr) {
				return;
			}
			const assets::AssetRegistry&					 registry = assets::AssetRegistry::Get();
			const std::vector<std::pair<EntityID, EntityID>> spokenFor = garmentsSpokenFor(world, colonist);
			const ChosenClothes::Lacking&					 lacking = chosen.lacking;
			outfits::BySlot<Findings>						 found;
			const auto isIn = [](const std::vector<EntityID>& items, EntityID item) { return std::ranges::find(items, item) != items.end(); };
			forEachPlacedStack(world, [&](const PlacedStack& stack) {
				const auto*				  thing = stack.uniqueItem != kInvalidEntity ? world.getComponent<UniqueItem>(stack.uniqueItem) : nullptr;
				const auto*				  definition = thing != nullptr ? registry.getDefinition(thing->defName) : nullptr;
				const assets::GarmentDef* garment = definition != nullptr ? definition->garment.get() : nullptr;
				if (garment == nullptr) {
					return;
				}
				for (const std::size_t index : asked) {
					const auto slot = static_cast<assets::ClothingSlot>(index);
					if (std::ranges::find(garment->wornIn, slot) == garment->wornIn.end() ||
						!isTickedBy(colony, colonist, slots[index].notWorn->askedBy, slot, *garment, definition->defName)) {
						continue;
					}
					Findings&	   findings = found[index];
					const auto*	   pack = world.getComponent<LaidByPack>(stack.holder);
					const bool	   onThem = stack.holder == colonist || (pack != nullptr && pack->colonist == colonist);
					const auto*	   at = world.getComponent<Location>(stack.holder);
					const double   meters = onThem ? 0.0 : at != nullptr ? world::distanceMeters(here->point, at->point) : std::numeric_limits<double>::max();
					const EntityID whose = whoseToWear(world, spokenFor, stack.uniqueItem, stack.holder);
					if (whose != kInvalidEntity && whose != colonist) {
						if (findings.nearestOwner == kInvalidEntity || meters < findings.ownersMeters) {
							findings.nearestOwner = whose;
							findings.ownersMeters = meters;
						}
					} else if (!onThem && !knowsPlaceOf(world, colonist, stack.uniqueItem, stack.holder)) {
						findings.unseen = true;
					} else if (isIn(chosen.gaveUp, stack.uniqueItem) || isIn(lacking.outOfReach, stack.uniqueItem) ||
							   !mayTake(world, colonist, stack.holder)) {
						findings.outOfReach = true;
					} else if (meters > static_cast<double>(lacking.farthest)) {
						findings.tooFar = true;
					} else {
						const ChosenClothes::Lacking::Kind kind{registry.getDefNameId(definition->defName), thing->material};
						const bool isOld = std::ranges::find(lacking.offered, kind) != lacking.offered.end();
						(isOld ? findings.couldHaveHad : findings.canHave) = true;
					}
				}
			});
			for (const std::size_t index : asked) {
				slots[index].notWorn = whyNow(*slots[index].notWorn, found[index]);
			}
		}
	} // namespace

	void setUpColonyOutfits(World& world, const outfits::ClothingConditions& definitions) {
		assert(colonyOutfits(world) == nullptr && "a world has one colony's outfits");
		world.addComponent<ClothingOfColony>(world.createEntity(), ClothingOfColony{std::make_unique<Clothing>(outfits::ColonyOutfits(definitions), GarmentMoves())});
		find(world)->moves.keep();
		world.addDestroyObserver([&world](EntityID gone) {
			if (world.hasComponent<Colonist>(gone)) {
				forgetClothing(world, gone);
			} else if (world.hasComponent<UniqueItem>(gone)) {
				if (outfits::ColonyOutfits* colony = colonyOutfits(world)) {
					colony->garmentIsGone(gone);
				}
			}
		});
	}

	outfits::ColonyOutfits* colonyOutfits(World& world) {
		Clothing* clothing = find(world);
		return clothing != nullptr ? &clothing->outfits : nullptr;
	}

	const outfits::ColonyOutfits* colonyOutfits(const World& world) {
		const Clothing* clothing = find(world);
		return clothing != nullptr ? &clothing->outfits : nullptr;
	}

	const outfits::BySlot<outfits::SlotAnswer>* slotAnswersOf(const World& world, EntityID colonist) {
		const outfits::ColonyOutfits* colony = colonyOutfits(world);
		const auto*					  last = world.getComponent<LastSlotAnswers>(colonist);
		if (colony == nullptr || last == nullptr || last->revision != colony->revisionOf(colonist)) {
			return nullptr;
		}
		last->asRead = last->slots;
		if (const auto* chosen = world.getComponent<ChosenClothes>(colonist); chosen != nullptr && chosen->lacking.farthest > 0.0F) {
			readReasons(world, *colony, colonist, *chosen, last->asRead);
		}
		return &last->asRead;
	}

	void keepSlotAnswers(World& world, EntityID colonist, outfits::BySlot<outfits::SlotAnswer> answers) {
		if (const outfits::ColonyOutfits* colony = colonyOutfits(world)) {
			world.addComponent<LastSlotAnswers>(colonist, LastSlotAnswers{.slots = std::move(answers), .revision = colony->revisionOf(colonist), .asRead = {}});
		}
	}

	void forgetClothing(World& world, EntityID colonist) {
		if (outfits::ColonyOutfits* colony = colonyOutfits(world)) {
			colony->forget(colonist);
		}
		if (world.hasComponent<LastSlotAnswers>(colonist)) {
			world.removeComponent<LastSlotAnswers>(colonist);
		}
		if (world.hasComponent<ChosenClothes>(colonist)) {
			world.removeComponent<ChosenClothes>(colonist);
		}
	}

	void garmentMoved(World& world, EntityID item) {
		const auto* thing = world.getComponent<UniqueItem>(item);
		const auto* definition = thing != nullptr ? assets::AssetRegistry::Get().getDefinition(thing->defName) : nullptr;
		if (definition == nullptr || definition->garment == nullptr || definition->garment->wornIn.empty()) {
			return;
		}
		if (Clothing* clothing = find(world)) {
			clothing->moves.record(item);
		}
	}

	const GarmentMoves* garmentMoves(const World& world) {
		const Clothing* clothing = find(world);
		return clothing != nullptr ? &clothing->moves : nullptr;
	}

	bool isTickedBy(
		const outfits::ColonyOutfits& colony, EntityID colonist, const outfits::AskedBy& asked, assets::ClothingSlot slot,
		const assets::GarmentDef& garment, std::string_view defName
	) {
		return hasTicks(colony, colonist, asked, slot, [&](const outfits::TypeTicks& ticks) { return ticks.includes(garment.type, defName); });
	}

	std::vector<std::pair<EntityID, EntityID>> garmentsSpokenFor(const World& world, EntityID colonist) {
		std::vector<std::pair<EntityID, EntityID>> spokenFor;
		world.visitEach<ClothesChange>([&](EntityID other, const ClothesChange& change) {
			for (const ClothesStep& step : change.steps) {
				if (other != colonist && step.kind == ClothesStep::Kind::PutOn) {
					spokenFor.emplace_back(step.item, other);
				}
			}
			return true;
		});
		return spokenFor;
	}

	EntityID whoseToWear(
		const World& world, const std::vector<std::pair<EntityID, EntityID>>& spokenFor, EntityID item, EntityID holder
	) {
		const outfits::ColonyOutfits* colony = colonyOutfits(world);
		if (const EntityID told = colony != nullptr ? colony->toldToWear(item) : kInvalidEntity; told != kInvalidEntity) {
			return told;
		}
		if (const EntityID owner = ownerOf(world, item); owner != kInvalidEntity) {
			return owner;
		}
		if (world.hasComponent<Colonist>(holder)) {
			return holder;
		}
		const auto other = std::ranges::find(spokenFor, item, &std::pair<EntityID, EntityID>::first);
		return other != spokenFor.end() ? other->second : kInvalidEntity;
	}

} // namespace ecs
