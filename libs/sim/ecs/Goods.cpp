#include "Goods.h"

#include <algorithm>
#include <cassert>
#include <utility>

namespace ecs {

	Goods::Goods(std::string defName, uint32_t quantity)
		: name(std::move(defName)),
		  units(quantity) {}

	Goods::Goods(Goods&& other) noexcept
		: name(std::move(other.name)),
		  units(std::exchange(other.units, 0U)) {}

	Goods& Goods::operator=(Goods&& other) noexcept {
		if (this != &other) {
			assert(empty() && "goods are overwritten while they still hold units");
			name = std::move(other.name);
			units = std::exchange(other.units, 0U);
		}
		return *this;
	}

	Goods::~Goods() {
		assert(empty() && "goods are dropped from the code while they still hold units: put them somewhere or spend them");
	}

	Goods Goods::lifted(std::string defName, uint32_t quantity) {
		return Goods{std::move(defName), quantity};
	}

	Goods Goods::split(uint32_t quantity) {
		const uint32_t taken = std::min(quantity, units);
		units -= taken;
		return Goods{name, taken};
	}

	void Goods::join(Goods&& other) {
		if (other.empty()) {
			return;
		}
		assert((empty() || name == other.name) && "goods of two items are joined");
		name = std::move(other.name);
		units += std::exchange(other.units, 0U);
	}

	uint32_t Goods::handOver(uint32_t quantity) {
		const uint32_t handed = std::min(quantity, units);
		units -= handed;
		return handed;
	}

	Goods makeGoods(World& /*world*/, const std::string& defName, uint32_t quantity) {
		return Goods::lifted(defName, quantity);
	}

	uint32_t spend(World& /*world*/, Goods goods) {
		return goods.handOver(goods.quantity());
	}

} // namespace ecs
