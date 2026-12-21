#include "assets/figure/FigureMesh.h"

#include "assets/ConvexFill.h"
#include "assets/DetailLevels.h"
#include "assets/FaceTone.h"
#include "assets/PartsAsset.h"
#include "assets/StrokeBands.h"
#include "assets/ViewProjection.h"
#include "assets/figure/FigureHead.h"
#include "assets/figure/FigureOrder.h"

#include <glm/geometric.hpp>

#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>
#include <optional>

namespace assets {

	namespace {

		using Ring = std::vector<glm::vec2>;

		// A decal sits this far off its layer, is seen where its normal has more than this along the view ray, and may
		// run this far past its stretch's ends.
		constexpr float kDecalLift = 0.002F;
		constexpr float kDecalSeen = 0.03F;
		constexpr float kDecalOverrun = 0.012F;
		constexpr float kPatchSeenShare = 0.6F;
		constexpr float kPatchRimWidth = 0.008F;
		// A lit ring is its ring shrunk to this about its screen box's centre and shifted up and left by these shares of
		// the box's half-size.
		constexpr float		kLitShrink = 0.8F;
		constexpr glm::vec2 kLitShift{0.17F, 0.16F};
		// A lump's lit tone and the head's shadow crescent, as shares of the outline's smaller dimension.
		constexpr float		kLumpLitShift = 0.14F;
		constexpr float		kCrescentShift = 0.17F;
		constexpr glm::vec2 kCrescentShare{0.75F, 0.6F};
		const cedar::Color	kCrescentColor{0.102F, 0.059F, 0.031F, 0.2F};
		// A lump's rim is a stroke this many rim widths wide, centred on its outline.
		constexpr float kLumpRimWidths = 1.5F;
		// A seam redraws the neighbour's segments within this many seam radii of the joint; a masked one inside a disc
		// of this many sides.
		constexpr float kSeamReach = 1.6F;
		constexpr int	kSeamDiscSides = 16;
		// A rim's corner that turns more than 60 degrees (the cosine of the turn under this) is rounded, not mitred, so
		// a sharp end does not grow a spike.
		constexpr float kRoundCornerCosine = 0.5F;
		// A cover's cloth stands this far off what the figure wears, and falls from the body to what he lies on over
		// this share of the body's height there.
		constexpr float kClothStandOff = 0.012F;
		constexpr float kClothFall = 0.4F;
		// Where it comes down beside him it stays this far inside the edge of what he lies on.
		constexpr float kClothEdgeInset = 0.03F;
		// A cover's edge is on the cut when it is this near it.
		constexpr float kOnCutMeters = 1.0e-4F;
		// A side of what he lies on is seen when its outward normal has more than this down the screen.
		constexpr float kSideSeen = 0.02F;
		// The opening under a hem reaches this far back past the cut, so no sliver of cloth is left along it.
		constexpr float kOpeningPastCut = 0.05F;

		float smoothStep(float low, float high, float value) {
			const float share = std::clamp((value - low) / (high - low), 0.0F, 1.0F);
			return share * share * (3.0F - 2.0F * share);
		}

		float signedArea(std::span<const glm::vec2> ring) {
			float area = 0.0F;
			for (size_t i = 0; i < ring.size(); ++i) {
				const glm::vec2 current = ring[i];
				const glm::vec2 next = ring[(i + 1) % ring.size()];
				area += current.x * next.y - next.x * current.y;
			}
			return area / 2.0F;
		}

		/// The part of `ring` on the side of the line through `from` and `to` that `keepSign` names (positive: its left),
		/// into `out`.
		void clipToLine(const Ring& ring, glm::vec2 from, glm::vec2 to, float keepSign, Ring& out) {
			out.clear();
			const glm::vec2 edge = to - from;
			const auto		side = [&](glm::vec2 point) { return keepSign * (edge.x * (point.y - from.y) - edge.y * (point.x - from.x)); };
			for (size_t i = 0; i < ring.size(); ++i) {
				const glm::vec2 current = ring[i];
				const glm::vec2 next = ring[(i + 1) % ring.size()];
				const float		currentSide = side(current);
				const float		nextSide = side(next);
				if (currentSide >= 0.0F) {
					out.push_back(current);
				}
				if ((currentSide >= 0.0F) != (nextSide >= 0.0F)) {
					out.push_back(current + (next - current) * (currentSide / (currentSide - nextSide)));
				}
			}
		}

		Ring clipToLine(const Ring& ring, glm::vec2 from, glm::vec2 to, float keepSign) {
			Ring out;
			clipToLine(ring, from, to, keepSign, out);
			return out;
		}

		/// The part of the convex `subject` inside the convex `clip`.
		Ring clipConvex(Ring subject, const Ring& clip) {
			const float sign = signedArea(clip) >= 0.0F ? 1.0F : -1.0F;
			Ring		spare;
			spare.reserve(subject.size() + clip.size());
			for (size_t i = 0; i < clip.size() && subject.size() >= 3; ++i) {
				clipToLine(subject, clip[i], clip[(i + 1) % clip.size()], sign, spare);
				subject.swap(spare);
			}
			return subject.size() >= 3 ? subject : Ring{};
		}

		struct Box {
			glm::vec2 low{std::numeric_limits<float>::max()};
			glm::vec2 high{std::numeric_limits<float>::lowest()};

			[[nodiscard]] bool apartFrom(const Box& other) const {
				return low.x > other.high.x || high.x < other.low.x || low.y > other.high.y || high.y < other.low.y;
			}
		};

		Box boxOf(std::span<const glm::vec2> ring) {
			Box box;
			for (const glm::vec2 point : ring) {
				box.low = glm::min(box.low, point);
				box.high = glm::max(box.high, point);
			}
			return box;
		}

		/// The convex `subject` less the convex `hole`, as convex pieces that do not overlap.
		std::vector<Ring> convexDifference(Ring subject, const Ring& hole) {
			std::vector<Ring> pieces;
			const float		  sign = signedArea(hole) >= 0.0F ? 1.0F : -1.0F;
			for (size_t i = 0; i < hole.size() && subject.size() >= 3; ++i) {
				const glm::vec2 from = hole[i];
				const glm::vec2 to = hole[(i + 1) % hole.size()];
				Ring			outside = clipToLine(subject, from, to, -sign);
				if (outside.size() >= 3 && std::abs(signedArea(outside)) > 1.0e-9F) {
					pieces.push_back(std::move(outside));
				}
				subject = clipToLine(subject, from, to, sign);
			}
			return pieces;
		}

		/// A convex ring grown outward by `distance`, its corners mitred and its sharp ones rounded.
		Ring grown(const Ring& ring, float distance) {
			const size_t count = ring.size();
			if (count < 3) {
				return ring;
			}
			const float sign = signedArea(ring) >= 0.0F ? 1.0F : -1.0F;
			const auto	outward = [&](size_t index) {
				 const glm::vec2 edge = ring[(index + 1) % count] - ring[index];
				 const float	 length = glm::length(edge);
				 return length > 0.0F ? glm::vec2{edge.y, -edge.x} * (sign / length) : glm::vec2{0.0F};
			};
			Ring out;
			out.reserve(count);
			for (size_t i = 0; i < count; ++i) {
				const glm::vec2 before = outward((i + count - 1) % count);
				const glm::vec2 after = outward(i);
				const glm::vec2 sum = before + after;
				if (glm::dot(before, after) >= kRoundCornerCosine) {
					out.push_back(ring[i] + sum * (2.0F / glm::dot(sum, sum) * distance));
					continue;
				}
				out.push_back(ring[i] + before * distance);
				if (glm::dot(sum, sum) > 1.0e-12F) {
					out.push_back(ring[i] + glm::normalize(sum) * distance);
				}
				out.push_back(ring[i] + after * distance);
			}
			return out;
		}

		/// A shape that is star-shaped about the mean of its points, as a fan from there.
		void appendStarFill(std::span<const glm::vec2> ring, cedar::Color color, TriangleWork& out) {
			if (ring.size() < 3) {
				return;
			}
			glm::vec2 middle{0.0F};
			for (const glm::vec2 point : ring) {
				middle += point;
			}
			const uint32_t centre = out.add(middle / static_cast<float>(ring.size()), color);
			const uint32_t first = out.add(ring[0], color);
			uint32_t	   previous = first;
			for (size_t i = 1; i < ring.size(); ++i) {
				const uint32_t current = out.add(ring[i], color);
				out.indices.insert(out.indices.end(), {centre, previous, current});
				previous = current;
			}
			out.indices.insert(out.indices.end(), {centre, previous, first});
		}

		glm::vec2 smallerSide(const Ring& ring) {
			const Box box = boxOf(ring);
			return box.high - box.low;
		}

		Ring shifted(const Ring& ring, glm::vec2 by) {
			Ring out = ring;
			for (glm::vec2& point : out) {
				point += by;
			}
			return out;
		}

		bool sameColor(cedar::Color first, cedar::Color second) {
			return first.r == second.r && first.g == second.g && first.b == second.b;
		}

		/// Two neighbouring rings of a stretch on the screen.
		struct Segment {
			Ring	  hull;
			Ring	  lit;
			Box		  hullBox;
			glm::vec3 centre{0.0F};
		};

		struct Chunk {
			const PartLayer*	 layer = nullptr;
			float				 from = 0.0F;
			float				 to = 1.0F;
			std::vector<Segment> segments;
		};

		struct Part {
			size_t			   bone = 0;
			LoftSpec		   spec;
			std::vector<Chunk> chunks; ///< in painting order
			const BodyPartDef* def = nullptr;
			bool			   drawn = false;
			bool			   upperBody = false; ///< the torso or a part of an arm
			bool			   covered = false;	  ///< wholly under a cover, which is drawn in its place
		};

		/// The cloth of what a lying figure rests on, spread over him (section 4.12).
		struct Cloth {
			Ring			  sheet;	  ///< flat on what he lies on, from its foot to the cut across his chest
			std::vector<Ring> sides;	  ///< where it hangs down the sides the viewer sees
			std::vector<float> sideTones;
			Ring			  edge;		  ///< the sheet's outline less the cut, an open line
			std::vector<Ring> tents;	  ///< the cloth lifted over his trunk and arms, and over his legs
			std::vector<Ring> hem;		  ///< the band along the cut's edge, over him and across the sheet
			Ring			  opening;	  ///< where the viewer sees in under the hem; empty when it faces away
		};

		/// A joint where two parts of one colour meet with no rim between them.
		struct Seam {
			size_t	  first = 0;
			size_t	  second = 0;
			glm::vec3 point{0.0F};
			float	  radius = 0.0F;
			bool	  masked = false;
		};

		class Builder {
		  public:
			Builder(const FigureMeshArgs& newArgs, uint8_t newLevel)
				: args(newArgs),
				  view(newArgs.view),
				  pixelsPerMeter(newArgs.figure.detailLevels[newLevel]),
				  level(newLevel),
				  ray(viewRay(newArgs.view)) {}

			void build();

			TriangleWork	  work;
			std::vector<Ring> hulls;
			glm::vec2		  crown{0.0F, std::numeric_limits<float>::max()};
			float			  frontGroundY = std::numeric_limits<float>::lowest();
			int				  loops = 0;
			bool			  paintsPastOutline = false;

		  private:
			[[nodiscard]] bool	draws(float lod) const { return drawnAt(lod, pixelsPerMeter); }
			[[nodiscard]] float lineWidth(float width) const { return view.lineWidthMeters(width, pixelsPerMeter); }
			[[nodiscard]] glm::vec2 project(glm::vec3 point) const { return projectToView(point, view); }

			void stroke(std::span<const glm::vec2> points, cedar::Color color, float width, bool closed) {
				cedar::TessellatedMesh band;
				if (closed) {
					appendClosedStroke(points, color, lineWidth(width), band);
				} else {
					appendOpenStroke(points, color, lineWidth(width), 0.0F, band);
				}
				work.append(band);
			}

			void				  cutPart(Part& part, const DressedBone& dressed);
			[[nodiscard]] std::vector<Segment> segmentsOf(const LoftGeometry& geometry) const;
			void				  spreadCover(const FigurePose& pose, std::span<const DressedBone> dressed, size_t neckIndex);
			[[nodiscard]] std::vector<Ring> clothPieces(Ring shape) const;
			void				  drawCover();
			[[nodiscard]] Chunk*  chunkAt(Part& part, glm::vec3 point) const;
			void				  drawPart(size_t index);
			void				  drawDecals(const Part& part, const Chunk& chunk);
			void				  drawHead(const FigurePose& pose);
			void				  drawLump(const Ring& outline, const HeadLump& lump, float opacity, bool rimmed);
			void				  noteOutline(const Ring& outline);

			const FigureMeshArgs& args;
			const ViewConfig&	  view;
			float				  pixelsPerMeter;
			uint8_t				  level;
			glm::vec3			  ray;
			LoftDetail			  detail;
			std::vector<std::vector<SectionKey>> keys; ///< by bone, the keys this level keeps
			std::vector<Part>	  parts;
			std::vector<Seam>	  seams;
			std::optional<Cloth>  cloth;
			/// How far a rim reaches past its shape: as far as the outline round a placed part or a wall does, and no less
			/// than the view's least line width where the level holds it.
			float				  rimWidth = 0.0F;
		};

		void Builder::noteOutline(const Ring& outline) {
			for (const glm::vec2 point : outline) {
				if (point.y < crown.y) {
					crown = point;
				}
			}
		}

		std::vector<Segment> Builder::segmentsOf(const LoftGeometry& geometry) const {
			std::vector<Ring> rings;
			std::vector<Ring> lit;
			rings.reserve(geometry.rings.size());
			lit.reserve(geometry.rings.size());
			for (const std::vector<glm::vec3>& ring : geometry.rings) {
				Ring& screen = rings.emplace_back();
				screen.reserve(ring.size());
				for (const glm::vec3 point : ring) {
					screen.push_back(project(point));
				}
				const Box		box = boxOf(screen);
				const glm::vec2 centre = (box.low + box.high) / 2.0F;
				const glm::vec2 half = (box.high - box.low) / 2.0F;
				Ring&			pulled = lit.emplace_back();
				pulled.reserve(screen.size());
				for (const glm::vec2 point : screen) {
					pulled.push_back(centre + (point - centre) * kLitShrink - kLitShift * half);
				}
			}
			const auto hullOfBoth = [](const Ring& first, const Ring& second) {
				Ring both;
				both.reserve(first.size() + second.size());
				both.insert(both.end(), first.begin(), first.end());
				both.insert(both.end(), second.begin(), second.end());
				return convexHull(std::move(both));
			};
			std::vector<Segment> segments;
			segments.reserve(rings.size());
			for (size_t ring = 0; ring + 1 < rings.size(); ++ring) {
				Segment& segment = segments.emplace_back();
				segment.hull = hullOfBoth(rings[ring], rings[ring + 1]);
				segment.lit = hullOfBoth(lit[ring], lit[ring + 1]);
				segment.hullBox = boxOf(segment.hull);
				segment.centre = (geometry.centres[ring] + geometry.centres[ring + 1]) / 2.0F;
			}
			return segments;
		}

		void Builder::spreadCover(const FigurePose& pose, std::span<const DressedBone> dressed, size_t neckIndex) {
			const UseCover& cover = *args.cover;
			const glm::vec3 hips = pose.joints[kRootJoint];
			const glm::vec3 neck = pose.joints[kSpineTopJoint];
			const glm::vec2 spine = glm::vec2(hips - neck);
			if (glm::length(spine) < kOnCutMeters) {
				return;
			}
			// The cut is the line across him at `upTo` of his spine; the cloth lies on the side his feet are.
			const glm::vec2 toFeet = glm::normalize(spine);
			const glm::vec2 acrossBed{-toFeet.y, toFeet.x};
			const glm::vec2 cut = glm::vec2(glm::mix(hips, neck, cover.upTo));
			const float		top = args.pins.restTop;
			const auto		past = [&](glm::vec2 point) { return glm::dot(point - cut, toFeet); };
			const auto		along = [&](glm::vec2 point) { return glm::dot(point - cut, acrossBed); };
			const auto		onGround = [&](float at, float height) { return glm::vec3{cut + acrossBed * at, height}; };

			Cloth		spread;
			const float cosine = std::cos(args.turnRadians);
			const float sine = std::sin(args.turnRadians);
			Ring		footprint;
			for (const glm::vec2 point : cover.outline) {
				footprint.push_back({point.x * cosine - point.y * sine, point.x * sine + point.y * cosine});
			}
			const Ring ground = clipToLine(footprint, cut, cut + acrossBed, -1.0F);
			if (ground.size() < 3) {
				return;
			}
			const float turnSign = signedArea(ground) >= 0.0F ? 1.0F : -1.0F;
			size_t		afterCut = 0;
			bool		hasCut = false;
			for (size_t point = 0; point < ground.size(); ++point) {
				const glm::vec2 from = ground[point];
				const glm::vec2 to = ground[(point + 1) % ground.size()];
				spread.sheet.push_back(project({from, top}));
				if (std::abs(past(from)) < kOnCutMeters && std::abs(past(to)) < kOnCutMeters) {
					afterCut = (point + 1) % ground.size();
					hasCut = true;
					continue;
				}
				const glm::vec2 edge = to - from;
				const glm::vec2 outward = glm::vec2{edge.y, -edge.x} * (turnSign / std::max(glm::length(edge), kOnCutMeters));
				if (cover.hangMeters > 0.0F && outward.y > kSideSeen) {
					spread.sides.push_back({project({from, top}), project({to, top}), project({to, top - cover.hangMeters}), project({from, top - cover.hangMeters})});
					spread.sideTones.push_back(faceTone(outward, view));
				}
			}
			for (size_t point = 0; point < ground.size(); ++point) {
				spread.edge.push_back(spread.sheet[(afterCut + point) % ground.size()]);
			}
			if (!hasCut) {
				spread.edge.push_back(spread.edge.front());
			}

			float low = std::numeric_limits<float>::max();
			float high = std::numeric_limits<float>::lowest();
			for (const glm::vec2 point : ground) {
				low = std::min(low, along(point));
				high = std::max(high, along(point));
			}

			// The cloth over each part past the cut, and the section of them all on the cut, which the hem follows.
			Ring							   trunk;
			Ring							   legs;
			std::vector<glm::vec2>			   section; ///< how far along the cut, and how high
			const auto						   liftOver = [&](Ring& tent, const std::vector<glm::vec3>& ring, glm::vec3 centre, bool onCut) {
				  float half = 0.0F;
				  for (const glm::vec3 point : ring) {
					  half = std::max(half, std::abs(along(glm::vec2(point)) - along(glm::vec2(centre))));
					  if (onCut) {
						  section.emplace_back(along(glm::vec2(point)), point.z);
					  }
				  }
				  // The cloth falls from the part to what he lies on, a little way out from it.
				  const float reach = half + kClothFall * std::max(centre.z - top, 0.0F);
				  for (const float side : {-1.0F, 1.0F}) {
					  const float at = std::clamp(along(glm::vec2(centre)) + side * reach, low + kClothEdgeInset, high - kClothEdgeInset);
					  tent.push_back(project({glm::vec2(centre) + acrossBed * (at - along(glm::vec2(centre))), top}));
					  if (onCut) {
						  section.emplace_back(at, top);
					  }
				  }
			};
			for (size_t index = 0; index < parts.size(); ++index) {
				Part& part = parts[index];
				if (index == neckIndex) {
					continue;
				}
				const float startPast = past(glm::vec2(part.spec.start));
				const float endPast = past(glm::vec2(part.spec.start + part.spec.along * part.spec.length));
				if (startPast <= 0.0F && endPast <= 0.0F) {
					continue;
				}
				float from = 0.0F;
				float to = 1.0F;
				if (startPast < 0.0F) {
					from = startPast / (startPast - endPast);
				} else if (endPast < 0.0F) {
					to = startPast / (startPast - endPast);
				} else {
					part.covered = true;
				}
				float worn = 0.0F;
				for (const PartLayer& layer : dressed[part.bone].layers) {
					worn = std::max({worn, layer.standOff.start, layer.standOff.end});
				}
				const float		   off = worn + kClothStandOff;
				const LoftGeometry geometry = loftGeometry(part.spec, from, to, {.from = from, .to = to, .start = off, .end = off}, detail);
				Ring&			   tent = part.upperBody ? trunk : legs;
				for (size_t ring = 0; ring < geometry.rings.size(); ++ring) {
					const bool onCut = (from > 0.0F && ring == 0) || (to < 1.0F && ring + 1 == geometry.rings.size());
					liftOver(tent, geometry.rings[ring], geometry.centres[ring], onCut);
					if (!onCut) {
						for (const glm::vec3 point : geometry.rings[ring]) {
							tent.push_back(project(point));
						}
					}
				}
			}

			// The hem: across the sheet to the cloth's foot beside him, over him by the upper side of the section, and on
			// across the sheet, a band from the cut onto the cloth.
			std::ranges::sort(section, [](glm::vec2 first, glm::vec2 second) { return first.x < second.x || (first.x == second.x && first.y < second.y); });
			std::vector<glm::vec2> over;
			for (const glm::vec2 point : section) {
				while (over.size() >= 2) {
					const glm::vec2 before = over[over.size() - 2];
					const glm::vec2 last = over.back();
					if ((last.x - before.x) * (point.y - before.y) - (last.y - before.y) * (point.x - before.x) < 0.0F) {
						break;
					}
					over.pop_back();
				}
				over.push_back(point);
			}
			if (hasCut) {
				low = std::min(along(ground[afterCut]), along(ground[(afterCut + ground.size() - 1) % ground.size()]));
				high = std::max(along(ground[afterCut]), along(ground[(afterCut + ground.size() - 1) % ground.size()]));
			}
			Ring arch;
			for (const glm::vec2 point : over) {
				arch.push_back(project(onGround(point.x, point.y)));
				trunk.push_back(arch.back());
			}
			// With his head toward the viewer the hem's arch is open to him: what is under it is the figure, not cloth.
			if (toFeet.y < 0.0F && arch.size() >= 3) {
				arch.push_back(project(onGround(over.front().x, top) - glm::vec3{toFeet * kOpeningPastCut, 0.0F}));
				arch.push_back(project(onGround(over.back().x, top) - glm::vec3{toFeet * kOpeningPastCut, 0.0F}));
				spread.opening = convexHull(std::move(arch));
			}
			if (hasCut && (over.empty() || low < over.front().x)) {
				over.insert(over.begin(), {low, top});
			}
			if (hasCut && (over.size() < 2 || high > over.back().x)) {
				over.emplace_back(high, top);
			}
			const glm::vec3 band{toFeet * cover.hemWidthMeters, 0.0F};
			for (size_t point = 0; point + 1 < over.size(); ++point) {
				const glm::vec3 from = onGround(over[point].x, over[point].y);
				const glm::vec3 to = onGround(over[point + 1].x, over[point + 1].y);
				spread.hem.push_back({project(from), project(to), project(to + band), project(from + band)});
			}
			for (Ring* tent : {&trunk, &legs}) {
				if (tent->size() >= 3) {
					spread.tents.push_back(convexHull(std::move(*tent)));
				}
			}
			cloth = std::move(spread);
		}

		std::vector<Ring> Builder::clothPieces(Ring shape) const {
			if (cloth->opening.size() < 3) {
				return {std::move(shape)};
			}
			return convexDifference(std::move(shape), cloth->opening);
		}

		void Builder::drawCover() {
			const UseCover&	   cover = *args.cover;
			const BodyPartDef& torso = *parts.front().def;
			const bool		   rimmed = draws(torso.rimLod);
			const cedar::Color rimColor = view.outlineColor;

			paintsPastOutline = true;
			for (const Ring& piece : clothPieces(cloth->sheet)) {
				appendConvexFill(piece, cover.color, work);
			}
			for (size_t side = 0; side < cloth->sides.size(); ++side) {
				appendConvexFill(cloth->sides[side], shaded(cover.color, cloth->sideTones[side]), work);
			}
			if (rimmed) {
				// Centred on its edge, as the outline of the part it lies on is.
				stroke(cloth->edge, rimColor, view.outlineWidthMeters, false);
				for (const Ring& side : cloth->sides) {
					stroke(side, rimColor, view.outlineWidthMeters, true);
				}
			}

			// Every tent's rim before any tent's fill, so they read as one cloth.
			std::vector<Ring> pieces;
			for (const Ring& tent : cloth->tents) {
				for (Ring& piece : clothPieces(tent)) {
					pieces.push_back(std::move(piece));
				}
			}
			std::vector<Ring> rims;
			for (const Ring& piece : pieces) {
				rims.push_back(grown(piece, rimWidth));
				if (rimmed) {
					appendConvexFill(rims.back(), rimColor, work);
				}
			}
			const bool twoTone = draws(torso.toneLod);
			for (const Ring& piece : pieces) {
				appendConvexFill(piece, twoTone ? shaded(cover.color, args.figure.shade) : cover.color, work);
			}
			if (twoTone) {
				// A tent's lit tone is the tent drawn in to its middle and up and left, as a part's lit ring is.
				for (const Ring& tent : cloth->tents) {
					const Box		box = boxOf(tent);
					const glm::vec2 centre = (box.low + box.high) / 2.0F;
					const glm::vec2 half = (box.high - box.low) / 2.0F;
					Ring			lit;
					lit.reserve(tent.size());
					for (const glm::vec2 point : tent) {
						lit.push_back(centre + (point - centre) * kLitShrink - kLitShift * half);
					}
					for (const Ring& piece : clothPieces(clipConvex(std::move(lit), tent))) {
						appendConvexFill(piece, cover.color, work);
					}
				}
			}
			if (cover.hemWidthMeters > 0.0F && draws(cover.hemLod)) {
				for (const Ring& band : cloth->hem) {
					appendConvexFill(band, cover.hemColor, work);
				}
			}
			hulls.insert(hulls.end(), std::make_move_iterator(rims.begin()), std::make_move_iterator(rims.end()));
		}

		void Builder::cutPart(Part& part, const DressedBone& dressed) {
			for (const PartStretch& stretch : dressed.stretches) {
				Chunk& chunk = part.chunks.emplace_back();
				chunk.layer = &dressed.layers[stretch.layer];
				chunk.from = stretch.from;
				chunk.to = stretch.to;
				chunk.segments = segmentsOf(loftGeometry(part.spec, stretch.from, stretch.to, chunk.layer->standOff, detail));
			}
			// Nearer stretches cover farther ones: along the bone when it points toward the viewer, else against it.
			if (glm::dot(part.spec.along, ray) < 0.0F) {
				std::ranges::reverse(part.chunks);
			}
		}

		Chunk* Builder::chunkAt(Part& part, glm::vec3 point) const {
			Chunk* best = nullptr;
			float  gap = std::numeric_limits<float>::max();
			for (Chunk& chunk : part.chunks) {
				for (const Segment& segment : chunk.segments) {
					const float distance = glm::distance(segment.centre, point);
					if (distance < gap) {
						gap = distance;
						best = &chunk;
					}
				}
			}
			return best;
		}

		void Builder::drawDecals(const Part& part, const Chunk& chunk) {
			if (chunk.layer->piece == nullptr) {
				return;
			}
			for (const GarmentDecalDef& decal : chunk.layer->piece->decals) {
				if (!draws(decal.lod)) {
					continue;
				}
				const cedar::Color color = decal.colorSource == DecalColorSource::Skin	  ? args.body.parameters.skin
										   : decal.colorSource == DecalColorSource::Fixed ? decal.fixedColor
																						  : chunk.layer->worn->colors[decal.garmentColor];
				std::vector<glm::vec2> places = decal.points;
				if (decal.kind == DecalKind::Ring) {
					for (int step = 0; step <= 24; ++step) {
						places.emplace_back(decal.ringAt, 15.0F * static_cast<float>(step));
					}
				}
				Ring			  points;
				std::vector<bool> seen;
				size_t			  seenCount = 0;
				for (const glm::vec2 place : places) {
					const SurfacePoint found = surfaceAt(part.spec, chunk.layer->standOff, place.x, place.y, kDecalLift);
					points.push_back(project(found.point));
					seen.push_back(glm::dot(found.normal, ray) > kDecalSeen && place.x >= chunk.from - kDecalOverrun && place.x <= chunk.to + kDecalOverrun);
					seenCount += seen.back() ? 1 : 0;
				}
				if (decal.kind == DecalKind::Patch) {
					if (static_cast<float>(seenCount) >= static_cast<float>(points.size()) * kPatchSeenShare) {
						appendStarFill(points, color, work);
						if (decal.rim) {
							stroke(points, view.outlineColor, kPatchRimWidth, true);
						}
					}
					continue;
				}
				Ring run;
				for (size_t point = 0; point <= points.size(); ++point) {
					if (point < points.size() && seen[point]) {
						run.push_back(points[point]);
						continue;
					}
					if (run.size() > 1) {
						stroke(run, color, decal.width, false);
					}
					run.clear();
				}
			}
		}

		void Builder::drawPart(size_t index) {
			Part&			   part = parts[index];
			const float		   shade = args.figure.shade;
			const bool		   twoTone = draws(part.def->toneLod);
			const bool		   rimmed = draws(part.def->rimLod);
			const cedar::Color rimColor = view.outlineColor;

			for (Chunk& chunk : part.chunks) {
				const cedar::Color color = chunk.layer->color;
				std::vector<Ring>  rims;
				for (const Segment& segment : chunk.segments) {
					rims.push_back(grown(segment.hull, rimWidth));
				}
				if (rimmed) {
					for (const Ring& rim : rims) {
						appendConvexFill(rim, rimColor, work);
					}
				}

				// A neighbour of the same colour that is already drawn is painted again over this part's rim near the
				// joint, so the joint shows no line.
				std::vector<const Segment*> patches;
				for (const Seam& seam : seams) {
					if (seam.first != index && seam.second != index) {
						continue;
					}
					Part& other = parts[seam.first == index ? seam.second : seam.first];
					if (!other.drawn || !rimmed || chunkAt(part, seam.point) != &chunk) {
						continue;
					}
					const Chunk* theirs = chunkAt(other, seam.point);
					if (theirs == nullptr || !sameColor(theirs->layer->color, color)) {
						continue;
					}
					if (!seam.masked) {
						for (const Segment& segment : theirs->segments) {
							if (glm::distance(segment.centre, seam.point) < seam.radius * kSeamReach) {
								patches.push_back(&segment);
							}
						}
						continue;
					}
					// At a shoulder or hip the repaint is held inside a disc round the joint and inside this part's own
					// rim, so it can only replace this part's rim.
					const glm::vec2 centre = project(seam.point);
					Ring			disc;
					for (int side = 0; side < kSeamDiscSides; ++side) {
						const float angle = 2.0F * std::numbers::pi_v<float> * static_cast<float>(side) / static_cast<float>(kSeamDiscSides);
						disc.push_back(centre + glm::vec2{std::cos(angle), std::sin(angle)} * seam.radius);
					}
					// Nearly every rim and every segment of theirs is clear of the disc, which its box says without a clip.
					const Box		  discBox{.low = centre - seam.radius, .high = centre + seam.radius};
					std::vector<Ring> regions;
					std::vector<Box>  regionBoxes;
					for (const Ring& rim : rims) {
						if (boxOf(rim).apartFrom(discBox)) {
							continue;
						}
						if (Ring region = clipConvex(disc, rim); !region.empty()) {
							regionBoxes.push_back(boxOf(region));
							regions.push_back(std::move(region));
						}
					}
					const bool theirTone = draws(other.def->toneLod);
					for (const bool lit : {false, true}) {
						if (lit && !theirTone) {
							continue;
						}
						for (size_t region = 0; region < regions.size(); ++region) {
							for (const Segment& segment : theirs->segments) {
								// The lit ring lies inside its hull, so the hull's box clears both.
								if (glm::distance(project(segment.centre), centre) > seam.radius * 3.0F || segment.hullBox.apartFrom(regionBoxes[region])) {
									continue;
								}
								appendConvexFill(
									clipConvex(lit ? segment.lit : segment.hull, regions[region]), lit || !theirTone ? color : shaded(color, shade), work
								);
							}
						}
					}
				}

				// The patches with this part's own fills, tone by tone, as one shape of one colour.
				for (const Segment& segment : chunk.segments) {
					patches.push_back(&segment);
				}
				for (const Segment* segment : patches) {
					appendConvexFill(segment->hull, twoTone ? shaded(color, shade) : color, work);
				}
				if (twoTone) {
					for (const Segment* segment : patches) {
						appendConvexFill(segment->lit, color, work);
					}
				}
				drawDecals(part, chunk);
				hulls.insert(hulls.end(), std::make_move_iterator(rims.begin()), std::make_move_iterator(rims.end()));
			}
			part.drawn = true;
		}

		void Builder::drawLump(const Ring& outline, const HeadLump& lump, float opacity, bool rimmed) {
			cedar::Color color = lump.color;
			color.a = opacity;
			const bool twoTone = !lump.flat && draws(args.figure.body.headToneLod);
			if (!twoTone) {
				appendConvexFill(outline, color, work);
			} else {
				const glm::vec2 size = smallerSide(outline);
				const float		off = std::max(1.5F / pixelsPerMeter, std::min(size.x, size.y) * kLumpLitShift);
				const Ring		lit = clipConvex(shifted(outline, {-off, -0.8F * off}), outline);
				// The shaded tone only where the lit one is not, so a lump fading in blends once.
				for (const Ring& piece : convexDifference(outline, lit)) {
					appendConvexFill(piece, shaded(color, args.figure.shade), work);
				}
				appendConvexFill(lit, color, work);
			}
			if (rimmed && draws(args.figure.body.headRimLod)) {
				cedar::Color rimColor = view.outlineColor;
				rimColor.a = opacity;
				stroke(outline, rimColor, kLumpRimWidths * view.outlineHalfWidthMeters(), true);
			}
		}

		void Builder::drawHead(const FigurePose& pose) {
			const FigureDef&	 figure = args.figure;
			const ExpressionDef* expression = args.expression;
			if (expression == nullptr) {
				expression = figure.face.expression(args.clip.expression.empty() ? "content" : args.clip.expression);
			}
			const FigureHead head = describeHead({
				.figure = figure,
				.body = args.body,
				.expression = *expression,
				.strength = pose.strength,
				.away = pose.away,
				.headAxes = pose.headAxes,
				.outlineColor = view.outlineColor,
				.pixelsPerMeter = pixelsPerMeter,
				.coverColumns = figure.tessellation.coverColumns[level],
				.coverRows = figure.tessellation.coverRows[level],
			});
			const int		lumpPoints = figure.tessellation.lumpPoints[level];
			const Ellipsoid volume{.centre = pose.joints[kHeadJoint], .radii = head.radii, .axes = pose.headAxes};
			const glm::vec3 normal = seenNormal(volume, view);

			struct PlacedLump {
				const HeadLump* lump = nullptr;
				Ring			outline;
				float			show = 0.0F;
			};
			std::vector<PlacedLump> lumps;
			for (const HeadLump& lump : head.lumps) {
				const Ellipsoid lumpVolume{.centre = surfacePoint(volume, lump.direction), .radii = lump.radii, .axes = pose.headAxes};
				lumps.push_back({
					.lump = &lump,
					.outline = outlineOf(lumpVolume, lumpPoints, view),
					.show = smoothStep(lump.showFrom, lump.showFrom + 0.2F, glm::dot(glm::normalize(lump.direction), normal)),
				});
				noteOutline(lumps.back().outline);
				hulls.push_back(lumps.back().outline);
			}
			// Lumps behind the head, the head, then lumps in front, fading in as they come round: nothing pops.
			for (const PlacedLump& placed : lumps) {
				if (placed.show < 1.0F) {
					drawLump(placed.outline, *placed.lump, 1.0F, true);
				}
			}

			const Ring outline = outlineOf(volume, lumpPoints, view);
			noteOutline(outline);
			hulls.push_back(grown(outline, rimWidth));
			appendConvexFill(outline, head.skin, work);
			const auto place = [&](glm::vec3 direction) {
				// A point facing away is slid to the seen edge, so paint never leaves the outline.
				const float along = glm::dot(direction, normal);
				return project(surfacePoint(volume, along < 0.0F ? glm::normalize(direction - normal * along) : direction));
			};
			const auto awayAll = [&](std::span<const glm::vec3> directions) {
				return std::ranges::all_of(directions, [&](glm::vec3 direction) { return glm::dot(direction, normal) < 0.0F; });
			};
			for (const HeadPaint& paint : head.paint) {
				switch (paint.kind) {
					case HeadPaintKind::Fill: {
						if (paint.directions.size() < 3 || awayAll(paint.directions)) {
							break;
						}
						Ring shape;
						for (const glm::vec3 direction : paint.directions) {
							shape.push_back(place(direction));
						}
						appendStarFill(shape, paint.color, work);
						break;
					}
					case HeadPaintKind::Quads:
						for (size_t quad = 0; quad + 3 < paint.directions.size(); quad += 4) {
							const std::span<const glm::vec3> corners(&paint.directions[quad], 4);
							// By the quad's middle: a coarse quad with a corner or two round the back would be slid across the
							// whole head.
							if (glm::dot(corners[0] + corners[1] + corners[2] + corners[3], normal) < 0.0F) {
								continue;
							}
							const std::array<glm::vec2, 4> shape = {place(corners[0]), place(corners[1]), place(corners[2]), place(corners[3])};
							appendConvexFill(shape, paint.color, work);
						}
						break;
					case HeadPaintKind::Line: {
						Ring run;
						for (size_t point = 0; point <= paint.directions.size(); ++point) {
							if (point < paint.directions.size() && glm::dot(paint.directions[point], normal) >= 0.0F) {
								run.push_back(project(surfacePoint(volume, paint.directions[point])));
								continue;
							}
							if (run.size() > 1) {
								stroke(run, paint.color, paint.width, false);
							}
							run.clear();
						}
						break;
					}
				}
			}
			if (draws(figure.body.headToneLod)) {
				const glm::vec2 size = smallerSide(outline);
				const float		off = std::max(1.5F / pixelsPerMeter, std::min(size.x, size.y) * kCrescentShift);
				for (const Ring& piece : convexDifference(outline, shifted(outline, -kCrescentShare * off))) {
					appendConvexFill(piece, kCrescentColor, work);
				}
			}
			if (draws(figure.body.headRimLod)) {
				stroke(outline, view.outlineColor, kLumpRimWidths * view.outlineHalfWidthMeters(), true);
			}
			for (const PlacedLump& placed : lumps) {
				if (placed.show > 0.0F) {
					drawLump(placed.outline, *placed.lump, placed.show, placed.lump->rimmed);
				}
			}
		}

		void Builder::build() {
			const FigureDef&   figure = args.figure;
			const FigureBody&  body = args.body;
			const SkeletonDef& skeleton = figure.skeleton;
			detail = {
				.ringPoints = figure.tessellation.ringPoints[level],
				.roundEndRings = figure.tessellation.roundEndRings[level],
				.midStations = figure.tessellation.midStations[level],
			};
			rimWidth = lineWidth(view.outlineHalfWidthMeters());

			const float			 phase = args.phase - std::floor(args.phase);
			const FigureChannels channels = evaluateClip(figure, args.clip, phase, body.girth);
			const FigurePose	 pose = poseFigure(figure, body, args.clip, channels, args.pins, args.turnRadians);
			const std::vector<DressedBone> dressed = dressFigure(figure, args.outfit, body.parameters.skin, pixelsPerMeter);
			for (const glm::vec3 joint : pose.joints) {
				frontGroundY = std::max(frontGroundY, joint.y);
			}

			keys.assign(skeleton.boneCount(), {});
			for (size_t bone = 0; bone < keys.size(); ++bone) {
				for (const SectionKey& key : body.sections[bone]) {
					if (draws(key.lod)) {
						keys[bone].push_back(key);
					}
				}
			}
			const auto partDef = [&](size_t bone) -> const BodyPartDef* {
				for (const BodyPartDef& part : figure.body.parts) {
					if (skeleton.boneIndex(part.bone) == bone) {
						return &part;
					}
				}
				return nullptr;
			};

			std::vector<OrderPart> order;
			const auto			   addPart = [&](size_t bone, glm::vec3 start, glm::vec3 end, bool trunk) -> OrderPart& {
				Part& part = parts.emplace_back();
				part.bone = bone;
				part.def = partDef(bone);
				part.spec = makeLoftSpec(start, end, pose.across, pose.front, trunk);
				part.spec.keys = keys[bone];
				part.spec.exponent = part.def->exponent;
				part.spec.roundStart = part.def->roundStart;
				part.spec.roundEnd = part.def->roundEnd;
				// Three spheres stand for a part: its ends and its middle.
				const SectionKey& first = body.sections[bone].front();
				const SectionKey& last = body.sections[bone].back();
				const float		  startRadius = (first.width + first.depth) / 2.0F;
				const float		  endRadius = (last.width + last.depth) / 2.0F;
				OrderPart&		  proxies = order.emplace_back();
				proxies.proxies = {{start, startRadius}, {(start + end) / 2.0F, (startRadius + endRadius) / 2.0F}, {end, endRadius}};
				return proxies;
			};

			const glm::vec3 hips = pose.joints[kRootJoint];
			const glm::vec3 neck = pose.joints[kSpineTopJoint];
			const glm::vec3 spineUp = glm::normalize(neck - hips);
			const float		spineLength = glm::distance(neck, hips);
			const int		trunkGroup = 0;
			{
				OrderPart& torso = addPart(SkeletonDef::kSpineBone, hips - spineUp * skeleton.spineBelow, neck, true);
				parts.back().upperBody = true;
				torso.group = trunkGroup;
				torso.torso = true;
				torso.trunk = true;
				// The torso is wider than its bone: spheres across the chest, one at the belly, two at the hips.
				const auto onSpine = [&](float share, float across, float forward) {
					return hips + spineUp * (share * spineLength) + pose.across * across + pose.front * forward;
				};
				const float shoulder = body.value("shoulderOffset");
				const float hip = body.value("hipHalf");
				torso.proxies.clear();
				for (const float side : {-0.5F, 0.0F, 0.5F}) {
					torso.proxies.push_back({onSpine(0.66F, side * shoulder, 0.0F), 0.12F + 0.03F * body.girth});
				}
				torso.proxies.push_back({onSpine(0.3F, 0.0F, 0.03F * body.girth), 0.13F + 0.05F * body.girth});
				for (const float side : {-0.4F, 0.4F}) {
					torso.proxies.push_back({onSpine(0.0F, side * hip, 0.0F), 0.12F});
				}
			}
			const size_t neckIndex = parts.size();
			addPart(SkeletonDef::kNeckBone, neck, glm::mix(neck, pose.joints[kHeadJoint], skeleton.neckPartTo), true);
			for (const size_t side : {kLeftSide, kRightSide}) {
				for (size_t limb = 0; limb < skeleton.limbs.size(); ++limb) {
					const bool arm = skeleton.limbs[limb].mount == skeleton.spineTopJoint;
					for (size_t bone = 0; bone < 3; ++bone) {
						const size_t index = parts.size();
						OrderPart&	 proxies = addPart(
							  SkeletonDef::limbBone(limb, bone), pose.joints[limbJoint(limb, side, bone)], pose.joints[limbJoint(limb, side, bone + 1)], false
						  );
						parts.back().upperBody = arm;
						proxies.group = 1 + static_cast<int>(limb * 2 + side);
						proxies.arm = arm;
						proxies.trunk = !arm && bone == 0;
						seams.push_back({
							.first = bone == 0 ? 0 : index - 1,
							.second = index,
							.point = pose.joints[limbJoint(limb, side, bone)],
							.radius = body.seamRadii[SkeletonDef::limbBone(limb, bone)],
							.masked = bone == 0,
						});
						if (!draws(skeleton.limbs[limb].bones[bone].seamLod)) {
							seams.pop_back();
						}
					}
				}
			}
			for (Part& part : parts) {
				cutPart(part, dressed[part.bone]);
			}

			const size_t headIndex = order.size();
			// The neck's top is inside the head, so the head is over it at any pose: judged by their spheres, a sleeper with
			// his head up the screen had his neck drawn over his chin.
			order.push_back({.proxies = {{pose.joints[kHeadJoint], 0.13F * body.headScale}}, .after = {neckIndex}});
			if (args.cover != nullptr && args.clip.lying) {
				spreadCover(pose, dressed, neckIndex);
			}
			const size_t coverIndex = order.size();
			if (cloth.has_value()) {
				// A cover is over every part it reaches, and the head, which it stops short of, is over it.
				OrderPart& over = order.emplace_back();
				over.proxies = {{glm::mix(hips, neck, args.cover->upTo), body.value("shoulderOffset")}, {hips, body.value("hipHalf")}};
				for (size_t index = 0; index < headIndex; ++index) {
					if (index != neckIndex) {
						over.after.push_back(index);
					}
				}
				order[headIndex].after.push_back(coverIndex);
			}
			const PartOrder sorted = orderParts(order, view);
			loops = sorted.loops;
			for (const size_t index : sorted.order) {
				if (index == headIndex) {
					drawHead(pose);
				} else if (index == coverIndex) {
					drawCover();
				} else if (!parts[index].covered) {
					drawPart(index);
				}
			}
		}

	} // namespace

	FigureMesh buildFigureMesh(const FigureMeshArgs& args) {
		FigureMesh result;
		if (args.level >= args.figure.detailLevels.size()) {
			result.error = "the figure has no detail level " + std::to_string(args.level);
			return result;
		}
		Builder builder(args, args.level);
		builder.build();
		if (builder.work.positions.size() > std::numeric_limits<uint16_t>::max()) {
			result.error = "the figure's mesh has " + std::to_string(builder.work.positions.size()) + " vertices, past the 65,535 one mesh holds";
			return result;
		}
		result.mesh.vertices = std::move(builder.work.positions);
		result.mesh.colors = std::move(builder.work.colors);
		result.mesh.indices.reserve(builder.work.indices.size());
		for (const uint32_t index : builder.work.indices) {
			result.mesh.indices.push_back(static_cast<uint16_t>(index));
		}
		result.crown = builder.crown;
		result.frontGroundY = builder.frontGroundY;
		for (const auto& vertex : result.mesh.vertices) {
			result.minX = std::min(result.minX, vertex.x);
			result.maxX = std::max(result.maxX, vertex.x);
		}
		result.orderLoops = builder.loops;
		result.paintsPastOutline = builder.paintsPastOutline;
		if (args.outlineHulls) {
			const uint8_t reference = referenceDetailLevel(args.figure.detailLevels);
			if (reference == args.level) {
				result.outlineHulls = std::move(builder.hulls);
			} else {
				Builder outline(args, reference);
				outline.build();
				result.outlineHulls = std::move(outline.hulls);
			}
		}
		return result;
	}

} // namespace assets
