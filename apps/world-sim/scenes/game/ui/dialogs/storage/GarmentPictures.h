#pragma once

// GarmentPictures - the garments' pictures a list shows beside their names, each built the first time it is asked for.
// They all go when the assets or the view config reload and when the ui's scale changes.

#include <cedar/vector/Types.h>

#include <compare>
#include <cstddef>
#include <cstdint>
#include <map>
#include <string>

namespace assets {
	class AssetRegistry;
}

namespace world_sim {

	class GarmentPictures {
	  public:
		// The picture of `garment` made of `material`, fitted to a square of `side` at the origin and cut for `pixelScale`
		// device pixels a unit. Empty for a thing with nothing to draw. Good until the next call.
		[[nodiscard]] const cedar::TessellatedMesh&
		picture(assets::AssetRegistry& registry, const std::string& garment, const std::string& material, float side, float pixelScale);

		[[nodiscard]] std::size_t size() const { return pictures.size(); }

	  private:
		struct Key {
			std::string garment;
			std::string material;
			float		side = 0.0F;
			auto		operator<=>(const Key&) const = default;
		};

		std::map<Key, cedar::TessellatedMesh> pictures;
		std::uint64_t						  builtGeneration = 0; // the registry's
		std::uint64_t						  builtRevision = 0;   // the view config's
		float								  builtScale = 0.0F;
	};

} // namespace world_sim
