#include "scenes/game/dev/ClothingCommand.h"

#include "scenes/game/dev/DevJson.h"
#include "scenes/game/dev/ItemsStateJson.h"

#include <assets/AssetRegistry.h>
#include <assets/Entries.h>
#include <assets/figure/FigureDef.h>
#include <assets/figure/GarmentTypes.h>
#include <ecs/ColonyClothing.h>
#include <ecs/ColonyMembership.h>
#include <ecs/UniqueItems.h>
#include <ecs/World.h>
#include <ecs/components/ChosenClothes.h>
#include <ecs/components/Colonist.h>
#include <ecs/components/Inventory.h>
#include <ecs/components/UniqueItem.h>
#include <outfits/ChooseClothes.h>
#include <outfits/ClothingConditions.h>
#include <outfits/ColonyOutfits.h>
#include <outfits/TypeTicks.h>

#include <algorithm>
#include <charconv>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <sstream>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

namespace world_sim {

	namespace {

		std::vector<std::string> split(const std::string& list) {
			std::vector<std::string> parts;
			std::istringstream		 in(list);
			for (std::string part; std::getline(in, part, ',');) {
				parts.push_back(part);
			}
			return parts;
		}

		template <typename Number>
		std::optional<Number> numberIn(const std::string& text) {
			Number	   read{};
			const auto end = text.data() + text.size();
			const auto [last, error] = std::from_chars(text.data(), end, read);
			return !text.empty() && error == std::errc{} && last == end ? std::optional(read) : std::nullopt;
		}

		std::optional<assets::ClothingSlot> slotNamed(const std::string& name) {
			const auto found = std::ranges::find(assets::kClothingSlotNames, name);
			return found != assets::kClothingSlotNames.end()
					   ? std::optional(static_cast<assets::ClothingSlot>(found - assets::kClothingSlotNames.begin()))
					   : std::nullopt;
		}

		/// Calls `visit(path, type)` for `type`, which is at `at`, and everything under it.
		void forEachType(const assets::GarmentType& type, const outfits::TypePath& at, const std::function<void(const outfits::TypePath&)>& visit) {
			visit(at);
			for (const assets::GarmentType& child : type.children) {
				outfits::TypePath under = at;
				if (child.garment.empty()) {
					under.branches.push_back(child.name);
				} else {
					under.garment = child.garment;
				}
				forEachType(child, under, visit);
			}
		}

		/// A place in the tree as `types=` says it: a garment's def name, or the last of its branches.
		std::string nameOf(const outfits::TypePath& at) {
			return !at.garment.empty() ? at.garment : at.branches.empty() ? std::string("All") : at.branches.back();
		}

		struct SlotSetting {
			assets::ClothingSlot			  slot{};
			std::optional<outfits::TypeTicks> ticks; ///< none is Auto
			std::string						  refusal;
		};

		SlotSetting slotSetting(const std::string& slotName, const std::string& types) {
			SlotSetting						setting;
			const std::optional<assets::ClothingSlot> slot = slotNamed(slotName);
			if (!slot.has_value()) {
				setting.refusal = "no slot '" + slotName + "'";
				return setting;
			}
			setting.slot = *slot;
			if (types == "auto") {
				return setting;
			}
			const assets::GarmentType tree = assets::garmentTypes(assets::AssetRegistry::Get(), *slot);
			setting.ticks.emplace();
			for (const std::string& type : split(types)) {
				if (type == "Nothing") {
					setting.ticks->setNothing(true);
					continue;
				}
				std::string known;
				bool		found = false;
				forEachType(tree, {}, [&](const outfits::TypePath& at) {
					known += (known.empty() ? "" : ", ") + nameOf(at);
					if (nameOf(at) == type) {
						setting.ticks->set(at, true, tree);
						found = true;
					}
				});
				if (!found) {
					setting.refusal = "no type '" + type + "' in " + slotName + " (" + known + ", Nothing)";
				}
			}
			return setting;
		}

		std::optional<outfits::OutfitId> outfitNamed(const outfits::ColonyOutfits& colony, const std::string& name) {
			const auto found = std::ranges::find(colony.outfits(), name, &outfits::Outfit::name);
			return found != colony.outfits().end() ? std::optional(found->id) : std::nullopt;
		}

		std::optional<ecs::EntityID> memberNamed(const ecs::World& world, const std::string& text) {
			const auto id = numberIn<ecs::EntityID>(text);
			return id.has_value() && world.isAlive(*id) && ecs::isColonyMember(world, *id) ? id : std::nullopt;
		}

		std::string idText(ecs::EntityID entity) {
			return entity == ecs::kInvalidEntity ? "null" : std::to_string(static_cast<unsigned long long>(entity));
		}

		std::string quoted(const std::string& text) {
			return "\"" + jsonEscape(text) + "\"";
		}

		/// The names `types=` would take to tick the same.
		std::string ticksJson(const outfits::TypeTicks& ticks, assets::ClothingSlot slot) {
			std::vector<std::string> ticked;
			forEachType(assets::garmentTypes(assets::AssetRegistry::Get(), slot), {}, [&](const outfits::TypePath& at) {
				if (ticks.stateOf(at) == outfits::TickState::Ticked) {
					ticked.push_back(nameOf(at));
				}
			});
			if (ticks.nothing()) {
				ticked.emplace_back("Nothing");
			}
			return jsonStrings(ticked);
		}

		/// `{slot:value}` of the slots `value(slot)` gives something for.
		template <typename Value>
		std::string bySlotJson(Value value) {
			std::string json = "{";
			for (std::size_t slot = 0; slot < assets::kClothingSlotNames.size(); ++slot) {
				if (const std::optional<std::string> text = value(static_cast<assets::ClothingSlot>(slot))) {
					json += (json.size() > 1 ? ",\"" : "\"") + std::string(assets::kClothingSlotNames[slot]) + "\":" + *text;
				}
			}
			return json + "}";
		}

		std::string outfitNamesJson(const outfits::ColonyOutfits& colony, std::span<const outfits::OutfitId> outfits) {
			std::vector<std::string> names;
			for (const outfits::OutfitId id : outfits) {
				names.push_back(colony.outfit(id)->name);
			}
			return jsonStrings(names);
		}

		std::string conditionJson(const outfits::ColonyOutfits& colony, const outfits::TriggeringCondition& condition, std::span<const outfits::OutfitId> outfits) {
			std::ostringstream out;
			out << "{\"id\":" << static_cast<uint32_t>(condition.id) << ",\"is\":" << quoted(condition.definition) << ",\"work\":" << quoted(condition.work)
				<< ",\"from\":" << condition.fromHour << ",\"to\":" << condition.toHour << ",\"outfits\":" << outfitNamesJson(colony, outfits) << "}";
			return out.str();
		}

		std::string nameOfColonist(const ecs::World& world, ecs::EntityID entity) {
			const auto* colonist = world.getComponent<ecs::Colonist>(entity);
			return colonist != nullptr ? colonist->name : std::string("somebody");
		}

		std::string askedByText(const outfits::AskedBy& askedBy) {
			switch (askedBy.from) {
				case outfits::AskedFrom::Hand:
					return "by hand";
				case outfits::AskedFrom::Assigned:
					return "assigned";
				case outfits::AskedFrom::Condition:
					return "condition " + std::to_string(static_cast<uint32_t>(askedBy.condition));
			}
			return {};
		}

		std::string colonistJson(const ecs::World& world, const outfits::ColonyOutfits& colony, const assets::EntryLibrary& library, ecs::EntityID colonist) {
			const outfits::ColonistClothing& theirs = colony.clothingOf(colonist);
			std::ostringstream				 out;
			out << "{\"colonist\":" << idText(colonist) << ",\"name\":" << quoted(nameOfColonist(world, colonist)) << ",\"assigned\":"
				<< (theirs.assigned.has_value() ? quoted(colony.outfit(*theirs.assigned)->name) : "null")
				<< ",\"slots\":" << bySlotJson([&](assets::ClothingSlot slot) {
					   const auto& ticks = theirs.slots[static_cast<std::size_t>(slot)];
					   return ticks.has_value() ? std::optional(ticksJson(*ticks, slot)) : std::nullopt;
				   });
			out << ",\"told\":[";
			for (std::size_t index = 0; index < theirs.told.size(); ++index) {
				out << (index > 0 ? "," : "") << idText(theirs.told[index].item);
			}
			out << "],\"conditions\":[";
			bool first = true;
			for (const outfits::ColonistCondition& each : colony.conditionsOf(colonist)) {
				if (each.from != outfits::ConditionFrom::Colony) {
					out << (first ? "" : ",") << conditionJson(colony, *each.condition, each.outfits);
					first = false;
				}
			}
			out << "]";
			const auto*				 chosen = world.getComponent<ecs::ChosenClothes>(colonist);
			std::vector<std::string> activities;
			for (const auto row : chosen != nullptr ? chosen->activities : std::vector<assets::EntryHandle<assets::WorkRow>>{}) {
				activities.push_back(library.workRows[row.index].id);
			}
			out << ",\"activities\":" << jsonStrings(activities)
				<< ",\"reason\":" << quoted(ecs::clothesReasonName(chosen != nullptr ? chosen->reason : ecs::ChosenClothes::Reason::None)) << ",\"wear\":[";
			first = true;
			for (const ecs::ItemStack& garment : world.getComponent<ecs::Inventory>(colonist)->worn) {
				const auto* item = world.getComponent<ecs::UniqueItem>(garment.uniqueItem);
				out << (first ? "" : ",") << "{\"id\":" << idText(garment.uniqueItem) << ",\"garment\":" << quoted(garment.defName)
					<< ",\"for\":" << quoted(item != nullptr ? putOnForText(item->putOnFor) : std::string{}) << "}";
				first = false;
			}
			const auto* answers = ecs::slotAnswersOf(world, colonist);
			out << "],\"answers\":" << bySlotJson([&](assets::ClothingSlot slot) -> std::optional<std::string> {
				const outfits::SlotAnswer answer = answers != nullptr ? (*answers)[static_cast<std::size_t>(slot)] : outfits::SlotAnswer{};
				if (!answer.metFor.has_value() && !answer.notWorn.has_value()) {
					return std::nullopt;
				}
				const std::string asked(assets::kClothingSlotNames[static_cast<std::size_t>(slot)]);
				return "{\"metFor\":" + (answer.metFor.has_value() ? quoted(askedByText(*answer.metFor)) : "null") +
					   ",\"notWorn\":" + (answer.notWorn.has_value() ? quoted(askedByText(answer.notWorn->askedBy)) : "null") + ",\"why\":" +
					   (answer.notWorn.has_value() ? quoted(outfits::describe(*answer.notWorn, asked, nameOfColonist(world, answer.notWorn->owner))) : "null") + "}";
			}) << "}";
			return out.str();
		}

	} // namespace

	std::string outfitCommand(ecs::World& world, const ClothingParam& param) {
		outfits::ColonyOutfits*			 colony = ecs::colonyOutfits(world);
		const std::string				 name = param("name");
		std::optional<outfits::OutfitId> outfit = outfitNamed(*colony, name);
		if (!param("delete").empty()) {
			if (!outfit.has_value()) {
				return "outfit: no outfit '" + name + "'";
			}
			colony->deleteOutfit(*outfit);
			return {};
		}
		std::optional<SlotSetting> setting;
		if (!param("slot").empty() || !param("types").empty()) {
			setting = slotSetting(param("slot"), param("types"));
			if (!setting->refusal.empty()) {
				return "outfit: " + setting->refusal;
			}
		}
		if (!outfit.has_value()) {
			outfit = colony->createOutfit(name);
		}
		if (setting.has_value()) {
			colony->setSlot(*outfit, setting->slot, setting->ticks.value_or(outfits::TypeTicks{}));
		}
		return {};
	}

	std::string conditionCommand(ecs::World& world, const assets::EntryLibrary& library, const ClothingParam& param) {
		outfits::ColonyOutfits*		 colony = ecs::colonyOutfits(world);
		std::optional<ecs::EntityID> colonist;
		if (!param("colonist").empty()) {
			colonist = memberNamed(world, param("colonist"));
			if (!colonist.has_value()) {
				return "condition: no colony member #" + param("colonist");
			}
		}
		if (!param("delete").empty()) {
			const auto id = numberIn<uint32_t>(param("delete"));
			const auto all = colonist.has_value() ? std::span<const outfits::TriggeringCondition>(colony->clothingOf(*colonist).conditions) : colony->conditions();
			if (!id.has_value() || std::ranges::find(all, outfits::ConditionId{*id}, &outfits::TriggeringCondition::id) == all.end()) {
				return "condition: no condition " + param("delete");
			}
			if (colonist.has_value()) {
				colony->sameAsColony(*colonist, outfits::ConditionId{*id});
			} else {
				colony->removeCondition(outfits::ConditionId{*id});
			}
			return {};
		}
		const outfits::ClothingCondition* definition = colony->definitions().find(param("is"));
		if (definition == nullptr) {
			std::string known;
			for (const outfits::ClothingCondition& each : colony->definitions().all) {
				known += (known.empty() ? "" : ", ") + each.id;
			}
			return "condition: no condition is '" + param("is") + "' (" + known + ")";
		}
		outfits::TriggeringCondition condition;
		condition.definition = definition->id;
		if (definition->asks == outfits::ConditionAsks::Work) {
			condition.work = param("work");
			if (!library.findWorkRow(condition.work).valid()) {
				return "condition: no work row '" + condition.work + "'";
			}
		} else if (definition->asks == outfits::ConditionAsks::Hours) {
			const auto from = numberIn<double>(param("from"));
			const auto to = numberIn<double>(param("to"));
			if (!from.has_value() || !to.has_value()) {
				return "condition: " + definition->id + " needs from= and to=, in hours";
			}
			condition.fromHour = *from;
			condition.toHour = *to;
		}
		for (const std::string& name : split(param("outfits"))) {
			const std::optional<outfits::OutfitId> outfit = outfitNamed(*colony, name);
			if (!outfit.has_value()) {
				return "condition: no outfit '" + name + "'";
			}
			condition.outfits.push_back(*outfit);
		}
		if (colonist.has_value()) {
			colony->addCondition(*colonist, std::move(condition));
		} else {
			colony->addCondition(std::move(condition));
		}
		return {};
	}

	std::string clothingCommand(ecs::World& world, const ClothingParam& param) {
		outfits::ColonyOutfits*			   colony = ecs::colonyOutfits(world);
		const std::optional<ecs::EntityID> colonist = memberNamed(world, param("colonist"));
		if (!colonist.has_value()) {
			return "clothing: no colony member #" + param("colonist");
		}
		const std::string				 name = param("outfit");
		std::optional<outfits::OutfitId> outfit;
		if (!name.empty() && name != "none") {
			outfit = outfitNamed(*colony, name);
			if (!outfit.has_value()) {
				return "clothing: no outfit '" + name + "'";
			}
		}
		std::optional<SlotSetting> setting;
		if (!param("slot").empty() || !param("types").empty()) {
			setting = slotSetting(param("slot"), param("types"));
			if (!setting->refusal.empty()) {
				return "clothing: " + setting->refusal;
			}
		}
		std::optional<outfits::ToldToWear> told;
		if (!param("wear").empty()) {
			const ecs::EntityID item = numberIn<ecs::EntityID>(param("wear")).value_or(ecs::kInvalidEntity);
			const auto*			thing = world.getComponent<ecs::UniqueItem>(item);
			const auto*			definition = thing != nullptr ? assets::AssetRegistry::Get().getDefinition(thing->defName) : nullptr;
			if (definition == nullptr || definition->garment == nullptr || definition->garment->wornIn.empty()) {
				return "clothing: #" + param("wear") + " is no garment worn in a slot";
			}
			told = outfits::ToldToWear{.item = item, .slots = definition->garment->wornIn};
		}
		if (!name.empty()) {
			colony->assign(*colonist, outfit);
		}
		if (setting.has_value()) {
			colony->setSlot(*colonist, setting->slot, std::move(setting->ticks));
		}
		if (told.has_value()) {
			colony->tellToWear(*colonist, std::move(*told));
		}
		return {};
	}

	std::string clothingJson(const ecs::World& world, const assets::EntryLibrary& library) {
		const outfits::ColonyOutfits& colony = *ecs::colonyOutfits(world);
		std::ostringstream			  out;
		out << "{\"outfits\":[";
		bool first = true;
		for (const outfits::Outfit& outfit : colony.outfits()) {
			out << (first ? "" : ",") << "{\"id\":" << static_cast<uint32_t>(outfit.id) << ",\"name\":" << quoted(outfit.name)
				<< ",\"slots\":" << bySlotJson([&](assets::ClothingSlot slot) {
					   const outfits::TypeTicks& ticks = outfit.slots[static_cast<std::size_t>(slot)];
					   return ticks.noneTicked() ? std::nullopt : std::optional(ticksJson(ticks, slot));
				   })
				<< "}";
			first = false;
		}
		out << "],\"conditions\":[";
		first = true;
		for (const outfits::TriggeringCondition& condition : colony.conditions()) {
			out << (first ? "" : ",") << conditionJson(colony, condition, condition.outfits);
			first = false;
		}
		out << "],\"colonists\":[";
		first = true;
		world.visitEach<ecs::Colonist>([&](ecs::EntityID entity, const ecs::Colonist&) {
			if (ecs::isColonyMember(world, entity) && world.hasComponent<ecs::Inventory>(entity)) {
				out << (first ? "" : ",") << colonistJson(world, colony, library, entity);
				first = false;
			}
			return true;
		});
		out << "]}";
		return out.str();
	}

} // namespace world_sim
