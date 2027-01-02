#include "Goods.h"

#include "World.h"
#include "components/UniqueItem.h"

#include <assets/AssetRegistry.h>
#include <cedar/utils/Log.h>

#include <algorithm>
#include <cassert>
#include <cstddef>
#include <iterator>
#include <utility>

namespace ecs {

	namespace {
		bool isUnique(const std::string& defName) {
			const auto* definition = assets::AssetRegistry::Get().getDefinition(defName);
			return definition != nullptr && definition->isUniqueItem();
		}

		/// "2 x AxePrimitive (items 41 42)"
		std::string described(const Goods& goods) {
			std::string text = std::to_string(goods.quantity()) + " x " + goods.defName();
			if (!goods.uniqueItems().empty()) {
				text += " (items";
				for (const EntityID item : goods.uniqueItems()) {
					text += " " + std::to_string(static_cast<unsigned long long>(item));
				}
				text += ")";
			}
			return text;
		}
	} // namespace

	Goods::Goods(std::string defName, uint32_t quantity, std::vector<EntityID> uniqueItems)
		: name(std::move(defName)),
		  units(quantity),
		  items(std::move(uniqueItems)) {
		assert(items.size() == (isUnique(name) ? units : 0U) && "a unique item is taken without its id, or a counted one with an id");
	}

	Goods::Goods(Goods&& other) noexcept
		: boundFor(other.boundFor),
		  askedFor(other.askedFor),
		  name(std::move(other.name)),
		  units(std::exchange(other.units, 0U)),
		  items(std::exchange(other.items, {})) {}

	Goods& Goods::operator=(Goods&& other) noexcept {
		if (this != &other) {
			if (!empty()) {
				LOG_ERROR(Engine, "[Goods] %s lost: overwritten while they still held units", described(*this).c_str());
				assert(false && "goods are overwritten while they still hold units");
			}
			name = std::move(other.name);
			units = std::exchange(other.units, 0U);
			items = std::exchange(other.items, {});
			boundFor = other.boundFor;
			askedFor = other.askedFor;
		}
		return *this;
	}

	Goods::~Goods() {
		if (!empty()) {
			LOG_ERROR(Engine, "[Goods] %s lost: gone out of scope while they still held units", described(*this).c_str());
			assert(false && "goods go out of scope while they still hold units: put them somewhere or spend them");
		}
	}

	Goods Goods::split(uint32_t quantity) {
		const uint32_t taken = std::min(quantity, units);
		units -= taken;
		const auto			  end = items.begin() + std::min<std::ptrdiff_t>(taken, std::ssize(items));
		std::vector<EntityID> ids(items.begin(), end);
		items.erase(items.begin(), end);
		Goods apart{name, taken, std::move(ids)};
		apart.boundFor = boundFor;
		apart.askedFor = askedFor;
		return apart;
	}

	void Goods::join(Goods&& other) {
		if (other.empty()) {
			return;
		}
		if (!empty() && name != other.name) {
			LOG_ERROR(Engine, "[Goods] %s refused by %s: two items can't be joined", described(other).c_str(), described(*this).c_str());
			assert(false && "goods of two items are joined");
			return;
		}
		name = std::move(other.name);
		units += std::exchange(other.units, 0U);
		boundFor = other.boundFor != kInvalidEntity ? other.boundFor : boundFor;
		askedFor = askedFor || other.askedFor;
		items.insert(items.end(), other.items.begin(), other.items.end());
		other.items.clear();
	}

	HandedOver Goods::handOver(uint32_t quantity) {
		HandedOver handed{.quantity = std::min(quantity, units)};
		if (handed.quantity > 0 && !items.empty()) {
			handed = {.quantity = 1, .uniqueItem = items.front()};
			items.erase(items.begin());
		}
		units -= handed.quantity;
		return handed;
	}

	Goods makeGoods(World& world, const std::string& defName, uint32_t quantity, const std::string& material) {
		std::vector<EntityID> made;
		if (isUnique(defName)) {
			made.reserve(quantity);
			for (uint32_t unit = 0; unit < quantity; ++unit) {
				made.push_back(world.createEntity());
				world.addComponent<UniqueItem>(made.back(), UniqueItem{.defName = defName, .material = material});
			}
		}
		return Goods{defName, quantity, std::move(made)};
	}

	uint32_t spend(World& world, Goods goods) {
		uint32_t spent = 0;
		while (!goods.empty()) {
			const HandedOver ended = goods.handOver(goods.quantity());
			spent += ended.quantity;
			if (ended.uniqueItem != kInvalidEntity) {
				world.destroyEntity(ended.uniqueItem);
			}
		}
		return spent;
	}

} // namespace ecs
