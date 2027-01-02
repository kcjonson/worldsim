#include "scenes/game/dev/ItemsStateJson.h"

#include "scenes/game/dev/DevCoordinate.h"
#include "scenes/game/dev/DevJson.h"

#include <assets/AssetRegistry.h>
#include <assets/PartsAsset.h>
#include <assets/figure/FigureLook.h>
#include <ecs/UniqueItems.h>
#include <ecs/World.h>
#include <ecs/components/Appearance.h>
#include <ecs/components/ClothesChange.h>
#include <ecs/components/Inventory.h>
#include <ecs/components/Location.h>
#include <ecs/components/StorageConfiguration.h>
#include <ecs/components/UniqueItem.h>
#include <ecs/components/WorkQueue.h>

#include <algorithm>
#include <map>
#include <sstream>
#include <vector>

namespace world_sim {

	namespace {
		struct Holding {
			ecs::EntityID holder;
			std::string	  place;
		};

		std::string idText(ecs::EntityID entity) {
			return entity == ecs::kInvalidEntity ? "null" : std::to_string(static_cast<unsigned long long>(entity));
		}

		/// The slots of an inventory are a pack only on somebody's back.
		std::string placeName(const ecs::World& world, const ecs::PlacedStack& stack) {
			if (stack.place == ecs::ItemPlace::Pack) {
				if (world.hasComponent<ecs::WorkQueue>(stack.holder)) {
					return "station";
				}
				if (world.hasComponent<ecs::StorageConfiguration>(stack.holder)) {
					return "storage container";
				}
			}
			return ecs::itemPlaceName(stack.place);
		}
	} // namespace

	std::string garmentColorsJson(const ecs::World& world, ecs::EntityID garment) {
		std::string json = "[";
		if (const auto* item = world.getComponent<ecs::UniqueItem>(garment)) {
			for (const cedar::Color& color : assets::garmentColors(assets::AssetRegistry::Get(), item->defName, item->material)) {
				json += (json.size() > 1 ? ",\"" : "\"") + assets::formatRgbHexColor(color) + "\"";
			}
		}
		return json + "]";
	}

	std::string wornJson(const ecs::World& world, const ecs::Inventory& inventory) {
		std::string json = "[";
		for (const ecs::ItemStack& garment : inventory.worn) {
			const auto*		  item = world.getComponent<ecs::UniqueItem>(garment.uniqueItem);
			const std::string material = item != nullptr ? jsonEscape(item->material) : std::string{};
			json += (json.size() > 1 ? ",{" : "{") + ("\"garment\":\"" + jsonEscape(garment.defName)) + "\",\"id\":" + idText(garment.uniqueItem) +
					",\"material\":\"" + material + "\",\"colors\":" + garmentColorsJson(world, garment.uniqueItem) + "}";
		}
		return json + "]";
	}

	std::string putOnForText(const outfits::PutOnFor& putOnFor) {
		return putOnFor.condition != outfits::ConditionId{} ? "condition " + std::to_string(static_cast<uint32_t>(putOnFor.condition)) : putOnFor.definition;
	}

	std::string clothesChangeJson(const ecs::World& world, ecs::EntityID colonist) {
		std::string json = "[";
		if (const auto* change = world.getComponent<ecs::ClothesChange>(colonist)) {
			for (const ecs::ClothesStep& step : change->steps) {
				const char* kind = "put on";
				if (step.kind == ecs::ClothesStep::Kind::TakeOff) {
					kind = "take off";
				} else if (step.kind == ecs::ClothesStep::Kind::PutAway) {
					kind = "put away";
				} else if (step.kind == ecs::ClothesStep::Kind::TakeBack) {
					kind = "take back";
				}
				json += (json.size() > 1 ? ",{\"step\":\"" : "{\"step\":\"") + std::string(kind) + "\",\"id\":" + idText(step.item) + ",\"for\":\"" +
						jsonEscape(putOnForText(step.putOnFor)) + "\"}";
			}
		}
		return json + "]";
	}

	std::string useAreaFields(const ecs::PlacedItemIndex::Entry& item) {
		const auto ringOf = [&item](const auto& corners, double unitMeters) {
			std::string ring = "[";
			for (const auto& corner : corners) {
				const glm::dvec2 inFrame = glm::dvec2(static_cast<double>(corner.x), static_cast<double>(corner.y)) * unitMeters;
				const glm::dvec2 meters = devMetersFromLanding(item.frame.point(inFrame));
				ring += (ring.size() > 1 ? "," : "") + ("[" + jsonNumber(meters.x)) + "," + jsonNumber(meters.y) + "]";
			}
			return ring + "]";
		};
		std::string areas;
		for (const std::vector<assets::AreaPolygon>& area : item.world.useAreas) {
			for (const assets::AreaPolygon& polygon : area) {
				areas += (areas.empty() ? "" : ",") + ringOf(polygon.outer, 1.0);
			}
		}
		std::string standing;
		for (const geometry::RegionPolygon& piece : item.standing.pieces) {
			standing += (standing.empty() ? "" : ",") + ringOf(piece.outer, 1.0e-6); // held in micrometres
		}
		return "\"useAreas\":[" + areas + "],\"standing\":[" + standing + "]";
	}

	std::string itemsStateJson(const ecs::World& world, std::span<const ecs::EntityID> onTheirWay) {
		std::map<ecs::EntityID, std::vector<Holding>> holdings;
		ecs::forEachPlacedStack(world, [&](const ecs::PlacedStack& stack) {
			if (stack.uniqueItem != ecs::kInvalidEntity) {
				holdings[stack.uniqueItem].push_back({stack.holder, placeName(world, stack)});
			}
		});
		for (const ecs::EntityID item : onTheirWay) {
			holdings[item].push_back({ecs::kInvalidEntity, "on its way"});
		}
		std::map<ecs::EntityID, const ecs::UniqueItem*> items; // by id, so two reads list them alike
		world.visitEach<ecs::UniqueItem>([&items](ecs::EntityID item, const ecs::UniqueItem& data) {
			items.emplace(item, &data);
			return true;
		});

		std::ostringstream out;
		out << "{\"items\":[";
		bool first = true;
		for (const auto& [item, data] : items) {
			out << (first ? "" : ",") << "{\"id\":" << idText(item) << ",\"defName\":\"" << jsonEscape(data->defName) << "\",\"material\":\""
				<< jsonEscape(data->material) << "\",\"colors\":" << garmentColorsJson(world, item) << ",\"owner\":" << idText(ecs::ownerOf(world, item))
				<< ",\"putOnFor\":\"" << jsonEscape(putOnForText(data->putOnFor)) << "\",\"places\":[";
			first = false;
			bool firstPlace = true;
			for (const Holding& holding : holdings[item]) {
				out << (firstPlace ? "" : ",") << "{\"place\":\"" << holding.place << "\",\"holder\":" << idText(holding.holder);
				firstPlace = false;
				if (const auto* appearance = world.getComponent<ecs::Appearance>(holding.holder)) {
					out << ",\"holderDefName\":\"" << jsonEscape(appearance->defName) << "\"";
				}
				if (const auto* location = world.getComponent<ecs::Location>(holding.holder)) {
					const glm::dvec2 meters = devMetersFromLanding(location->point);
					out << ",\"x\":" << meters.x << ",\"y\":" << meters.y;
				}
				out << "}";
			}
			out << "]}";
		}
		out << "],\"faults\":[";
		first = true;
		for (const std::string& fault : ecs::uniqueItemFaults(world, onTheirWay)) {
			out << (first ? "" : ",") << "\"" << jsonEscape(fault) << "\"";
			first = false;
		}
		out << "]}";
		return out.str();
	}

} // namespace world_sim
