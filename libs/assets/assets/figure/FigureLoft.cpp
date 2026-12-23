#include "assets/figure/FigureLoft.h"

#include "assets/ConvexFill.h"
#include "assets/DetailLevels.h"
#include "assets/figure/FigureCloth.h"
#include "assets/figure/FigureGarments.h"
#include "assets/figure/GarmentSlots.h"

#include <glm/geometric.hpp>
#include <glm/trigonometric.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <numbers>
#include <optional>
#include <ranges>
#include <utility>

namespace assets {

	namespace {

		// A bone nearer the figure's left than this takes the alternate axis for its across.
		constexpr float kLeastAcross = 0.2F;
		// A section never draws thinner than this, whatever its keys and stand-off.
		constexpr float kLeastSection = 0.004F;
		// A station this close to a stretch's end is left to the end.
		constexpr float kStationInset = 0.02F;

		float superellipse(float value, float exponent) {
			return std::copysign(std::pow(std::abs(value), 2.0F / exponent), value);
		}

		LoftSection grown(const LoftSpec& spec, const StandOff& standOff, float fraction) {
			LoftSection		   section = sectionAt(spec.keys, fraction);
			const float		   off = standOff.at(fraction);
			section.width = std::max(kLeastSection, section.width + off);
			section.depth = std::max(kLeastSection, section.depth + off);
			return section;
		}

	} // namespace

	LoftSpec makeLoftSpec(glm::vec3 start, glm::vec3 end, glm::vec3 left, glm::vec3 alternate, bool trunk) {
		LoftSpec spec;
		spec.start = start;
		spec.length = std::max(glm::length(end - start), 1.0e-6F);
		spec.along = (end - start) / spec.length;
		glm::vec3 across = left - spec.along * glm::dot(left, spec.along);
		if (glm::length(across) < kLeastAcross) {
			across = alternate - spec.along * glm::dot(alternate, spec.along);
		}
		spec.across = glm::normalize(across);
		spec.front = trunk ? glm::cross(spec.along, spec.across) : glm::cross(spec.across, spec.along);
		return spec;
	}

	LoftSection sectionAt(std::span<const SectionKey> keys, float at) {
		size_t index = 0;
		while (index + 2 < keys.size() && at > keys[index + 1].at) {
			++index;
		}
		const SectionKey& before = keys[index == 0 ? 0 : index - 1];
		const SectionKey& first = keys[index];
		const SectionKey& second = keys[index + 1];
		const SectionKey& after = keys[std::min(keys.size() - 1, index + 2)];
		const float		  span = second.at - first.at;
		const float		  share = std::clamp((at - first.at) / span, 0.0F, 1.0F);
		const float		  square = share * share;
		const float		  cube = square * share;
		const auto		  spline = [&](float SectionKey::* value) {
			   const float startTangent = &before == &first ? second.*value - first.*value : (second.*value - before.*value) / (second.at - before.at) * span;
			   const float endTangent = &after == &second ? second.*value - first.*value : (after.*value - first.*value) / (after.at - first.at) * span;
			   return (2.0F * cube - 3.0F * square + 1.0F) * (first.*value) + (cube - 2.0F * square + share) * startTangent +
					  (-2.0F * cube + 3.0F * square) * (second.*value) + (cube - square) * endTangent;
		};
		return {.width = spline(&SectionKey::width), .depth = spline(&SectionKey::depth), .forward = spline(&SectionKey::forward)};
	}

	float hipsOnTorso(const SkeletonDef& skeleton, const FigureBody& body) {
		return skeleton.spineBelow / (skeleton.spineBelow + body.boneLengths[SkeletonDef::kSpineBone]);
	}

	float StandOff::at(float fraction) const {
		return std::lerp(start, end, std::clamp((fraction - from) / (to - from), 0.0F, 1.0F));
	}

	std::span<const glm::vec2> RingShares::of(float exponent) {
		const auto found = std::ranges::find(entries, exponent, &Entry::exponent);
		if (found != entries.end()) {
			return found->shares;
		}
		Entry& entry = entries.emplace_back(Entry{.exponent = exponent, .shares = {}});
		entry.shares.reserve(static_cast<size_t>(ringPoints));
		for (int point = 0; point < ringPoints; ++point) {
			const float angle = 2.0F * std::numbers::pi_v<float> * static_cast<float>(point) / static_cast<float>(ringPoints);
			entry.shares.emplace_back(superellipse(std::sin(angle), exponent), superellipse(std::cos(angle), exponent));
		}
		return entry.shares;
	}

	LoftGeometry
	loftGeometry(const LoftSpec& spec, float from, float to, const StandOff& standOff, const LoftDetail& detail, RingShares& shares) {
		std::vector<float> stations = {from, to};
		const auto		   station = [&](float at) {
			if (at > from + kStationInset && at < to - kStationInset) {
				stations.push_back(at);
			}
		};
		for (size_t key = 0; key < spec.keys.size(); ++key) {
			station(spec.keys[key].at);
			for (int mid = 1; key + 1 < spec.keys.size() && mid <= detail.midStations; ++mid) {
				station(std::lerp(spec.keys[key].at, spec.keys[key + 1].at, static_cast<float>(mid) / static_cast<float>(detail.midStations + 1)));
			}
		}
		std::ranges::sort(stations);

		const std::span<const glm::vec2> ringPoints = shares.of(spec.exponent);

		LoftGeometry geometry;
		const size_t mostRings = stations.size() + 2 * static_cast<size_t>(detail.roundEndRings);
		geometry.rings.reserve(mostRings);
		geometry.centres.reserve(mostRings);
		const auto	 ring = [&](float at, float shrink, float push) {
			  const LoftSection section = grown(spec, standOff, at);
			  const float		mean = (section.width + section.depth) / 2.0F;
			  const glm::vec3	centre = spec.start + spec.along * (at * spec.length + push * mean) + spec.front * section.forward;
			  std::vector<glm::vec3>& points = geometry.rings.emplace_back();
			  points.reserve(ringPoints.size());
			  for (const glm::vec2 share : ringPoints) {
				  points.push_back(centre + spec.across * (section.width * shrink * share.x) + spec.front * (section.depth * shrink * share.y));
			  }
			  geometry.centres.push_back(centre);
		};
		// A rounded end's rings sit at these angles of a hemisphere: 36 and 68 degrees for two.
		const auto capAngle = [&](int index) {
			return glm::radians(4.0F + 64.0F * static_cast<float>(index + 1) / static_cast<float>(detail.roundEndRings));
		};
		if (spec.roundStart && from <= 1.0e-6F) {
			for (int index = detail.roundEndRings - 1; index >= 0; --index) {
				ring(0.0F, std::cos(capAngle(index)), -std::sin(capAngle(index)));
			}
		}
		for (const float at : stations) {
			ring(at, 1.0F, 0.0F);
		}
		if (spec.roundEnd && to >= 1.0F - 1.0e-6F) {
			for (int index = 0; index < detail.roundEndRings; ++index) {
				ring(1.0F, std::cos(capAngle(index)), std::sin(capAngle(index)));
			}
		}
		return geometry;
	}

	SurfacePoint surfaceAt(const LoftSpec& spec, const StandOff& standOff, float fraction, float bearingDegrees, float lift) {
		const LoftSection section = grown(spec, standOff, std::clamp(fraction, 0.0F, 1.0F));
		const float		  sine = std::sin(glm::radians(bearingDegrees));
		const float		  cosine = std::cos(glm::radians(bearingDegrees));
		const glm::vec3	  centre = spec.start + spec.along * (fraction * spec.length) + spec.front * section.forward;
		return {
			.point = centre + spec.across * ((section.width + lift) * superellipse(sine, spec.exponent)) +
					 spec.front * ((section.depth + lift) * superellipse(cosine, spec.exponent)),
			.normal = glm::normalize(spec.across * (sine / section.width) + spec.front * (cosine / section.depth)),
		};
	}

	FigureWorn wornGarment(const GarmentDef& garment, cedar::Color main) {
		FigureWorn worn{.garment = &garment, .colors = {main}};
		for (const GarmentColorDef& color : garment.colors | std::views::drop(1)) {
			worn.colors.push_back(color.shade.has_value() ? shaded(main, *color.shade) : color.value);
		}
		return worn;
	}

	float DressedPart::wornBetween(float from, float to) const {
		float worn = 0.0F;
		for (const PartLayer& layer : layers) {
			if (layer.standOff.from < to && layer.standOff.to > from) {
				worn = std::max({worn, layer.standOff.start, layer.standOff.end});
			}
		}
		for (const ClothLayer& layer : cloth) {
			if (layer.standOff.from < to && layer.standOff.to > from) {
				worn = std::max({worn, layer.standOff.start, layer.standOff.end});
			}
		}
		return worn;
	}

	bool DressedPart::coveredOver(const GarmentDef& inner, float from, float to) const {
		const auto covers = [&](const FigureWorn* worn, const StandOff& standOff) {
			return worn != nullptr && standOff.from <= from && standOff.to >= to && wornInside(inner, *worn->garment);
		};
		const auto bothSides = [](const GarmentSlotDef& slot) {
			return std::ranges::none_of(slot.cuts.back()->sides, [](const ClothSide& side) { return side.pieces.empty(); });
		};
		return std::ranges::any_of(layers, [&](const PartLayer& layer) { return covers(layer.worn, layer.standOff); }) ||
			   std::ranges::any_of(cloth, [&](const ClothLayer& layer) { return covers(layer.worn, layer.standOff) && bothSides(*layer.slot); });
	}

	namespace {

		// A drawing that ends on a bone's round end still covers this much of the bone.
		constexpr float kLeastCloth = 0.01F;

		/// A slot's cloth on the parts its drawings reach, not yet pushed out.
		struct SlotWear {
			std::vector<std::pair<size_t, ClothLayer>> layers;
			/// How far it goes out to clear what is under it. It is pushed out as one, so a sleeve has no step at the elbow.
			float bump = 0.0F;
		};

		bool drawnCloth(const GarmentSlotDef& slot, uint8_t level) {
			return level < slot.cuts.size() && std::ranges::any_of(slot.cuts[level]->sides, [](const ClothSide& side) { return !side.pieces.empty(); });
		}

		SlotWear slotWear(
			const GarmentSlotDef& slot, const FigureWorn& worn, const SkeletonDef& skeleton, const FigureBody& body, uint8_t level, std::span<const DressedPart> parts
		) {
			const std::optional<SlotBones> bones = slotBones(slot.slot, skeleton, body);
			if (!bones.has_value() || !drawnCloth(slot, level)) {
				return {};
			}
			const float height = slotSize(slot.slot).y;
			const auto	looseAt = [&](float y) { return std::lerp(slot.looseStart, slot.looseEnd, y / height); };
			std::vector<std::pair<size_t, ClothLayer>> layers;
			float									   under = 0.0F;
			for (size_t bone = 0; bone < bones->boneCount; ++bone) {
				const float from = std::max(slot.drawnFrom, bone == 0 ? 0.0F : bones->marks[1]);
				const float to = std::min(slot.drawnTo, bone + 1 == bones->boneCount ? height : bones->marks[1]);
				if (from >= to) {
					continue;
				}
				// The torso's template runs against its bone.
				StandOff standOff{.from = bones->fraction(bone, from), .to = bones->fraction(bone, to), .start = looseAt(from), .end = looseAt(to)};
				if (standOff.from > standOff.to) {
					std::swap(standOff.from, standOff.to);
					std::swap(standOff.start, standOff.end);
				}
				standOff.from = std::min(standOff.from, 1.0F - kLeastCloth);
				standOff.to = std::max(standOff.to, standOff.from + kLeastCloth);
				const size_t part = bones->part(skeleton, bone);
				under = std::max(under, parts[part].wornBetween(standOff.from, standOff.to));
				layers.push_back({part, {.slot = &slot, .worn = &worn, .bone = bone, .standOff = standOff, .covered = {}}});
			}
			const float bump = std::max(0.0F, under + kLayerClearance - std::min(looseAt(slot.drawnFrom), looseAt(slot.drawnTo)));
			return {.layers = std::move(layers), .bump = bump};
		}

		/// The cloth of `legs`, which hangs from the torso and stands off what that wears at the hips. What the legs wear
		/// is held by the rings it hangs in (hangOf).
		SlotWear hangWear(const GarmentSlotDef& slot, const FigureWorn& worn, const SkeletonDef& skeleton, const FigureBody& body, uint8_t level, const DressedPart& torso) {
			if (!drawnCloth(slot, level)) {
				return {};
			}
			const float hips = hipsOnTorso(skeleton, body);
			float		under = torso.wornBetween(hips - 0.01F, hips + 0.01F);
			for (const ClothLayer& inner : torso.hanging) {
				under = std::max(under, inner.standOff.start);
			}
			SlotWear wear{.layers = {}, .bump = std::max(0.0F, under + kLayerClearance - slot.looseStart)};
			wear.layers.push_back(
				{SkeletonDef::kSpineBone, {.slot = &slot, .worn = &worn, .standOff = {.from = 0.0F, .to = 1.0F, .start = slot.looseStart, .end = slot.looseEnd}, .covered = {}}}
			);
			return wear;
		}

		/// Puts a garment's drawn cloth on. Its `body` and `legs` go out together, so there is no step at the waist.
		void wearSlots(const FigureWorn& worn, const SkeletonDef& skeleton, const FigureBody& body, uint8_t level, std::vector<DressedPart>& parts) {
			std::vector<SlotWear> wears;
			float				  waist = 0.0F;
			for (const GarmentSlotDef& slot : worn.garment->slots) {
				const bool hangs = slot.slot == GarmentSlot::Legs;
				wears.push_back(hangs ? hangWear(slot, worn, skeleton, body, level, parts[SkeletonDef::kSpineBone]) : slotWear(slot, worn, skeleton, body, level, parts));
				if (hangs || slot.slot == GarmentSlot::Body) {
					waist = std::max(waist, wears.back().bump);
				}
			}
			for (SlotWear& wear : wears) {
				for (auto& [part, layer] : wear.layers) {
					const GarmentSlotDef& slot = *layer.slot;
					const bool			  hangs = slot.slot == GarmentSlot::Legs;
					const float			  bump = hangs || slot.slot == GarmentSlot::Body ? waist : wear.bump;
					layer.looseStart = slot.looseStart + bump;
					layer.looseEnd = slot.looseEnd + bump;
					layer.standOff.start += bump;
					layer.standOff.end += bump;
					(hangs ? parts[part].hanging : parts[part].cloth).push_back(std::move(layer));
				}
			}
		}

		/// Marks the cloth in a list of layers, innermost first, that the cloth over it hides.
		std::vector<WornCut> markCovered(std::vector<ClothLayer>& layers, uint8_t level) {
			std::vector<WornCut> cuts;
			for (const ClothLayer& layer : layers) {
				cuts.push_back({.cut = layer.slot->cuts[level].get(), .mirrored = layer.slot->mirrorOf.has_value()});
			}
			for (size_t layer = 0; layer < cuts.size(); ++layer) {
				layers[layer].covered = coveredCells(cuts[layer], std::span(cuts).subspan(layer + 1));
			}
			return cuts;
		}

		/// Marks the cloth on a part that cloth over it hides, and takes the skin it all hides out of the stretches.
		void leaveOutCovered(DressedPart& part, const SkeletonDef& skeleton, const FigureBody& body, uint8_t level) {
			if (part.cloth.empty()) {
				return;
			}
			const std::vector<WornCut> cuts = markCovered(part.cloth, level);

			// A part is under one slot, so its layers share the slot's bones and marks.
			const ClothLayer&		 first = part.cloth.front();
			const SlotBones			 bones = *slotBones(first.slot->slot, skeleton, body);
			std::vector<std::pair<float, float>> bare;
			for (const BareSpan& span : bareSpans(cuts)) {
				if (bones.boneAt((span.from + span.to) / 2.0F) != first.bone) {
					continue;
				}
				const float top = bones.fraction(first.bone, span.from);
				const float bottom = bones.fraction(first.bone, span.to);
				auto [from, to] = std::minmax({top, bottom});
				// A row over a round end is all at the bone's end. Any other that comes to the end leaves the round
				// part out where cloth goes round it: the cloth is open there and wouldn't hold it.
				if (to - from >= kLeastCloth) {
					const bool lowCrossed = top < bottom ? span.topCrossed : span.bottomCrossed;
					const bool highCrossed = top < bottom ? span.bottomCrossed : span.topCrossed;
					from = lowCrossed ? std::max(from, kLeastCloth / 2.0F) : from;
					to = highCrossed ? std::min(to, 1.0F - kLeastCloth / 2.0F) : to;
				} else {
					from = std::min(from, 1.0F - kLeastCloth);
					to = std::max(to, from + kLeastCloth);
				}
				bare.emplace_back(from, to);
			}
			std::ranges::sort(bare);
			std::vector<PartStretch> kept;
			for (const PartStretch& stretch : part.stretches) {
				if (part.layers[stretch.layer].worn != nullptr) {
					kept.push_back(stretch);
					continue;
				}
				const size_t before = kept.size();
				for (const auto& [from, to] : bare) {
					const PartStretch piece{.layer = stretch.layer, .from = std::max(from, stretch.from), .to = std::min(to, stretch.to)};
					if (piece.from >= piece.to) {
						continue;
					}
					if (kept.size() > before && piece.from <= kept.back().to) {
						kept.back().to = std::max(kept.back().to, piece.to);
					} else {
						kept.push_back(piece);
					}
				}
			}
			part.stretches = std::move(kept);
		}

	} // namespace

	std::vector<DressedPart>
	dressFigure(const FigureDef& figure, const FigureBody& body, std::span<const FigureWorn> outfit, float pixelsPerMeter, const ClipDef& clip) {
		std::vector<DressedPart> parts(figure.skeleton.partCount());
		const uint8_t			 level = detailLevelFor(figure.detailLevels, pixelsPerMeter);
		for (DressedPart& part : parts) {
			part.layers.push_back({.standOff = {}, .color = body.parameters.skin, .rank = 0, .worn = nullptr, .decals = nullptr});
		}
		for (size_t index = 0; index < outfit.size(); ++index) {
			const FigureWorn& worn = outfit[index];
			if (!worn.garment->wornDuring(clip)) {
				continue;
			}
			for (const GarmentPieceDef& piece : worn.garment->pieces) {
				const std::optional<size_t> boneIndex = figure.skeleton.boneIndex(piece.bone);
				if (!boneIndex.has_value() || !drawnAt(piece.lod, pixelsPerMeter)) {
					continue;
				}
				for (size_t part = 0; part < parts.size(); ++part) {
					if (figure.skeleton.partBone(part) != *boneIndex) {
						continue;
					}
					// It stands clear of the largest stand-off already on the stretch it covers.
					const float under = parts[part].wornBetween(piece.from, piece.to);
					const float bump = std::max(0.0F, under + kLayerClearance - std::min(piece.standOffStart, piece.standOffEnd));
					parts[part].layers.push_back({
						.standOff = {.from = piece.from, .to = piece.to, .start = piece.standOffStart + bump, .end = piece.standOffEnd + bump},
						.color = worn.colors[piece.color],
						.rank = static_cast<int>(index + 1) * 10 + piece.over,
						.worn = &worn,
						.decals = &piece.decals,
					});
				}
			}
			wearSlots(worn, figure.skeleton, body, level, parts);
		}
		// A shell lies on everything the outfit puts on its stretch, but for a garment over it that covers it whole.
		for (const FigureWorn& worn : outfit) {
			if (!worn.garment->wornDuring(clip)) {
				continue;
			}
			for (const GarmentShellDef& shell : worn.garment->shells) {
				const std::optional<size_t> boneIndex = figure.skeleton.boneIndex(shell.bone);
				if (!boneIndex.has_value() || !drawnAt(shell.lod, pixelsPerMeter)) {
					continue;
				}
				for (size_t part = 0; part < parts.size(); ++part) {
					if (figure.skeleton.partBone(part) != *boneIndex || parts[part].coveredOver(*worn.garment, shell.from, shell.to)) {
						continue;
					}
					const float off = parts[part].wornBetween(shell.from, shell.to) + shell.standOff;
					parts[part].shells.push_back({
						.standOff = {.from = shell.from, .to = shell.to, .start = off, .end = off},
						.color = {},
						.rank = 0,
						.worn = &worn,
						.decals = &shell.decals,
					});
				}
			}
		}

		for (DressedPart& bone : parts) {
			std::vector<float> cuts;
			for (const PartLayer& layer : bone.layers) {
				cuts.push_back(layer.standOff.from);
				cuts.push_back(layer.standOff.to);
			}
			std::ranges::sort(cuts);
			cuts.erase(std::unique(cuts.begin(), cuts.end()), cuts.end());
			for (size_t cut = 0; cut + 1 < cuts.size(); ++cut) {
				const float middle = (cuts[cut] + cuts[cut + 1]) / 2.0F;
				size_t		top = 0;
				for (size_t layer = 1; layer < bone.layers.size(); ++layer) {
					const PartLayer& candidate = bone.layers[layer];
					// A later layer of the same rank wins, as a later garment does.
					if (candidate.standOff.from <= middle && candidate.standOff.to >= middle && candidate.rank >= bone.layers[top].rank) {
						top = layer;
					}
				}
				if (!bone.stretches.empty() && bone.stretches.back().layer == top) {
					bone.stretches.back().to = cuts[cut + 1];
				} else {
					bone.stretches.push_back({.layer = top, .from = cuts[cut], .to = cuts[cut + 1]});
				}
			}
			leaveOutCovered(bone, figure.skeleton, body, level);
			markCovered(bone.hanging, level);
		}
		return parts;
	}

} // namespace assets
