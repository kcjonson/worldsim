#include "assets/figure/FigureGarments.h"

#include "assets/ConvexFill.h"
#include "assets/ViewProjection.h"

#include <glm/geometric.hpp>
#include <glm/trigonometric.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <iterator>
#include <numbers>
#include <utility>

namespace assets {

	namespace {

		// A hang starts this far above the joint it hangs from, and at eye level over the round tops of the limbs in it,
		// which would show above it; it stands this far at least over what the trunk wears there.
		constexpr float kHangRise = 0.02F;
		constexpr float kHangClearance = 0.004F;
		// How much of the hem's flare the middle ring has.
		constexpr float kMiddleFlareShare = 0.6F;
		// The middle ring is no nearer either end of the hang than this share of it.
		constexpr float kMiddleInset = 0.15F;
		// A cap stands this far over what its bone wears at the joint.
		constexpr float kCapClearance = 0.012F;
		// A pack sinks this far into what the back wears, so it sits against it.
		constexpr float kPackSink = 0.012F;
		// A mark sits this far off its layer, is seen where its normal has more than this along the view ray, and may
		// run this far past its stretch's ends.
		constexpr float kDecalLift = 0.002F;
		constexpr float kDecalSeen = 0.03F;
		constexpr float kDecalOverrun = 0.012F;
		constexpr float kPatchSeenShare = 0.6F;
		constexpr int	kRingSteps = 24;
		// A hang is this far outside one under it, which is looked at in this many places down it.
		constexpr float kHangsApart = 0.005F;
		constexpr int	kClearStations = 24;

		// Where garments on one layer meet, the one whose place is later here lies outside.
		constexpr std::array<GarmentPlace, kGarmentPlaceNames.size()> kInnermostFirst = {
			GarmentPlace::Body, GarmentPlace::Legs, GarmentPlace::Feet, GarmentPlace::Hands, GarmentPlace::Neck,
			GarmentPlace::Face, GarmentPlace::Head, GarmentPlace::Belt, GarmentPlace::Back,
		};

		/// A garment's layer, one with none being outside every layer, and the first of its places in kInnermostFirst. Two
		/// on one layer that share no place never tie.
		std::pair<size_t, size_t> depthOf(const GarmentDef& garment) {
			const size_t layer = garment.layer.has_value() ? static_cast<size_t>(*garment.layer) : kGarmentLayerNames.size();
			const auto	 place = std::ranges::find_first_of(kInnermostFirst, garment.places);
			return {layer, static_cast<size_t>(std::distance(kInnermostFirst.begin(), place))};
		}

		/// The largest of a section's two half-sizes.
		float reachOf(const LoftSection& section) {
			return std::max(section.width, section.depth);
		}

		/// How much a ring of half-sizes `width` and `depth` and superellipse `exponent` has to grow to hold a disc of
		/// `radius` at `centre`; 1 when it holds it already.
		float growthToHold(float width, float depth, float exponent, glm::vec2 centre, float radius) {
			float most = 0.0F;
			for (int step = 0; step < 16; ++step) {
				const float		angle = 2.0F * std::numbers::pi_v<float> * static_cast<float>(step) / 16.0F;
				const glm::vec2 point = centre + glm::vec2{std::cos(angle), std::sin(angle)} * radius;
				most = std::max(most, std::pow(std::abs(point.x) / width, exponent) + std::pow(std::abs(point.y) / depth, exponent));
			}
			return most > 1.0F ? std::pow(most, 1.0F / exponent) : 1.0F;
		}

		const BodyPartDef* partDefOf(const FigureDef& figure, size_t bone) {
			for (const BodyPartDef& part : figure.body.parts) {
				if (figure.skeleton.boneIndex(part.bone) == bone) {
					return &part;
				}
			}
			return nullptr;
		}

		/// What a hang's loft is made to, measured or drawn.
		struct HangShape {
			float				 hem = 0.0F; ///< lengths of the limb's first bone from its mount
			std::array<float, 3> standOff{}; ///< of the top ring, the middle one, and the hem
			float				 flare = 1.0F;
		};

		HangShape shapeOf(const GarmentArgs& args, const GarmentHangDef& def) {
			const float hips = hipsOnTorso(args.figure.skeleton, args.body);
			const float worn = args.dressed[SkeletonDef::kSpineBone].wornBetween(hips - 0.01F, hips + 0.01F);
			const float standOff = std::max(def.standOff, worn + kHangClearance);
			return {.hem = def.hem, .standOff = {standOff, standOff, standOff}, .flare = def.flare};
		}

		/// The template's y at a drawn hang's three rings: its top, the knee or half-way to a hem above it, and its hem.
		std::array<float, 3> marksOf(const ClothLayer& cloth) {
			const float hem = cloth.slot->drawnTo;
			return {0.0F, hem > kLegsKnee ? kLegsKnee : hem / 2.0F, hem};
		}

		HangShape shapeOf(const GarmentArgs& args, const ClothLayer& cloth, size_t limb) {
			const float				   first = args.body.boneLengths[SkeletonDef::limbBone(limb, 0)];
			const float				   second = args.body.boneLengths[SkeletonDef::limbBone(limb, 1)];
			const std::array<float, 3> marks = marksOf(cloth);
			const float				   hem = marks[2];
			const float past = (hem - kLegsKnee) / (kLegsAnkle - kLegsKnee);
			return {
				.hem = hem > kLegsKnee ? 1.0F + past * second / first : hem / kLegsKnee,
				.standOff = {cloth.looseStart, std::lerp(cloth.looseStart, cloth.looseEnd, marks[1] / hem), cloth.looseEnd},
			};
		}

		FigureHang hangOf(const GarmentArgs& args, const HangShape& shape, size_t limb) {
			const SkeletonDef& skeleton = args.figure.skeleton;
			const FigurePose&  pose = args.pose;
			const size_t	   firstBone = SkeletonDef::limbBone(limb, 0);
			const size_t	   secondBone = SkeletonDef::limbBone(limb, 1);
			const float		   firstLength = args.body.boneLengths[firstBone];
			const float		   secondLength = args.body.boneLengths[secondBone];

			// A point of one side's limb `lengths` of its first bone from its mount, and how far the limb reaches round
			// it there with what it wears.
			struct LimbPoint {
				glm::vec3 point{0.0F};
				float	  radius = 0.0F;
			};
			const auto limbAt = [&](size_t side, float lengths) {
				const bool	 onFirst = lengths <= 1.0F;
				const size_t bone = onFirst ? firstBone : secondBone;
				const float	 fraction = onFirst ? lengths : std::min(1.0F, (lengths - 1.0F) * firstLength / secondLength);
				const glm::vec3 from = pose.joints[limbJoint(limb, side, onFirst ? 0 : 1)];
				const glm::vec3 to = pose.joints[limbJoint(limb, side, onFirst ? 1 : 2)];
				return LimbPoint{
					.point = glm::mix(from, to, fraction),
					.radius = reachOf(sectionAt(args.body.sections[bone], fraction)) + args.dressed[skeleton.limbPart(limb, side, onFirst ? 0 : 1)].wornBetween(fraction - 0.01F, fraction + 0.01F),
				};
			};

			const std::vector<SectionKey>& trunk = args.body.sections[SkeletonDef::kSpineBone];
			const LoftSection			   root = sectionAt(trunk, hipsOnTorso(skeleton, args.body));
			const float exponent = partDefOf(args.figure, SkeletonDef::kSpineBone)->exponent;

			FigureHang hang;
			hang.limb = limb;
			hang.hem = shape.hem;
			hang.coversSecond = shape.hem > 1.0F;
			const std::array<LimbPoint, 2> hips = {limbAt(kLeftSide, 0.0F), limbAt(kRightSide, 0.0F)};
			hang.start =
				pose.joints[kRootJoint] + pose.up * (kHangRise + std::max(hips[0].radius, hips[1].radius) * (1.0F - args.steepCheats));
			const std::array<LimbPoint, 2> knees = {limbAt(kLeftSide, 1.0F), limbAt(kRightSide, 1.0F)};
			const std::array<LimbPoint, 2> hem = {limbAt(kLeftSide, shape.hem), limbAt(kRightSide, shape.hem)};
			// Over a seated lap a hang past the knees lies along the thighs and falls from the knees, whatever the
			// shins do: its last ring stands before the knees, from their tops down to the hem.
			const bool	draped = args.clip.seated && hang.coversSecond;
			const float kneeReach = std::max(knees[0].radius, knees[1].radius) + shape.standOff[1];
			const float fall = (shape.hem - 1.0F) * firstLength;
			if (draped) {
				const glm::vec3 kneeMiddle = (knees[0].point + knees[1].point) / 2.0F;
				const glm::vec3 hipMiddle = (hips[0].point + hips[1].point) / 2.0F;
				hang.end = kneeMiddle + glm::normalize(kneeMiddle - hipMiddle) * kneeReach + glm::vec3{0.0F, 0.0F, (kneeReach - fall) / 2.0F};
				hang.fallsTo = kneeMiddle.z - fall;
			} else {
				hang.end = (hem[0].point + hem[1].point) / 2.0F;
			}
			const LoftSpec spec = makeLoftSpec(hang.start, hang.end, pose.across, pose.front, false);

			// A ring that holds both sides' limbs at one level: half their spread along each axis, the limb's reach, and
			// the stand-off, about their middle, then grown until neither side's limb is outside its curve.
			const auto holding = [&](const std::array<LimbPoint, 2>& limbs, float standOff, float flare) {
				const glm::vec3 middle = (limbs[0].point + limbs[1].point) / 2.0F;
				const glm::vec3 spread = (limbs[0].point - limbs[1].point) / 2.0F;
				const float		radius = std::max(limbs[0].radius, limbs[1].radius);
				const glm::vec3 offset = middle - spec.start;
				SectionKey		key;
				key.at = std::clamp(glm::dot(offset, spec.along) / spec.length, 0.0F, 1.0F);
				key.forward = glm::dot(offset, spec.front);
				// The ring has no shift across, so one whose limbs stand to a side is that much wider.
				const glm::vec2 centre{std::abs(glm::dot(spread, spec.across)) + std::abs(glm::dot(offset, spec.across)), std::abs(glm::dot(spread, spec.front))};
				key.width = centre.x + radius + standOff;
				key.depth = centre.y + radius + standOff;
				const float growth = flare * growthToHold(key.width, key.depth, exponent, centre, radius);
				key.width *= growth;
				key.depth *= growth;
				return key;
			};
			const float				 middleLengths = hang.coversSecond ? 1.0F : shape.hem / 2.0F;
			SectionKey				 middle = holding({limbAt(kLeftSide, middleLengths), limbAt(kRightSide, middleLengths)}, shape.standOff[1], std::lerp(1.0F, shape.flare, kMiddleFlareShare));
			middle.at = std::clamp(middle.at, kMiddleInset, 1.0F - kMiddleInset);
			SectionKey bottom = holding(draped ? knees : hem, shape.standOff[2], shape.flare);
			bottom.at = 1.0F;
			bottom.forward = 0.0F;
			if (draped) {
				bottom.depth = std::max(bottom.depth, shape.flare * (kneeReach + fall) / 2.0F);
			}
			// The top ring holds the thighs where they leave the hips, which a seated figure's stand before his trunk.
			SectionKey top = holding(hips, shape.standOff[0], 1.0F);
			top.at = 0.0F;
			top.width = std::max(top.width, root.width + shape.standOff[0]);
			top.depth = std::max(top.depth, root.depth + shape.standOff[0]);
			top.forward += root.forward / 2.0F;
			hang.keys = {top, middle, bottom};
			return hang;
		}

		/// Grows a hang's rings until its loft is clear of one under it, down to whichever hem is higher.
		void clearInner(FigureHang& hang, const FigureHang& inner, const FigurePose& pose, float exponent) {
			const LoftSpec outer = loftOf(hang, pose, exponent);
			const LoftSpec under = loftOf(inner, pose, exponent);
			for (int station = 0; station <= kClearStations; ++station) {
				const float share = static_cast<float>(station) / static_cast<float>(kClearStations);
				for (int step = 0; step < kRingSteps; ++step) {
					const float bearing = 360.0F * static_cast<float>(step) / static_cast<float>(kRingSteps);
					// What is under a seated lap is out of sight, and falls as far as each hem says.
					if (hang.fallsTo.has_value() && bearing > 90.0F && bearing < 270.0F) {
						continue;
					}
					const glm::vec3 point = surfaceAt(under, {}, share, bearing, kHangsApart).point;
					const glm::vec3 offset = point - outer.start;
					const float		at = glm::dot(offset, outer.along) / outer.length;
					if (at > 1.0F || (hang.fallsTo.has_value() && point.z < *hang.fallsTo)) {
						continue;
					}
					const LoftSection section = sectionAt(hang.keys, std::max(at, 0.0F));
					const float		  across = std::abs(glm::dot(offset, outer.across)) / section.width;
					const float		  front = std::abs(glm::dot(offset, outer.front) - section.forward) / section.depth;
					const float		  reach = std::pow(std::pow(across, exponent) + std::pow(front, exponent), 1.0F / exponent);
					if (reach <= 1.0F) {
						continue;
					}
					// As far on every side, so a deep ring doesn't get much wider for the sake of its depth.
					const float	 out = (reach - 1.0F) * glm::length(glm::vec2{across * section.width, front * section.depth}) / reach;
					const size_t above = at > hang.keys[1].at ? 1 : 0;
					for (const size_t ring : {above, above + 1}) {
						hang.keys[ring].width += out;
						hang.keys[ring].depth += out;
					}
				}
			}
		}

		/// The spheres a hang is ordered by.
		std::vector<OrderProxy> hangProxies(const FigureHang& hang, const FigurePose& pose, float exponent) {
			const LoftSpec	  spec = loftOf(hang, pose, exponent);
			const SectionKey& middle = hang.keys[1];
			const float		  top = hang.keys.front().width;
			const float		  bottom = hang.keys.back().width;
			return {
				{hang.start, 0.8F * top},
				{spec.start + spec.along * (middle.at * spec.length) + spec.front * middle.forward, 0.4F * (top + bottom)},
				{hang.end, 0.8F * bottom},
			};
		}

		FigurePack packOf(const GarmentArgs& args, const FigureWorn& worn, const GarmentPackDef& def) {
			const std::vector<SectionKey>& trunk = args.body.sections[SkeletonDef::kSpineBone];
			const float					   under = args.dressed[SkeletonDef::kSpineBone].wornBetween(def.from, def.to);
			const FigurePartSpan&		   span = args.spans[kTorsoPart];
			const LoftSpec				   spec = makeLoftSpec(span.start, span.end, args.pose.across, args.pose.front, true);

			FigurePack pack;
			pack.from = def.from;
			pack.to = def.to;
			pack.color = worn.colors[def.color];
			const cedar::Color trim = worn.colors[def.trim];
			pack.capColor = shaded(trim, def.capTone);
			pack.squareness = def.squareness;
			for (const float share : {0.0F, 0.5F, 1.0F}) {
				const float		  at = std::lerp(def.from, def.to, share);
				const LoftSection back = sectionAt(trunk, at);
				const float		  forward = back.forward - back.depth - under - def.halfDepth + kPackSink;
				pack.keys.push_back({.at = at, .width = def.halfWidth, .depth = def.halfDepth, .forward = forward});
				const glm::vec3 centre = spec.start + spec.along * (at * spec.length) + spec.front * forward;
				for (const float side : {-1.0F, 1.0F}) {
					pack.proxies.push_back({centre + spec.across * (side * def.halfWidth), def.halfDepth});
				}
			}
			const auto along = [&](float share) { return std::lerp(def.from, def.to, share); };
			if (def.ring && drawnAt(def.trimLod, args.pixelsPerMeter)) {
				pack.trim.push_back({
					.kind = DecalKind::Ring, .colorSource = DecalColorSource::Fixed, .fixedColor = trim, .width = def.ringWidth, .ringAt = along(def.ringAt), .lod = def.trimLod
				});
			}
			if (def.backLine && drawnAt(def.trimLod, args.pixelsPerMeter)) {
				GarmentDecalDef line{.kind = DecalKind::Line, .colorSource = DecalColorSource::Fixed, .fixedColor = trim, .width = def.backLineWidth, .lod = def.trimLod};
				for (int step = 0; step <= 3; ++step) {
					line.points.emplace_back(std::lerp(along(def.backLineFrom), along(def.backLineTo), static_cast<float>(step) / 3.0F), 180.0F);
				}
				pack.trim.push_back(std::move(line));
			}
			return pack;
		}

	} // namespace

	LoftSpec loftOf(const FigureHang& hang, const FigurePose& pose, float exponent) {
		LoftSpec spec = makeLoftSpec(hang.start, hang.end, pose.across, pose.front, false);
		spec.keys = hang.keys;
		spec.exponent = exponent;
		return spec;
	}

	HangSurface surfaceOf(const FigureHang& hang, const LoftSpec& loft, const LoftSpec* torso, const FigureDef& figure, const FigureBody& body) {
		std::optional<ClothRing> waist;
		if (torso != nullptr) {
			const float		  hips = hipsOnTorso(figure.skeleton, body);
			const LoftSection section = sectionAt(body.sections[SkeletonDef::kSpineBone], hips);
			waist = ClothRing(
				torso->start + torso->along * (hips * torso->length) + torso->front * section.forward, torso->across, torso->front,
				glm::vec2{section.width, section.depth} + hang.cloth->looseStart, torso->exponent
			);
		}
		return HangSurface(loft, hang.marks, waist);
	}

	float bodyFootOn(const FigureHang& hang, const FigureDef& figure, const FigureBody& body) {
		return kLegsKnee * figure.skeleton.spineBelow / body.boneLengths[SkeletonDef::limbBone(hang.limb, 0)];
	}

	std::optional<GarmentPlace> clashingPlace(const GarmentDef& first, const GarmentDef& second) {
		for (const GarmentPlace place : first.places) {
			if (std::ranges::find(second.places, place) != second.places.end() && (!hasLayers(place) || first.layer == second.layer)) {
				return place;
			}
		}
		return std::nullopt;
	}

	bool wornInside(const GarmentDef& inner, const GarmentDef& outer) {
		return depthOf(inner) < depthOf(outer);
	}

	std::vector<FigureWorn> putOn(std::vector<FigureWorn>& worn, FigureWorn garment) {
		return putOn(worn, std::move(garment), [](const FigureWorn& other) { return other.garment; });
	}

	FigureGarments wearGarments(const GarmentArgs& args) {
		const SkeletonDef& skeleton = args.figure.skeleton;
		FigureGarments	   garments;
		const auto		   legs = std::ranges::find(skeleton.limbs, skeleton.rootJoint, &SkeletonLimbDef::mount);
		const auto		   limb = static_cast<size_t>(legs - skeleton.limbs.begin());
		const auto		   hang = [&](const FigureWorn& worn, const HangShape& shape) -> FigureHang& {
			FigureHang	added = hangOf(args, shape, limb);
			const float exponent = partDefOf(args.figure, SkeletonDef::kSpineBone)->exponent;
			for (const FigureHang& inner : garments.hangs) {
				clearInner(added, inner, args.pose, exponent);
			}
			added.worn = &worn;
			added.proxies = hangProxies(added, args.pose, exponent);
			return garments.hangs.emplace_back(std::move(added));
		};
		for (const FigureWorn& worn : args.outfit) {
			const GarmentDef& garment = *worn.garment;
			if (!garment.wornDuring(args.clip)) {
				continue;
			}
			for (const GarmentHangDef& def : garment.hangs) {
				if (legs != skeleton.limbs.end() && drawnAt(def.lod, args.pixelsPerMeter)) {
					FigureHang& added = hang(worn, shapeOf(args, def));
					added.def = &def;
					added.color = worn.colors[def.color];
				}
			}
			for (const ClothLayer& cloth : args.dressed[SkeletonDef::kSpineBone].hanging) {
				if (legs != skeleton.limbs.end() && cloth.worn == &worn) {
					FigureHang& added = hang(worn, shapeOf(args, cloth, limb));
					added.cloth = &cloth;
					added.marks = marksOf(cloth);
				}
			}
			for (const GarmentPackDef& def : garment.packs) {
				if (drawnAt(def.lod, args.pixelsPerMeter)) {
					garments.packs.push_back(packOf(args, worn, def));
				}
			}
			for (const GarmentCapDef& def : garment.caps) {
				const std::optional<size_t> bone = skeleton.boneIndex(def.bone);
				if (!bone.has_value() || !drawnAt(def.lod, args.pixelsPerMeter)) {
					continue;
				}
				for (size_t part = 0; part < args.spans.size(); ++part) {
					const FigurePartSpan& span = args.spans[part];
					if (span.bone != *bone) {
						continue;
					}
					// As wide at least as the bone is at the joint with what it wears, its shape kept.
					const float needed = reachOf(sectionAt(args.body.sections[*bone], 0.0F)) + args.dressed[part].wornBetween(0.0F, 0.01F) + kCapClearance;
					const float growth = std::max(1.0F, needed / std::min(def.radii.x, def.radii.y));
					const float side = span.limb.has_value() && span.side == kRightSide ? -1.0F : 1.0F;
					garments.caps.push_back({
						.volume =
							{
								.centre = span.start + args.pose.across * (side * def.shift.x) + args.pose.front * def.shift.y + args.pose.up * def.shift.z,
								.radii = def.radii * growth,
								.axes = {args.pose.across, args.pose.front, args.pose.up},
							},
						.color = worn.colors[def.color],
						.part = part,
					});
				}
			}
		}
		return garments;
	}

	std::optional<HeadHelmet> helmetOf(const FigureDef& figure, std::span<const FigureWorn> outfit, float pixelsPerMeter, const ClipDef& clip) {
		std::optional<HeadHelmet> helmet;
		for (const FigureWorn& worn : outfit) {
			if (!worn.garment->cover.has_value() || !worn.garment->wornDuring(clip) || !drawnAt(worn.garment->cover->lod, pixelsPerMeter)) {
				continue;
			}
			const GarmentCoverDef& cover = *worn.garment->cover;
			const auto			   edge = std::ranges::find(figure.hair.edges, cover.edge, &HairEdgeDef::name);
			if (edge == figure.hair.edges.end()) {
				continue; // reported when the defs loaded (checkFigureReferences)
			}
			helmet = HeadHelmet{
				.edge = &*edge,
				.scale = cover.scale,
				.color = worn.colors[cover.color],
				.trim = worn.colors[cover.trim],
				.marks = &cover,
				.edgeLine = cover.edgeLine && drawnAt(cover.edgeLineLod, pixelsPerMeter),
				.ridge = cover.ridge && drawnAt(cover.ridgeLod, pixelsPerMeter),
				.nasal = cover.nasal && drawnAt(cover.nasalLod, pixelsPerMeter),
			};
		}
		return helmet;
	}

	std::vector<DecalShape> placeDecals(const DecalArgs& args) {
		const glm::vec3			ray = viewRay(args.view);
		std::vector<DecalShape> shapes;
		for (const GarmentDecalDef& decal : args.decals) {
			if (!drawnAt(decal.lod, args.pixelsPerMeter)) {
				continue;
			}
			const cedar::Color color = decal.colorSource == DecalColorSource::Skin	  ? args.skin
									   : decal.colorSource == DecalColorSource::Fixed ? decal.fixedColor
																					  : args.colors[decal.garmentColor];
			std::vector<glm::vec2> places = decal.points;
			if (decal.kind == DecalKind::Ring) {
				for (int step = 0; step <= kRingSteps; ++step) {
					places.emplace_back(decal.ringAt, 360.0F * static_cast<float>(step) / static_cast<float>(kRingSteps));
				}
			}
			std::vector<glm::vec2> points;
			std::vector<bool>	   seen;
			size_t				   seenCount = 0;
			for (const glm::vec2 place : places) {
				const SurfacePoint found = surfaceAt(args.spec, args.standOff, place.x, place.y, kDecalLift);
				points.push_back(projectToView(found.point, args.view));
				seen.push_back(glm::dot(found.normal, ray) > kDecalSeen && place.x >= args.from - kDecalOverrun && place.x <= args.to + kDecalOverrun);
				seenCount += seen.back() ? 1 : 0;
			}
			if (decal.kind == DecalKind::Patch) {
				if (static_cast<float>(seenCount) >= static_cast<float>(points.size()) * kPatchSeenShare) {
					shapes.push_back({.points = std::move(points), .color = color, .fill = true, .rim = decal.rim});
				}
				continue;
			}
			std::vector<glm::vec2> run;
			for (size_t point = 0; point <= points.size(); ++point) {
				if (point < points.size() && seen[point]) {
					run.push_back(points[point]);
					continue;
				}
				if (run.size() > 1) {
					shapes.push_back({.points = std::move(run), .color = color, .width = decal.width});
				}
				run.clear();
			}
		}
		return shapes;
	}

} // namespace assets
