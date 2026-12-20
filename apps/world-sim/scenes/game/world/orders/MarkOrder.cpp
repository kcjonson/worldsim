#include "MarkOrder.h"

#include "scenes/game/world/selection/WorldEntityResolve.h"

#include <ecs/components/Appearance.h>
#include <ecs/components/Location.h>

#include <cctype>

namespace world_sim {

	assets::EntryHandle<assets::MarkEntry>
	markKindOf(const assets::EntryLibrary& entries, const assets::AssetRegistry& registry, std::string_view defName) {
		const assets::AssetDefinition* def = registry.getDefinition(std::string(defName));
		if (def == nullptr) {
			return {};
		}
		if (def->capabilities.harvestable.has_value()) {
			return entries.findMark(def->capabilities.harvestable->orderKind);
		}
		// Anything else is taken by the kind on a capability it has: a huntable creature by Hunt.
		for (uint32_t index = 0; index < entries.marks.size(); ++index) {
			const assets::CapabilityType on = entries.marks[index].on;
			if (on != assets::CapabilityType::Harvestable && def->capabilities.has(on)) {
				return {.index = index};
			}
		}
		return {};
	}

	std::optional<MarkButton>
	markButton(const assets::EntryLibrary& entries, assets::EntryHandle<assets::MarkEntry> kind, const ecs::Mark* mark) {
		if (!kind.valid()) {
			return std::nullopt;
		}
		if (mark == nullptr) {
			return MarkButton{.label = entries.marks[kind.index].label};
		}
		if (mark->owner() != ecs::MarkOwner::Player || !mark->kind.valid()) {
			return std::nullopt;
		}
		std::string lowered = entries.marks[mark->kind.index].label;
		if (!lowered.empty()) {
			lowered[0] = static_cast<char>(std::tolower(static_cast<unsigned char>(lowered[0])));
		}
		return MarkButton{.label = "Cancel " + lowered, .cancels = true};
	}

	MarkPress markPress(const ecs::Mark* mark) {
		if (mark == nullptr) {
			return MarkPress::Mark;
		}
		return mark->owner() == ecs::MarkOwner::Player ? MarkPress::Unmark : MarkPress::Leave;
	}

	namespace {
		/// The kind that takes the thing, while it still stands; invalid otherwise.
		assets::EntryHandle<assets::MarkEntry> standingKind(const MarkOrderArgs& args) {
			const assets::EntryHandle<assets::MarkEntry> kind = markKindOf(args.entries, args.registry, args.thing.defName);
			if (!kind.valid()) {
				return {};
			}
			const bool stands =
				resolveWorldEntity(args.placement, args.thing) != nullptr ||
				args.spawned.holds(ecs::placeKey(args.thing.point, args.registry.getDefNameId(args.thing.defName)));
			return stands ? kind : assets::EntryHandle<assets::MarkEntry>{};
		}
	} // namespace

	std::optional<MarkButton> markButtonFor(const MarkOrderArgs& args, const ecs::MarkRegistry& marks) {
		const assets::EntryHandle<assets::MarkEntry> kind = standingKind(args);
		if (!kind.valid()) {
			return std::nullopt;
		}
		return markButton(args.entries, kind, marks.find(ecs::placeKey(args.thing.point, args.registry.getDefNameId(args.thing.defName))));
	}

	void toggleMarkOn(const MarkOrderArgs& args, ecs::MarkRegistry& marks, double now) {
		const assets::EntryHandle<assets::MarkEntry> kind = standingKind(args);
		if (!kind.valid()) {
			return;
		}
		const uint32_t		defNameId = args.registry.getDefNameId(args.thing.defName);
		const ecs::PlaceKey target = ecs::placeKey(args.thing.point, defNameId);
		switch (markPress(marks.find(target))) {
			case MarkPress::Mark:
				marks.mark(kind, defNameId, args.thing.point, now);
				return;
			case MarkPress::Unmark:
				marks.unmark(target);
				return;
			case MarkPress::Leave:
				return;
		}
	}

	namespace {
		/// The creature's def, while it lives; none once it is gone.
		const ecs::Appearance* livingCreature(const CreatureOrderArgs& args) {
			return args.world.isAlive(args.creature) ? args.world.getComponent<ecs::Appearance>(args.creature) : nullptr;
		}
	} // namespace

	std::optional<MarkButton> markButtonFor(const CreatureOrderArgs& args, const ecs::MarkRegistry& marks) {
		const ecs::Appearance* appearance = livingCreature(args);
		if (appearance == nullptr) {
			return std::nullopt;
		}
		const ecs::Mark* mark = marks.find(ecs::MoverKey{args.creature});
		if (mark == nullptr && !args.inSight) {
			return std::nullopt;
		}
		return markButton(args.entries, markKindOf(args.entries, args.registry, appearance->defName), mark);
	}

	void toggleMarkOn(const CreatureOrderArgs& args, ecs::MarkRegistry& marks, double now) {
		const ecs::Appearance* appearance = livingCreature(args);
		if (appearance == nullptr) {
			return;
		}
		const assets::EntryHandle<assets::MarkEntry> kind = markKindOf(args.entries, args.registry, appearance->defName);
		const ecs::MoverKey							 target{args.creature};
		if (!kind.valid()) {
			return;
		}
		switch (markPress(marks.find(target))) {
			case MarkPress::Mark:
				if (const auto* location = args.world.getComponent<ecs::Location>(args.creature); location != nullptr && args.inSight) {
					marks.markCreature(kind, args.creature, args.registry.getDefNameId(appearance->defName), location->point, now);
				}
				return;
			case MarkPress::Unmark:
				marks.unmark(target);
				return;
			case MarkPress::Leave:
				return;
		}
	}

} // namespace world_sim
