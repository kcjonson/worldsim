#include "DebugOverlay.h"

#include "scenes/game/dev/DevCoordinate.h"
#include "scenes/shared/SalalUi.h"

#include <sitka/Context.h>
#include <world/Biome.h>

#include <cmath>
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
		// The way there from the landing and how far it is over the ground. The landing's own flat frame, which the dev API's
		// coordinates are measured in, stretches without end towards the horizon.
		const world::WorldPoint landing = devLandingPoint();
		const glm::dvec2		position = world::directionTo(landing, camera.center()) * world::distanceMeters(landing, camera.center());
		cameraLine.get()->setText(
			std::format(
				"Position: ({}, {}) Chunk: {}",
				std::lround(position.x),
				std::lround(position.y),
				world::chunkText(chunk)
			)
		);
		const auto  current = ground.ground(chunk, world::globe::GroundScope::All);
		biome.get()->setText(
			current != nullptr ? "Biome: " + std::string(world::biomeToString(current->answers.biomeAt(camera.center().place()).value_or(world::Biome::Count))) : "Biome: Loading..."
		);
	}

} // namespace world_sim
