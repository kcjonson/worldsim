#include "assets/StrokeBands.h"

#include <cedar/vector/SVGLoader.h>

#include <vector>

namespace assets {

	void appendClosedStroke(std::span<const glm::vec2> ring, cedar::Color color, float width, cedar::TessellatedMesh& out) {
		cedar::LoadedSVGShape shape;
		shape.paths.emplace_back(std::vector<glm::vec2>(ring.begin(), ring.end()), true);
		shape.hasFill = false;
		shape.hasStroke = true;
		shape.strokeColor = color;
		shape.strokeWidth = width;
		cedar::appendShapeMesh(shape, out);
		out.parts.clear();
	}

} // namespace assets
