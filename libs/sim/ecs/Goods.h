#pragma once

// Goods: units of one item on their way from one place to another. A place is a hand, the belt, a pack, a storage
// container or a station's store (ItemStack), or a loose pile (ResourceStack). Taking from a place gives Goods, and
// putting them in one takes the Goods and gives back what didn't fit, so whoever moves them always has the rest to
// settle.
//
// Items come into being only through makeGoods and are used up only through spend.
//
// Related docs:
// - /docs/technical/physical-stack-inventory.md (Items that are their own thing)

#include <cstdint>
#include <string>

namespace ecs {

	class World;

	class [[nodiscard]] Goods {
	  public:
		Goods() = default;
		Goods(const Goods&) = delete;
		Goods& operator=(const Goods&) = delete;
		Goods(Goods&& other) noexcept;
		/// Asserts these are empty: units still here would be lost.
		Goods& operator=(Goods&& other) noexcept;
		/// Asserts these are empty: goods end in a place or in spend, never by going out of scope.
		~Goods();

		/// Units a place has just given up. Only for code that takes them out of that place in the same breath
		/// (Inventory, liftFromPile, a site giving back what was delivered); an item new to the world is makeGoods's.
		static Goods lifted(std::string defName, uint32_t quantity);

		[[nodiscard]] const std::string& defName() const { return name; }
		[[nodiscard]] uint32_t			 quantity() const { return units; }
		[[nodiscard]] bool				 empty() const { return units == 0; }

		/// Up to `quantity` units taken off these.
		Goods split(uint32_t quantity);

		/// Take in `other`, which is the same item (or empty).
		void join(Goods&& other);

		/// Up to `quantity` units leave these for a place that now holds them. The units handed over.
		uint32_t handOver(uint32_t quantity);

	  private:
		Goods(std::string defName, uint32_t quantity);

		std::string name;
		uint32_t	units = 0;
	};

	/// The only way items come into being: a craft's output, a harvest, a thing picked up from the placed world, a
	/// kill's yield, a torn-down structure's salvage, a behavior's spawn into the hands, and the dev give verb. Made in `world`.
	Goods makeGoods(World& world, const std::string& defName, uint32_t quantity);

	/// The only way items end by being used, or by having nowhere to go: craft inputs, food, and goods no drop callback
	/// can land. Ends all of `goods`; the units spent.
	uint32_t spend(World& world, Goods goods);

} // namespace ecs
