#pragma once

// Evaluate a motion clip at a phase into per-part transforms. Pure (no rendering): the renderer
// (game or asset-manager preview) applies the resulting PartTransforms to a mesh's part vertex
// ranges. They are in the asset's meter (template) space; a caller drawing in a different space
// (a fitted preview) takes each through PartTransform::inSpace.

#include "assets/MotionDef.h"

#include <string>
#include <unordered_map>

namespace assets {

	/// Evaluate every driver of `clip` at `phase` (wrapped to [0,1)) into a PartTransform per part id.
	/// A driver's value is offset + amp * wave(freq*phase + phaseOffset); a part's drivers apply in the
	/// order the clip lists them, each onto what the earlier ones left.
	void evaluateClip(const MotionClip& clip, float phase, std::unordered_map<std::string, PartTransform>& out);

	/// What the clip does to the creature as one at `phase`: its whole-body drives (part="*") alone, in their
	/// order. Identity for a clip with none. What an outline of the rest pose is taken through.
	[[nodiscard]] PartTransform evaluateBody(const MotionClip& clip, float phase);

} // namespace assets
