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

	} // namespace

	ViewConfigAnswer reloadViewConfigs(const std::filesystem::path& configRoot) {
		const assets::ViewConfigReload view = assets::reloadViewConfig("restart the game to take it", configRoot);
		const assets::RenderingLoad	   rendering =
			assets::ConstructionRegistry::Get().loadRendering((configRoot / "construction" / "rendering.xml").string());

		ViewConfigAnswer answer;
		if (view.refusals.empty() && rendering.applied()) {
			answer.fields = ",\"changed\":" + keyList(view.changed) + ",\"revision\":" + std::to_string(assets::GameViewConfig::Get().revision()) +
							",\"renderingChanged\":" + keyList(rendering.changed) +
							",\"renderingRevision\":" + std::to_string(assets::ConstructionRegistry::Get().renderingRevision());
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
		if (!rendering.applied()) {
			answer.refusal += " construction/rendering.xml kept its running config:";
			for (std::size_t index = 0; index < rendering.problems.size(); ++index) {
				answer.refusal += (index == 0 ? " " : "; ") + rendering.problems[index].message;
			}
			answer.refusal += ".";
		} else if (!rendering.changed.empty()) {
			answer.refusal += " construction/rendering.xml was taken, changing " + std::to_string(rendering.changed.size()) + " key(s).";
		}
		return answer;
	}

} // namespace world_sim
