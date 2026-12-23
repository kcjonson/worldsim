#include "assets/figure/FigureLoft.h"

#include <glm/geometric.hpp>
#include <glm/trigonometric.hpp>

#include <algorithm>
#include <cmath>
#include <numbers>

namespace assets {

	namespace {

		// A bone nearer the figure's left than this takes the alternate axis for its across.
		constexpr float kLeastAcross = 0.2F;
		// A section never draws thinner than this, whatever its keys and stand-off.
		constexpr float kLeastSection = 0.004F;
		// A station this close to a stretch's end is left to the end.
		constexpr float kStationInset = 0.02F;
		// A later layer clears the ones under it by this much.
		constexpr float kLayerClearance = 0.005F;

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

	FigureWorn wornGarment(const GarmentDef& garment, const OutfitWearDef& wear) {
		FigureWorn worn{.garment = &garment, .colors = {}};
		for (const GarmentColorDef& color : garment.colors) {
			worn.colors.push_back(color.value);
		}
		for (const GarmentColorDef& override : wear.colors) {
			if (const std::optional<size_t> index = garment.colorIndex(override.name); index.has_value()) {
				worn.colors[*index] = override.value;
			}
		}
		return worn;
	}

	float DressedBone::wornBetween(float from, float to) const {
		float worn = 0.0F;
		for (const PartLayer& layer : layers) {
			if (layer.standOff.from < to && layer.standOff.to > from) {
				worn = std::max({worn, layer.standOff.start, layer.standOff.end});
			}
		}
		return worn;
	}

	std::vector<DressedBone> dressFigure(const FigureDef& figure, std::span<const FigureWorn> outfit, cedar::Color skin, float pixelsPerMeter, const ClipDef& clip) {
		std::vector<DressedBone> bones(figure.skeleton.boneCount());
		for (DressedBone& bone : bones) {
			bone.layers.push_back({.standOff = {}, .color = skin, .rank = 0, .worn = nullptr, .decals = nullptr});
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
				DressedBone& bone = bones[*boneIndex];
				// It stands clear of the largest stand-off already on the stretch it covers.
				const float under = bone.wornBetween(piece.from, piece.to);
				const float bump = std::max(0.0F, under + kLayerClearance - std::min(piece.standOffStart, piece.standOffEnd));
				bone.layers.push_back({
					.standOff = {.from = piece.from, .to = piece.to, .start = piece.standOffStart + bump, .end = piece.standOffEnd + bump},
					.color = worn.colors[piece.color],
					.rank = static_cast<int>(index + 1) * 10 + piece.over,
					.worn = &worn,
					.decals = &piece.decals,
				});
			}
		}
		// A shell lies on everything the outfit puts on its stretch, whatever the order they are worn in.
		for (const FigureWorn& worn : outfit) {
			if (!worn.garment->wornDuring(clip)) {
				continue;
			}
			for (const GarmentShellDef& shell : worn.garment->shells) {
				const std::optional<size_t> boneIndex = figure.skeleton.boneIndex(shell.bone);
				if (!boneIndex.has_value() || !drawnAt(shell.lod, pixelsPerMeter)) {
					continue;
				}
				DressedBone& bone = bones[*boneIndex];
				const float	 off = bone.wornBetween(shell.from, shell.to) + shell.standOff;
				bone.shells.push_back({
					.standOff = {.from = shell.from, .to = shell.to, .start = off, .end = off},
					.color = {},
					.rank = 0,
					.worn = &worn,
					.decals = &shell.decals,
				});
			}
		}

		for (DressedBone& bone : bones) {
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
		}
		return bones;
	}

} // namespace assets
