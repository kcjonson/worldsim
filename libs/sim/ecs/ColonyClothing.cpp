#include "ColonyClothing.h"

#include "World.h"
#include "components/ChosenClothes.h"
#include "components/Colonist.h"
#include "components/UniqueItem.h"

#include <cassert>
#include <memory>
#include <utility>

namespace ecs {

	namespace {
		/// On the one entity that holds them. By pointer, so they stay where they are whatever else the world holds.
		struct ClothingOfColony {
			std::unique_ptr<outfits::ColonyOutfits> outfits;
		};

		/// On a colonist who has chosen.
		struct LastSlotAnswers {
			outfits::BySlot<outfits::SlotAnswer> slots;
			uint64_t							 revision = 0; ///< ColonyOutfits::revisionOf them, as they chose
		};

		outfits::ColonyOutfits* find(const World& world) {
			outfits::ColonyOutfits* found = nullptr;
			world.visitEach<ClothingOfColony>([&](EntityID, const ClothingOfColony& clothing) {
				found = clothing.outfits.get();
				return false;
			});
			return found;
		}
	} // namespace

	void setUpColonyOutfits(World& world, const outfits::ClothingConditions& definitions) {
		assert(colonyOutfits(world) == nullptr && "a world has one colony's outfits");
		world.addComponent<ClothingOfColony>(world.createEntity(), ClothingOfColony{std::make_unique<outfits::ColonyOutfits>(definitions)});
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
		return find(world);
	}

	const outfits::ColonyOutfits* colonyOutfits(const World& world) {
		return find(world);
	}

	const outfits::BySlot<outfits::SlotAnswer>* slotAnswersOf(const World& world, EntityID colonist) {
		const outfits::ColonyOutfits* colony = colonyOutfits(world);
		const auto*					  last = world.getComponent<LastSlotAnswers>(colonist);
		return colony != nullptr && last != nullptr && last->revision == colony->revisionOf(colonist) ? &last->slots : nullptr;
	}

	void keepSlotAnswers(World& world, EntityID colonist, outfits::BySlot<outfits::SlotAnswer> answers) {
		if (const outfits::ColonyOutfits* colony = colonyOutfits(world)) {
			world.addComponent<LastSlotAnswers>(colonist, LastSlotAnswers{std::move(answers), colony->revisionOf(colonist)});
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

} // namespace ecs
