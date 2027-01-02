#include "FloraMeasure.h"

#include "assets/AssetDefinition.h"
#include "assets/placement/InstanceTransform.h"

#include <boolean/RingBoolean.h>
#include <predicates/Predicates.h>

#include <glm/vec2.hpp>

#include <algorithm>
#include <cmath>
#include <map>
#include <utility>

namespace assets {

	namespace {

		constexpr double kThousand = 1000.0;
		constexpr double kMillimetersToMeters = 0.001;

		// The crowns are united a tile at a time, which keeps the cost in step with the area measured.
		constexpr std::int64_t kTileMm = 10000;

		std::int64_t toMm(double meters) {
			return std::llround(meters * kThousand);
		}

		struct BoxMm {
			geometry::Vec2i64 low;
			geometry::Vec2i64 high;
		};

		// A crown's outline in millimetres from the area's middle, and its box.
		struct Crown {
			geometry::Ring ring;
			BoxMm		   box;
		};

		struct Cover {
			double measuredM2 = 0.0;
			double coveredM2 = 0.0;
		};

		// The part of `area` on the loaded chunks, and the part of that under the union of the crowns.
		Cover coverOf(const geometry::Ring& area, const std::vector<geometry::Ring>& loaded, const std::vector<Crown>& crowns) {
			std::vector<geometry::Ring> ground;
			for (const geometry::RegionPolygon& piece : geometry::regionOfFills({{area}, loaded}, {})) {
				ground.push_back(piece.outer);
				ground.insert(ground.end(), piece.holes.begin(), piece.holes.end());
			}
			Cover result;
			for (const geometry::Ring& ring : ground) {
				result.measuredM2 += geometry::signedAreaSquareMeters(ring); // a hole goes round clockwise, so it is taken off
			}
			std::vector<geometry::Ring> over;
			BoxMm						box{area.front(), area.front()};
			for (const geometry::Vec2i64& corner : area) {
				box.low = {std::min(box.low.x, corner.x), std::min(box.low.y, corner.y)};
				box.high = {std::max(box.high.x, corner.x), std::max(box.high.y, corner.y)};
			}
			for (std::int64_t lowY = box.low.y; lowY < box.high.y; lowY += kTileMm) {
				for (std::int64_t lowX = box.low.x; lowX < box.high.x; lowX += kTileMm) {
					const std::int64_t	 highX = std::min(lowX + kTileMm, box.high.x);
					const std::int64_t	 highY = std::min(lowY + kTileMm, box.high.y);
					const geometry::Ring tile{{lowX, lowY}, {highX, lowY}, {highX, highY}, {lowX, highY}};
					over.clear();
					for (const Crown& crown : crowns) {
						if (crown.box.low.x < highX && crown.box.high.x > lowX && crown.box.low.y < highY && crown.box.high.y > lowY) {
							over.push_back(crown.ring);
						}
					}
					if (over.empty()) {
						continue;
					}
					for (const geometry::RegionPolygon& piece : geometry::regionOfFills({over, {tile}, ground}, {})) {
						result.coveredM2 += geometry::signedAreaSquareMeters(piece.outer);
						for (const geometry::Ring& hole : piece.holes) {
							result.coveredM2 += geometry::signedAreaSquareMeters(hole);
						}
					}
				}
			}
			return result;
		}

	} // namespace

	bool isTreeDef(const AssetDefinition& def) {
		const auto& groups = def.placement.groups;
		return std::find(groups.begin(), groups.end(), kTreeGroup) != groups.end();
	}

	double woodPerTree(const AssetDefinition& def) {
		if (!def.capabilities.harvestable.has_value() || def.capabilities.harvestable->yieldDefName != "Wood") {
			return 0.0;
		}
		const HarvestableCapability& h = *def.capabilities.harvestable;
		if (h.totalResourceMax > 0) {
			return (static_cast<double>(h.totalResourceMin) + static_cast<double>(h.totalResourceMax)) * 0.5;
		}
		return (static_cast<double>(h.amountMin) + static_cast<double>(h.amountMax)) * 0.5;
	}

	FloraMeasurement measureFlora(
		world::WorldPoint									   middle,
		const geometry::Ring&								   area,
		const std::vector<geometry::Ring>&					   loaded,
		const std::vector<PlacementExecutor::PlacedHit>&	   entities,
		const std::unordered_map<std::string, FloraDefTraits>& traits,
		const CrownLookup&									   crowns
	) {
		FloraMeasurement out;
		out.areaM2 = std::abs(geometry::signedAreaSquareMeters(area));

		std::map<std::string, FloraDefMeasure> treesByDef;
		std::map<std::string, FloraDefMeasure> othersByDef;
		std::vector<Crown>					   crownOutlines;
		for (const PlacementExecutor::PlacedHit& hit : entities) {
			const PlacedEntity* entity = hit.entity;
			if (!entity->isTallOccluder) {
				continue;
			}
			const auto					traitIt = traits.find(entity->defName);
			const FloraDefTraits* const def = traitIt != traits.end() ? &traitIt->second : nullptr;
			const bool					isTree = def != nullptr && def->isTree;

			const glm::dvec2 at = world::offsetExact(middle, hit.point);
			if (geometry::pointInPolygon({toMm(at.x), toMm(at.y)}, area) != geometry::PointInPolygon::Outside) {
				FloraDefMeasure& m = (isTree ? treesByDef : othersByDef)[entity->defName];
				m.defName = entity->defName;
				m.count++;
				m.woodPerTree = def != nullptr ? def->woodPerTree : 0.0;
				if (isTree && !def->ageClassNames.empty()) {
					if (m.ageClasses.empty()) {
						for (const std::string& name : def->ageClassNames) {
							m.ageClasses.push_back({.name = name});
						}
					}
					if (entity->traits.ageClass < m.ageClasses.size()) {
						m.ageClasses[entity->traits.ageClass].count++;
					}
				}
			}

			const std::vector<geometry::Ring>* crown = isTree ? crowns(*entity) : nullptr;
			if (crown == nullptr) {
				continue;
			}
			const InstanceTransform transform(glm::vec2(at), entity->rotation, entity->scale);
			for (const geometry::Ring& ring : *crown) {
				if (ring.empty()) {
					continue;
				}
				Crown outline;
				for (const auto& p : ring) {
					const glm::dvec2 world =
						transform.toWorldPrecise(glm::dvec2{static_cast<double>(p.x) * kMillimetersToMeters, static_cast<double>(p.y) * kMillimetersToMeters});
					const geometry::Vec2i64 corner = {toMm(world.x), toMm(world.y)};
					if (outline.ring.empty()) {
						outline.box = {corner, corner};
					}
					outline.box.low = {std::min(outline.box.low.x, corner.x), std::min(outline.box.low.y, corner.y)};
					outline.box.high = {std::max(outline.box.high.x, corner.x), std::max(outline.box.high.y, corner.y)};
					outline.ring.push_back(corner);
				}
				crownOutlines.push_back(std::move(outline));
			}
		}

		const Cover cover = coverOf(area, loaded, crownOutlines);
		out.measuredAreaM2 = cover.measuredM2;
		out.canopyCover = cover.measuredM2 > 0.0 ? cover.coveredM2 / cover.measuredM2 : 0.0;
		const double perThousand = out.measuredAreaM2 > 0.0 ? kThousand / out.measuredAreaM2 : 0.0;
		double		 wood = 0.0;
		for (auto& [name, m] : treesByDef) {
			m.perThousandM2 = m.count * perThousand;
			for (FloraAgeMeasure& age : m.ageClasses) {
				age.perThousandM2 = age.count * perThousand;
			}
			m.woodPerThousandM2 = m.count * m.woodPerTree * perThousand;
			out.treeCount += m.count;
			wood += m.count * m.woodPerTree;
			out.defs.push_back(std::move(m));
		}
		for (auto& [name, m] : othersByDef) {
			m.perThousandM2 = m.count * perThousand;
			m.woodPerThousandM2 = m.count * m.woodPerTree * perThousand;
			out.otherTallOccluders.push_back(std::move(m));
		}
		out.treesPerThousandM2 = out.treeCount * perThousand;
		out.woodPerThousandM2 = wood * perThousand;
		return out;
	}

	std::vector<FloraTreeSighting> nearestTreesOfAge(
		world::WorldPoint									   near,
		const std::string&									   ageClass,
		const std::string&									   defName,
		size_t											   limit,
		const std::vector<PlacementExecutor::PlacedHit>&	   entities,
		const std::unordered_map<std::string, FloraDefTraits>& traits
	) {
		std::vector<FloraTreeSighting> found;
		for (const PlacementExecutor::PlacedHit& hit : entities) {
			const PlacedEntity* entity = hit.entity;
			if (!entity->isTallOccluder || (!defName.empty() && entity->defName != defName)) {
				continue;
			}
			const auto traitIt = traits.find(entity->defName);
			if (traitIt == traits.end() || !traitIt->second.isTree) {
				continue;
			}
			const std::vector<std::string>& names = traitIt->second.ageClassNames;
			if (entity->traits.ageClass >= names.size() || names[entity->traits.ageClass] != ageClass) {
				continue;
			}
			found.push_back({entity->defName, hit.point, ageClass, entity->traits.variant, world::distanceMeters(near, hit.point)});
		}
		const size_t kept = std::min(limit, found.size());
		std::partial_sort(found.begin(), found.begin() + static_cast<std::ptrdiff_t>(kept), found.end(), [](const FloraTreeSighting& a, const FloraTreeSighting& b) {
			return a.distance < b.distance;
		});
		found.resize(kept);
		return found;
	}

} // namespace assets
