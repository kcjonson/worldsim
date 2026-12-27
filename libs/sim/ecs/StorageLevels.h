#pragma once

// How much a storage container has room for, is short of, and can spare of an item: the one place that weighs the item's
// own minimum and maximum against its category's, which are totals over everything under the category (storage-system.md,
// Container configuration). What is on its way in or out is counted before the two are combined, since goods of one item
// use up what is left of the category for every other.

#include "ClaimIndex.h"
#include "EntityID.h"
#include "Ownership.h"

#include <assets/AssetDefinition.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <limits>
#include <optional>
#include <string>
#include <vector>

namespace assets {
	class AssetRegistry;
}

namespace ecs {

	class World;
	struct Inventory;
	struct StorageConfiguration;
	struct Task;

	/// Units on their way into a storage container, or out of it.
	struct Moving {
		uint32_t ofItem = 0;
		uint32_t ofCategory = 0; ///< everything under the item's category, `ofItem` included
	};

	/// What a storage container holds of each category that has a minimum or a maximum. One with none is never counted, so a
	/// storage container as it starts out costs no walk of its stacks.
	class CategoryTotals {
	  public:
		CategoryTotals(const StorageConfiguration& config, const Inventory& inventory, const assets::AssetRegistry& registry);

		[[nodiscard]] uint32_t of(assets::ItemCategory category) const { return units[static_cast<std::size_t>(category)]; }
		/// Whether any category has a number to count toward.
		[[nodiscard]] bool counted() const { return isCounted; }

	  private:
		std::array<uint32_t, static_cast<std::size_t>(assets::ItemCategory::Count)> units{};
		bool																		 isCounted = false;
	};

	/// One item in one storage container: what is there, and the numbers the item and its category have. Everybody's units
	/// count, whoever owns them.
	struct StorageLevel {
		static constexpr uint32_t kNoLimit = std::numeric_limits<uint32_t>::max();

		bool				 takes = false; ///< a rule takes the item
		assets::ItemCategory category = assets::ItemCategory::None;
		uint32_t			 addable = 0; ///< what its slots and stacks have room for
		uint32_t			 held = 0;
		uint32_t			 minimum = 0;
		uint32_t			 maximum = kNoLimit;
		uint32_t			 categoryHeld = 0; ///< counted only while the category has a minimum or a maximum
		uint32_t			 categoryMinimum = 0;
		uint32_t			 categoryMaximum = kNoLimit;

		/// Whether the category has a number, so that what moves of its other items matters to this one.
		[[nodiscard]] bool countsCategory() const { return categoryMinimum > 0 || categoryMaximum != kNoLimit; }

		/// What it still takes once `arriving` is there: no more than fits, nor past either maximum.
		[[nodiscard]] uint32_t room(Moving arriving = {}) const { return takes ? std::min(less(addable, arriving.ofItem), underMaximums(arriving)) : 0U; }

		/// What the item lacks of its own minimum, and the category of its.
		[[nodiscard]] uint32_t itemShort(Moving arriving = {}) const { return takes ? less(minimum, sum(held, arriving.ofItem)) : 0U; }
		[[nodiscard]] uint32_t categoryShort(Moving arriving = {}) const {
			return takes ? less(categoryMinimum, sum(categoryHeld, arriving.ofCategory)) : 0U;
		}

		/// How much of the item would go toward a minimum, its own or its category's, whether or not it fits. None once either
		/// maximum is reached, for nothing more may be brought.
		[[nodiscard]] uint32_t shortage(Moving arriving = {}) const {
			return std::min(std::max(itemShort(arriving), categoryShort(arriving)), underMaximums(arriving));
		}
		/// The same toward the item's own minimum alone.
		[[nodiscard]] uint32_t ownShortage(Moving arriving = {}) const { return std::min(itemShort(arriving), underMaximums(arriving)); }

		/// The share of a minimum still missing, 0 to 1: the item's own or its category's, whichever lacks more of it.
		[[nodiscard]] float missingShare(Moving arriving = {}) const {
			const auto share = [](uint32_t lacking, uint32_t kept) { return kept > 0 ? static_cast<float>(lacking) / static_cast<float>(kept) : 0.0F; };
			return std::max(share(itemShort(arriving), minimum), share(categoryShort(arriving), categoryMinimum));
		}

		/// What may go to another storage container once `leaving` has gone: what stands above both minimums. No minimum holds an
		/// item it doesn't take, so all of that may go.
		[[nodiscard]] uint32_t spare(Moving leaving = {}) const {
			const uint32_t own = less(held, sum(minimum, leaving.ofItem));
			return takes && categoryMinimum > 0 ? std::min(own, less(categoryHeld, sum(categoryMinimum, leaving.ofCategory))) : own;
		}

		/// The same storage container with `units` more of the item in it.
		[[nodiscard]] StorageLevel with(uint32_t units) const {
			StorageLevel filled = *this;
			filled.held = sum(held, units);
			filled.categoryHeld = sum(categoryHeld, units);
			filled.addable = less(addable, units);
			return filled;
		}

	  private:
		[[nodiscard]] static constexpr uint32_t less(uint32_t amount, uint32_t taken) { return amount > taken ? amount - taken : 0U; }
		[[nodiscard]] static constexpr uint32_t sum(uint32_t first, uint32_t second) { return first > kNoLimit - second ? kNoLimit : first + second; }
		[[nodiscard]] uint32_t					underMaximums(Moving arriving) const {
			 const uint32_t own = maximum != kNoLimit ? less(maximum, sum(held, arriving.ofItem)) : kNoLimit;
			 return categoryMaximum != kNoLimit ? std::min(own, less(categoryMaximum, sum(categoryHeld, arriving.ofCategory))) : own;
		}
	};

	/// The level of the item `defName`, of `category`, with the storage container's own `totals`.
	[[nodiscard]] StorageLevel storageLevel(
		const StorageConfiguration& config, const Inventory& inventory, const std::string& defName, assets::ItemCategory category,
		const CategoryTotals& totals
	);

	/// The level of `item` in `container`; one that takes and holds nothing for anything but a storage container. `totals`,
	/// for a caller asking about many of its items, are counted when empty and read after.
	[[nodiscard]] StorageLevel storageLevelOf(
		const World& world, const assets::AssetRegistry& registry, EntityID container, uint32_t item, std::optional<CategoryTotals>* totals = nullptr
	);

	/// The level of each category that `container` takes anything of and keeps a minimum of, with nothing of any one item in
	/// it: what is there, and what the category is short of. `totals` is as for storageLevelOf.
	[[nodiscard]] std::vector<StorageLevel> categoriesKept(
		const World& world, const assets::AssetRegistry& registry, EntityID container, std::optional<CategoryTotals>* totals = nullptr
	);

	/// What every task `self` leaves out is bringing to the storage root `rootGoalId`, cuts not yet landed included. `his`, the
	/// task of a colonist deciding whether to fetch or cut more of `item`, adds the goods of the category's other items he
	/// already carries there, which `self` hides; none for goods he would only carry in.
	[[nodiscard]] Moving arrivingAt(
		const ClaimIndex& claims, const assets::AssetRegistry& registry, const StorageLevel& level, uint64_t rootGoalId, uint32_t item,
		ClaimExclusion self, const Task* his = nullptr
	);

	/// The things in `container` others are on their way for by their ids.
	[[nodiscard]] Moving claimedByIdIn(
		const World& world, const assets::AssetRegistry& registry, const StorageLevel& level, EntityID container, uint32_t item,
		const ItemsClaimed& claimed
	);

	/// What every task `self` leaves out will take from `container`.
	struct LeavingStorage {
		Moving	 units;
		uint32_t byName = 0; ///< of `units.ofItem`, those claimed by the count
		/// The highest-ranked of those taking anything a count of the item by name misses: one of it by its id, or, while the
		/// category has a minimum, any of the category's other items.
		std::optional<ClaimHolder> holderOfOthers;
	};
	[[nodiscard]] LeavingStorage leavingFrom(
		const World& world, const assets::AssetRegistry& registry, const ClaimIndex& claims, const StorageLevel& level, EntityID container,
		uint32_t item, ClaimExclusion self
	);

	/// Of `free` shared units of `item` in `container`, which a count of it by name has left for a taker that leaves the
	/// minimums, how many must stay for them once all that every task `self` leaves out is on its way for has gone: somebody's
	/// own of the item, taken by its id, and the category's other items. `taken` is what others take of it by name. With them
	/// comes the highest-ranked of those taking the rest. What a query offers and what the runner then takes both ask this.
	/// `totals` are counted only when somebody takes something.
	struct HeldBack {
		uint32_t				   units = 0;
		std::optional<ClaimHolder> holder;
	};
	[[nodiscard]] HeldBack heldBackByOthers(
		const World& world, const assets::AssetRegistry& registry, const ClaimIndex& claims, EntityID container, uint32_t item, uint32_t free,
		uint32_t taken, ClaimExclusion self, std::optional<CategoryTotals>* totals = nullptr
	);

} // namespace ecs
