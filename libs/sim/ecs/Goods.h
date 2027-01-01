#pragma once

// Goods: units of one item on their way from one place to another. A place is a hand, the belt, the body that wears it,
// a pack, a storage container or a station's store (ItemStack), or a loose pile (ResourceStack). Taking from a place
// gives Goods, and putting them in one takes the Goods and gives back what didn't fit, so whoever moves them always has
// the rest to settle.
//
// Items come into being only through makeGoods and are used up only through spend. Two things that look like items
// aren't, and pass neither: the hands of someone carrying a crate show its name (liftPackaged, setDownPackage,
// applyInstall), and the dev give verb writes a build site's deliveries straight onto its totals.
//
// Related docs:
// - /docs/technical/physical-stack-inventory.md (Items that are their own thing)

#include "EntityID.h"

#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace ecs {

	class World;
	struct ItemStack;
	struct ResourceStack;
	struct StructureBlueprint;

	/// What a place takes from goods in one go: counted units, or one unique item.
	struct HandedOver {
		uint32_t quantity = 0;
		EntityID uniqueItem = kInvalidEntity;
	};

	class [[nodiscard]] Goods {
	  public:
		Goods() = default;
		Goods(const Goods&) = delete;
		Goods& operator=(const Goods&) = delete;
		Goods(Goods&& other) noexcept;
		/// These must be empty: units still here are lost, which is logged and asserted.
		Goods& operator=(Goods&& other) noexcept;
		/// These must be empty: goods end in a place or in spend, never by going out of scope. Units still here are lost,
		/// which is logged and asserted.
		~Goods();

		[[nodiscard]] const std::string& defName() const { return name; }
		[[nodiscard]] uint32_t			 quantity() const { return units; }
		[[nodiscard]] bool				 empty() const { return units == 0; }

		/// One id a unit when the item is unique, none when it is counted.
		[[nodiscard]] std::span<const EntityID> uniqueItems() const { return items; }

		/// The storage container whose minimum they were cut or fetched for (ResourceStack::boundFor), if any.
		EntityID boundFor = kInvalidEntity;

		/// They come of what the player marked, had crafted, or had taken apart, and aren't stored or used yet, so hauling
		/// fetches them from as far as any work goes. Goods any of which are count as such.
		bool askedFor = false;

		/// Up to `quantity` units taken off these.
		Goods split(uint32_t quantity);

		/// Take in `other`, which is the same item (or empty). Another item is refused, logged, and asserted, and both stay
		/// as they were. Bound goods bind the whole to their container.
		void join(Goods&& other);

		/// Up to `quantity` units leave these for a place that now holds them, a unique item one at a time.
		[[nodiscard]] HandedOver handOver(uint32_t quantity);

	  private:
		// The only ways units get into goods: made new, or lifted out of a place that counts them.
		friend Goods makeGoods(World& world, const std::string& defName, uint32_t quantity, const std::string& material);
		friend Goods liftFrom(ItemStack& stack, uint32_t quantity);
		friend Goods liftFromPile(ResourceStack& pile, const std::string& defName, uint32_t quantity);
		friend Goods liftDelivered(StructureBlueprint& blueprint, const std::string& defName, uint32_t quantity);
		friend struct GoodsForTest;

		Goods(std::string defName, uint32_t quantity, std::vector<EntityID> uniqueItems = {});

		std::string			  name;
		uint32_t			  units = 0;
		std::vector<EntityID> items; ///< as many as the units, or none
	};

	/// The only way items come into being: a craft's output, a harvest, a thing picked up from the placed world, a
	/// kill's yield, a torn-down structure's salvage, a new colonist's clothes, a behavior's spawn into the hands, and the dev give verb. A unique item
	/// gets an entity for each unit, made of `material`; a counted one has no material of its own.
	Goods makeGoods(World& world, const std::string& defName, uint32_t quantity, const std::string& material = {});

	/// The only way items end by being used, or by having nowhere to go: craft inputs, food, what a
	/// building site takes (it keeps totals), goods no drop callback can land, and drops still queued
	/// as the scene exits. Ends all of `goods`, unique items with their data; the units spent.
	uint32_t spend(World& world, Goods goods);

} // namespace ecs
