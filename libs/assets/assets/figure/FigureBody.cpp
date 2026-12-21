#include "assets/figure/FigureBody.h"

#include <algorithm>
#include <cmath>

namespace assets {

	namespace {

		float termValue(const FigureBody& body, const BodyTerm& term) {
			if (term.name.empty()) {
				return term.constant;
			}
			if (!term.mixWith.empty()) {
				return std::lerp(body.value(term.name), body.value(term.mixWith), term.mixShare);
			}
			return body.value(term.name) * term.factor + term.offset;
		}

		float numberValue(const FigureBody& body, const BodyNumber& number, const BodyProportions& proportions) {
			const BodyParameters& person = body.parameters;
			const float			  sum = termValue(body, number.term) + number.girth * person.girth + number.muscle * person.muscle + number.chest * person.chest;
			switch (number.scale) {
				case BodyScale::Limb:
					return sum * proportions.limbThickness;
				case BodyScale::Trunk:
					return sum * proportions.trunkDepth;
				case BodyScale::None:
					break;
			}
			return sum;
		}

	} // namespace

	float FigureBody::value(std::string_view name) const {
		const auto found = std::ranges::find(values, name, [](const auto& entry) -> std::string_view { return entry.first; });
		return found == values.end() ? 0.0F : found->second;
	}

	FigureBody resolveBody(const FigureDef& figure, const BodyParameters& parameters) {
		const BodyProportions& proportions = figure.body.proportions;
		const SkeletonDef&	   skeleton = figure.skeleton;
		FigureBody			   body;
		body.parameters = parameters;
		body.girth = parameters.girth;
		body.reach = proportions.reach;

		const float scale = parameters.height / proportions.referenceHeight;
		const float headScale = parameters.head * (0.9F + 0.1F * scale) * proportions.headSize;
		const float legSegment = (parameters.height * parameters.legs - 0.05F) / 2.0F;
		const float thigh = legSegment * proportions.thighLength;
		const float shin = legSegment * proportions.shinLength;
		const float neck = 0.035F + 0.135F * headScale;
		const float spine = parameters.height - (thigh + shin + 0.05F) - 0.02F - neck - 0.135F * headScale;
		const float hipHalf = parameters.hips * proportions.hipWidth;
		body.headScale = headScale;
		body.headRadii = skeleton.headRadii * headScale;
		body.values = {
			{"headScale", headScale},
			{"thigh", thigh},
			{"shin", shin},
			{"neck", neck},
			{"spine", spine},
			{"upperArm", 0.27F * scale * proportions.armLength},
			{"forearm", 0.23F * scale * proportions.armLength},
			{"hand", 0.10F * scale},
			{"foot", 0.12F * scale},
			{"shoulderOffset", parameters.shoulders * proportions.shoulderWidth},
			{"hipHalf", hipHalf},
			{"hipOffset", 0.56F * hipHalf},
		};

		body.boneLengths.assign(skeleton.boneCount(), 0.0F);
		body.seamRadii.assign(skeleton.boneCount(), 0.0F);
		body.sections.assign(skeleton.boneCount(), {});
		body.boneLengths[SkeletonDef::kSpineBone] = body.value(skeleton.spineLength);
		body.boneLengths[SkeletonDef::kNeckBone] = body.value(skeleton.neckLength);
		for (size_t limb = 0; limb < skeleton.limbs.size(); ++limb) {
			for (size_t bone = 0; bone < 3; ++bone) {
				body.boneLengths[SkeletonDef::limbBone(limb, bone)] = body.value(skeleton.limbs[limb].bones[bone].length);
			}
		}

		// Named values and parts in the order written: a part reads the values named before it, which is every one it
		// names (the loader checked), so the named values go first.
		for (const NamedBodyValue& named : figure.body.named) {
			float value = 0.0F;
			if (named.between.has_value()) {
				const float first = body.value((*named.between)[0]);
				const float second = body.value((*named.between)[1]);
				const float trait = named.by == BodyTrait::Girth ? parameters.girth : named.by == BodyTrait::Muscle ? parameters.muscle : parameters.chest;
				value = std::lerp(std::min(first, second) * named.low, std::max(first, second) * named.high, trait);
			} else {
				value = numberValue(body, named.sum, proportions);
			}
			body.values.emplace_back(named.name, value);
		}

		const float spineBelow = skeleton.spineBelow;
		for (const BodyPartDef& part : figure.body.parts) {
			const std::optional<size_t> bone = skeleton.boneIndex(part.bone);
			if (!bone.has_value()) {
				continue;
			}
			for (const SectionKeyDef& key : part.keys) {
				body.sections[*bone].push_back({
					.at = key.spineShare.has_value() ? (spineBelow + *key.spineShare * spine) / (spineBelow + spine) : key.at,
					.width = numberValue(body, key.width, proportions),
					.depth = numberValue(body, key.depth, proportions),
					.forward = numberValue(body, key.forward, proportions),
					.lod = key.lod,
				});
			}
		}
		for (size_t limb = 0; limb < skeleton.limbs.size(); ++limb) {
			for (size_t bone = 0; bone < 3; ++bone) {
				body.seamRadii[SkeletonDef::limbBone(limb, bone)] = termValue(body, skeleton.limbs[limb].bones[bone].seam);
			}
		}
		return body;
	}

} // namespace assets
