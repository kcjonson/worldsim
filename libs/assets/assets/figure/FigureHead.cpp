#include "assets/figure/FigureHead.h"

#include "assets/ConvexFill.h"
#include "assets/ViewProjection.h"

#include <glm/geometric.hpp>
#include <glm/trigonometric.hpp>

#include <algorithm>
#include <cmath>
#include <initializer_list>
#include <numbers>

namespace assets {

	namespace {

		// An edge at or above this elevation is a bald one: no cover.
		constexpr float kBaldEdge = 89.5F;
		// A helmet's lines (section 4.7): the rim along its edge with a trim line on it, the ridge over its crown to the
		// nape, and the bar down over the nose.
		constexpr float kHelmetEdgeWidth = 0.024F;
		constexpr float kHelmetEdgeTrimWidth = 0.013F;
		constexpr float kHelmetRidgeWidth = 0.024F;
		constexpr float kHelmetRidgeTone = 1.25F;
		constexpr float kHelmetNapeElevation = -30.0F;
		constexpr float kHelmetNasalDrop = 32.0F;
		constexpr float kHelmetNasalWidth = 0.036F;
		constexpr float kHelmetNasalTrimWidth = 0.024F;

		float smoothStep(float low, float high, float value) {
			const float share = std::clamp((value - low) / (high - low), 0.0F, 1.0F);
			return share * share * (3.0F - 2.0F * share);
		}

		float foldBearing(float bearing) {
			const float wrapped = std::abs(std::remainder(bearing, 360.0F));
			return wrapped;
		}

		cedar::Color mixed(cedar::Color first, cedar::Color second, float share) {
			return {std::lerp(first.r, second.r, share), std::lerp(first.g, second.g, share), std::lerp(first.b, second.b, share), 1.0F};
		}

		/// A hair edge's elevation at a bearing: its rows eased with a smoothstep between neighbours.
		float edgeLow(const HairEdgeDef& edge, float bearing) {
			const float folded = foldBearing(bearing);
			for (size_t row = 0; row + 1 < edge.rows.size(); ++row) {
				if (folded <= edge.rows[row + 1].x) {
					return std::lerp(edge.rows[row].y, edge.rows[row + 1].y, smoothStep(edge.rows[row].x, edge.rows[row + 1].x, folded));
				}
			}
			return edge.rows.back().y;
		}

	} // namespace

	glm::vec3 seenNormal(const Ellipsoid& volume, const ViewConfig& view) {
		const glm::vec3 ray = viewRay(view);
		return glm::normalize(glm::vec3{
			glm::dot(ray, volume.axes[0]) / volume.radii.x, glm::dot(ray, volume.axes[1]) / volume.radii.y, glm::dot(ray, volume.axes[2]) / volume.radii.z
		});
	}

	glm::vec3 surfacePoint(const Ellipsoid& volume, glm::vec3 direction) {
		return volume.centre + volume.axes[0] * (direction.x * volume.radii.x) + volume.axes[1] * (direction.y * volume.radii.y) +
			   volume.axes[2] * (direction.z * volume.radii.z);
	}

	std::vector<glm::vec2> outlineOf(const Ellipsoid& volume, int count, const ViewConfig& view) {
		const glm::vec3 normal = seenNormal(volume, view);
		const glm::vec3 helper = std::abs(normal.x) < 0.9F ? glm::vec3{1.0F, 0.0F, 0.0F} : glm::vec3{0.0F, 1.0F, 0.0F};
		const glm::vec3 first = glm::normalize(glm::cross(normal, helper));
		const glm::vec3 second = glm::cross(normal, first);
		std::vector<glm::vec2> outline;
		outline.reserve(static_cast<size_t>(count));
		for (int point = 0; point < count; ++point) {
			const float angle = 2.0F * std::numbers::pi_v<float> * static_cast<float>(point) / static_cast<float>(count);
			outline.push_back(projectToView(surfacePoint(volume, first * std::cos(angle) + second * std::sin(angle)), view));
		}
		return outline;
	}

	glm::vec3 headDirection(float bearingDegrees, float elevationDegrees) {
		const float bearing = glm::radians(bearingDegrees);
		const float elevation = glm::radians(elevationDegrees);
		return {std::cos(elevation) * std::sin(bearing), std::cos(elevation) * std::cos(bearing), std::sin(elevation)};
	}

	float luminance(cedar::Color color) {
		return 255.0F * (0.3F * color.r + 0.59F * color.g + 0.11F * color.b);
	}

	FigureHead describeHead(const HeadArgs& args) {
		const FaceDef&		  face = args.figure.face;
		const BodyParameters& person = args.body.parameters;
		const HairStyleDef*	  style = args.figure.hair.style(person.hairStyle);
		const float			  headScale = args.body.headScale;
		const float			  features = face.featureScale;
		const cedar::Color	  skin = person.skin;
		const cedar::Color	  hair = person.hairColor;
		const cedar::Color	  rim = args.outlineColor;
		const bool			  dark = luminance(skin) < 115.0F;
		const auto			  draws = [&](float lod) { return drawnAt(lod, args.pixelsPerMeter); };

		FigureHead head;
		const HeadHelmet* helmet = args.helmet;
		head.radii = args.body.headRadii * (helmet != nullptr ? helmet->scale : 1.0F);
		head.skin = skin;

		// Where a face or edge point is painted: slid up the head while he faces the viewer (the lift).
		const float lift = face.lift * args.strength;
		const auto	at = [&](float bearing, float elevation) {
			 const glm::vec3 direction = headDirection(bearing, elevation);
			 const float	 angle = glm::radians(lift * (1.0F - smoothStep(40.0F, 105.0F, foldBearing(bearing))));
			 return glm::vec3{
				 direction.x, direction.y * std::cos(angle) - direction.z * std::sin(angle), direction.y * std::sin(angle) + direction.z * std::cos(angle)
			 };
		};
		const auto ring = [&](float bearing, float elevation, float bearingRadius, float elevationRadius, int count) {
			std::vector<glm::vec3> directions;
			for (int point = 0; point < count; ++point) {
				const float angle = 2.0F * std::numbers::pi_v<float> * static_cast<float>(point) / static_cast<float>(count);
				directions.push_back(at(bearing + bearingRadius * std::cos(angle), elevation + elevationRadius * std::sin(angle)));
			}
			return directions;
		};
		const auto fill = [&](std::vector<glm::vec3> directions, cedar::Color color, float opacity = 1.0F) {
			color.a = opacity;
			head.paint.push_back({.kind = HeadPaintKind::Fill, .directions = std::move(directions), .color = color, .width = 0.0F});
		};
		const auto line = [&](std::vector<glm::vec3> directions, cedar::Color color, float width) {
			head.paint.push_back({.kind = HeadPaintKind::Line, .directions = std::move(directions), .color = color, .width = width});
		};
		const auto through = [&](std::initializer_list<glm::vec2> points, float bearing, float elevation, float scale) {
			std::vector<glm::vec3> directions;
			for (const glm::vec2 point : points) {
				directions.push_back(at(bearing + point.x * scale, elevation + point.y * scale));
			}
			return directions;
		};

		// The fringe: an edge across the forehead is raised clear of the brows while he faces the viewer, and lowered
		// from behind, where a ball-shaped head would show forehead over the crown.
		const auto edgeAt = [&](float bearing) {
			const float low = helmet != nullptr										? edgeLow(*helmet->edge, bearing)
							  : style != nullptr && style->edge.has_value() ? edgeLow(args.figure.hair.edges[*style->edge], bearing)
																			: 90.0F;
			if (low >= kBaldEdge) {
				return low;
			}
			const float front = 1.0F - smoothStep(35.0F, 80.0F, foldBearing(bearing));
			return std::lerp(std::lerp(low, std::max(low, face.fringe), args.strength * front), std::min(low, 26.0F), args.away * front);
		};

		if (face.draws(FaceFeature::Blush, args.pixelsPerMeter) && args.expression.blush > 0.0F) {
			for (const float side : {1.0F, -1.0F}) {
				fill(ring(side * 40.0F, -15.0F, 9.5F, 6.5F, 14), mixed(skin, face.blushColor, dark ? 0.55F : 0.9F), args.expression.blush);
			}
		}

		cedar::Color browColor = shaded(hair, 0.68F);
		if (std::abs(luminance(browColor) - luminance(skin)) < 45.0F) {
			browColor = shaded(browColor, 0.5F);
		}
		for (const float side : {1.0F, -1.0F}) {
			const float bearing = side * (22.0F + (features - 1.0F) * 5.0F);
			const float elevation = 2.0F + (features - 1.0F) * 2.0F;
			if (args.expression.eye == EyeShape::Open) {
				if (face.draws(FaceFeature::EyeWhite, args.pixelsPerMeter)) {
					fill(ring(bearing, elevation, 8.0F * features, 9.0F * features, 18), face.whiteColor);
				}
				if (face.draws(FaceFeature::Iris, args.pixelsPerMeter)) {
					fill(ring(bearing - side * 0.6F, elevation - 0.8F * features, 6.2F * features, 7.6F * features, 16), face.irisColor);
				}
				if (face.draws(FaceFeature::Glint, args.pixelsPerMeter)) {
					fill(ring(bearing - 2.4F * features, elevation + 3.0F * features, 1.8F * features, 2.3F * features, 8), cedar::Color::white());
				}
				if (face.draws(FaceFeature::Lash, args.pixelsPerMeter)) {
					std::vector<glm::vec3> lash;
					for (int step = 0; step <= 12; ++step) {
						const float angle = glm::radians(15.0F * static_cast<float>(step));
						lash.push_back(at(bearing + 8.2F * features * std::cos(angle), elevation + 9.2F * features * std::sin(angle)));
					}
					line(std::move(lash), rim, 0.008F * features);
				}
			} else if (face.draws(FaceFeature::Lash, args.pixelsPerMeter)) {
				line(
					through({{-8.0F, 1.0F}, {-5.0F, -3.0F}, {0.0F, -4.5F}, {5.0F, -3.0F}, {8.0F, 1.0F}}, bearing, elevation, features), rim, 0.011F * features
				);
			}

			if (face.draws(FaceFeature::Brow, args.pixelsPerMeter)) {
				// A brow is a band of quads: a quadratic through the expression's three heights, thinning outward.
				const float			   raise = (features - 1.0F) * 9.0F;
				std::vector<glm::vec3> top;
				std::vector<glm::vec3> bottom;
				for (int step = 0; step <= 8; ++step) {
					const float share = static_cast<float>(step) / 8.0F;
					const float browBearing = side * std::lerp(9.0F + (features - 1.0F) * 2.0F, 37.0F + (features - 1.0F) * 7.0F, share);
					const float browElevation = (1.0F - share) * (1.0F - share) * args.expression.brow[0] +
												2.0F * share * (1.0F - share) * (2.0F * args.expression.brow[1] - (args.expression.brow[0] + args.expression.brow[2]) / 2.0F) +
												share * share * args.expression.brow[2] + raise;
					const float thickness = std::lerp(3.8F, 1.8F, share) * features;
					top.push_back(at(browBearing, browElevation + thickness / 2.0F));
					bottom.push_back(at(browBearing, browElevation - thickness / 2.0F));
				}
				HeadPaint& brow = head.paint.emplace_back();
				brow.kind = HeadPaintKind::Quads;
				brow.color = browColor;
				for (size_t step = 0; step + 1 < top.size(); ++step) {
					brow.directions.insert(brow.directions.end(), {top[step], top[step + 1], bottom[step + 1], bottom[step]});
				}
			}
		}

		if (face.draws(FaceFeature::Mouth, args.pixelsPerMeter)) {
			const cedar::Color mouthColor = dark ? cedar::Color{0.2F, 0.07F, 0.059F, 1.0F} : face.mouthColor;
			const float		   widen = 1.0F + (features - 1.0F) * 0.4F;
			if (args.expression.mouth == MouthShape::Smile) {
				std::vector<glm::vec3> smile;
				for (const glm::vec2 point : {glm::vec2{-11.0F, -24.0F}, {-6.0F, -28.0F}, {0.0F, -29.5F}, {6.0F, -28.0F}, {11.0F, -24.0F}}) {
					smile.push_back(at(point.x * widen, point.y + 5.0F));
				}
				line(std::move(smile), mouthColor, 0.011F);
			} else {
				fill(ring(0.0F, -23.0F, 3.6F, 2.8F, 10), mouthColor);
			}
		}

		const bool hairCover = helmet == nullptr && style != nullptr && style->edge.has_value() && draws(style->coverLod);
		if (helmet != nullptr || hairCover) {
			if (hairCover && style->shadow && draws(style->shadowLod)) {
				std::vector<glm::vec3> shadow;
				for (float bearing = -84.0F; bearing <= 84.0F; bearing += 6.0F) {
					if (edgeAt(bearing) < 89.0F) {
						shadow.push_back(at(bearing, edgeAt(bearing) - 4.0F));
					} else if (!shadow.empty()) {
						line(std::move(shadow), shaded(skin, 0.8F), 0.02F);
						shadow = {};
					}
				}
				line(std::move(shadow), shaded(skin, 0.8F), 0.02F);
			}

			// The cover: columns round the head from the edge to the crown, each a quad a row.
			const glm::vec3		   pole{0.0F, 0.0F, 1.0F};
			std::vector<glm::vec3> bottoms;
			std::vector<bool>	   covered;
			for (int column = 0; column <= args.coverColumns; ++column) {
				const float bearing = -180.0F + 360.0F * static_cast<float>(column) / static_cast<float>(args.coverColumns);
				const float low = edgeAt(bearing);
				covered.push_back(low < kBaldEdge);
				bottoms.push_back(at(bearing, low));
			}
			HeadPaint cover;
			cover.kind = HeadPaintKind::Quads;
			cover.color = helmet != nullptr ? helmet->color : hair;
			const auto toward = [&](glm::vec3 bottom, int row) {
				return glm::normalize(glm::mix(bottom, pole, static_cast<float>(row) / static_cast<float>(args.coverRows)));
			};
			for (size_t column = 0; column + 1 < bottoms.size(); ++column) {
				if (!covered[column] && !covered[column + 1]) {
					continue;
				}
				for (int row = 0; row < args.coverRows; ++row) {
					cover.directions.insert(
						cover.directions.end(),
						{toward(bottoms[column], row), toward(bottoms[column + 1], row), toward(bottoms[column + 1], row + 1), toward(bottoms[column], row + 1)}
					);
				}
			}
			head.paint.push_back(std::move(cover));

			if (helmet != nullptr) {
				const glm::vec3 brow = at(0.0F, edgeAt(0.0F));
				if (helmet->ridge) {
					std::vector<glm::vec3> ridge;
					for (int step = 0; step <= 4; ++step) {
						ridge.push_back(glm::normalize(glm::mix(brow, pole, static_cast<float>(step) / 4.0F)));
					}
					for (float elevation = 75.0F; elevation >= kHelmetNapeElevation; elevation -= 15.0F) {
						ridge.push_back(headDirection(180.0F, elevation));
					}
					line(std::move(ridge), shaded(helmet->color, kHelmetRidgeTone), kHelmetRidgeWidth);
				}
				if (helmet->edgeLine) {
					line(bottoms, rim, kHelmetEdgeWidth);
					line(bottoms, helmet->trim, kHelmetEdgeTrimWidth);
				}
				if (helmet->nasal) {
					const std::vector<glm::vec3> bar = {brow, at(0.0F, edgeAt(0.0F) - kHelmetNasalDrop / 2.0F), at(0.0F, edgeAt(0.0F) - kHelmetNasalDrop)};
					line(bar, rim, kHelmetNasalWidth);
					line(bar, helmet->trim, kHelmetNasalTrimWidth);
				}
			}
			const cedar::Color hairDark = shaded(hair, 0.6F);
			if (hairCover && style->edgeLine && draws(style->edgeLineLod)) {
				std::vector<glm::vec3> edge;
				for (size_t column = 0; column < bottoms.size(); ++column) {
					if (covered[column]) {
						edge.push_back(bottoms[column]);
					}
				}
				line(std::move(edge), hairDark, 0.007F);
			}
			if (hairCover && style->marks == HairMarks::Radial && draws(style->marksLod)) {
				const glm::vec3 centre = headDirection(180.0F, 70.0F);
				for (float bearing = -150.0F; bearing <= 180.0F; bearing += 30.0F) {
					const glm::vec3		   from = at(bearing, edgeAt(bearing));
					std::vector<glm::vec3> strand;
					for (int step = 0; step <= 6; ++step) {
						strand.push_back(glm::normalize(glm::mix(from, centre, std::lerp(0.12F, 0.62F, static_cast<float>(step) / 6.0F))));
					}
					line(std::move(strand), hairDark, 0.006F);
				}
			}
			if (hairCover && style->shine && draws(style->shineLod)) {
				// The shine stays under the light as the head turns: the light's direction in the head's own frame.
				const glm::vec3 light = glm::normalize(glm::vec3{-0.3F, -0.22F, 0.93F});
				const glm::vec3 local =
					glm::normalize(glm::vec3{glm::dot(light, args.headAxes[0]), glm::dot(light, args.headAxes[1]), glm::dot(light, args.headAxes[2])});
				const glm::vec3		   first = glm::normalize(glm::cross(local, glm::vec3{0.0F, 1.0F, 0.0F}));
				const glm::vec3		   second = glm::cross(local, first);
				std::vector<glm::vec3> shine;
				for (int point = 0; point < 14; ++point) {
					const float angle = 2.0F * std::numbers::pi_v<float> * static_cast<float>(point) / 14.0F;
					shine.push_back(glm::normalize(local + first * (0.2F * std::cos(angle)) + second * (0.08F * std::sin(angle))));
				}
				fill(std::move(shine), shaded(hair, 1.28F), 0.75F);
			}
		}

		if (helmet == nullptr && style != nullptr && style->ears && face.draws(FaceFeature::Ears, args.pixelsPerMeter)) {
			for (const float bearing : {90.0F, -90.0F}) {
				head.lumps.push_back({
					.direction = headDirection(bearing, -4.0F) * 0.97F,
					.radii = glm::vec3{0.016F, 0.026F, 0.036F} * headScale,
					.color = skin,
					.showFrom = 0.3F,
					.rimmed = true,
					.flat = true,
				});
			}
		}
		if (face.draws(FaceFeature::Nose, args.pixelsPerMeter)) {
			head.lumps.push_back({
				.direction = at(0.0F, -7.0F),
				.radii = glm::vec3{0.013F, 0.019F, 0.025F} * headScale,
				.color = shaded(skin, 0.93F),
				.showFrom = 0.0F,
				.rimmed = false,
				.flat = true,
			});
		}
		if (style != nullptr) {
			for (const HairMassDef& mass : style->masses) {
				// A mass above a helmet's edge is under it.
				if (draws(mass.lod) && (helmet == nullptr || mass.elevation < edgeLow(*helmet->edge, mass.bearing))) {
					head.lumps.push_back({
						.direction = headDirection(mass.bearing, mass.elevation) * mass.reach,
						.radii = mass.radii * headScale,
						.color = hair,
						.showFrom = 0.0F,
						.rimmed = true,
						.flat = false,
					});
				}
			}
		}
		return head;
	}

} // namespace assets
