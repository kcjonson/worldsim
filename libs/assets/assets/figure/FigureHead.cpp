#include "assets/figure/FigureHead.h"

#include "assets/ConvexFill.h"
#include "assets/PartsAsset.h"
#include "assets/ViewProjection.h"

#include <glm/geometric.hpp>
#include <glm/trigonometric.hpp>

#include <algorithm>
#include <cmath>
#include <initializer_list>
#include <numbers>
#include <span>

namespace assets {

	namespace {

		// An edge at or above this elevation is a bald one: no cover.
		constexpr float kBaldEdge = 89.5F;
		// A helmet's ridge comes over the crown and down the back of the head in steps of this many degrees.
		constexpr float kRidgeStep = 15.0F;
		// How much of the way to the face's eyeLevelFringe a higher edge comes down at eye level, so styles still differ.
		constexpr float kFringeDrop = 0.75F;
		// How far out an ear's middle is, in head radii: within the head, only its rim shows past the head's own.
		constexpr float kEarReach = 1.09F;
		// Halvings of a half circle that find where a lump's surface meets the head's: to under a tenth of a degree.
		constexpr int kMeetingSteps = 11;
		// A beard is painted in this many columns round the jaw, each this many quads from its upper edge to its lower.
		constexpr int kBeardColumns = 20;
		constexpr int kBeardRows = 4;
		// The mouth's colour on a full beard darker than this (luminance): the face's own would not show on it.
		constexpr float		   kDarkBeard = 115.0F;
		constexpr cedar::Color kMouthOnDarkBeard{0.788F, 0.541F, 0.471F, 1.0F};
		// The inside of an open mouth.
		constexpr cedar::Color kOpenMouth{0.478F, 0.184F, 0.165F, 1.0F};
		// Hair marks: a strand runs from this share of the way to its end to that share, in this many steps.
		constexpr float kWhorlStrandTo = 0.4F;
		constexpr float kStrandFrom = 0.12F;
		constexpr float kStrandTo = 0.62F;
		constexpr int	kStrandSteps = 6;
		constexpr float kMarkWidth = 0.006F;
		// A fall leaves the skull this far behind the head's centre, and with cloth over it there this far behind and below it,
		// in head scales; it ends this far off the back, past this share of the back's depth.
		constexpr float kFallBehind = 0.07F;
		constexpr float kFallBehindHelmet = 0.10F;
		constexpr float kFallBelowHelmet = 0.085F;
		constexpr float kFallBackShare = 0.72F;
		constexpr float kFallOffBack = 0.03F;
		constexpr float kFallHeadScaleDrop = 0.1F;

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

		/// The directions round the edge of an ellipsoid as the viewer sees it.
		std::vector<glm::vec3> edgeDirections(const Ellipsoid& volume, int count, const ViewProjection& view) {
			const glm::vec3		   normal = seenNormal(volume, view);
			const glm::vec3		   helper = std::abs(normal.x) < 0.9F ? glm::vec3{1.0F, 0.0F, 0.0F} : glm::vec3{0.0F, 1.0F, 0.0F};
			const glm::vec3		   first = glm::normalize(glm::cross(normal, helper));
			const glm::vec3		   second = glm::cross(normal, first);
			std::vector<glm::vec3> directions;
			directions.reserve(static_cast<size_t>(count));
			for (int point = 0; point < count; ++point) {
				const float angle = 2.0F * std::numbers::pi_v<float> * static_cast<float>(point) / static_cast<float>(count);
				directions.push_back(first * std::cos(angle) + second * std::sin(angle));
			}
			return directions;
		}

	} // namespace

	glm::vec3 seenNormal(const Ellipsoid& volume, const ViewProjection& view) {
		const glm::vec3 ray = viewRay(view);
		return glm::normalize(glm::vec3{
			glm::dot(ray, volume.axes[0]) / volume.radii.x, glm::dot(ray, volume.axes[1]) / volume.radii.y, glm::dot(ray, volume.axes[2]) / volume.radii.z
		});
	}

	glm::vec3 surfacePoint(const Ellipsoid& volume, glm::vec3 direction) {
		return volume.centre + volume.axes[0] * (direction.x * volume.radii.x) + volume.axes[1] * (direction.y * volume.radii.y) +
			   volume.axes[2] * (direction.z * volume.radii.z);
	}

	std::vector<glm::vec2> outlineOf(const Ellipsoid& volume, int count, const ViewProjection& view) {
		std::vector<glm::vec2> outline;
		outline.reserve(static_cast<size_t>(count));
		for (const glm::vec3 direction : edgeDirections(volume, count, view)) {
			outline.push_back(projectToView(surfacePoint(volume, direction), view));
		}
		return outline;
	}

	LumpSeen lumpSeen(const Ellipsoid& volume, glm::vec3 direction, glm::vec3 radii, int count, const ViewProjection& view) {
		// All in the frame where `volume` is the unit sphere.
		const glm::vec3 size = radii / volume.radii;
		const glm::vec3 pole = glm::normalize(direction);
		const glm::vec3 normal = seenNormal(volume, view);
		const float		facing = glm::dot(pole, normal);
		const auto		outsideLump = [&](glm::vec3 point) {
			 const glm::vec3 from = (point - direction) / size;
			 return glm::dot(from, from) > 1.0F;
		};

		// Where the two surfaces meet, round the pole from the side furthest from the viewer.
		const glm::vec3		   slant = pole * facing - normal;
		const glm::vec3 helper = std::abs(pole.z) < 0.9F ? glm::vec3{0.0F, 0.0F, 1.0F} : glm::vec3{1.0F, 0.0F, 0.0F};
		const glm::vec3		   away = glm::normalize(glm::length(slant) > 1.0e-3F ? slant : glm::cross(pole, helper));
		const glm::vec3		   side = glm::cross(pole, away);
		std::vector<glm::vec3> meeting;
		meeting.reserve(static_cast<size_t>(count));
		for (int point = 0; point < count; ++point) {
			const float		angle = 2.0F * std::numbers::pi_v<float> * static_cast<float>(point) / static_cast<float>(count);
			const glm::vec3 across = away * std::cos(angle) + side * std::sin(angle);
			float			inside = 0.0F;
			float			outside = std::numbers::pi_v<float>;
			for (int step = 0; step < kMeetingSteps; ++step) {
				const float middle = (inside + outside) / 2.0F;
				(outsideLump(pole * std::cos(middle) + across * std::sin(middle)) ? outside : inside) = middle;
			}
			meeting.push_back(pole * std::cos(outside) + across * std::sin(outside));
		}

		LumpSeen		seen{.toward = facing >= 0.0F};
		const Ellipsoid lump{.centre = surfacePoint(volume, direction), .radii = radii, .axes = volume.axes};
		const auto		drawn = [&](glm::vec3 point) {
			 return projectToView(surfacePoint(volume, point), view);
		};
		for (const glm::vec3 point : edgeDirections(lump, count, view)) {
			const glm::vec3 onVolume = direction + size * point;
			if (glm::dot(onVolume, onVolume) >= 1.0F) {
				seen.outline.push_back(drawn(onVolume));
			}
		}
		for (const glm::vec3 point : meeting) {
			seen.outline.push_back(drawn(point));
		}
		seen.outline = convexHull(std::move(seen.outline));
		if (seen.toward) {
			return seen;
		}

		// The volume's edge from one end of a run to the other, by the angle from where the pole is nearest it.
		const glm::vec3 nearPole = glm::normalize(pole - normal * facing);
		const glm::vec3 beside = glm::cross(normal, nearPole);
		const auto		angleOf = [&](glm::vec3 point) {
			 return std::atan2(glm::dot(point, beside), glm::dot(point, nearPole));
		};
		const auto addRun = [&](std::span<const glm::vec3> line) {
			LumpSeen::Run& run = seen.runs.emplace_back();
			const float	   first = angleOf(line.front());
			const float	   last = angleOf(line.back());
			for (size_t point = 0; point < line.size(); ++point) {
				const float angle = std::lerp(first, last, static_cast<float>(point) / static_cast<float>(line.size() - 1));
				run.meeting.push_back(drawn(line[point]));
				run.edge.push_back(drawn(nearPole * std::cos(angle) + beside * std::sin(angle)));
			}
		};
		std::vector<glm::vec3> line;
		float				   mostSeen = 0.0F;
		for (size_t point = 0; point < meeting.size(); ++point) {
			const glm::vec3 from = meeting[point];
			const glm::vec3 to = meeting[(point + 1) % meeting.size()];
			const float		fromSeen = glm::dot(from, normal);
			const float		toSeen = glm::dot(to, normal);
			mostSeen = std::max(mostSeen, fromSeen);
			if (fromSeen >= 0.0F) {
				line.push_back(from);
			}
			if ((fromSeen >= 0.0F) != (toSeen >= 0.0F)) {
				line.push_back(glm::normalize(glm::mix(from, to, fromSeen / (fromSeen - toSeen))));
				if (toSeen < 0.0F) {
					addRun(line);
					line.clear();
				}
			}
		}
		seen.hidden = facing / (facing - mostSeen);
		return seen;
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
			float low = helmet != nullptr									  ? edgeLow(*helmet->edge, bearing)
						: style != nullptr && style->edge.has_value() ? edgeLow(args.figure.hair.edges[*style->edge], bearing)
																	  : 90.0F;
			if (low >= kBaldEdge) {
				return low;
			}
			if (helmet == nullptr && style->partDrop != 0.0F) {
				// A parting: the edge sits lower on the left of the face and higher on the right.
				const float side = std::remainder(bearing, 360.0F);
				low -= style->partDrop * std::sin(glm::radians(std::clamp(side, -90.0F, 90.0F))) * (1.0F - smoothStep(60.0F, 100.0F, std::abs(side)));
			}
			const float front = 1.0F - smoothStep(35.0F, 80.0F, foldBearing(bearing));
			if (helmet == nullptr && face.eyeLevelFringe.has_value()) {
				// At eye level a high edge comes down to show some hair, and one over the brows goes up clear of them.
				const float fringeShare =
					low > *face.eyeLevelFringe ? kFringeDrop * front : 1.0F - smoothStep(30.0F, 60.0F, foldBearing(bearing));
				low = std::lerp(low, *face.eyeLevelFringe, fringeShare * (1.0F - args.steepCheats));
			}
			return std::lerp(std::lerp(low, std::max(low, face.fringe), args.strength * front), std::min(low, 26.0F), args.away * front);
		};

		if (face.draws(FaceFeature::Blush, args.pixelsPerMeter) && args.expression.blush > 0.0F) {
			for (const float side : {1.0F, -1.0F}) {
				fill(ring(side * 40.0F, -15.0F, 9.5F, 6.5F, 14), mixed(skin, face.blushColor, dark ? 0.55F : 0.9F), args.expression.blush);
			}
		}

		const BeardDef* beard = person.beard == Beard::Full		 ? &args.figure.hair.beards.full
								: person.beard == Beard::Stubble ? &args.figure.hair.beards.stubble
																 : nullptr;
		if (beard != nullptr && !draws(beard->lod)) {
			beard = nullptr;
		}
		const cedar::Color beardColor = beard != nullptr ? mixed(skin, hair, beard->hairShare) : skin;
		if (beard != nullptr) {
			// Columns round the jaw from one cheek to the other, as the cover's are round the skull: a quad is cut where
			// the head turns away, so the band ends on the head's seen edge at any turn.
			HeadPaint& band = head.paint.emplace_back();
			band.kind = HeadPaintKind::Quads;
			band.color = beardColor;
			const float			   dip = beard->dip + beard->eyeLevelDip * (1.0F - args.steepCheats);
			// At eye level the head's lower edge is the chin itself, so the band runs on to the head's underside.
			const float			   drop = std::lerp(90.0F + beard->top, beard->drop, args.steepCheats);
			std::vector<glm::vec2> upper;
			std::vector<glm::vec2> lower;
			for (int column = 0; column <= kBeardColumns; ++column) {
				const float angle = std::numbers::pi_v<float> * (1.0F + static_cast<float>(column) / static_cast<float>(kBeardColumns));
				const float bearing = beard->halfWidth * std::cos(angle) * (1.0F + beard->taper * std::sin(angle));
				const float across = bearing / beard->halfWidth;
				upper.emplace_back(bearing, beard->top - dip * (1.0F - across * across));
				lower.emplace_back(bearing, std::min(upper.back().y, beard->top + drop * std::sin(angle)));
			}
			const auto cell = [&](int column, int row) {
				const float share = static_cast<float>(row) / static_cast<float>(kBeardRows);
				return at(upper[column].x, std::lerp(upper[column].y, lower[column].y, share));
			};
			for (int column = 0; column < kBeardColumns; ++column) {
				for (int row = 0; row < kBeardRows; ++row) {
					band.directions.insert(band.directions.end(), {cell(column, row), cell(column + 1, row), cell(column + 1, row + 1), cell(column, row + 1)});
				}
			}
		}

		cedar::Color browColor = shaded(hair, 0.68F);
		if (std::abs(luminance(browColor) - luminance(skin)) < 45.0F) {
			browColor = shaded(browColor, 0.5F);
		}
		for (const float side : {1.0F, -1.0F}) {
			const float bearing = side * (22.0F + (features - 1.0F) * 5.0F);
			const float elevation = 2.0F + (features - 1.0F) * 2.0F;
			const EyeShape eye = args.expression.eye;
			if (eye == EyeShape::Open || eye == EyeShape::Lidded || eye == EyeShape::Angry) {
				if (face.draws(FaceFeature::EyeWhite, args.pixelsPerMeter)) {
					fill(ring(bearing, elevation, 8.0F * features, 9.0F * features, 18), face.whiteColor);
				}
				if (face.draws(FaceFeature::Iris, args.pixelsPerMeter)) {
					fill(ring(bearing - side * 0.6F, elevation - 0.8F * features, 6.2F * features, 7.6F * features, 16), face.irisColor);
				}
				if (face.draws(FaceFeature::Glint, args.pixelsPerMeter)) {
					fill(ring(bearing - 2.4F * features, elevation + 3.0F * features, 1.8F * features, 2.3F * features, 8), cedar::Color::white());
				}
				if (face.draws(FaceFeature::Lash, args.pixelsPerMeter) && eye == EyeShape::Lidded) {
					// A lid over the upper half of the eye, its line, and a crease under the eye.
					std::vector<glm::vec3> lid;
					for (int step = 0; step <= 12; ++step) {
						const float angle = glm::radians(8.0F + 164.0F * static_cast<float>(step) / 12.0F);
						lid.push_back(at(bearing + 8.6F * features * std::cos(angle), elevation + 9.6F * features * std::sin(angle)));
					}
					const float corner = 8.6F * features * std::cos(glm::radians(8.0F));
					lid.push_back(at(bearing - corner, elevation - 0.5F * features));
					lid.push_back(at(bearing + corner, elevation - 0.5F * features));
					fill(std::move(lid), shaded(skin, 0.9F));
					line(through({{-8.6F, -0.5F}, {0.0F, -1.4F}, {8.6F, -0.5F}}, bearing, elevation, features), rim, 0.009F * features);
					line(through({{-6.0F, -12.0F}, {0.0F, -13.5F}, {6.0F, -12.0F}}, bearing, elevation, features), shaded(skin, 0.8F), 0.007F * features);
				} else if (face.draws(FaceFeature::Lash, args.pixelsPerMeter)) {
					std::vector<glm::vec3> lash;
					for (int step = 0; step <= 12; ++step) {
						const float angle = glm::radians(15.0F * static_cast<float>(step));
						lash.push_back(at(bearing + 8.2F * features * std::cos(angle), elevation + 9.2F * features * std::sin(angle)));
					}
					line(std::move(lash), rim, 0.008F * features);
				}
			} else if (!face.draws(FaceFeature::Lash, args.pixelsPerMeter)) {
				// Too far for its line: a flat dark mark where an open eye has its iris dot, so no face is eyeless.
				if (face.draws(FaceFeature::Iris, args.pixelsPerMeter)) {
					fill(ring(bearing, elevation - 0.8F * features, 6.2F * features, 3.0F * features, 10), rim);
				}
			} else {
				if (eye == EyeShape::Happy) {
					line(
						through({{-8.0F, -3.0F}, {-5.0F, 3.0F}, {0.0F, 6.0F}, {5.0F, 3.0F}, {8.0F, -3.0F}}, bearing, elevation, features), rim, 0.013F * features
					);
				} else if (eye == EyeShape::Shut) {
					// Screwed shut: a chevron that points at the nose.
					line(through({{8.0F * side, 6.0F}, {-5.0F * side, 0.0F}, {8.0F * side, -6.0F}}, bearing, elevation, features), rim, 0.012F * features);
				} else {
					line(
						through({{-8.0F, 1.0F}, {-5.0F, -3.0F}, {0.0F, -4.5F}, {5.0F, -3.0F}, {8.0F, 1.0F}}, bearing, elevation, features), rim, 0.011F * features
					);
				}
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
					const float thickness = std::lerp(eye == EyeShape::Angry ? 5.0F : 3.8F, 1.8F, share) * features;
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
			const bool		   onDarkBeard = beard != nullptr && person.beard == Beard::Full && luminance(beardColor) < kDarkBeard;
			const cedar::Color mouthColor = onDarkBeard ? kMouthOnDarkBeard : dark ? cedar::Color{0.2F, 0.07F, 0.059F, 1.0F} : face.mouthColor;
			const float		   widen = 1.0F + (features - 1.0F) * 0.4F;
			const auto		   mouth = [&](std::initializer_list<glm::vec2> points) {
				std::vector<glm::vec3> directions;
				for (const glm::vec2 point : points) {
					directions.push_back(at(point.x * widen, point.y + 5.0F));
				}
				return directions;
			};
			const auto closed = [](std::vector<glm::vec3> outline) {
				outline.push_back(outline.front());
				return outline;
			};
			switch (args.expression.mouth) {
				case MouthShape::Smile:
					line(mouth({{-11.0F, -24.0F}, {-6.0F, -28.0F}, {0.0F, -29.5F}, {6.0F, -28.0F}, {11.0F, -24.0F}}), mouthColor, 0.011F);
					break;
				case MouthShape::Frown:
					line(mouth({{-10.0F, -31.0F}, {-5.0F, -27.0F}, {0.0F, -26.0F}, {5.0F, -27.0F}, {10.0F, -31.0F}}), mouthColor, 0.011F);
					break;
				case MouthShape::Flat:
					line(mouth({{-6.0F, -28.0F}, {1.0F, -28.6F}, {7.0F, -27.6F}}), mouthColor, 0.011F);
					break;
				case MouthShape::Small:
					fill(ring(0.0F, -23.0F, 3.6F, 2.8F, 10), mouthColor);
					break;
				case MouthShape::Open: {
					const std::vector<glm::vec3> inside = mouth(
						{{-14.0F, -21.5F}, {0.0F, -23.0F}, {14.0F, -21.5F}, {11.0F, -31.0F}, {5.0F, -37.0F}, {0.0F, -38.5F}, {-5.0F, -37.0F}, {-11.0F, -31.0F}}
					);
					fill(inside, kOpenMouth);
					fill(mouth({{-10.5F, -23.0F}, {0.0F, -24.2F}, {10.5F, -23.0F}, {9.0F, -27.0F}, {-9.0F, -27.0F}}), cedar::Color::white());
					line(closed(inside), rim, 0.006F);
					break;
				}
				case MouthShape::Grimace: {
					const std::vector<glm::vec3> teeth = mouth({{-11.0F, -24.0F}, {0.0F, -22.8F}, {11.0F, -24.0F}, {12.0F, -30.0F}, {0.0F, -32.0F}, {-12.0F, -30.0F}});
					fill(teeth, cedar::Color::white());
					line(closed(teeth), rim, 0.007F);
					line(mouth({{-11.5F, -27.0F}, {0.0F, -27.6F}, {11.5F, -27.0F}}), rim, 0.005F);
					break;
				}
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
			cover.color = helmet != nullptr ? helmet->color : mixed(skin, hair, style->coverHairShare);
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
				// A helmet's lines (section 4.7), sized by its garment: the ridge over its crown to the nape, the rim
				// along its edge with a trim line on it, and the bar down over the nose.
				const GarmentCoverDef& marks = *helmet->marks;
				const glm::vec3		   brow = at(0.0F, edgeAt(0.0F));
				if (helmet->ridge) {
					std::vector<glm::vec3> ridge;
					for (int step = 0; step <= 4; ++step) {
						ridge.push_back(glm::normalize(glm::mix(brow, pole, static_cast<float>(step) / 4.0F)));
					}
					for (float elevation = 90.0F - kRidgeStep; elevation > marks.ridgeTo; elevation -= kRidgeStep) {
						ridge.push_back(headDirection(180.0F, elevation));
					}
					ridge.push_back(headDirection(180.0F, marks.ridgeTo));
					line(std::move(ridge), shaded(helmet->color, marks.ridgeTone), marks.ridgeWidth);
				}
				if (helmet->edgeLine) {
					line(bottoms, rim, marks.edgeLineWidth);
					line(bottoms, helmet->trim, marks.edgeLineTrimWidth);
				}
				if (helmet->nasal) {
					const std::vector<glm::vec3> bar = {brow, at(0.0F, edgeAt(0.0F) - marks.nasalDrop / 2.0F), at(0.0F, edgeAt(0.0F) - marks.nasalDrop)};
					line(bar, rim, marks.nasalWidth);
					line(bar, helmet->trim, marks.nasalTrimWidth);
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
			if (hairCover && style->marks != HairMarks::None && draws(style->marksLod)) {
				// A strand from the edge part of the way toward a point of the head.
				const auto strand = [&](float bearing, glm::vec3 toward, float from = kStrandFrom, float to = kStrandTo) {
					const glm::vec3		   start = at(bearing, edgeAt(bearing));
					std::vector<glm::vec3> points;
					for (int step = 0; step <= kStrandSteps; ++step) {
						points.push_back(glm::normalize(glm::mix(start, toward, std::lerp(from, to, static_cast<float>(step) / static_cast<float>(kStrandSteps)))));
					}
					line(std::move(points), hairDark, kMarkWidth);
				};
				switch (style->marks) {
					case HairMarks::None:
						break;
					case HairMarks::Radial:
						for (float bearing = -150.0F; bearing <= 180.0F; bearing += 30.0F) {
							strand(bearing, headDirection(180.0F, 70.0F));
						}
						break;
					case HairMarks::Side:
						// The parting, whole, and the hair combed away from it on the other side.
						strand(30.0F, headDirection(140.0F, 62.0F), 0.0F, 1.0F);
						strand(-45.0F, headDirection(-120.0F, 50.0F));
						strand(-10.0F, headDirection(-120.0F, 50.0F));
						break;
					case HairMarks::Centre: {
						std::vector<glm::vec3> parting;
						const glm::vec3		   brow = at(0.0F, edgeAt(0.0F));
						for (int step = 0; step <= 4; ++step) {
							parting.push_back(glm::normalize(glm::mix(brow, pole, static_cast<float>(step) / 4.0F)));
						}
						for (float elevation = 90.0F - kRidgeStep; elevation > 5.0F; elevation -= kRidgeStep) {
							parting.push_back(headDirection(180.0F, elevation));
						}
						parting.push_back(headDirection(180.0F, 5.0F));
						line(std::move(parting), hairDark, kMarkWidth);
						strand(-60.0F, headDirection(180.0F, 60.0F));
						strand(60.0F, headDirection(180.0F, 60.0F));
						break;
					}
					case HairMarks::Whorl: {
						const glm::vec3		   centre = headDirection(180.0F, 66.0F);
						const glm::vec3		   first = glm::normalize(glm::cross(centre, glm::vec3{1.0F, 0.0F, 0.0F}));
						const glm::vec3		   second = glm::cross(centre, first);
						std::vector<glm::vec3> spiral;
						for (int step = 0; step <= 18; ++step) {
							const float share = static_cast<float>(step) / 18.0F;
							const float angle = 3.0F * std::numbers::pi_v<float> * share;
							const float reach = std::lerp(0.05F, 0.25F, share);
							spiral.push_back(glm::normalize(centre + first * (reach * std::cos(angle)) + second * (reach * std::sin(angle))));
						}
						line(std::move(spiral), hairDark, kMarkWidth);
						for (const float bearing : {-28.0F, 4.0F, 30.0F}) {
							strand(bearing, centre, kStrandFrom, kWhorlStrandTo);
						}
						break;
					}
				}
			}
			if (hairCover && style->shine && draws(style->shineLod)) {
				// The shine stays under the light as the head turns: the light's direction in the head's own frame.
				const glm::vec3 light = glm::normalize(args.light);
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
				const glm::vec3 grows = headDirection(bearing, -4.0F);
				if (underHeadCloth(args.cloth, grows)) {
					continue;
				}
				head.lumps.push_back({
					.direction = grows * kEarReach,
					.radii = glm::vec3{0.016F, 0.026F, 0.036F} * headScale,
					.color = skin,
					.flat = true,
				});
			}
		}
		if (face.draws(FaceFeature::Nose, args.pixelsPerMeter)) {
			head.lumps.push_back({
				.direction = at(0.0F, -7.0F),
				.radii = glm::vec3{0.013F, 0.019F, 0.025F} * headScale,
				.color = shaded(skin, 0.93F),
				.flat = true,
				.rimUnder = true,
			});
		}
		if (style != nullptr) {
			for (const HairMassDef& mass : style->masses) {
				// A mass above a helmet's edge is under it.
				if (draws(mass.lod) && (helmet == nullptr || mass.elevation < edgeLow(*helmet->edge, mass.bearing)) &&
					!underHeadCloth(args.cloth, headDirection(mass.bearing, mass.elevation))) {
					head.lumps.push_back({
						.direction = headDirection(mass.bearing, mass.elevation) * mass.reach,
						.radii = glm::mix(mass.eyeLevelRadii, mass.radii, args.steepCheats) * headScale,
						.color = hair,
						.flat = false,
						.hair = true,
						.blend = mass.blend && helmet == nullptr,
					});
				}
			}
		}
		// At eye level the band is the whole beard: past the chin a mass would show less than its rim and the head's.
		if (beard != nullptr && args.steepCheats > 0.0F) {
			for (const HairMassDef& mass : beard->masses) {
				if (draws(mass.lod) && !underHeadCloth(args.cloth, headDirection(mass.bearing, mass.elevation))) {
					head.lumps.push_back({
						.direction = headDirection(mass.bearing, mass.elevation) * mass.reach,
						.radii = mass.radii * headScale,
						.color = beardColor,
						.flat = false,
						.behind = true,
					});
				}
			}
		}
		return head;
	}

	std::optional<HairFall> hairFall(const HairFallArgs& args) {
		const HairStyleDef* style = args.figure.hair.style(args.body.parameters.hairStyle);
		if (style == nullptr || !style->fall.has_value() || !drawnAt(style->fall->lod, args.pixelsPerMeter)) {
			return std::nullopt;
		}
		const HairFallDef& def = *style->fall;
		const float		   headScale = args.body.headScale;
		const glm::vec3	   head = args.pose.joints[kHeadJoint];
		const glm::vec3	   neck = args.pose.joints[kSpineTopJoint];
		HairFall		   fall;
		fall.start = args.covered ? head - args.pose.headAxes[1] * (kFallBehindHelmet * headScale) - args.pose.headAxes[2] * (kFallBelowHelmet * headScale)
								   : head - args.pose.headAxes[1] * (kFallBehind * headScale);
		fall.end = neck + args.pose.up * (glm::distance(head, neck) - def.length - kFallHeadScaleDrop * (headScale - 1.0F)) -
				   args.pose.front * (kFallBackShare * args.body.value("backDepth") + args.wornOnBack + kFallOffBack);
		for (const HairFallKeyDef& key : def.keys) {
			fall.keys.push_back({.at = key.at, .width = key.width * headScale, .depth = key.depth * headScale});
		}
		fall.color = args.body.parameters.hairColor;
		return fall;
	}

} // namespace assets
