#include "FieldGeometryCache.h"

#include <cedar/vector/Tessellator.h>
#include <construction/SnapEngine.h>

#include <algorithm>
#include <utility>

namespace world_sim {

	namespace {

		cedar::Rect boundsOf(const std::vector<cedar::Vec2>& points) {
			cedar::Vec2 least = points.front();
			cedar::Vec2 most = points.front();
			for (const cedar::Vec2 point : points) {
				least = {std::min(least.x, point.x), std::min(least.y, point.y)};
				most = {std::max(most.x, point.x), std::max(most.y, point.y)};
			}
			return {least.x, least.y, most.x - least.x, most.y - least.y};
		}

		FieldGeom outlined(const fields::Field& field) {
			FieldGeom geom{.id = field.id, .frame = field.frame, .ring = field.ring};
			geom.outline = construction::metersFloatOf(field.ring);
			geom.aabb = boundsOf(geom.outline);
			cedar::TessellatedMesh mesh;
			cedar::Tessellator	   tessellator;
			if (tessellator.Tessellate(cedar::VectorPath{geom.outline, true}, mesh)) {
				geom.fillVertices = std::move(mesh.vertices);
				geom.fillIndices = std::move(mesh.indices);
			}
			return geom;
		}

	} // namespace

	void FieldGeometryCache::refresh(const fields::FieldStore& store, const std::optional<FieldRowTurn>& turning) {
		if (store.version() == builtVersion && turning == builtTurning) {
			return;
		}
		builtVersion = store.version();
		builtTurning = turning;

		std::vector<FieldGeom> kept = std::exchange(drawn, {});
		drawn.reserve(store.all().size());
		for (const fields::Field& field : store.all()) {
			const auto before = std::ranges::lower_bound(kept, field.id, {}, &FieldGeom::id);
			const bool stands =
				before != kept.end() && before->id == field.id && before->frame == field.frame && before->ring == field.ring;
			FieldGeom& geom = drawn.emplace_back(stands ? std::move(*before) : outlined(field));
			if (!stands) {
				++outlinesBuilt;
			}
			const std::int32_t rows = turning && turning->field == field.id ? turning->rowMillidegrees : field.rowMillidegrees;
			if (!stands || geom.rowMillidegrees != rows) {
				geom.rowMillidegrees = rows;
				geom.rowLines = rowLines(field.ring, rows, store.config().rowLineSpacingMeters);
				++rowsBuilt;
			}
		}
	}

} // namespace world_sim
