#pragma once

// Goods: units of one item on their way from one place to another. A place is a hand, the belt, a pack, a storage
// container or a station's store (ItemStack), or a loose pile (ResourceStack). Taking from a place gives Goods, and
// putting them in one takes the Goods and gives back what didn't fit, so whoever moves them always has the rest to
// settle.
//
// Items come into being only through makeGoods and are used up only through spend. Two things that look like items
// aren't, and pass neither: the hands of someone carrying a crate show its name (liftPackaged, setDownPackage,
// applyInstall), and the dev give verb writes a build site's deliveries straight onto its totals.
//
// Related docs:
// - /docs/technical/physical-stack-inventory.md (Items that are their own thing)

#include <cstdint>
#include <string>

namespace ecs {

	class World;
	struct ItemStack;
	struct ResourceStack;
	struct StructureBlueprint;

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

		/// Up to `quantity` units taken off these.
		Goods split(uint32_t quantity);

		/// Take in `other`, which is the same item (or empty). Another item is refused, logged, and asserted, and both stay
		/// as they were.
		void join(Goods&& other);

		/// Up to `quantity` units leave these for a place that now holds them. The units handed over.
		[[nodiscard]] uint32_t handOver(uint32_t quantity);

	  private:
		// The only ways units get into goods: made new, or lifted out of a place that counts them.
		friend Goods makeGoods(World& world, const std::string& defName, uint32_t quantity);
		friend Goods liftFrom(ItemStack& stack, uint32_t quantity);
		friend Goods liftFromPile(ResourceStack& pile, const std::string& defName, uint32_t quantity);
		friend Goods liftDelivered(StructureBlueprint& blueprint, const std::string& defName, uint32_t quantity);
		friend struct GoodsForTest;

		Goods(std::string defName, uint32_t quantity);

		std::string name;
		uint32_t	units = 0;
	};

	/// The only way items come into being: a craft's output, a harvest, a thing picked up from the placed world, a
	/// kill's yield, a torn-down structure's salvage, a behavior's spawn into the hands, and the dev give verb. Made in `world`.
	Goods makeGoods(World& world, const std::string& defName, uint32_t quantity);

	/// The only way items end by being used, or by having nowhere to go: craft inputs, food, what a
	/// building site takes (it keeps totals), goods no drop callback can land, what the dev give verb made and found no room
	/// for, and drops still queued as the scene exits. Ends all of `goods`; the units spent.
	uint32_t spend(World& world, Goods goods);

} // namespace ecs
