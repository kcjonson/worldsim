#include "assets/figure/GarmentPictureParts.h"

#include "assets/PartsAsset.h"
#include "assets/StrokeBands.h"
#include "assets/figure/FigureHead.h"

#include <glm/geometric.hpp>

#include <algorithm>
#include <cstddef>
#include <iterator>
#include <optional>
#include <ranges>
#include <span>
#include <utility>
#include <vector>

namespace assets {

	namespace {

		// At eye level a cover's rows run along the head's edge, so it takes more of them than the game's view does.
		constexpr int kCoverRowsTimes = 2;

		// A line is let go a little before it runs out of sight round the head, where it would turn along the edge.
		constexpr float kLineFacing = 0.12F;

		PictureLayer layerOf(const SkeletonDef& skeleton, const FigurePartSpan& span) {
			if (!span.limb.has_value()) {
				return PictureLayer::Trunk;
			}
			const bool arm = skeleton.limbs[*span.limb].mount == skeleton.spineTopJoint;
			return span.limbBone < 2 ? (arm ? PictureLayer::Arm : PictureLayer::Leg) : (arm ? PictureLayer::Hand : PictureLayer::Foot);
		}

		/// A helmet's cover, as the head's own drawing gives it, with the half of it that faces away as its inside.
		void addCover(const PictureStand& stand, std::vector<PicturePiece>& pieces) {
			const std::optional<HeadHelmet> helmet = helmetOf(stand.figure, {&stand.worn, 1}, stand.pixelsPerMeter, stand.clip);
			if (!helmet.has_value()) {
				return;
			}
			const FigureHead head = describeHead({
				.figure = stand.figure,
				.body = stand.body,
				.expression = *stand.figure.face.expression("content"),
				.strength = stand.pose.strength,
				.away = stand.pose.away,
				.steepCheats = stand.projection.steepCheats,
				.headAxes = stand.pose.headAxes,
				.light = stand.projection.light,
				.outlineColor = stand.view.outlineColor,
				.pixelsPerMeter = stand.pixelsPerMeter,
				.coverColumns = stand.figure.tessellation.coverColumns.front(),
				.coverRows = stand.figure.tessellation.coverRows.front() * kCoverRowsTimes,
				.helmet = &*helmet,
				.cloth = {},
			});
			const Ellipsoid volume{.centre = stand.pose.joints[kHeadJoint], .radii = head.radii, .axes = stand.pose.headAxes};
			const glm::vec3 normal = seenNormal(volume, stand.projection);
			const auto		place = [&](glm::vec3 direction) { return projectToView(surfacePoint(volume, direction), stand.projection); };

			PicturePiece& piece = pieces.emplace_back();
			piece.layer = PictureLayer::Head;
			Ring all;
			// The face is painted before the cover, and the helmet's lines after it.
			const auto cover = std::ranges::find(std::views::reverse(head.paint), HeadPaintKind::Quads, &HeadPaint::kind);
			for (const HeadPaint& paint : std::ranges::subrange(cover.base() - 1, head.paint.end())) {
				if (paint.kind == HeadPaintKind::Quads) {
					for (size_t quad = 0; quad + 3 < paint.directions.size(); quad += 4) {
						const std::span<const glm::vec3> corners = std::span(paint.directions).subspan(quad, 4);
						for (const float facing : {-1.0F, 1.0F}) {
							Ring shape;
							keptPart(corners, place, [&](glm::vec3 direction) { return facing * glm::dot(direction, normal); }, shape);
							all.insert(all.end(), shape.begin(), shape.end());
							appendConvexFill(shape, facing > 0.0F ? paint.color : shaded(paint.color, stand.insideShade), facing > 0.0F ? piece.outside : piece.inside);
						}
					}
					continue;
				}
				Ring	   run;
				const auto drawRun = [&] {
					cedar::TessellatedMesh band;
					appendOpenStroke(run, paint.color, stand.view.lineWidthMeters(paint.width, stand.pixelsPerMeter), 0.0F, band);
					piece.outside.append(band);
					run.clear();
				};
				for (const glm::vec3 direction : paint.directions) {
					if (glm::dot(direction, normal) >= kLineFacing) {
						run.push_back(place(direction));
					} else {
						drawRun();
					}
				}
				drawRun();
			}
			piece.rims.push_back(grown(convexHull(std::move(all)), stand.rimWidth));
		}

	} // namespace

	void addMeasuredPieces(const PictureStand& stand, std::vector<PicturePiece>& pieces) {
		const SkeletonDef& skeleton = stand.figure.skeleton;
		// The neck before the torso, whose top is over a collar's foot.
		std::vector<size_t> parts{kNeckPart, kTorsoPart};
		for (size_t part = 0; part < stand.spans.size(); ++part) {
			if (stand.spans[part].limb.has_value()) {
				parts.push_back(part);
			}
		}
		for (const size_t part : parts) {
			const DressedPart& dressed = stand.dressed[part];
			PicturePiece	   piece{.layer = layerOf(skeleton, stand.spans[part]), .side = stand.spans[part].side};
			const auto		   paint = [&](const LoftSpec& spec, const PartStretch& stretch) {
				const PartLayer& layer = dressed.layers[stretch.layer];
				if (layer.worn != nullptr) {
					addLoft(piece, stand, spec, stretch.from, stretch.to, layer.standOff, layer.color);
					addDecals(piece, stand, spec, layer.standOff, *layer.decals, stretch.from, stretch.to);
				}
			};
			for (const PartStretch& stretch : dressed.stretches) {
				paint(stand.specs[part], stretch);
			}
			for (const PartLayer& shell : dressed.shells) {
				addDecals(piece, stand, stand.specs[part], shell.standOff, *shell.decals, shell.standOff.from, shell.standOff.to);
			}
			if (!piece.outside.indices.empty()) {
				pieces.push_back(std::move(piece));
			}
		}
		for (const FigureHang& hang : stand.garments.hangs) {
			if (hang.def != nullptr) {
				const LoftSpec spec = loftOf(hang, stand.pose, stand.specs[kTorsoPart].exponent);
				PicturePiece&  piece = pieces.emplace_back(PicturePiece{.layer = PictureLayer::Skirt});
				addLoft(piece, stand, spec, 0.0F, 1.0F, {}, hang.color);
				addDecals(piece, stand, spec, {}, hang.def->decals, 0.0F, 1.0F);
			}
		}
		addCover(stand, pieces);
	}

} // namespace assets
