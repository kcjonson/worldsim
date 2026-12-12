#include "assets/StrokeBands.h"

#include <vector/SVGLoader.h>

#include <vector>

namespace assets {

	void appendClosedStroke(std::span<const glm::vec2> ring, Foundation::Color color, float width, renderer::TessellatedMesh& out) {
		renderer::LoadedSVGShape shape;
		shape.paths.emplace_back(std::vector<glm::vec2>(ring.begin(), ring.end()), true);
		shape.hasFill = false;
		shape.hasStroke = true;
		shape.strokeColor = color;
		shape.strokeWidth = width;
		renderer::appendShapeMesh(shape, out);
		out.parts.clear();
	}

} // namespace assets
