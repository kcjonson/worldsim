#include "FieldStore.h"

#include <construction/ConstructionValidator.h>
#include <construction/ConstructionWorld.h>
#include <construction/StructureFrame.h>
#include <core/Vec2i64.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <utility>

namespace fields {

	namespace {

		constexpr const char* kNoSuchField = "there is no such field";

		double perimeterMeters(const geometry::Ring& ring) {
			double millimeters = 0.0;
			for (std::size_t corner = 0; corner < ring.size(); ++corner) {
				const geometry::Vec2i64 run = ring[(corner + 1) % ring.size()] - ring[corner];
				millimeters += std::sqrt(geometry::dot(run, run).toDouble());
			}
			return millimeters / static_cast<double>(geometry::kMillimetersPerMeter);
		}

		std::string rowRefusal(std::int32_t rowMillidegrees) {
			return rowMillidegrees >= 0 && rowMillidegrees < kHalfTurnMillidegrees ? std::string()
																				   : "the row direction must be from 0 up to 180 degrees";
		}

	} // namespace

	std::string nameGiven(FieldId id) {
		return "Field " + std::to_string(id);
	}

	const Field* FieldStore::get(FieldId id) const {
		const auto found = std::ranges::lower_bound(records, id, {}, &Field::id);
		return found != records.end() && found->id == id ? &*found : nullptr;
	}

	Field* FieldStore::find(FieldId id) {
		const auto found = std::ranges::lower_bound(records, id, {}, &Field::id);
		return found != records.end() && found->id == id ? &*found : nullptr;
	}

	std::string FieldStore::shapeRefusal(const geometry::Ring& ring) const {
		using construction::ValidationCode;
		const construction::OutlineLimits& limits = rules.outline;
		ValidationCode					   code = ValidationCode::Ok;
		if (ring.size() < 3) {
			code = ValidationCode::TooFewPoints;
		} else if (construction::hasTooManyPoints(ring, limits)) {
			code = ValidationCode::TooManyPoints;
		} else if (!construction::withinStructureReach(ring)) {
			code = ValidationCode::AreaTooLarge;
		} else if (construction::edgesMeeting(ring, /*closed=*/true) ||
				   construction::cornerNearEdge(ring, construction::kFoundationTouchToleranceMm)) {
			// Read in another frame, an outline nearer to itself than this could touch, and then overlap nothing.
			code = ValidationCode::SelfIntersects;
		} else if (construction::isAreaTooSmall(std::abs(geometry::signedAreaSquareMeters(ring)), perimeterMeters(ring), limits)) {
			code = ValidationCode::AreaTooSmall;
		}
		return construction::validationReason(code);
	}

	FieldStore::Added FieldStore::add(const world::Frame& frame, geometry::Ring ring, std::int32_t rowMillidegrees) {
		if (std::string refusal = shapeRefusal(ring); !refusal.empty()) {
			return {.refusal = std::move(refusal)};
		}
		if (std::string refusal = rowRefusal(rowMillidegrees); !refusal.empty()) {
			return {.refusal = std::move(refusal)};
		}
		if (geometry::signedAreaSquareMeters(ring) < 0.0) {
			std::reverse(ring.begin() + 1, ring.end()); // the first corner stays first
		}
		const FieldId	 id = next++;
		world::PointRing outline = frame.ring(ring);
		records.push_back({
			.id = id,
			.name = nameGiven(id),
			.frame = frame,
			.ring = std::move(ring),
			.outline = std::move(outline),
			.rowMillidegrees = rowMillidegrees,
		});
		++changes;
		++outlineChanges;
		return {.id = id};
	}

	std::string FieldStore::setRows(FieldId id, std::int32_t rowMillidegrees) {
		Field* field = find(id);
		if (field == nullptr) {
			return kNoSuchField;
		}
		if (std::string refusal = rowRefusal(rowMillidegrees); !refusal.empty()) {
			return refusal;
		}
		if (field->rowMillidegrees != rowMillidegrees) {
			field->rowMillidegrees = rowMillidegrees;
			++changes;
		}
		return {};
	}

	std::string FieldStore::rename(FieldId id, const std::string& name) {
		Field* field = find(id);
		if (field == nullptr) {
			return kNoSuchField;
		}
		if (name.find_first_not_of(" \t\r\n") == std::string::npos) {
			return "a field needs a name";
		}
		if (field->name != name) {
			field->name = name;
			++changes;
		}
		return {};
	}

	std::string FieldStore::setCrop(FieldId id, std::uint32_t crop) {
		Field* field = find(id);
		if (field == nullptr) {
			return kNoSuchField;
		}
		if (field->crop != crop) {
			field->crop = crop;
			++changes;
		}
		return {};
	}

	std::string FieldStore::remove(FieldId id) {
		const Field* field = find(id);
		if (field == nullptr) {
			return kNoSuchField;
		}
		records.erase(records.begin() + (field - records.data()));
		++changes;
		++outlineChanges;
		return {};
	}

	void FieldStore::setEntity(FieldId id, ecs::EntityID entity) {
		if (Field* field = find(id); field != nullptr) {
			field->entity = entity;
			++changes;
		}
	}

} // namespace fields
