#include "DebugOverlay.h"

#include "scenes/game/dev/DevCoordinate.h"
#include "scenes/shared/SalalUi.h"

#include <sitka/Context.h>
#include <world/Biome.h>

#include <format>

namespace world_sim {

	void DebugOverlay::onMount() {
		const sitka::Theme& theme = getContext()->getTheme();
		sitka::Layout		 column = getLayout();
		column.display = sitka::Display::Flex;
		column.flexDirection = sitka::FlexDirection::Column;
		column.gap = theme.get(tokens::spacing::space05);
		column.alignItems = sitka::AlignItems::Start;
		setLayout(column);
		const sitka::Style line = world_sim::text(theme, {.size = tokens::fontSize::fsMd, .color = tokens::color::textBright});
		chunks = addChild<sitka::Text>({.id = "debug_chunks", .style = line, .text = "Chunks: 0"});
		cameraLine = addChild<sitka::Text>({.id = "debug_position", .style = line, .text = "Position: (0, 0)"});
		biome = addChild<sitka::Text>({.id = "debug_biome", .style = line, .text = "Biome: Unknown"});
	}

	void DebugOverlay::updateData(const world::WorldCamera& camera, const world::globe::GroundKeeper& ground) {
		if (chunks.get() == nullptr) {
			return;
		}
		chunks.get()->setText(std::format("Chunks: {}", ground.loader().heldCount()));
		const auto		chunk = camera.center().chunk();
		// A dev readout: the camera's metres from the landing, as the dev API's coordinates give them.
		const glm::dvec2 position = devMetersFromLanding(camera.center());
		cameraLine.get()->setText(
			std::format(
				"Position: ({}, {}) Chunk: {}",
				static_cast<int>(position.x),
				static_cast<int>(position.y),
				world::chunkText(chunk)
			)
		);
		const auto  current = ground.ground(chunk, world::globe::GroundScope::All);
		biome.get()->setText(
			current != nullptr ? "Biome: " + std::string(world::biomeToString(current->answers.biomeAt(camera.center().place()).value_or(world::Biome::Count))) : "Biome: Loading..."
		);
	}

} // namespace world_sim
