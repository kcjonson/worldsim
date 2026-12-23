#include "Goods.h"

#include <cedar/utils/Log.h>

#include <algorithm>
#include <cassert>
#include <utility>

namespace ecs {

	namespace {
		void logLost(const Goods& lost, const char* how) {
			LOG_ERROR(Engine, "[Goods] %u x %s lost: %s", lost.quantity(), lost.defName().c_str(), how);
		}
	} // namespace

	Goods::Goods(std::string defName, uint32_t quantity)
		: name(std::move(defName)),
		  units(quantity) {}

	Goods::Goods(Goods&& other) noexcept
		: name(std::move(other.name)),
		  units(std::exchange(other.units, 0U)) {}

	Goods& Goods::operator=(Goods&& other) noexcept {
		if (this != &other) {
			if (!empty()) {
				logLost(*this, "overwritten while they still held units");
				assert(false && "goods are overwritten while they still hold units");
			}
			name = std::move(other.name);
			units = std::exchange(other.units, 0U);
		}
		return *this;
	}

	Goods::~Goods() {
		if (!empty()) {
			logLost(*this, "gone out of scope while they still held units");
			assert(false && "goods go out of scope while they still hold units: put them somewhere or spend them");
		}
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
		if (!empty() && name != other.name) {
			LOG_ERROR(
				Engine, "[Goods] %u x %s refused by %u x %s: two items can't be joined", other.units, other.name.c_str(), units, name.c_str()
			);
			assert(false && "goods of two items are joined");
			return;
		}
		name = std::move(other.name);
		units += std::exchange(other.units, 0U);
	}

	uint32_t Goods::handOver(uint32_t quantity) {
		const uint32_t handed = std::min(quantity, units);
		units -= handed;
		return handed;
	}

	Goods makeGoods(World& /*world*/, const std::string& defName, uint32_t quantity) {
		return Goods{defName, quantity};
	}

	uint32_t spend(World& /*world*/, Goods goods) {
		return goods.handOver(goods.quantity());
	}

} // namespace ecs
