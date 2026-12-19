#include "DebugOverlay.h"

#include "scenes/shared/SalalUi.h"

#include <ecs/EntityPosition.h>
#include <sitka/Context.h>
#include <world/Biome.h>
#include <world/coordinates/WorldGrid.h>

#include <format>

namespace world_sim {

	namespace {
		constexpr float kPadding = 10.0F;
	} // namespace

	void DebugOverlay::onMount() {
		const sitka::Theme& theme = getContext()->getTheme();
		sitka::Layout		 column = getLayout();
		column.display = sitka::Display::Flex;
		column.flexDirection = sitka::FlexDirection::Column;
		column.gap = theme.get(tokens::spacing::space05);
		column.padding = kPadding;
		column.alignItems = sitka::AlignItems::Start;
		setLayout(column);
		const sitka::Style line = world_sim::text(theme, {.size = tokens::fontSize::fsMd, .color = tokens::color::textBright});
		chunks = addChild<sitka::Text>({.id = "debug_chunks", .style = line, .text = "Chunks: 0"});
		cameraLine = addChild<sitka::Text>({.id = "debug_position", .style = line, .text = "Position: (0, 0)"});
		biome = addChild<sitka::Text>({.id = "debug_biome", .style = line, .text = "Biome: Unknown"});
	}

	void DebugOverlay::updateData(const world::WorldCamera& camera, const world::ChunkManager& chunkManager) {
		if (chunks.get() == nullptr) {
			return;
		}
		chunks.get()->setText(std::format("Chunks: {}", chunkManager.loadedChunkCount()));
		const auto		chunk = world::heldChunkOf(camera.center());
		const glm::vec2 position = ecs::playFrameMeters(camera.center());
		cameraLine.get()->setText(
			std::format(
				"Position: ({}, {}) Chunk: ({}, {})",
				static_cast<int>(position.x),
				static_cast<int>(position.y),
				chunk.column(),
				chunk.row()
			)
		);
		const auto* current = chunkManager.getChunk(chunk);
		biome.get()->setText(
			current != nullptr ? "Biome: " + std::string(world::biomeToString(current->primaryBiome())) : "Biome: Loading..."
		);
	}

} // namespace world_sim
