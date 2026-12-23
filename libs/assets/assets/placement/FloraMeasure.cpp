#include "FloraMeasure.h"

#include "assets/AssetDefinition.h"
#include "assets/placement/InstanceTransform.h"

#include <boolean/RingBoolean.h>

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

		bool contains(const FloraRect& r, double x, double y) {
			return x >= r.minX && x < r.maxX && y >= r.minY && y < r.maxY;
		}

		double overlapArea(const FloraRect& a, const FloraRect& b) {
			const double w = std::min(a.maxX, b.maxX) - std::max(a.minX, b.minX);
			const double h = std::min(a.maxY, b.maxY) - std::max(a.minY, b.minY);
			return (w > 0.0 && h > 0.0) ? w * h : 0.0;
		}

		std::int64_t toMm(double meters) {
			return std::llround(meters * kThousand);
		}

		struct BoxMm {
			geometry::Vec2i64 low;
			geometry::Vec2i64 high;
		};

		// A crown's outline in millimetres from the rect's low corner, and its box.
		struct Crown {
			geometry::Ring ring;
			BoxMm		   box;
		};

		// The fraction of the areas (disjoint boxes, in the crowns' frame) under the union of the crowns.
		double coveredFraction(const std::vector<BoxMm>& areas, const std::vector<Crown>& crowns) {
			double						measured = 0.0;
			double						covered = 0.0;
			std::vector<geometry::Ring> over;
			for (const BoxMm& area : areas) {
				for (std::int64_t lowY = area.low.y; lowY < area.high.y; lowY += kTileMm) {
					for (std::int64_t lowX = area.low.x; lowX < area.high.x; lowX += kTileMm) {
						const std::int64_t	 highX = std::min(lowX + kTileMm, area.high.x);
						const std::int64_t	 highY = std::min(lowY + kTileMm, area.high.y);
						const geometry::Ring tile{{lowX, lowY}, {highX, lowY}, {highX, highY}, {lowX, highY}};
						measured += geometry::signedAreaSquareMeters(tile);
						over.clear();
						for (const Crown& crown : crowns) {
							if (crown.box.low.x < highX && crown.box.high.x > lowX && crown.box.low.y < highY && crown.box.high.y > lowY) {
								over.push_back(crown.ring);
							}
						}
						if (over.empty()) {
							continue;
						}
						for (const geometry::RegionPolygon& piece : geometry::regionOfFills({over, {tile}}, {})) {
							covered += geometry::signedAreaSquareMeters(piece.outer);
							for (const geometry::Ring& hole : piece.holes) {
								covered += geometry::signedAreaSquareMeters(hole); // clockwise, so negative
							}
						}
					}
				}
			}
			return measured > 0.0 ? covered / measured : 0.0;
		}

	} // namespace

	bool floraPointWithinWorld(float x, float y) {
		return std::isfinite(x) && std::isfinite(y) && std::abs(x) <= kFloraMaxCoordMeters && std::abs(y) <= kFloraMaxCoordMeters;
	}

	bool floraRectWithinLimits(const FloraRect& rect) {
		if (!floraPointWithinWorld(rect.minX, rect.minY) || !floraPointWithinWorld(rect.maxX, rect.maxY)) {
			return false;
		}
		const float width = rect.maxX - rect.minX;
		const float height = rect.maxY - rect.minY;
		return width > 0.0F && height > 0.0F && width <= kFloraMaxSpanMeters && height <= kFloraMaxSpanMeters;
	}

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
		world::WorldPoint									   origin,
		const FloraRect&									   rect,
		const std::vector<FloraRect>&						   loadedAreas,
		const std::vector<PlacementExecutor::PlacedHit>&	   entities,
		const std::unordered_map<std::string, FloraDefTraits>& traits,
		const CrownLookup&									   crowns
	) {
		if (!floraRectWithinLimits(rect)) {
			return {};
		}
		FloraMeasurement out;
		out.rect = rect;
		out.rectAreaM2 = rect.area();

		const auto fromRect = [&rect](double x, double y) {
			return geometry::Vec2i64{toMm(x - static_cast<double>(rect.minX)), toMm(y - static_cast<double>(rect.minY))};
		};
		std::vector<BoxMm> areas;
		for (const FloraRect& area : loadedAreas) {
			out.measuredAreaM2 += overlapArea(rect, area);
			areas.push_back(
				{fromRect(std::max(area.minX, rect.minX), std::max(area.minY, rect.minY)),
				 fromRect(std::min(area.maxX, rect.maxX), std::min(area.maxY, rect.maxY))}
			);
		}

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

			const glm::dvec2 at = world::offsetExact(origin, hit.point);
			const double	 x = at.x;
			const double	 y = at.y;
			const bool	 counted = contains(rect, x, y) &&
								 std::any_of(loadedAreas.begin(), loadedAreas.end(), [&](const FloraRect& a) { return contains(a, x, y); });
			if (counted) {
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
					const geometry::Vec2i64 corner = fromRect(world.x, world.y);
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

		out.canopyCover = coveredFraction(areas, crownOutlines);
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
		world::WorldPoint									   origin,
		glm::vec2											   near,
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
			const glm::dvec2 at = world::offsetExact(origin, hit.point);
			const double	 dx = at.x - near.x;
			const double	 dy = at.y - near.y;
			found.push_back({entity->defName, glm::vec2(at), ageClass, entity->traits.variant, std::sqrt(dx * dx + dy * dy)});
		}
		const size_t kept = std::min(limit, found.size());
		std::partial_sort(found.begin(), found.begin() + static_cast<std::ptrdiff_t>(kept), found.end(), [](const FloraTreeSighting& a, const FloraTreeSighting& b) {
			return a.distance < b.distance;
		});
		found.resize(kept);
		return found;
	}

} // namespace assets
