#pragma once

// DebugOverlay - three development lines: chunks loaded, the camera's position and chunk, and that
// chunk's biome. A column hugging its text, which the pointer passes through to the world.

#include <sitka/Component.h>
#include <sitka/shapes/Text.h>
#include <world/camera/WorldCamera.h>
#include <world/chunk/ChunkManager.h>

namespace world_sim {

	class DebugOverlay : public sitka::Component {
	  public:
		struct Args {
			UI_COMMON_ARGS
		};

		void updateData(const world::WorldCamera& camera, const world::ChunkManager& chunkManager);

		[[nodiscard]] const char* typeName() const override { return "DebugOverlay"; }

	  protected:
		void							onMount() override;
		[[nodiscard]] sitka::PointerEvents defaultPointerEvents() const override { return sitka::PointerEvents::None; }

	  private:
		sitka::Ref<sitka::Text> chunks;
		sitka::Ref<sitka::Text> cameraLine;
		sitka::Ref<sitka::Text> biome;
	};

} // namespace world_sim
