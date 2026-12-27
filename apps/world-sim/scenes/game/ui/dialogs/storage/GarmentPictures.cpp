#include "GarmentPictures.h"

#include <assets/AssetRegistry.h>
#include <assets/ViewConfig.h>
#include <assets/figure/GarmentPicture.h>
#include <cedar/graphics/Rect.h>

namespace world_sim {

	const cedar::TessellatedMesh& GarmentPictures::picture(
		assets::AssetRegistry& registry,
		const std::string&	   garment,
		const std::string&	   material,
		float				   side,
		float				   pixelScale
	) {
		const std::uint64_t revision = assets::GameViewConfig::Get().revision();
		if (builtGeneration != registry.generation() || builtRevision != revision || builtScale != pixelScale) {
			pictures.clear();
			builtRevision = revision;
			builtGeneration = registry.generation();
			builtScale = pixelScale;
		}
		const auto [found, added] = pictures.try_emplace(Key{.garment = garment, .material = material, .side = side});
		if (added) {
			found->second = assets::fittedGarmentPicture(registry, garment, material, cedar::Rect{0.0F, 0.0F, side, side}, pixelScale);
		}
		return found->second;
	}

} // namespace world_sim
