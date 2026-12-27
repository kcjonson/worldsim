#include "assets/figure/GarmentPicture.h"

#include "assets/AssetRegistry.h"
#include "assets/ConvexFill.h"
#include "assets/DetailLevels.h"
#include "assets/StrokeBands.h"
#include "assets/ViewProjection.h"
#include "assets/figure/FigureCloth.h"
#include "assets/figure/FigureGarments.h"
#include "assets/figure/FigureHead.h"
#include "assets/figure/FigureLoft.h"
#include "assets/figure/FigurePose.h"
#include "assets/figure/FigureRings.h"
#include "assets/figure/GarmentCut.h"
#include "assets/figure/GarmentSlots.h"
#include "assets/figure/HeadCloth.h"

#include <cedar/vector/MeshBounds.h>

#include <glm/common.hpp>
#include <glm/vec3.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <limits>
#include <memory>
#include <numbers>
#include <optional>
#include <set>
#include <utility>
#include <vector>

namespace assets {

	namespace {

		// Far enough out that a sleeve is clear of the body.
		constexpr float kArmsOut = 17.0F;
		// The inside of a back is the figure's shade this many times over.
		constexpr float kInsideShades = 3.0F;
		// A pair of gloves lies this far apart, in metres.
		constexpr float kHandsApart = 0.05F;
		// A shoulder out past the trunk is set by the trunk this far in from its side, in metres, or by the middle of a
		// trunk too narrow for that.
		constexpr float kPastTrunk = 0.03F;
		// A row at each place down a body (GarmentSlots.h), and none between.
		constexpr int kMostClothSteps = 1;
		// Up to this density a row of cloth is painted whole, not cell by cell.
		constexpr float kWholeRowsTo = 24.0F;
		// Pixels: a hollow in a cloth's edge this deep on average is not seen filled in.
		constexpr float kOutlineHollow = 0.15F;

		/// In painting order.
		enum class PictureLayer : uint8_t { Leg, Skirt, Trunk, Arm, Hand, Foot, Head, Over };

		/// One piece of a garment in its picture. Every piece's rims are painted first, then the inside of every piece, then the
		/// pieces by layer: a sleeve runs on into a shirt with no line across it, and what shows in a collar is the back's inside.
		struct PicturePiece {
			PictureLayer	  layer = PictureLayer::Trunk;
			size_t			  side = kLeftSide;
			std::vector<Ring> rims;
			TriangleWork	  inside;
			TriangleWork	  outside;
		};

		/// The nobody a garment is on.
		struct PictureStand {
			const FigureDef&				figure; ///< cut for the picture's one level
			const FigureBody&				body;
			const FigureWorn&				worn;
			const FigurePose&				pose;
			std::span<const FigurePartSpan> spans;
			std::span<const LoftSpec>		specs; ///< by part, with every key a bone has
			std::span<const DressedPart>	dressed;
			const FigureGarments&			garments;
			const ClipDef&					clip;
			ViewProjection					projection;
			const ViewConfig&				view;
			float							pixelsPerMeter = 0.0F;
			float							rimWidth = 0.0F;
			float							hollow = 0.0F; ///< metres: an edge this far off on average is not seen to be
			RingShares&						ringShares;
			float							insideShade = 1.0F; ///< the inside of a back, of its colour

			[[nodiscard]] LoftDetail loftDetail() const {
				return {
					.roundEndRings = figure.tessellation.roundEndRings.front(),
					.midStations = figure.tessellation.midStations.front(),
				};
			}
		};

		/// Joins a convex ring to one it is beside, when what that takes in between them is no deeper than `hollow` on average,
		/// and leaves out the corners that are nearer than that to the line past them. False when it is deeper.
		bool joinRing(std::vector<glm::vec2>& ring, std::span<const glm::vec2> next, float hollow) {
			Ring both(ring.begin(), ring.end());
			both.insert(both.end(), next.begin(), next.end());
			both = hullOf(std::move(both));
			if (both.size() < 3) {
				return false;
			}
			const Box	box = boxOf(both);
			const float slack = hollow * glm::distance(box.low, box.high);
			if (std::abs(signedArea(both)) - std::abs(signedArea(ring)) - std::abs(signedArea(next)) > slack) {
				return false;
			}
			const auto held = [&both](size_t corner) {
				const std::array around = {both[(corner + both.size() - 1) % both.size()], both[corner], both[(corner + 1) % both.size()]};
				return std::abs(signedArea(around)) * 2.0F / std::max(glm::distance(around[0], around[2]), 1.0e-6F);
			};
			while (both.size() > 3) {
				size_t least = 0;
				for (size_t corner = 1; corner < both.size(); ++corner) {
					least = held(corner) < held(least) ? corner : least;
				}
				if (held(least) >= hollow / 2.0F) {
					break;
				}
				both.erase(both.begin() + static_cast<std::ptrdiff_t>(least));
			}
			ring.assign(both.begin(), both.end());
			return true;
		}

		/// Gives a piece the outlines round `hulls`.
		void addRims(std::span<const std::vector<glm::vec2>> hulls, const PictureStand& stand, PicturePiece& piece) {
			std::vector<std::vector<glm::vec2>> joined;
			for (const std::vector<glm::vec2>& hull : hulls) {
				if (std::ranges::none_of(joined, [&](std::vector<glm::vec2>& other) { return joinRing(other, hull, stand.hollow); })) {
					joined.push_back(hull);
				}
			}
			for (const std::vector<glm::vec2>& hull : joined) {
				piece.rims.push_back(grown(hull, stand.rimWidth));
			}
		}

		/// Paints a stretch of a loft in one colour.
		void addLoft(PicturePiece& piece, const PictureStand& stand, const LoftSpec& spec, float from, float to, const StandOff& standOff, cedar::Color color) {
			const LoftGeometry					geometry = loftGeometry(spec, from, to, standOff, stand.loftDetail(), stand.ringShares);
			std::vector<std::vector<glm::vec2>> hulls;
			for (size_t ring = 0; ring + 1 < geometry.rings.size(); ++ring) {
				Ring both;
				for (const std::vector<glm::vec3>& points : {geometry.rings[ring], geometry.rings[ring + 1]}) {
					for (const glm::vec3 point : points) {
						both.push_back(projectToView(point, stand.projection));
					}
				}
				both = hullOf(std::move(both));
				if (hulls.empty() || !joinRing(hulls.back(), both, stand.hollow)) {
					hulls.emplace_back(both.begin(), both.end());
				}
			}
			addRims(hulls, stand, piece);
			for (const std::vector<glm::vec2>& hull : hulls) {
				appendConvexFill(hull, color, piece.outside);
			}
		}

		/// Paints marks on a loft.
		void addDecals(PicturePiece& piece, const PictureStand& stand, const LoftSpec& spec, const StandOff& standOff, std::span<const GarmentDecalDef> decals) {
			for (const DecalShape& shape : placeDecals({
					 .spec = spec,
					 .standOff = standOff,
					 .decals = decals,
					 .colors = stand.worn.colors,
					 .from = standOff.from,
					 .to = standOff.to,
					 .pixelsPerMeter = stand.pixelsPerMeter,
					 .view = stand.projection,
				 })) {
				cedar::TessellatedMesh line;
				appendOpenStroke(shape.points, shape.color, stand.view.lineWidthMeters(shape.width, stand.pixelsPerMeter), 0.0F, line);
				piece.outside.append(line);
			}
		}

		/// `figure` with one detail level: the fewest columns of cloth, since a picture is flat, no more rows than its places
		/// down a body, and all else as `level` has it.
		FigureDef cutForPicture(const FigureDef& figure, uint8_t level) {
			FigureDef  flat = figure;
			const auto only = [&](auto& values, size_t kept) { values = {values[kept]}; };
			only(flat.detailLevels, level);
			FigureTessellation& tessellation = flat.tessellation;
			for (std::vector<int>* values : {&tessellation.ringPoints, &tessellation.roundEndRings, &tessellation.midStations, &tessellation.lumpPoints,
											 &tessellation.coverColumns, &tessellation.coverRows}) {
				only(*values, level);
			}
			only(tessellation.clothColumns, 0);
			only(tessellation.clothSteps, level);
			tessellation.clothSteps.front() = std::min(tessellation.clothSteps.front(), kMostClothSteps);
			only(tessellation.clothCurve, level);
			return flat;
		}

		/// Standing, with the arms straight and out to the sides.
		FigurePose poseStand(const FigureDef& figure, const FigureBody& body, const ClipDef& clip, bool fromBehind) {
			FigureChannels	   channels = evaluateClip(figure, clip, 0.0F, body.girth);
			const SkeletonDef& skeleton = figure.skeleton;
			for (size_t limb = 0; limb < skeleton.limbs.size(); ++limb) {
				if (skeleton.limbs[limb].mount == skeleton.spineTopJoint) {
					channels.limbs[limb].fill({.out = kArmsOut, .lowerOut = kArmsOut});
				}
			}
			return poseFigure(figure, body, clip, channels, {}, fromBehind ? std::numbers::pi_v<float> : 0.0F, 0.0F);
		}

		std::vector<LoftSpec> specsOf(const FigureDef& figure, const FigureBody& body, const FigurePose& pose, std::span<const FigurePartSpan> spans) {
			std::vector<LoftSpec> specs;
			for (const FigurePartSpan& span : spans) {
				LoftSpec&  spec = specs.emplace_back(makeLoftSpec(span.start, span.end, pose.across, pose.front, span.trunk));
				const auto part = std::ranges::find_if(figure.body.parts, [&](const BodyPartDef& candidate) { return figure.skeleton.boneIndex(candidate.bone) == span.bone; });
				spec.keys = body.sections[span.bone];
				spec.exponent = part->exponent;
				spec.roundStart = part->roundStart;
				spec.roundEnd = part->roundEnd;
			}
			return specs;
		}

		PictureLayer layerOf(GarmentSlot slot) {
			switch (slot) {
				case GarmentSlot::Head:
					return PictureLayer::Head;
				case GarmentSlot::Body:
					return PictureLayer::Trunk;
				case GarmentSlot::Legs:
					return PictureLayer::Skirt;
				case GarmentSlot::LeftArm:
				case GarmentSlot::RightArm:
					return PictureLayer::Arm;
				case GarmentSlot::LeftHand:
				case GarmentSlot::RightHand:
					return PictureLayer::Hand;
				case GarmentSlot::LeftLeg:
				case GarmentSlot::RightLeg:
					return PictureLayer::Leg;
				case GarmentSlot::LeftFoot:
				case GarmentSlot::RightFoot:
					return PictureLayer::Foot;
			}
			return PictureLayer::Trunk;
		}

		/// Whether every corner of `ring` is in a hull, or within `slack` of it.
		bool holds(std::span<const glm::vec2> hull, std::span<const glm::vec2> ring, float slack) {
			const float turn = signedArea(hull) < 0.0F ? -1.0F : 1.0F;
			for (size_t corner = 0; corner < hull.size(); ++corner) {
				const glm::vec2 edge = hull[(corner + 1) % hull.size()] - hull[corner];
				for (const glm::vec2 point : ring) {
					const glm::vec2 to = point - hull[corner];
					if (turn * (edge.x * to.y - edge.y * to.x) < -slack * glm::length(edge)) {
						return false;
					}
				}
			}
			return true;
		}

		/// Joins each shape's patches from row to row. Cloth that lies flat has no row over another, so a shape can be painted
		/// from its top to its bottom at once.
		void joinRows(std::vector<ClothPatch>& patches, float hollow) {
			std::ranges::stable_sort(patches, {}, &ClothPatch::shape);
			std::vector<ClothPatch> joined;
			size_t					first = 0; // of the shape's in `joined`
			for (ClothPatch& patch : patches) {
				if (joined.empty() || joined.back().shape != patch.shape) {
					first = joined.size();
				}
				const auto beside = std::find_if(joined.begin() + static_cast<std::ptrdiff_t>(first), joined.end(), [&](ClothPatch& other) {
					const bool alike = !patch.stroke && !other.stroke && other.color.r == patch.color.r && other.color.g == patch.color.g && other.color.b == patch.color.b;
					return alike && joinRing(other.ring, patch.ring, hollow);
				});
				if (beside == joined.end()) {
					joined.push_back(std::move(patch));
				}
			}
			patches = std::move(joined);
		}

		/// One slot's cloth: its front, and the inside of its back where the front leaves any of a row open.
		void addSlot(
			const PictureStand& stand, GarmentSlot slot, const ClothCut& cut, bool mirrored, size_t side, const std::function<glm::vec3(SlotSide, glm::vec2)>& place,
			std::vector<PicturePiece>& pieces
		) {
			PicturePiece piece{.layer = layerOf(slot), .side = side};
			// A trunk's front joined over its rows would close its neck, and joinRows below knows a hollow.
			const JoinedPatches whole = slot == GarmentSlot::Head ? JoinedPatches::All : JoinedPatches::AlongRows;
			const auto			wrap = [&](size_t firstRow, size_t rowCount, bool inside) {
				WrappedCloth cloth = wrapCloth({
					.cut = cut,
					.firstRow = firstRow,
					.rowCount = rowCount,
					.mirrored = mirrored,
					.place = place,
					.view = stand.projection,
					.colors = stand.worn.colors,
					.keepFarSide = inside,
					.joined = stand.pixelsPerMeter <= kWholeRowsTo ? whole : JoinedPatches::None,
					.ball = slot == GarmentSlot::Head,
					.hollow = stand.hollow,
				});
				ClothFace& face = inside ? cloth.farSide : cloth.nearSide;
				TriangleWork&	 work = inside ? piece.inside : piece.outside;
				addRims(face.hulls, stand, piece);
				// A mark that runs past the shapes the outlines go round, a cuff's turned edge, has its own.
				for (const ClothPatch& patch : face.patches) {
					if (!patch.big && !patch.stroke && std::ranges::none_of(face.hulls, [&](const std::vector<glm::vec2>& hull) { return holds(hull, patch.ring, stand.hollow); })) {
						piece.rims.push_back(grown(patch.ring, stand.rimWidth));
					}
				}
				if (stand.pixelsPerMeter <= kWholeRowsTo) {
					joinRows(face.patches, stand.hollow);
				}
				appendClothEdges(face, stand.view, stand.pixelsPerMeter, nullptr, work);
				for (const ClothPatch& patch : face.patches) {
					appendConvexFill(patch.ring, inside ? shaded(patch.color, stand.insideShade) : patch.color, work);
				}
			};
			const size_t rows = cut.grid.rowCount();
			const auto	 opens = [&](size_t row) {
				const std::vector<uint8_t>& full = cut.sides[static_cast<size_t>(SlotSide::Front)].full;
				const auto					from = full.begin() + static_cast<std::ptrdiff_t>(cut.grid.cell(row, 0));
				return std::any_of(from, from + static_cast<std::ptrdiff_t>(cut.grid.columnCount()), [](uint8_t cell) { return cell == 0; });
			};
			for (size_t row = 0; row < rows;) {
				size_t end = row;
				while (end < rows && opens(end)) {
					++end;
				}
				if (end > row) {
					wrap(row, end - row, true);
				}
				row = end + 1;
			}
			wrap(0, rows, false);
			pieces.push_back(std::move(piece));
		}

		void addSlots(const PictureStand& stand, std::vector<PicturePiece>& pieces) {
			const SkeletonDef& skeleton = stand.figure.skeleton;
			const LoftSpec&	   torso = stand.specs[kTorsoPart];
			std::optional<BodySkirt>  skirt;
			const std::vector<float>* skirtRows = nullptr;
			for (const FigureHang& hang : stand.garments.hangs) {
				skirt = BodySkirt{
					.surface = surfaceOf(hang, loftOf(hang, stand.pose, torso.exponent), &torso, stand.figure, stand.body),
					.overlap = bodyFootOn(hang, stand.figure, stand.body),
				};
				skirtRows = &hang.cloth->slot->cuts.front()->grid.rows;
				addSlot(
					stand, GarmentSlot::Legs, *hang.cloth->slot->cuts.front(), false, kLeftSide,
					[&](SlotSide side, glm::vec2 at) { return skirt->surface.point(aroundBody(GarmentSlot::Legs, side, at.x, false), at.y); }, pieces
				);
			}
			// The skirt is straight between its rows, so `body` over it is too, or their edges would part.
			const auto skirtPoint = [&](SlotSide side, glm::vec2 at) {
				const float				  down = skirt->overlap * (at.y - kBodyHips) / (kBodyCrotch - kBodyHips);
				const std::vector<float>& rows = *skirtRows;
				const auto				  next = std::min(std::ranges::upper_bound(rows, down), rows.end() - 1);
				const float				  around = aroundBody(GarmentSlot::Body, side, at.x, false);
				const float				  above = *(next - 1);
				return glm::mix(skirt->surface.point(around, above), skirt->surface.point(around, *next), (down - above) / (*next - above));
			};
			std::set<GarmentSlot> added;
			for (const DressedPart& part : stand.dressed) {
				for (const ClothLayer& layer : part.cloth) {
					const GarmentSlot slot = layer.slot->slot;
					if (!added.insert(slot).second) {
						continue; // the slot's other bone
					}
					const SlotBones		  bones = *slotBones(slot, skeleton, stand.body);
					std::vector<LoftSpec> specs;
					for (size_t bone = 0; bone < bones.boneCount; ++bone) {
						specs.push_back(stand.specs[bones.part(skeleton, bone)]);
					}
					SlotSurface surface(slot, bones, specs, {.start = layer.looseStart, .end = layer.looseEnd});
					const bool	mirrored = layer.slot->mirrorOf.has_value();
					BodySkirt*	below = slot == GarmentSlot::Body && skirt.has_value() ? &*skirt : nullptr;
					addSlot(
						stand, slot, *layer.slot->cuts.front(), mirrored, bones.side,
						[&](SlotSide side, glm::vec2 at) {
							return below != nullptr && at.y > kBodyHips ? skirtPoint(side, at) : clothPoint(slot, surface, nullptr, side, at, mirrored);
						},
						pieces
					);
				}
			}
			for (const HeadClothLayer& layer : dressHead({&stand.worn, 1}, 0, stand.clip)) {
				const Ellipsoid surface{.centre = stand.pose.joints[kHeadJoint], .radii = stand.body.headRadii + layer.loose, .axes = stand.pose.headAxes};
				const float		tip = headTip(stand.figure.face, stand.pose.strength);
				addSlot(
					stand, GarmentSlot::Head, *layer.cut, false, kLeftSide,
					[&](SlotSide side, glm::vec2 at) { return surfacePoint(surface, headDirectionAt({.side = side, .at = at}, tip)); }, pieces
				);
			}
		}

		PictureLayer layerOf(const SkeletonDef& skeleton, const FigurePartSpan& span) {
			if (!span.limb.has_value()) {
				return PictureLayer::Trunk;
			}
			const bool arm = skeleton.limbs[*span.limb].mount == skeleton.spineTopJoint;
			return span.limbBone < 2 ? (arm ? PictureLayer::Arm : PictureLayer::Leg) : (arm ? PictureLayer::Hand : PictureLayer::Foot);
		}

		void addPlatesAndShells(const PictureStand& stand, std::vector<PicturePiece>& pieces) {
			for (size_t part = 0; part < stand.spans.size(); ++part) {
				const DressedPart& dressed = stand.dressed[part];
				PicturePiece	   piece{.layer = layerOf(stand.figure.skeleton, stand.spans[part]), .side = stand.spans[part].side};
				for (const PartStretch& stretch : dressed.stretches) {
					if (const PartLayer& layer = dressed.layers[stretch.layer]; layer.worn != nullptr) {
						addLoft(piece, stand, stand.specs[part], stretch.from, stretch.to, layer.standOff, layer.color);
					}
				}
				for (const PartShell& shell : dressed.shells) {
					addDecals(piece, stand, stand.specs[part], shell.standOff, shell.def->decals);
				}
				if (!piece.outside.indices.empty()) {
					pieces.push_back(std::move(piece));
				}
			}
		}

		void addCapsAndPacks(const PictureStand& stand, std::vector<PicturePiece>& pieces) {
			for (const FigureCap& cap : stand.garments.caps) {
				PicturePiece& piece = pieces.emplace_back(PicturePiece{.layer = PictureLayer::Over});
				const auto	  outline = outlineOf(cap.volume, stand.figure.tessellation.lumpPoints.front(), stand.projection);
				// Over the cloth it stands on, so its outline is too.
				appendConvexFill(grown(outline, stand.rimWidth), stand.view.outlineColor, piece.outside);
				appendConvexFill(outline, cap.color, piece.outside);
			}
			for (const FigurePack& pack : stand.garments.packs) {
				PicturePiece& piece = pieces.emplace_back(PicturePiece{.layer = PictureLayer::Over});
				LoftSpec	  spec = stand.specs[kTorsoPart];
				spec.keys = pack.keys;
				spec.exponent = pack.squareness;
				spec.roundStart = false;
				spec.roundEnd = false;
				addLoft(piece, stand, spec, pack.from, pack.to, {}, pack.color);
				addDecals(piece, stand, spec, {.from = pack.from, .to = pack.to}, pack.trim);
			}
		}

		void move(PicturePiece& piece, glm::vec2 by) {
			for (Ring& rim : piece.rims) {
				for (glm::vec2& point : rim) {
					point += by;
				}
			}
			for (TriangleWork* work : {&piece.inside, &piece.outside}) {
				for (glm::vec2& position : work->positions) {
					position += by;
				}
			}
		}

		/// Brings a pair of gloves together: worn, they are the width of a figure apart.
		void pairHands(std::vector<PicturePiece>& pieces) {
			if (!std::ranges::all_of(pieces, [](const PicturePiece& piece) { return piece.layer == PictureLayer::Hand; })) {
				return;
			}
			for (PicturePiece& piece : pieces) {
				const float sign = piece.side == kLeftSide ? 1.0F : -1.0F;
				float		inner = std::numeric_limits<float>::max();
				for (const Ring& rim : piece.rims) {
					for (const glm::vec2 point : rim) {
						inner = std::min(inner, sign * point.x);
					}
				}
				move(piece, {sign * (kHandsApart / 2.0F - inner), 0.0F});
			}
		}

		/// Lets each sleeve down until its shoulder is no higher than the trunk beside it: a round shoulder stands over the
		/// collar, more with its arm turned out, and on cloth that lies flat that is a bump with a notch by it.
		void settleArms(std::vector<PicturePiece>& pieces) {
			Ring trunk;
			for (const PicturePiece& piece : pieces) {
				if (piece.layer == PictureLayer::Trunk) {
					for (const Ring& rim : piece.rims) {
						trunk.insert(trunk.end(), rim.begin(), rim.end());
					}
				}
			}
			trunk = hullOf(std::move(trunk));
			if (trunk.size() < 3) {
				return;
			}
			const Box	box = boxOf(trunk);
			const float leftmost = box.low.x + kPastTrunk;
			const float rightmost = box.high.x - kPastTrunk;
			for (const size_t side : {kLeftSide, kRightSide}) {
				if (std::ranges::none_of(pieces, [side](const PicturePiece& piece) { return piece.layer == PictureLayer::Arm && piece.side == side; })) {
					continue;
				}
				glm::vec2 top{0.0F, std::numeric_limits<float>::max()};
				for (const PicturePiece& piece : pieces) {
					if (piece.layer == PictureLayer::Arm && piece.side == side) {
						for (const Ring& rim : piece.rims) {
							for (const glm::vec2 point : rim) {
								top = point.y < top.y ? point : top;
							}
						}
					}
				}
				const float x = leftmost < rightmost ? std::clamp(top.x, leftmost, rightmost) : (box.low.x + box.high.x) / 2.0F;
				float		beside = std::numeric_limits<float>::max();
				for (size_t corner = 0; corner < trunk.size(); ++corner) {
					const glm::vec2 from = trunk[corner];
					const glm::vec2 to = trunk[(corner + 1) % trunk.size()];
					if ((from.x <= x) != (to.x <= x)) {
						beside = std::min(beside, std::lerp(from.y, to.y, (x - from.x) / (to.x - from.x)));
					}
				}
				for (PicturePiece& piece : pieces) {
					if ((piece.layer == PictureLayer::Arm || piece.layer == PictureLayer::Hand) && piece.side == side && beside > top.y) {
						move(piece, {0.0F, beside - top.y});
					}
				}
			}
		}

		void append(const TriangleWork& from, TriangleWork& to) {
			const auto base = static_cast<uint32_t>(to.positions.size());
			to.positions.insert(to.positions.end(), from.positions.begin(), from.positions.end());
			to.colors.insert(to.colors.end(), from.colors.begin(), from.colors.end());
			for (const uint32_t index : from.indices) {
				to.indices.push_back(base + index);
			}
		}

	} // namespace

	cedar::TessellatedMesh
	buildGarmentPicture(const GarmentDef& garment, std::span<const cedar::Color> colors, const FigureDef& figure, uint8_t level, const ViewConfig& view) {
		const ClipDef* stand = figure.clip(kStandClip);
		if (stand == nullptr || level >= figure.detailLevels.size()) {
			return {};
		}
		const FigureScratch::Use			 scratch;
		const FigureDef						 flat = cutForPicture(figure, level);
		std::vector<DrawingIssue>			 reported; // when the garment loaded
		std::shared_ptr<const GarmentDef>	 cut = cutGarment(garment, flat, reported);
		const FigureWorn					 worn{.garment = cut.get(), .colors = {colors.begin(), colors.end()}};
		const std::span<const FigureWorn>	 outfit(&worn, 1);
		const FigureBody					 body = resolveBody(flat, flat.body.base);
		const float							 pixelsPerMeter = flat.detailLevels.front();
		const bool							 onlyPack = !cut->packs.empty() && cut->plates.empty() && cut->caps.empty() && cut->slots.empty();
		const FigurePose					 pose = poseStand(flat, body, *stand, onlyPack);
		const std::vector<FigurePartSpan>	 spans = figurePartSpans(flat.skeleton, pose);
		const std::vector<LoftSpec>			 specs = specsOf(flat, body, pose, spans);
		const std::vector<DressedPart>		 dressed = dressFigure(flat, body, outfit, pixelsPerMeter, *stand);
		const FigureGarments				 garments = wearGarments({
							.figure = flat, .body = body, .outfit = outfit, .dressed = dressed, .pose = pose, .spans = spans, .pixelsPerMeter = pixelsPerMeter, .clip = *stand, .steepCheats = 0.0F,
		});
		RingShares		   ringShares(flat.tessellation.ringPoints.front());
		const PictureStand on{
			.figure = flat,
			.body = body,
			.worn = worn,
			.pose = pose,
			.spans = spans,
			.specs = specs,
			.dressed = dressed,
			.garments = garments,
			.clip = *stand,
			.projection = viewProjection(Viewpoint::Front, view),
			.view = view,
			.pixelsPerMeter = pixelsPerMeter,
			.rimWidth = view.lineWidthMeters(view.outlineHalfWidthMeters(), pixelsPerMeter),
			.hollow = kOutlineHollow / pixelsPerMeter,
			.ringShares = ringShares,
			.insideShade = std::pow(figure.shade, kInsideShades),
		};
		std::vector<PicturePiece> pieces;
		addPlatesAndShells(on, pieces);
		addSlots(on, pieces);
		addCapsAndPacks(on, pieces);
		std::ranges::stable_sort(pieces, {}, &PicturePiece::layer);
		pairHands(pieces);
		settleArms(pieces);

		TriangleWork work;
		for (const PicturePiece& piece : pieces) {
			for (const Ring& rim : piece.rims) {
				appendConvexFill(rim, view.outlineColor, work);
			}
		}
		for (const PicturePiece& piece : pieces) {
			append(piece.inside, work);
		}
		for (const PicturePiece& piece : pieces) {
			append(piece.outside, work);
		}
		if (work.positions.empty() || work.positions.size() > std::numeric_limits<uint16_t>::max()) {
			return {};
		}
		const Box		box = boxOf(work.positions);
		const glm::vec2 middle = (box.low + box.high) / 2.0F;
		cedar::TessellatedMesh mesh;
		mesh.vertices.reserve(work.positions.size());
		for (const glm::vec2 position : work.positions) {
			mesh.vertices.emplace_back(position.x - middle.x, position.y - middle.y);
		}
		mesh.colors = std::move(work.colors);
		mesh.indices.reserve(work.indices.size());
		for (const uint32_t index : work.indices) {
			mesh.indices.push_back(static_cast<uint16_t>(index));
		}
		return mesh;
	}

	cedar::TessellatedMesh
	fittedGarmentPicture(AssetRegistry& registry, const std::string& garment, const std::string& material, const cedar::Rect& box, float pixelScale) {
		const AssetDefinition* def = registry.getDefinition(garment);
		if (def == nullptr || def->garment == nullptr) {
			return {};
		}
		const uint32_t				  picture = registry.garmentTemplate(garment, material);
		const cedar::TessellatedMesh* reference = registry.getTemplate(picture);
		if (reference == nullptr) {
			return {};
		}
		const cedar::Rect			 size = cedar::computeBounds(*reference);
		const float					 pixelsPerMeter = std::min(box.width / size.width, box.height / size.height) * pixelScale;
		const std::span<const float> levels = registry.detailLevels(picture);
		const uint8_t				 coarsest = referenceDetailLevel(levels);
		// The nearest level, not detailLevelFor's one below: at just under a level's density, its lines still show.
		const auto	  off = [pixelsPerMeter](float density) { return std::abs(std::log(density / pixelsPerMeter)); };
		const auto	  level = static_cast<uint8_t>(std::ranges::min_element(levels.begin() + coarsest, levels.end(), {}, off) - levels.begin());
		cedar::TessellatedMesh mesh = level == coarsest ? *reference : registry.buildTemplateLevel(picture, level).mesh.value_or(*reference);
		cedar::fitToRect(mesh, cedar::computeBounds(mesh), box);
		return mesh;
	}

} // namespace assets
