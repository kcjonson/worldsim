#include "FieldClearing.h"

#include "scenes/game/world/CountedNouns.h"

#include <assets/AssetRegistry.h>

#include <vector>

namespace world_sim {

	std::string leftText(const ecs::FieldLeft& left) {
		const auto&				 registry = assets::AssetRegistry::Get();
		std::vector<CountedNoun> nouns;
		nouns.reserve(left.standing.size());
		for (const ecs::FieldLeft::Kind& kind : left.standing) {
			const assets::AssetDefinition* definition = registry.getDefinitionById(kind.defNameId);
			nouns.push_back({.noun = definition != nullptr ? &definition->noun : nullptr, .count = kind.count});
		}
		std::string text = countedByNoun(nouns);
		if (left.loose > 0) {
			text += (text.empty() ? "" : ", ") + std::to_string(left.loose) + (left.loose == 1 ? " loose item" : " loose items");
		}
		return text;
	}

	const ecs::FieldLeft& KeptLook::over(
		const world::PointRing&				   outline,
		bool								   held,
		std::chrono::steady_clock::time_point  now,
		const std::function<ecs::FieldLeft()>& look
	) {
		constexpr std::chrono::milliseconds kSameAgainAfter{1000};
		constexpr std::chrono::milliseconds kHeldAgainAfter{250};
		const bool							isSame = last && last->outline == outline;
		const std::chrono::milliseconds		wait = isSame ? kSameAgainAfter : held ? kHeldAgainAfter : std::chrono::milliseconds{0};
		if (!last || now - last->at >= wait) {
			last = Taken{.outline = outline, .at = now, .left = look()};
		}
		return last->left;
	}

} // namespace world_sim
