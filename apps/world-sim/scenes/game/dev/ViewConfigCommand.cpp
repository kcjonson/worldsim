#include "ViewConfigCommand.h"

#include "DevJson.h"

#include <assets/AssetBootstrap.h>
#include <assets/ConstructionRegistry.h>
#include <assets/ViewConfig.h>

#include <vector>

namespace world_sim {

	namespace {

		std::string keyList(const std::vector<std::string>& changed) {
			std::string list = "[";
			for (std::size_t index = 0; index < changed.size(); ++index) {
				list += (index == 0 ? "\"" : ",\"") + jsonEscape(changed[index]) + "\"";
			}
			return list + "]";
		}

		/// What a construction file's reload did, for a refusal: its problems, or how many keys it changed.
		std::string fileOutcome(
			const std::string& file, const std::string& kept, const std::vector<assets::ConfigParseError>& problems, std::size_t changed
		) {
			if (!problems.empty()) {
				std::string outcome = " " + file + " kept its running " + kept + ":";
				for (std::size_t index = 0; index < problems.size(); ++index) {
					outcome += (index == 0 ? " " : "; ") + problems[index].message;
				}
				return outcome + ".";
			}
			return changed == 0 ? std::string() : " " + file + " was taken, changing " + std::to_string(changed) + " key(s).";
		}

	} // namespace

	ViewConfigAnswer reloadViewConfigs(const std::filesystem::path& configRoot) {
		const assets::ViewConfigReload view = assets::reloadViewConfig("restart the game to take it", configRoot);
		const assets::RenderingLoad	   rendering =
			assets::ConstructionRegistry::Get().loadRendering((configRoot / "construction" / "rendering.xml").string());
		const assets::PatternsLoad patterns =
			assets::ConstructionRegistry::Get().loadPatterns((configRoot / "construction" / "materials.xml").string());

		ViewConfigAnswer answer;
		if (view.refusals.empty() && rendering.applied() && patterns.applied()) {
			answer.fields = ",\"changed\":" + keyList(view.changed) + ",\"revision\":" + std::to_string(assets::GameViewConfig::Get().revision()) +
							",\"renderingChanged\":" + keyList(rendering.changed) + ",\"patternsChanged\":" + keyList(patterns.changed) +
							",\"renderingRevision\":" + std::to_string(assets::ConstructionRegistry::Get().renderingRevision()) +
							",\"floorPatternRevision\":" + std::to_string(assets::ConstructionRegistry::Get().floorPatternRevision());
			return answer;
		}
		answer.refusal = "view-config:";
		if (!view.refusals.empty()) {
			answer.refusal += " view.xml kept its running config:";
			for (std::size_t index = 0; index < view.refusals.size(); ++index) {
				answer.refusal += (index == 0 ? " " : "; ") + view.refusals[index];
			}
			answer.refusal += ".";
		} else if (!view.changed.empty()) {
			answer.refusal += " view.xml was taken, changing " + std::to_string(view.changed.size()) + " key(s).";
		}
		answer.refusal += fileOutcome("construction/rendering.xml", "config", rendering.problems, rendering.changed.size());
		answer.refusal += fileOutcome("construction/materials.xml", "patterns", patterns.problems, patterns.changed.size());
		return answer;
	}

} // namespace world_sim
