#include "PlantTraits.h"

#include "assets/AssetDefinition.h"
#include "assets/placement/PlacementExecutor.h"

#include <core/IntegerDivision.h>

#include <glm/vec3.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace assets::globe {

	namespace {

		constexpr std::int64_t	kCellMillimeters = 100;
		constexpr std::uint64_t kAgeSalt = 0x7EE5A9E5C0FFEEU;
		constexpr std::uint64_t kVariantSalt = 0x5A71A27B10CCU;

	} // namespace

	TreeTraits plantTraits(const PlantTraitsArgs& args) {
		const AssetDefinition&		  def = args.def;
		const geometry::globe::Place& place = args.place;
		const auto					  cellOf = [](std::int64_t number) {
			   return geometry::floorDiv(number, kCellMillimeters);
		};
		const glm::i64vec3	cell(cellOf(place.x), cellOf(place.y), cellOf(place.z));
		const std::uint64_t defKey = draws::combine(args.worldSeed, draws::nameKey(def.defName));
		const auto			drawn = [&](std::uint64_t salt) {
			 std::uint64_t key = draws::combine(defKey, salt);
			 for (const std::int64_t number : {cell.x, cell.y, cell.z}) {
				 key = draws::combine(key, static_cast<std::uint64_t>(number));
			 }
			 return key;
		};

		TreeTraits traits;
		if (def.ageClasses.size() > 1) {
			const glm::dvec3 direction(directionOf(place));
			traits.ageClass = ageClassOf(
				def,
				{.field = args.groves.ageAt(direction),
				 .stand = args.stand ? *args.stand : args.groves.standAt(direction),
				 .own = draws::unit(drawn(kAgeSalt))}
			);
		}
		const std::uint32_t variants = def.ageClasses.empty() ? def.variantCount : def.ageClasses[traits.ageClass].variants;
		if (variants > 1) {
			traits.variant = static_cast<std::uint16_t>(drawn(kVariantSalt) % variants);
		}
		return traits;
	}

	float crownRadius(const cedar::TessellatedMesh& mesh) {
		if (mesh.vertices.empty()) {
			return 0.0F;
		}
		const auto [least, most] = std::ranges::minmax_element(mesh.vertices, {}, [](const auto& vertex) { return vertex.x; });
		return 0.5F * (most->x - least->x);
	}

	float steppedCrown(float radius) {
		return kCrownStepMeters * std::floor(radius / kCrownStepMeters + 0.5F);
	}

} // namespace assets::globe
