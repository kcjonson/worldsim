#include "scenes/game/dev/ConstructionStateJson.h"

#include "scenes/game/dev/DevCoordinate.h"
#include "scenes/game/dev/DevJson.h"

#include <assets/AssetRegistry.h>
#include <assets/ConstructionRegistry.h>
#include <construction/ConstructionValidator.h>
#include <construction/StructureFrame.h>

#include <cstdint>
#include <sstream>
#include <string>
#include <vector>

namespace world_sim {

	namespace {

		double toMeters(double millimeters) {
			return millimeters / static_cast<double>(geometry::kMillimetersPerMeter);
		}

		std::string idsJson(const std::vector<std::uint64_t>& ids) {
			std::string out = "[";
			for (std::size_t index = 0; index < ids.size(); ++index) {
				out += (index == 0 ? "" : ",") + std::to_string(ids[index]);
			}
			return out + "]";
		}

	} // namespace

	std::string cornersJson(const world::PointRing& ring) {
		std::ostringstream out;
		out << "[";
		for (std::size_t corner = 0; corner < ring.size(); ++corner) {
			const glm::dvec2 meters = devMetersFromLanding(ring[corner]);
			out << (corner == 0 ? "" : ",") << "{\"x\":" << jsonNumber(meters.x) << ",\"y\":" << jsonNumber(meters.y) << "}";
		}
		out << "]";
		return out.str();
	}

	std::string holesJson(const std::vector<world::PointRing>& holes) {
		std::string out = "[";
		for (std::size_t hole = 0; hole < holes.size(); ++hole) {
			out += (hole == 0 ? "" : ",") + cornersJson(holes[hole]);
		}
		return out + "]";
	}

	std::string removalsJson(const construction::ConstructionWorld& world, const BlueprintFragment& blueprintFragment) {
		std::ostringstream out;
		out << "[";
		bool first = true;
		for (const construction::FloorRemoval& removal : world.removals()) {
			const std::size_t wallsLeft =
				construction::wallsOutsideOutline(world, removal.target, world.structureFrame(removal.structure), removal.outlineRegion()).size();
			out << (first ? "" : ",") << "{\"id\":" << removal.id << ",\"target\":" << removal.target
				<< ",\"entity\":" << static_cast<unsigned long long>(removal.entity)
				<< ",\"area\":" << jsonNumber(world.removalAreaSquareMeters(removal.id)) << ",\"wallsLeft\":" << wallsLeft
				<< ",\"state\":\"" << (wallsLeft > 0 ? "waitingOnWalls" : "removing") << "\",\"corners\":" << cornersJson(removal.piece)
				<< ",\"holes\":" << holesJson(removal.pieceHoles) << ",\"outline\":" << cornersJson(removal.outline)
				<< ",\"outlineHoles\":" << holesJson(removal.outlineHoles) << ",\"wallsOrderedDown\":" << idsJson(removal.wallsOrderedDown)
				<< ",\"openingsOrderedDown\":" << idsJson(removal.openingsOrderedDown);
			if (removal.entity != ecs::kInvalidEntity) {
				out << blueprintFragment(removal.entity);
			}
			out << "}";
			first = false;
		}
		out << "]";
		return out.str();
	}

	std::string fieldsJson(const fields::FieldStore& store, const ecs::StripSystem& strips) {
		std::ostringstream out;
		out << "[";
		bool first = true;
		for (const fields::Field& field : store.all()) {
			out << (first ? "" : ",") << "{\"id\":" << field.id << ",\"name\":\"" << jsonEscape(field.name)
				<< "\",\"entity\":" << static_cast<unsigned long long>(field.entity)
				<< ",\"rowDegrees\":" << jsonNumber(field.rowMillidegrees / fields::kMillidegreesPerDegree)
				<< ",\"crop\":\"" << jsonEscape(assets::AssetRegistry::Get().getDefName(field.crop)) << "\""
				<< ",\"openStrips\":" << strips.openStrips(field.entity).size() << ",\"corners\":" << cornersJson(field.outline) << "}";
			first = false;
		}
		out << "]";
		return out.str();
	}

	std::string openingsJson(const construction::ConstructionWorld& world, const BlueprintFragment& blueprintFragment) {
		std::ostringstream out;
		out << "[";
		bool first = true;
		for (const auto& opening : world.openings()) {
			out << (first ? "" : ",");
			first = false;
			// 0 for a preset the registry does not hold.
			const assets::OpeningThickness* thickness = assets::ConstructionRegistry::Get().getOpeningThickness(opening.thicknessPreset);
			const double					thicknessMeters = thickness != nullptr ? static_cast<double>(thickness->thicknessMeters) : 0.0;
			out << "{\"id\":" << static_cast<unsigned long long>(opening.id) << ",\"type\":\"" << jsonEscape(opening.type) << "\",\"material\":\""
				<< jsonEscape(opening.material) << "\",\"thicknessPreset\":\"" << jsonEscape(opening.thicknessPreset)
				<< "\",\"thicknessMeters\":" << jsonNumber(thicknessMeters)
				<< ",\"wall\":" << static_cast<unsigned long long>(opening.segment)
				<< ",\"fractionAlongWall\":" << jsonNumber(static_cast<double>(opening.t)) << ",\"state\":\""
				<< (opening.state == construction::FoundationState::Built ? "Built" : "Blueprint") << "\",\"entity\":"
				<< static_cast<unsigned long long>(opening.entity);

			const auto* segment = world.getSegment(opening.segment);
			const auto* start = segment != nullptr ? world.getVertex(segment->v0) : nullptr;
			const auto* end = segment != nullptr ? world.getVertex(segment->v1) : nullptr;
			if (start != nullptr && end != nullptr) {
				const double			along = static_cast<double>(opening.t);
				const glm::dvec2		from = devMetersFromLanding(start->point);
				const geometry::Vec2i64 run = construction::millimetersBetween(start->point, end->point);
				out << ",\"x\":" << jsonNumber(from.x + toMeters(static_cast<double>(run.x) * along))
					<< ",\"y\":" << jsonNumber(from.y + toMeters(static_cast<double>(run.y) * along));
			}

			if (opening.entity != ecs::kInvalidEntity) {
				out << blueprintFragment(opening.entity);
			}
			out << "}";
		}
		out << "]";
		return out.str();
	}

} // namespace world_sim
