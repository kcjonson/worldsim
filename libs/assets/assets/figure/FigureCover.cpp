#include "assets/figure/FigureCover.h"

#include "assets/DetailLevels.h"

#include <glm/geometric.hpp>

#include <algorithm>

namespace assets {

	CoverSleeper coverSleeper(
		const FigureDef& figure, const FigureBody& body, std::span<const FigureWorn> outfit, const ClipDef& clip, const FigurePins& pins
	) {
		const SkeletonDef& skeleton = figure.skeleton;
		// The reference level: the cloth is one shape whatever level draws it.
		const uint8_t		 level = referenceDetailLevel(figure.detailLevels);
		const LoftDetail	 detail{
				.ringPoints = figure.tessellation.ringPoints[level],
				.roundEndRings = figure.tessellation.roundEndRings[level],
				.midStations = figure.tessellation.midStations[level],
		};
		const FigureChannels		   channels = evaluateClip(figure, clip, 0.0F, body.girth);
		const FigurePose			   pose = poseFigure(figure, body, clip, channels, pins, 0.0F);
		const std::vector<DressedBone> dressed = dressFigure(figure, outfit, body.parameters.skin, figure.detailLevels[level]);

		CoverSleeper sleeper{
			.hips = pose.joints[kRootJoint],
			.neck = pose.joints[kSpineTopJoint],
			.head = pose.joints[kHeadJoint],
			.restTop = pins.restTop,
		};
		const std::vector<FigurePartSpan> spans = figurePartSpans(skeleton, pose);
		for (size_t index = 0; index < spans.size(); ++index) {
			const FigurePartSpan& span = spans[index];
			CoverPart&			  part = sleeper.parts.emplace_back();
			part.neck = index == kNeckPart;
			part.from = span.start;
			part.to = span.end;
			if (span.limb.has_value()) {
				part.limb = skeleton.limbs[*span.limb].name;
				part.bone = skeleton.limbs[*span.limb].bones[span.limbBone].name;
				part.side = span.side == kLeftSide ? "left" : "right";
			} else {
				part.bone = part.neck ? skeleton.neckBone : skeleton.spineBone;
			}

			LoftSpec spec = makeLoftSpec(span.start, span.end, pose.across, pose.front, span.trunk);
			spec.keys = body.sections[span.bone];
			for (const BodyPartDef& def : figure.body.parts) {
				if (skeleton.boneIndex(def.bone) == span.bone) {
					spec.exponent = def.exponent;
					spec.roundStart = def.roundStart;
					spec.roundEnd = def.roundEnd;
				}
			}
			float worn = 0.0F;
			for (const PartLayer& layer : dressed[span.bone].layers) {
				worn = std::max({worn, layer.standOff.start, layer.standOff.end});
			}
			const LoftGeometry geometry = loftGeometry(spec, 0.0F, 1.0F, {.from = 0.0F, .to = 1.0F, .start = worn, .end = worn}, detail);
			for (size_t ring = 0; ring < geometry.rings.size(); ++ring) {
				CoverSection& section = part.sections.emplace_back();
				section.centre = geometry.centres[ring];
				section.top = section.centre.z;
				for (const glm::vec3 point : geometry.rings[ring]) {
					section.radius = std::max(section.radius, glm::distance(glm::vec2(point), glm::vec2(section.centre)));
					section.top = std::max(section.top, point.z);
				}
			}
		}
		return sleeper;
	}

} // namespace assets
