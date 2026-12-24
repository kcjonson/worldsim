#include "assets/figure/FigureMesh.h"

#include "assets/ConvexFill.h"
#include "assets/DetailLevels.h"
#include "assets/FaceTone.h"
#include "assets/PartsAsset.h"
#include "assets/StrokeBands.h"
#include "assets/ViewProjection.h"
#include "assets/figure/FigureCloth.h"
#include "assets/figure/FigureGarments.h"
#include "assets/figure/FigureHead.h"
#include "assets/figure/FigureOrder.h"
#include "assets/figure/FigureScratch.h"
#include "assets/figure/GarmentSlots.h"
#include "assets/figure/HeadCloth.h"

#include <glm/geometric.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <deque>
#include <iterator>
#include <limits>
#include <numbers>
#include <optional>
#include <ranges>
#include <utility>

namespace assets {

	namespace {

		using Ring = ScratchVector<glm::vec2>;

		constexpr float kPatchRimWidth = 0.008F;
		// A pack's far end is drawn when it faces the viewer by more than this, rimmed this wide.
		constexpr float kEndCapSeen = 0.02F;
		constexpr float kEndCapRimWidth = 0.007F;
		// A hang's seam with the trunk is hidden inside a disc this many of its top's half-widths round where it starts.
		constexpr float kHangSeamReach = 1.15F;
		// A lit ring is its ring shrunk to this about its screen box's centre and shifted up and left by these shares of
		// the box's half-size.
		constexpr float		kLitShrink = 0.8F;
		constexpr glm::vec2 kLitShift{0.17F, 0.16F};
		// At eye level it reaches the lit side's edge: a sliver of shade there would draw every joint's outline.
		constexpr glm::vec2 kEyeLevelLitShift{1.0F - kLitShrink};
		// A lump's lit tone and the head's shadow crescent, as shares of the outline's smaller dimension.
		constexpr float		kLumpLitShift = 0.14F;
		constexpr float		kCrescentShift = 0.17F;
		// The most a tone is shifted off its outline, as a share of the outline's smaller side: a shift is held to a
		// pixel and a half so it shows, and on a lump smaller than that it would leave the lump one tone or none.
		constexpr float kMostToneShift = 0.4F;
		constexpr glm::vec2 kCrescentShare{0.75F, 0.6F};
		const cedar::Color	kCrescentColor{0.102F, 0.059F, 0.031F, 0.2F};
		// The back of the head this far down, in degrees: with cloth there a fall leaves the skull under it.
		constexpr float kNapeElevation = -30.0F;
		// A lump's rim is a stroke this many rim widths wide, centred on its outline.
		constexpr float kLumpRimWidths = 1.5F;
		// A lump painted over the head's rim goes this many of the rim's half-widths out, past the points of its corners.
		constexpr float kPastRim = 1.5F;
		// A seam redraws the neighbour's segments within this many seam radii of the joint; a masked one inside a disc
		// of this many sides.
		constexpr float kSeamReach = 1.6F;
		constexpr int	kSeamDiscSides = 16;
		// Cloth's own drawn edges are a line this far past them, from this density up.
		constexpr float kClothEdgeWidth = 0.008F;
		constexpr float kClothEdgeLod = 48.0F;
		// Below this density a row of cloth is painted whole, not cell by cell.
		constexpr float kClothCellsLod = 24.0F;
		// Pixels: hanging cloth is outlined over the legs, and a hollow in its edge this deep on average is not seen filled in.
		constexpr float kOutlineHollow = 0.15F;
		// Square pixels: one outline round all of a hat may cover this much past the skull that its pieces' own don't.
		constexpr float kOutlineSpill = 1.0F;
		// Cloth is at a joint when it comes this near it, as a share of the bone.
		constexpr float kAtJoint = 0.03F;
		// A rim's corner that turns more than 60 degrees (the cosine of the turn under this) is rounded, not mitred, so
		// a sharp end does not grow a spike.
		constexpr float kRoundCornerCosine = 0.5F;
		// At eye level a figure edge on to the viewer, or lying, counts as facing the viewer: only a back turned to the
		// viewer by more than this is one.
		constexpr float kEdgeOn = 0.02F;
		// A cover's shape with a facing is seen when that has more than this along the view ray.
		constexpr float kFacingSeen = 0.02F;
		// A hair fall rests on the back over this last stretch of the spine's part.
		constexpr float kFallRestsFrom = 0.8F;
		// Seen from above a cover's rows run toward the viewer; at eye level they run along the head's edge, which
		// their straight sides would cut short, so there are this many times as many.
		constexpr float kEyeLevelCoverRows = 4.0F;
		// At eye level a mount's joint is further from the trunk's end on the screen by this much.
		constexpr float kEyeLevelSeam = 1.2F;
		// At eye level a thigh pointing down by more than this share of its length is under the trunk from every side,
		// or its round top stands over a jacket's hem from behind. From above it is over the trunk or under it by turn.
		// A shin that hangs from such a thigh is over it, or a greave's top is behind the trousers' knee.
		constexpr float kEyeLevelHanging = 0.8F;
		// At eye level a limb's bone nearer than this to square on to the viewer has its outer clothes over its inner
		// ones: which end of it is nearer is then a matter of a slight lean, which put a trouser leg over a greave's top.
		constexpr float kEyeLevelSquareOn = 0.2F;
		// Something carried (section 4.11): held at this share of the torso, its middle this share of its half-depth
		// out from the chest, and this far over the arms it rests on.
		constexpr float kCarriedAtChest = 0.62F;
		constexpr float kCarriedOutShare = 0.85F;
		constexpr float kCarriedOverArms = 0.02F;

		/// Which way a ring turns, as insideConvex takes it.
		float turnOf(std::span<const glm::vec2> ring) {
			return signedArea(ring) >= 0.0F ? 1.0F : -1.0F;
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

		/// Which side of the line along `edge` through `from` a point is on, and how far times the edge's length:
		/// positive to its left.
		float sideOf(glm::vec2 edge, glm::vec2 from, glm::vec2 point) {
			return edge.x * (point.y - from.y) - edge.y * (point.x - from.x);
		}

		/// The part of `ring` where `sides`, one for each of its points, is not negative.
		Ring clipToSides(std::span<const glm::vec2> ring, std::span<const float> sides) {
			Ring out;
			out.reserve(ring.size() + 1);
			for (size_t i = 0; i < ring.size(); ++i) {
				const size_t next = i + 1 < ring.size() ? i + 1 : 0;
				if (sides[i] >= 0.0F) {
					out.push_back(ring[i]);
				}
				if ((sides[i] >= 0.0F) != (sides[next] >= 0.0F)) {
					out.push_back(ring[i] + (ring[next] - ring[i]) * (sides[i] / (sides[i] - sides[next])));
				}
			}
			return out;
		}

		/// The part of the convex `whole` inside the convex `clip`.
		Ring clipConvex(std::span<const glm::vec2> whole, std::span<const glm::vec2> clip) {
			// The box of `whole` past an edge by more than this, either way, says the side of every point without a look
			// at them, rounding included.
			constexpr float		 kClear = 1.0e-6F;
			const float			 sign = turnOf(clip);
			const Box			 box = boxOf(whole);
			const glm::vec2		 middle = (box.low + box.high) / 2.0F;
			const glm::vec2		 half = (box.high - box.low) / 2.0F;
			Ring				 subject(whole.begin(), whole.end());
			ScratchVector<float> sides;
			sides.reserve(whole.size() + clip.size());
			for (size_t i = 0; i < clip.size() && subject.size() >= 3; ++i) {
				const glm::vec2 from = clip[i];
				const glm::vec2 edge = clip[i + 1 < clip.size() ? i + 1 : 0] - from;
				const float		middleSide = sign * sideOf(edge, from, middle);
				const float		reach = std::abs(edge.x) * half.y + std::abs(edge.y) * half.x;
				if (middleSide + reach < -kClear) {
					return {};
				}
				if (middleSide - reach > kClear) {
					continue;
				}
				sides.resize(subject.size());
				float least = 0.0F;
				for (size_t point = 0; point < subject.size(); ++point) {
					sides[point] = sign * sideOf(edge, from, subject[point]);
					least = std::min(least, sides[point]);
				}
				if (least < 0.0F) {
					subject = clipToSides(subject, sides);
				}
			}
			return subject.size() >= 3 ? subject : Ring{};
		}

		/// The convex `whole` less the convex `hole`, as convex pieces that do not overlap: all of it for a hole that is
		/// no polygon.
		ScratchVector<Ring> convexDifference(std::span<const glm::vec2> whole, std::span<const glm::vec2> hole) {
			ScratchVector<Ring> pieces;
			Ring				subject(whole.begin(), whole.end());
			if (hole.size() < 3) {
				if (subject.size() >= 3) {
					pieces.push_back(std::move(subject));
				}
				return pieces;
			}
			const float			 sign = turnOf(hole);
			ScratchVector<float> inward;
			ScratchVector<float> outward;
			for (size_t i = 0; i < hole.size() && subject.size() >= 3; ++i) {
				const glm::vec2 from = hole[i];
				const glm::vec2 edge = hole[(i + 1) % hole.size()] - from;
				inward.clear();
				outward.clear();
				for (const glm::vec2 point : subject) {
					inward.push_back(sign * sideOf(edge, from, point));
					outward.push_back(-inward.back());
				}
				Ring outside = clipToSides(subject, outward);
				if (outside.size() >= 3 && std::abs(signedArea(outside)) > 1.0e-9F) {
					pieces.push_back(std::move(outside));
				}
				subject = clipToSides(subject, inward);
			}
			return pieces;
		}

		/// The convex hull of `points`.
		Ring hullOf(Ring points) {
			std::ranges::sort(points, beforeInHull);
			points.erase(std::unique(points.begin(), points.end()), points.end());
			Ring hull(points.size() * 2);
			hull.resize(hullOfSorted(points, hull));
			return hull;
		}

		/// The convex `pieces` less every one of the convex `holes`.
		ScratchVector<Ring> convexDifference(ScratchVector<Ring> pieces, const ScratchVector<Ring>& holes) {
			for (const Ring& hole : holes) {
				ScratchVector<Ring> left;
				for (Ring& piece : pieces) {
					if (boxOf(piece).apartFrom(boxOf(hole))) {
						left.push_back(std::move(piece));
						continue;
					}
					std::ranges::move(convexDifference(piece, hole), std::back_inserter(left));
				}
				pieces = std::move(left);
			}
			return pieces;
		}

		/// A convex ring grown outward by `distance`, its corners mitred and its sharp ones rounded.
		Ring grown(std::span<const glm::vec2> ring, float distance) {
			const size_t count = ring.size();
			if (count < 3) {
				return {ring.begin(), ring.end()};
			}
			const float sign = turnOf(ring);
			const auto	outward = [&](size_t index) {
				 const glm::vec2 edge = ring[index + 1 < count ? index + 1 : 0] - ring[index];
				 const float	 length = glm::length(edge);
				 return length > 0.0F ? glm::vec2{edge.y, -edge.x} * (sign / length) : glm::vec2{0.0F};
			};
			Ring out;
			out.reserve(count * 2);
			glm::vec2 after = outward(count - 1);
			for (size_t i = 0; i < count; ++i) {
				const glm::vec2 before = after;
				after = outward(i);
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

		/// A convex ring less the strip within `distance` of its edge.
		Ring shrunk(std::span<const glm::vec2> ring, float distance) {
			const float			 sign = turnOf(ring);
			Ring				 subject(ring.begin(), ring.end());
			ScratchVector<float> sides;
			for (size_t i = 0; i < ring.size() && subject.size() >= 3; ++i) {
				const glm::vec2 edge = ring[(i + 1) % ring.size()] - ring[i];
				const float		inside = distance * glm::length(edge);
				sides.clear();
				for (const glm::vec2 point : subject) {
					sides.push_back(sign * sideOf(edge, ring[i], point) - inside);
				}
				subject = clipToSides(subject, sides);
			}
			return subject.size() >= 3 ? subject : Ring{};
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

		/// How far a tone of `outline` is shifted off it: `share` of its smaller side, a pixel and a half at least, and
		/// never past kMostToneShift of that side.
		float toneShift(std::span<const glm::vec2> outline, float share, float pixelsPerMeter) {
			const Box		box = boxOf(outline);
			const glm::vec2 size = box.high - box.low;
			const float		smaller = std::min(size.x, size.y);
			return std::min(std::max(1.5F / pixelsPerMeter, smaller * share), smaller * kMostToneShift);
		}

		Ring shifted(std::span<const glm::vec2> ring, glm::vec2 by) {
			Ring out(ring.begin(), ring.end());
			for (glm::vec2& point : out) {
				point += by;
			}
			return out;
		}

		/// The stretch of the line `from` `to` that is inside the convex `ring`, as shares of the line.
		std::optional<std::pair<float, float>> stretchInside(std::span<const glm::vec2> ring, glm::vec2 from, glm::vec2 to) {
			const float sign = turnOf(ring);
			float		enters = 0.0F;
			float		leaves = 1.0F;
			for (size_t i = 0; i < ring.size(); ++i) {
				const glm::vec2 along = ring[(i + 1) % ring.size()] - ring[i];
				const float		fromInside = sign * sideOf(along, ring[i], from);
				const float		toInside = sign * sideOf(along, ring[i], to);
				if (fromInside < 0.0F && toInside < 0.0F) {
					return std::nullopt;
				}
				if (fromInside < 0.0F) {
					enters = std::max(enters, fromInside / (fromInside - toInside));
				} else if (toInside < 0.0F) {
					leaves = std::min(leaves, fromInside / (fromInside - toInside));
				}
			}
			return enters < leaves ? std::optional{std::pair{enters, leaves}} : std::nullopt;
		}

		/// An opaque colour under the head's shadow crescent.
		cedar::Color inCrescent(cedar::Color color) {
			const float share = kCrescentColor.a;
			return {std::lerp(color.r, kCrescentColor.r, share), std::lerp(color.g, kCrescentColor.g, share), std::lerp(color.b, kCrescentColor.b, share), 1.0F};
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
			const PartLayer*	   layer = nullptr;
			float				   from = 0.0F;
			float				   to = 1.0F;
			ScratchVector<Segment> segments;
		};

		/// One garment's cloth on a part, on the screen.
		struct PartCloth {
			const ClothLayer* layer = nullptr;
			WrappedCloth	  wrapped;
			Ring			  lit; ///< what is in the full colour; empty where the level draws one tone
			bool			  onHead = false; ///< shaded as the head is, not as a part
			ScratchVector<Ring> rims;
			std::optional<size_t> skirt; ///< of `parts`: the hang its garment goes on as, when its foot lies on that
		};

		struct Part {
			size_t			   bone = 0;
			LoftSpec		   spec;
			std::vector<Chunk> chunks; ///< in painting order
			std::vector<PartCloth> cloths; ///< innermost first, over the chunks
			const BodyPartDef* def = nullptr; ///< whose rim and tone tags it is drawn by
			bool			   drawn = false;
			bool			   hidden = false; ///< a cover says it is not drawn under it
			/// The bone's layers, for a bone's part: its shells are drawn over it.
			const DressedPart* dressed = nullptr;
			/// The one layer of a measured hang, a pack, or a hair fall, and the stretch of the part it is on.
			const PartLayer* whole = nullptr;
			float			 from = 0.0F;
			float			 to = 1.0F;
			/// A drawn hang's; its cloth is its one of `cloths`.
			const FigureHang* hang = nullptr;
			bool			  insideSeen = true; ///< whether any of a drawn hang's far side can be
			/// Hanging cloth and the legs under it leave the order: they are drawn at its two entries.
			bool covered = false;
			/// A pack's, whose far end is drawn as a cap.
			const FigurePack* pack = nullptr;
			/// The caps drawn after it, into the figure's garments.
			std::vector<size_t> caps;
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
			/// `newKeepsHulls`: whether `hulls` is wanted.
			Builder(const FigureMeshArgs& newArgs, uint8_t newLevel, bool newKeepsHulls)
				: args(newArgs),
				  view(newArgs.view),
				  projection(viewProjection(newArgs.viewpoint, newArgs.view)),
				  pixelsPerMeter(newArgs.figure.detailLevels[newLevel]),
				  level(newLevel),
				  keepsHulls(newKeepsHulls),
				  ray(viewRay(projection)),
				  ringShares(newArgs.figure.tessellation.ringPoints[newLevel]) {}

			/// Poses and dresses him and orders his parts, and draws nothing.
			void arrange();
			/// Draws what arrange() ordered.
			void draw();

			TriangleWork						work;
			std::vector<std::vector<glm::vec2>> hulls;
			/// What each part drew, in painting order, for a figure cut into slices.
			std::vector<SlicePiece> pieces;
			glm::vec2		  crown{0.0F, std::numeric_limits<float>::max()};
			float			  frontGroundY = std::numeric_limits<float>::lowest();
			int				  loops = 0;
			bool			  paintsPastOutline = false;
			std::optional<FigureCarry> carry;

		  private:
			[[nodiscard]] bool	draws(float lod) const { return drawnAt(lod, pixelsPerMeter); }
			[[nodiscard]] float lineWidth(float width) const { return view.lineWidthMeters(width, pixelsPerMeter); }
			[[nodiscard]] glm::vec2 project(glm::vec3 point) const { return projectToView(point, projection); }

			void stroke(std::span<const glm::vec2> points, cedar::Color color, float width, bool closed) {
				cedar::TessellatedMesh band;
				if (closed) {
					appendClosedStroke(points, color, lineWidth(width), band);
				} else {
					appendOpenStroke(points, color, lineWidth(width), 0.0F, band);
				}
				work.append(band);
			}

			void				  cutPart(Part& part, const DressedPart& dressed);
			void				  cutWhole(Part& part, const PartLayer& layer, float from, float to);
			void				  wrapSlots(Part& part);
			void				  wrapHang(Part& part);
			[[nodiscard]] float	  bodyFootOn(const FigureHang& hang) const;
			[[nodiscard]] HangSurface surfaceOf(const Part& hang) const;
			[[nodiscard]] LoftGeometry hangRings(HangSurface& surface, float to) const;
			void				  addCloth(Part& part, const ClothLayer& layer, WrappedCloth wrapped);
			void				  lightCloth(Part& part, const LoftGeometry& geometry) const;
			void				  leaveOutInside();
			void				  addHangingEntries(std::span<const FigurePartSpan> spans);
			void				  outlineFarSides();
			void				  drawFarSide(const Part& part);
			void				  drawClothEdges(const ClothFace& face, const Ring* within = nullptr);
			void				  paintSkirtOver(const Part& part, const PartCloth& cloth, bool rimmed);
			void				  paintHangOutlines(const Ring* within);
			void				  paintHangsOver(const Ring& region);
			[[nodiscard]] bool	  wornAt(const Part& part, const ClothLayer& layer, glm::vec3 joint) const;
			[[nodiscard]] bool	  clothAt(const Part& part, glm::vec3 joint) const;
			void				  joinCloth(size_t index);
			void				  paintCloth(const PartCloth& cloth, const Ring* within);
			[[nodiscard]] ScratchVector<Segment> segmentsOf(const LoftGeometry& geometry) const;
			[[nodiscard]] glm::vec3 turned(glm::vec3 point) const;
			[[nodiscard]] bool	  seen(const CoverShape& shape) const;
			[[nodiscard]] Ring	  onScreen(std::span<const glm::vec3> points) const;
			void				  drawCover();
			[[nodiscard]] Chunk*  chunkAt(Part& part, glm::vec3 point) const;
			void				  drawPart(size_t index);
			void				  drawDecals(const Part& part, const PartLayer& layer, float from, float to);
			void				  drawHead();
			[[nodiscard]] std::vector<PartCloth> wrapHead(const Ellipsoid& head) const;
			void drawLump(std::span<const glm::vec2> outline, cedar::Color color, bool flat, float toneLod, float rimLod);
			/// Strokes the runs of a closed `outline` that are outside the convex `shape`.
			void strokeOutside(std::span<const glm::vec2> outline, std::span<const glm::vec2> shape, cedar::Color color, float width);
			void				  fillLump(std::span<const glm::vec2> outline, std::span<const glm::vec2> within, cedar::Color color, bool flat, float toneLod);
			void				  noteOutline(std::span<const glm::vec2> outline);
			void				  keepHull(std::span<const glm::vec2> ring);

			const FigureMeshArgs& args;
			const ViewConfig&	  view;
			ViewProjection		  projection;
			float				  pixelsPerMeter;
			uint8_t				  level;
			bool				  keepsHulls;
			glm::vec3			  ray;
			LoftDetail			  detail;
			RingShares			  ringShares;
			std::vector<std::vector<SectionKey>> keys; ///< by bone, the keys this level keeps
			FigureGarments		  garments;
			std::deque<PartLayer> garmentLayers; ///< a hang's and a pack's one layer each
			std::optional<HeadHelmet> helmet;
			std::vector<HeadClothLayer> headCloth; ///< innermost first
			std::optional<HairFall> fall;
			/// The rim and tone tags a hair fall is drawn by: the head's, whose hair it is.
			BodyPartDef			  hairPart;
			std::vector<Part>	  parts;
			std::vector<Seam>	  seams;
			FigurePose			  pose;
			std::vector<DressedPart> dressed; ///< by part
			std::vector<OrderPart> order; ///< the parts, then the head, a cover, and what he carries
			std::vector<size_t>	  drawOrder; ///< of `order`, back to front, without the parts under a hang
			size_t				  headIndex = 0;
			std::optional<size_t> coverIndex;
			std::vector<size_t>	  hangParts;  ///< innermost first
			std::vector<size_t>	  hangLegs;	  ///< the parts under hanging cloth, back to front
			std::optional<size_t> hangFar;	  ///< of `order`: the inside of hanging cloth, and the legs in it
			std::optional<size_t> hangNear;	  ///< and the side of it toward the viewer
			std::optional<size_t> carriedIndex;
			glm::vec2			  carriedPoint{0.0F};
			bool				  carriedHandsOver = false;
			/// How far a rim reaches past its shape: as far as the outline round a placed part or a wall does, and no less
			/// than the view's least line width where the level holds it.
			float				  rimWidth = 0.0F;
		};

		void Builder::keepHull(std::span<const glm::vec2> ring) {
			if (keepsHulls) {
				hulls.emplace_back(ring.begin(), ring.end());
			}
		}

		void Builder::noteOutline(std::span<const glm::vec2> outline) {
			for (const glm::vec2 point : outline) {
				if (point.y < crown.y) {
					crown = point;
				}
			}
		}

		ScratchVector<Segment> Builder::segmentsOf(const LoftGeometry& geometry) const {
			ScratchVector<Ring> rings;
			ScratchVector<Ring> lit;
			rings.reserve(geometry.rings.size());
			lit.reserve(geometry.rings.size());
			const glm::vec2 litShift = glm::mix(kEyeLevelLitShift, kLitShift, projection.steepCheats);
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
					pulled.push_back(centre + (point - centre) * kLitShrink - litShift * half);
				}
				// A ring is in the hulls to both its neighbours, so it is sorted once here and merged there.
				std::ranges::sort(screen, beforeInHull);
				std::ranges::sort(pulled, beforeInHull);
			}
			const auto hullOfBoth = [](const Ring& first, const Ring& second) {
				Ring both(first.size() + second.size());
				std::ranges::merge(first, second, both.begin(), beforeInHull);
				both.erase(std::unique(both.begin(), both.end()), both.end());
				Ring hull(both.size() * 2);
				hull.resize(hullOfSorted(both, hull));
				return hull;
			};
			ScratchVector<Segment> segments;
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

		glm::vec3 Builder::turned(glm::vec3 point) const {
			const float cosine = std::cos(args.turnRadians);
			const float sine = std::sin(args.turnRadians);
			return {point.x * cosine - point.y * sine, point.x * sine + point.y * cosine, point.z};
		}

		bool Builder::seen(const CoverShape& shape) const {
			return !shape.facing.has_value() || glm::dot(turned(*shape.facing), ray) > kFacingSeen;
		}

		Ring Builder::onScreen(std::span<const glm::vec3> points) const {
			Ring ring;
			ring.reserve(points.size());
			for (const glm::vec3 point : points) {
				ring.push_back(project(turned(point)));
			}
			return ring;
		}

		/// A cover's shapes in the order its script wrote them (section 5.16), each by the rule its kind names.
		void Builder::drawCover() {
			const std::vector<CoverShape>& shapes = args.cloth->shapes;
			const BodyPartDef&			   torso = *parts[kTorsoPart].def;
			const bool					   rimmed = draws(torso.rimLod);
			const bool					   twoTone = draws(torso.toneLod);
			const cedar::Color			   rimColor = view.outlineColor;

			// The holes still to come, which a shape is drawn less.
			std::vector<std::pair<size_t, std::vector<glm::vec2>>> holes;
			for (size_t index = 0; index < shapes.size(); ++index) {
				if (shapes[index].kind == CoverShapeKind::Cut && seen(shapes[index])) {
					const Ring hole = onScreen(shapes[index].points);
					holes.emplace_back(index, convexHull({hole.begin(), hole.end()}));
				}
			}
			const auto less = [&](Ring shape, size_t index) {
				ScratchVector<Ring> pieces;
				pieces.push_back(std::move(shape));
				for (const auto& [at, hole] : holes) {
					if (at < index || hole.size() < 3) {
						continue;
					}
					ScratchVector<Ring> left;
					for (Ring& piece : pieces) {
						if (boxOf(piece).apartFrom(boxOf(hole))) {
							left.push_back(std::move(piece));
							continue;
						}
						for (Ring& part : convexDifference(piece, hole)) {
							left.push_back(std::move(part));
						}
					}
					pieces = std::move(left);
				}
				return pieces;
			};

			for (size_t index = 0; index < shapes.size(); ++index) {
				const CoverShape& shape = shapes[index];
				if (!draws(shape.lod) || !seen(shape)) {
					continue;
				}
				switch (shape.kind) {
					case CoverShapeKind::Flat: {
						const cedar::Color color = shape.faceToned ? shaded(shape.color, faceTone(glm::vec2(turned(*shape.facing)), view)) : shape.color;
						for (const Ring& piece : less(onScreen(shape.points), index)) {
							appendConvexFill(piece, color, work);
						}
						paintsPastOutline = true;
						break;
					}
					case CoverShapeKind::Outline:
						if (rimmed) {
							stroke(onScreen(shape.points), rimColor, view.outlineWidthMeters, shape.closed);
						}
						break;
					case CoverShapeKind::Line:
						stroke(onScreen(shape.points), shape.color, shape.widthMeters, shape.closed);
						break;
					case CoverShapeKind::Cut:
						break;
					case CoverShapeKind::Loft: {
						// Lofts written one after another are one solid: every rim before any fill, as a part's stretches are.
						size_t end = index;
						while (end < shapes.size() && shapes[end].kind == CoverShapeKind::Loft) {
							++end;
						}
						struct Piece {
							ScratchVector<Ring> shade;
							ScratchVector<Ring> lit;
							cedar::Color		color;
						};
						std::vector<Piece>	pieces;
						ScratchVector<Ring> rims;
						for (size_t loft = index; loft < end; ++loft) {
							if (!draws(shapes[loft].lod)) {
								continue;
							}
							LoftGeometry geometry;
							for (const std::vector<glm::vec3>& ring : shapes[loft].rings) {
								glm::vec3				centre{0.0F};
								std::vector<glm::vec3>& placed = geometry.rings.emplace_back();
								for (const glm::vec3 point : ring) {
									placed.push_back(turned(point));
									centre += placed.back();
								}
								geometry.centres.push_back(centre / static_cast<float>(ring.size()));
							}
							for (Segment& segment : segmentsOf(geometry)) {
								Piece& piece = pieces.emplace_back();
								piece.color = shapes[loft].color;
								piece.shade = less(std::move(segment.hull), loft);
								piece.lit = less(std::move(segment.lit), loft);
								for (const Ring& part : piece.shade) {
									rims.push_back(grown(part, rimWidth));
								}
							}
						}
						if (rimmed) {
							for (const Ring& rim : rims) {
								appendConvexFill(rim, rimColor, work);
							}
						}
						for (const Piece& piece : pieces) {
							for (const Ring& part : piece.shade) {
								appendConvexFill(part, twoTone ? shaded(piece.color, args.figure.shade) : piece.color, work);
							}
						}
						if (twoTone) {
							for (const Piece& piece : pieces) {
								for (const Ring& part : piece.lit) {
									appendConvexFill(part, piece.color, work);
								}
							}
						}
						for (const Ring& rim : rims) {
							keepHull(rim);
						}
						index = end - 1;
						break;
					}
				}
			}
		}

		void Builder::cutPart(Part& part, const DressedPart& dressed) {
			for (const PartStretch& stretch : dressed.stretches) {
				Chunk& chunk = part.chunks.emplace_back();
				chunk.layer = &dressed.layers[stretch.layer];
				chunk.from = stretch.from;
				chunk.to = stretch.to;
				chunk.segments = segmentsOf(loftGeometry(part.spec, stretch.from, stretch.to, chunk.layer->standOff, detail, ringShares));
			}
			// Nearer stretches cover farther ones: along the bone when it points toward the viewer, else against it.
			const float toward = glm::dot(part.spec.along, ray);
			if (toward < 0.0F) {
				std::ranges::reverse(part.chunks);
			}
			if (part.bone > SkeletonDef::kNeckBone && std::abs(toward) < kEyeLevelSquareOn * (1.0F - projection.steepCheats)) {
				std::ranges::stable_sort(part.chunks, {}, [](const Chunk& chunk) { return chunk.layer->rank; });
			}
		}

		/// One stretch of a part that has one layer: a hang, a pack.
		void Builder::cutWhole(Part& part, const PartLayer& layer, float from, float to) {
			Chunk& chunk = part.chunks.emplace_back();
			chunk.layer = &layer;
			chunk.from = from;
			chunk.to = to;
			chunk.segments = segmentsOf(loftGeometry(part.spec, from, to, layer.standOff, detail, ringShares));
		}

		/// Wraps the cloth of the slots a bone's part wears. The other bone of a slot is looked at too, for its bend.
		void Builder::wrapSlots(Part& part) {
			const SkeletonDef& skeleton = args.figure.skeleton;
			for (const ClothLayer& layer : part.dressed->cloth) {
				const SlotBones		  bones = *slotBones(layer.slot->slot, skeleton, args.body);
				std::vector<LoftSpec> specs;
				for (size_t bone = 0; bone < bones.boneCount; ++bone) {
					// Every key a bone has, so cloth has one shape at every level.
					LoftSpec& spec = specs.emplace_back(parts[bones.part(skeleton, bone)].spec);
					spec.keys = args.body.sections[parts[bones.part(skeleton, bone)].bone];
				}
				SlotSurface		surface(layer.slot->slot, bones, specs, {.start = layer.looseStart, .end = layer.looseEnd});
				const ClothCut& cut = *layer.slot->cuts[level];
				const auto		joint = std::ranges::find(cut.grid.rows, bones.marks[1]);
				const size_t	jointRow = bones.boneCount == 2 ? static_cast<size_t>(joint - cut.grid.rows.begin()) : cut.grid.rowCount();
				const bool		mirrored = layer.slot->mirrorOf.has_value();
				// Below the hips the cloth of a garment with a skirt is on the skirt: the trunk draws in there and the skirt
				// goes out, and one drawn edge down both would have a step in it.
				std::optional<HangSurface> skirt;
				const auto				   ownHang = std::ranges::find_if(hangParts, [&](size_t hang) { return parts[hang].hang != nullptr && parts[hang].hang->worn == layer.worn; });
				if (layer.slot->slot == GarmentSlot::Body && !args.clip.seated && ownHang != hangParts.end()) {
					skirt = surfaceOf(parts[*ownHang]);
				}
				// How far down `legs` the bottom of `body` is.
				const float overlap = skirt.has_value() ? bodyFootOn(*parts[*ownHang].hang) : 0.0F;
				addCloth(part, layer, wrapCloth({
					.cut = cut,
					.firstRow = layer.bone == 0 ? 0 : jointRow,
					.rowCount = layer.bone == 0 ? jointRow : cut.grid.rowCount() - jointRow,
					.mirrored = mirrored,
					.place = [&](SlotSide side, glm::vec2 at) {
						const float around = aroundBody(layer.slot->slot, side, at.x, mirrored);
						return skirt.has_value() && at.y > kBodyHips ? skirt->point(around, overlap * (at.y - kBodyHips) / (kBodyCrotch - kBodyHips)) : surface.point(around, at.y);
					},
					.view = projection,
					.colors = layer.worn->colors,
					.leftOut = &layer.covered,
					.wholeRows = !draws(kClothCellsLod),
				}));
				if (skirt.has_value()) {
					part.cloths.back().skirt = *ownHang;
				}
				if (draws(part.def->toneLod)) {
					lightCloth(part, loftGeometry(part.spec, skirt.has_value() ? hipsOnTorso(skeleton, args.body) : 0.0F, 1.0F, layer.standOff, detail, ringShares));
					if (skirt.has_value()) {
						lightCloth(part, hangRings(*skirt, overlap));
					}
				}
			}
		}

		/// How far down the template of `legs` the bottom of `body` is.
		float Builder::bodyFootOn(const FigureHang& hang) const {
			return kLegsKnee * args.figure.skeleton.spineBelow / args.body.boneLengths[SkeletonDef::limbBone(hang.limb, 0)];
		}

		/// What a drawn hang's cloth lies on.
		HangSurface Builder::surfaceOf(const Part& hang) const {
			// Over a seated lap the top ring stands upright before the trunk, whose own lies flat.
			std::optional<ClothRing> waist;
			if (!args.clip.seated) {
				const LoftSpec&	  torso = parts[kTorsoPart].spec;
				const float		  hips = hipsOnTorso(args.figure.skeleton, args.body);
				const LoftSection section = sectionAt(args.body.sections[SkeletonDef::kSpineBone], hips);
				waist = ClothRing(
					torso.start + torso.along * (hips * torso.length) + torso.front * section.forward, torso.across, torso.front,
					glm::vec2{section.width, section.depth} + hang.hang->cloth->looseStart, torso.exponent
				);
			}
			return HangSurface(hang.spec, hang.hang->marks, waist);
		}

		/// The rings a hang's cloth is lit by, from its top to `to` on the template of `legs`.
		LoftGeometry Builder::hangRings(HangSurface& surface, float to) const {
			LoftGeometry	 geometry;
			std::vector<float> rows;
			for (const float mark : {0.0F, kLegsMidThigh / 2.0F, kLegsMidThigh, kLegsKnee, kLegsMidShin}) {
				if (mark < to) {
					rows.push_back(mark);
				}
			}
			rows.push_back(to);
			const int ringPoints = args.figure.tessellation.ringPoints[level];
			for (const float row : rows) {
				std::vector<glm::vec3>& ring = geometry.rings.emplace_back();
				for (int point = 0; point < ringPoints; ++point) {
					ring.push_back(surface.point(4.0F * static_cast<float>(point) / static_cast<float>(ringPoints), row));
				}
				geometry.centres.push_back((surface.point(0.0F, row) + surface.point(2.0F, row)) / 2.0F);
			}
			return geometry;
		}

		/// Wraps a drawn hang's cloth on its loft, the inside of it too where that can be seen.
		void Builder::wrapHang(Part& part) {
			const ClothLayer& layer = *part.hang->cloth;
			HangSurface		  surface = surfaceOf(part);
			const ClothCut&	  cut = *layer.slot->cuts[level];
			addCloth(part, layer, wrapCloth({
				.cut = cut,
				.firstRow = 0,
				.rowCount = cut.grid.rowCount(),
				.place = [&](SlotSide side, glm::vec2 at) { return surface.point(aroundBody(GarmentSlot::Legs, side, at.x, false), at.y); },
				.view = projection,
				.colors = layer.worn->colors,
				.leftOut = &layer.covered,
				.keepFarSide = part.insideSeen,
				.wholeRows = !draws(kClothCellsLod),
				.hollow = kOutlineHollow / pixelsPerMeter,
			}));
			if (draws(part.def->toneLod)) {
				lightCloth(part, hangRings(surface, part.hang->marks.back()));
			}
		}

		void Builder::addCloth(Part& part, const ClothLayer& layer, WrappedCloth wrapped) {
			PartCloth& cloth = part.cloths.emplace_back();
			cloth.layer = &layer;
			cloth.wrapped = std::move(wrapped);
			for (const std::vector<glm::vec2>& hull : cloth.wrapped.nearSide.hulls) {
				cloth.rims.push_back(grown(hull, rimWidth));
			}
		}

		/// Has the cloth last put on a part in its full colour where the light falls on `geometry`, and wherever it did
		/// already.
		void Builder::lightCloth(Part& part, const LoftGeometry& geometry) const {
			PartCloth& cloth = part.cloths.back();
			for (const Segment& segment : segmentsOf(geometry)) {
				cloth.lit.insert(cloth.lit.end(), segment.lit.begin(), segment.lit.end());
			}
			cloth.lit = hullOf(std::move(cloth.lit));
		}

		void Builder::outlineFarSides() {
			for (const size_t index : hangParts) {
				for (const PartCloth& cloth : parts[index].cloths) {
					for (const std::vector<glm::vec2>& hull : cloth.wrapped.farSide.hulls) {
						const Ring rim = grown(hull, rimWidth);
						if (draws(parts[index].def->rimLod)) {
							appendConvexFill(rim, view.outlineColor, work);
						}
						keepHull(rim);
					}
				}
			}
		}

		/// The inside of a drawn hang, which is seen past an opening, below a shorter side, and up its mouth.
		void Builder::drawFarSide(const Part& part) {
			const float shade = args.figure.shade * args.figure.shade;
			for (const PartCloth& cloth : part.cloths) {
				const ClothFace& face = cloth.wrapped.farSide;
				if (draws(part.def->rimLod)) {
					drawClothEdges(face);
				}
				for (const ClothPatch& patch : face.patches) {
					appendConvexFill(patch.ring, shaded(patch.color, shade), work);
				}
			}
		}

		/// The outlines of all drawn hangs, which go under the cloth of every one: a row's runs across what shows between
		/// a coat's two sides.
		void Builder::paintHangOutlines(const Ring* within) {
			for (const size_t index : hangParts) {
				if (!draws(parts[index].def->rimLod)) {
					continue;
				}
				for (const PartCloth& cloth : parts[index].cloths) {
					for (const Ring& rim : cloth.rims) {
						appendConvexFill(within != nullptr ? clipConvex(rim, *within) : rim, view.outlineColor, work);
					}
				}
			}
		}

		/// Hanging cloth that is drawn already goes back over a leg inside it that has been painted again within `region`.
		void Builder::paintHangsOver(const Ring& region) {
			if (!parts[hangParts.front()].drawn) {
				return;
			}
			paintHangOutlines(&region);
			for (const size_t index : hangParts) {
				for (const PartCloth& cloth : parts[index].cloths) {
					paintCloth(cloth, &region);
				}
			}
		}

		/// Whether a part's cloth comes to a joint at or near its end.
		bool Builder::wornAt(const Part& part, const ClothLayer& layer, glm::vec3 joint) const {
			const float at = std::clamp(glm::dot(joint - part.spec.start, part.spec.along) / part.spec.length, 0.0F, 1.0F);
			return at >= layer.standOff.from - kAtJoint && at <= layer.standOff.to + kAtJoint;
		}

		bool Builder::clothAt(const Part& part, glm::vec3 joint) const {
			return std::ranges::any_of(part.cloths, [&](const PartCloth& cloth) { return wornAt(part, *cloth.layer, joint); });
		}

		/// Paints a layer's pieces: the shaded tone, then the full one where the part is lit. `within` holds it inside a
		/// convex shape.
		void Builder::paintCloth(const PartCloth& cloth, const Ring* within) {
			const std::vector<ClothPatch>& patches = cloth.wrapped.nearSide.patches;
			const bool					   twoTone = !cloth.lit.empty();
			const auto					   inShade = [&](cedar::Color color) {
				return cloth.onHead ? inCrescent(color) : shaded(color, args.figure.shade);
			};
			const float					   litTurn = turnOf(cloth.lit);
			ScratchVector<Ring>			   held; ///< by patch, its part in `within`
			if (within != nullptr) {
				held.reserve(patches.size());
				for (const ClothPatch& patch : patches) {
					held.push_back(clipConvex(patch.ring, *within));
				}
			}
			const auto ringOf = [&](size_t index) {
				return within != nullptr ? std::span<const glm::vec2>(held[index]) : std::span<const glm::vec2>(patches[index].ring);
			};
			std::vector<uint8_t> allLit(patches.size(), 1);
			for (size_t index = 0; index < patches.size(); ++index) {
				const std::span<const glm::vec2> ring = ringOf(index);
				if (twoTone && !std::ranges::all_of(ring, [&](glm::vec2 point) { return insideConvex(cloth.lit, litTurn, point); })) {
					allLit[index] = 0;
					appendConvexFill(ring, inShade(patches[index].color), work);
				}
			}
			for (size_t index = 0; index < patches.size(); ++index) {
				if (allLit[index] != 0) {
					appendConvexFill(ringOf(index), patches[index].color, work);
					continue;
				}
				appendConvexFill(clipConvex(ringOf(index), cloth.lit), patches[index].color, work);
			}
		}

		/// Where this part and one already drawn wear one garment at their joint, the other's is painted again over this
		/// part's rim, so the cloth runs on with no line across it.
		void Builder::joinCloth(size_t index) {
			const Part& part = parts[index];
			for (const Seam& seam : seams) {
				if (seam.first != index && seam.second != index) {
					continue;
				}
				const Part& other = parts[seam.first == index ? seam.second : seam.first];
				if (!other.drawn) {
					continue;
				}
				// The other's outermost at the joint. With something else of its own over the garment they share, this
				// part's edge belongs over it.
				const auto theirs = std::find_if(other.cloths.rbegin(), other.cloths.rend(), [&](const PartCloth& cloth) { return wornAt(other, *cloth.layer, seam.point); });
				if (theirs == other.cloths.rend()) {
					continue;
				}
				const auto mine = std::ranges::find_if(part.cloths, [&](const PartCloth& cloth) {
					return cloth.layer->worn == theirs->layer->worn && wornAt(part, *cloth.layer, seam.point);
				});
				if (mine == part.cloths.end()) {
					continue;
				}
				// As far as anything this part wears reaches: a jacket's outline goes past the seat of the trousers.
				float off = 0.0F;
				for (const PartCloth& cloth : part.cloths) {
					off = std::max({off, cloth.layer->standOff.start, cloth.layer->standOff.end});
				}
				const float		radius = seam.radius + off + rimWidth;
				const glm::vec2 centre = project(seam.point);
				const Box		discBox{.low = centre - radius, .high = centre + radius};
				Ring			disc;
				for (int side = 0; side < kSeamDiscSides; ++side) {
					const float angle = 2.0F * std::numbers::pi_v<float> * static_cast<float>(side) / static_cast<float>(kSeamDiscSides);
					disc.push_back(centre + glm::vec2{std::cos(angle), std::sin(angle)} * radius);
				}
				Ring reach;
				for (const PartCloth& cloth : part.cloths) {
					for (const Ring& rim : cloth.rims) {
						if (!boxOf(rim).apartFrom(discBox)) {
							reach.insert(reach.end(), rim.begin(), rim.end());
						}
					}
				}
				if (const Ring region = clipConvex(disc, hullOf(std::move(reach))); region.size() >= 3) {
					// What it wears over that further from the joint (trousers over a shirt's tail) goes back on, and this
					// part's rim over it.
					paintCloth(*theirs, &region);
					for (auto cloth = theirs.base(); cloth != other.cloths.end(); ++cloth) {
						paintCloth(*cloth, &region);
						for (const ClothPatch& patch : cloth->wrapped.nearSide.patches) {
							if (!patch.big) {
								continue;
							}
							const Ring over = clipConvex(patch.ring, region);
							for (const Ring& rim : mine->rims) {
								appendConvexFill(clipConvex(over, rim), view.outlineColor, work);
							}
						}
					}
					if (other.covered && other.hang == nullptr) {
						paintHangsOver(region);
					}
				}
			}
		}

		/// The trunk is painted after hanging cloth, and lying down it is behind it: the seat, and what is worn there, go
		/// under the skirt of a garment over them again.
		void Builder::paintSkirtOver(const Part& part, const PartCloth& cloth, bool rimmed) {
			const Part& skirt = parts[*cloth.skirt];
			if (!skirt.drawn) {
				return;
			}
			HangSurface surface = surfaceOf(skirt);
			Ring		seat;
			for (const LoftGeometry& below : {loftGeometry(part.spec, 0.0F, hipsOnTorso(args.figure.skeleton, args.body), cloth.layer->standOff, detail, ringShares), hangRings(surface, bodyFootOn(*skirt.hang))}) {
				for (const Segment& segment : segmentsOf(below)) {
					seat.insert(seat.end(), segment.hull.begin(), segment.hull.end());
				}
			}
			seat = grown(hullOf(std::move(seat)), rimWidth);
			for (const PartCloth& hanging : skirt.cloths) {
				if (rimmed) {
					drawClothEdges(hanging.wrapped.nearSide, &seat);
				}
				paintCloth(hanging, &seat);
			}
		}

		/// The line along cloth's own drawn edges. Its inner half goes under the cloth.
		void Builder::drawClothEdges(const ClothFace& face, const Ring* within) {
			if (!draws(kClothEdgeLod)) {
				return;
			}
			for (const std::vector<glm::vec2>& line : face.lines) {
				// It is broken where it doubles back, as a cuff seen edge on does, since a mitre there is a spike.
				size_t from = 0;
				for (size_t point = 1; point < line.size(); ++point) {
					if (point + 1 < line.size() && glm::dot(line[point] - line[point - 1], line[point + 1] - line[point]) > 0.0F) {
						continue;
					}
					cedar::TessellatedMesh band;
					appendOpenStroke(std::span(line).subspan(from, point + 1 - from), view.outlineColor, 2.0F * lineWidth(kClothEdgeWidth), 0.0F, band);
					if (within == nullptr) {
						work.append(band);
					} else {
						for (size_t corner = 0; corner + 2 < band.indices.size(); corner += 3) {
							Ring triangle;
							for (size_t next = 0; next < 3; ++next) {
								const cedar::Vec2 vertex = band.vertices[band.indices[corner + next]];
								triangle.emplace_back(vertex.x, vertex.y);
							}
							appendConvexFill(clipConvex(triangle, *within), view.outlineColor, work);
						}
					}
					from = point;
				}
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

		void Builder::drawDecals(const Part& part, const PartLayer& layer, float from, float to) {
			if (layer.decals == nullptr || layer.decals->empty()) {
				return;
			}
			const std::vector<DecalShape> shapes = placeDecals({
				.spec = part.spec,
				.standOff = layer.standOff,
				.decals = *layer.decals,
				.colors = layer.worn != nullptr ? std::span<const cedar::Color>(layer.worn->colors) : std::span<const cedar::Color>(),
				.skin = args.body.parameters.skin,
				.from = from,
				.to = to,
				.pixelsPerMeter = pixelsPerMeter,
				.view = projection,
			});
			for (const DecalShape& shape : shapes) {
				if (!shape.fill) {
					stroke(shape.points, shape.color, shape.width, false);
					continue;
				}
				appendStarFill(shape.points, shape.color, work);
				if (shape.rim) {
					stroke(shape.points, view.outlineColor, kPatchRimWidth, true);
				}
			}
		}

		void Builder::drawPart(size_t index) {
			Part&			   part = parts[index];
			const float		   shade = args.figure.shade;
			const bool		   twoTone = draws(part.def->toneLod);
			const bool		   rimmed = draws(part.def->rimLod);
			const cedar::Color rimColor = view.outlineColor;

			// Cloth's outlines go first, and the skin's with them, under everything the part wears: painted in turn, a
			// jacket's would run across the shirt in its opening.
			const auto outlinedFirst = [&](const Chunk& chunk) { return !part.cloths.empty() && chunk.layer->worn == nullptr; };
			if (rimmed && !part.cloths.empty() && part.hang == nullptr) {
				for (const Chunk& chunk : part.chunks) {
					for (size_t segment = 0; segment < chunk.segments.size() && outlinedFirst(chunk); ++segment) {
						appendConvexFill(grown(chunk.segments[segment].hull, rimWidth), rimColor, work);
					}
				}
				for (const PartCloth& cloth : part.cloths) {
					for (const Ring& rim : cloth.rims) {
						appendConvexFill(rim, rimColor, work);
					}
				}
				joinCloth(index);
			}
			for (Chunk& chunk : part.chunks) {
				const cedar::Color	color = chunk.layer->color;
				ScratchVector<Ring> rims;
				rims.reserve(chunk.segments.size());
				for (const Segment& segment : chunk.segments) {
					rims.push_back(grown(segment.hull, rimWidth));
				}
				if (rimmed && !outlinedFirst(chunk)) {
					for (const Ring& rim : rims) {
						appendConvexFill(rim, rimColor, work);
					}
				}

				// A neighbour of the same colour that is already drawn is painted again over this part's rim near the
				// joint, so the joint shows no line.
				std::vector<const Segment*> patches;
				const auto fill = [&](std::span<const Segment* const> segments) {
					for (const Segment* segment : segments) {
						appendConvexFill(segment->hull, twoTone ? shaded(color, shade) : color, work);
					}
					if (twoTone) {
						for (const Segment* segment : segments) {
							appendConvexFill(segment->lit, color, work);
						}
					}
				};
				for (const Seam& seam : seams) {
					if (seam.first != index && seam.second != index) {
						continue;
					}
					Part& other = parts[seam.first == index ? seam.second : seam.first];
					if (!other.drawn || !rimmed || chunkAt(part, seam.point) != &chunk || clothAt(part, seam.point) || clothAt(other, seam.point)) {
						continue;
					}
					const Chunk* theirs = chunkAt(other, seam.point);
					if (theirs == nullptr || !sameColor(theirs->layer->color, color)) {
						continue;
					}
					if (!seam.masked) {
						std::vector<const Segment*> near;
						for (const Segment& segment : theirs->segments) {
							if (glm::distance(segment.centre, seam.point) < seam.radius * kSeamReach) {
								near.push_back(&segment);
							}
						}
						if (other.covered && hangFar.has_value()) {
							fill(near);
							// A little past it: along one and the same edge a thread of the leg would show.
							for (const Segment* segment : near) {
								paintHangsOver(grown(segment->hull, rimWidth));
							}
						} else {
							patches.insert(patches.end(), near.begin(), near.end());
						}
						continue;
					}
					// At a shoulder or hip the repaint is held inside a disc round the joint and inside this part's own
					// rim, so it can only replace this part's rim.
					const glm::vec2 centre = project(seam.point);
					Ring			disc;
					disc.reserve(kSeamDiscSides);
					for (int side = 0; side < kSeamDiscSides; ++side) {
						const float angle = 2.0F * std::numbers::pi_v<float> * static_cast<float>(side) / static_cast<float>(kSeamDiscSides);
						disc.push_back(centre + glm::vec2{std::cos(angle), std::sin(angle)} * seam.radius);
					}
					// Nearly every rim and every segment of theirs is clear of the disc, which its box says without a clip.
					const Box		  discBox{.low = centre - seam.radius, .high = centre + seam.radius};
					ScratchVector<Ring> regions;
					ScratchVector<Box>	regionBoxes;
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
				fill(patches);
				drawDecals(part, *chunk.layer, chunk.from, chunk.to);
				for (const Ring& rim : rims) {
					keepHull(rim);
				}
			}
			for (const PartCloth& cloth : part.cloths) {
				// With no skin there and nothing worn inside it, there is no seat to cover.
				if (cloth.skirt.has_value() && (!part.chunks.empty() || &cloth != &part.cloths.front())) {
					paintSkirtOver(part, cloth, rimmed);
				}
				if (rimmed) {
					drawClothEdges(cloth.wrapped.nearSide);
				}
				paintCloth(cloth, nullptr);
				for (const Ring& rim : cloth.rims) {
					keepHull(rim);
				}
			}
			if (part.dressed != nullptr) {
				for (const PartLayer& shell : part.dressed->shells) {
					drawDecals(part, shell, shell.standOff.from, shell.standOff.to);
				}
			}
			// A pack's far end, as a lid, when it is toward the viewer.
			if (part.pack != nullptr && glm::dot(part.spec.along, ray) > kEndCapSeen) {
				const LoftGeometry end = loftGeometry(part.spec, part.pack->to, part.pack->to, {}, detail, ringShares);
				std::vector<glm::vec2> lid;
				for (const glm::vec3 point : end.rings.front()) {
					lid.push_back(project(point));
				}
				lid = convexHull(std::move(lid));
				appendConvexFill(lid, part.pack->capColor, work);
				if (rimmed) {
					stroke(lid, rimColor, kEndCapRimWidth, true);
				}
			}
			for (const size_t cap : part.caps) {
				const std::vector<glm::vec2> outline = outlineOf(garments.caps[cap].volume, args.figure.tessellation.lumpPoints[level], projection);
				drawLump(outline, garments.caps[cap].color, false, part.def->toneLod, part.def->rimLod);
				keepHull(grown(outline, rimWidth));
			}
			part.drawn = true;
		}

		/// A lump's tones, as `outline` gives them, painted inside `within`.
		void Builder::fillLump(std::span<const glm::vec2> outline, std::span<const glm::vec2> within, cedar::Color color, bool flat, float toneLod) {
			if (flat || !draws(toneLod)) {
				appendConvexFill(within, color, work);
				return;
			}
			const float off = toneShift(outline, kLumpLitShift, pixelsPerMeter);
			const Ring	lit = clipConvex(shifted(outline, {-off, -0.8F * off}), within);
			appendConvexFill(within, shaded(color, args.figure.shade), work);
			appendConvexFill(lit, color, work);
		}

		void Builder::drawLump(std::span<const glm::vec2> outline, cedar::Color color, bool flat, float toneLod, float rimLod) {
			fillLump(outline, outline, color, flat, toneLod);
			if (draws(rimLod)) {
				stroke(outline, view.outlineColor, kLumpRimWidths * view.outlineHalfWidthMeters(), true);
			}
		}

		void Builder::strokeOutside(std::span<const glm::vec2> outline, std::span<const glm::vec2> shape, cedar::Color color, float width) {
			const size_t edges = outline.size();
			const auto	 inside = [&](size_t edge) {
				  return stretchInside(shape, outline[edge % edges], outline[(edge + 1) % edges]);
			};
			// From an edge that is partly inside round to itself, so no run outside is cut in two at the ring's seam.
			size_t first = 0;
			while (first < edges && !inside(first)) {
				++first;
			}
			if (first == edges) {
				stroke(outline, color, width, true);
				return;
			}
			Ring run;
			for (size_t edge = first; edge <= first + edges; ++edge) {
				const glm::vec2 from = outline[edge % edges];
				const glm::vec2 to = outline[(edge + 1) % edges];
				const auto		stretch = inside(edge);
				if (!stretch) {
					run.push_back(to);
					continue;
				}
				if (!run.empty()) {
					const glm::vec2 end = glm::mix(from, to, stretch->first);
					if (run.size() > 1 || end != run.front()) {
						run.push_back(end);
						stroke(run, color, width, false);
					}
					run.clear();
				}
				run.push_back(glm::mix(from, to, stretch->second));
			}
		}

		/// The drawn cloth on the head, innermost first, with the outlines of what of it reaches past the skull.
		std::vector<PartCloth> Builder::wrapHead(const Ellipsoid& head) const {
			const float			   tip = headTip(args.figure.face, pose.strength);
			const std::vector<glm::vec2> skull = outlineOf(head, args.figure.tessellation.lumpPoints[level], projection);
			const float			   skullTurn = turnOf(skull);
			std::vector<PartCloth> cloths;
			for (const HeadClothLayer& layer : headCloth) {
				Ellipsoid surface = head;
				surface.radii += layer.loose;
				PartCloth& cloth = cloths.emplace_back();
				cloth.onHead = true;
				cloth.wrapped = wrapCloth({
					.cut = *layer.cut,
					.firstRow = 0,
					.rowCount = layer.cut->grid.rowCount(),
					.place = [&](SlotSide side, glm::vec2 at) { return surfacePoint(surface, headDirectionAt({.side = side, .at = at}, tip)); },
					.view = projection,
					.colors = layer.worn->colors,
					.leftOut = &layer.covered,
					.wholeRows = !draws(kClothCellsLod),
					.ball = true,
					.hollow = kOutlineHollow / pixelsPerMeter,
				});
				if (draws(args.figure.body.headToneLod)) {
					const std::vector<glm::vec2> outline = outlineOf(surface, args.figure.tessellation.lumpPoints[level], projection);
					cloth.lit = shifted(outline, -kCrescentShare * toneShift(outline, kCrescentShift, pixelsPerMeter));
				}
				Ring all;
				for (const ClothPatch& patch : cloth.wrapped.nearSide.patches) {
					all.insert(all.end(), patch.ring.begin(), patch.ring.end());
				}
				Ring whole = hullOf(std::move(all));
				if (whole.size() < 3) {
					continue;
				}
				whole = grown(whole, rimWidth);
				for (const std::vector<glm::vec2>& hull : cloth.wrapped.nearSide.hulls) {
					Ring rim = grown(hull, rimWidth);
					if (!std::ranges::all_of(rim, [&](glm::vec2 point) { return insideConvex(skull, skullTurn, point); })) {
						cloth.rims.push_back(std::move(rim));
					}
				}
				// Round all of it is one shape to paint, but where an opening is at the skull's edge it would be filled in.
				float spill = 0.0F;
				for (const Ring& piece : convexDifference(convexDifference(whole, skull), cloth.rims)) {
					spill += std::abs(signedArea(piece));
				}
				if (spill * pixelsPerMeter * pixelsPerMeter < kOutlineSpill) {
					cloth.rims.assign(1, std::move(whole));
				}
			}
			return cloths;
		}

		void Builder::drawHead() {
			const FigureDef&	 figure = args.figure;
			const ExpressionDef* expression = args.expression;
			if (expression == nullptr) {
				const bool postured = args.posture != nullptr && !args.clip.lying && !args.posture->expression.empty();
				expression = figure.face.expression(!args.clip.expression.empty() ? args.clip.expression : postured ? args.posture->expression : "content");
			}
			const FigureHead head = describeHead({
				.figure = figure,
				.body = args.body,
				.expression = *expression,
				.strength = pose.strength,
				.away = pose.away,
				.steepCheats = projection.steepCheats,
				.headAxes = pose.headAxes,
				.light = projection.light,
				.outlineColor = view.outlineColor,
				.pixelsPerMeter = pixelsPerMeter,
				.coverColumns = figure.tessellation.coverColumns[level],
				.coverRows = static_cast<int>(std::lround(
					static_cast<float>(figure.tessellation.coverRows[level]) * std::lerp(kEyeLevelCoverRows, 1.0F, projection.steepCheats)
				)),
				.helmet = helmet.has_value() ? &*helmet : nullptr,
				.cloth = headCloth,
			});
			const int		lumpPoints = figure.tessellation.lumpPoints[level];
			const Ellipsoid volume{.centre = pose.joints[kHeadJoint], .radii = head.radii, .axes = pose.headAxes};
			const glm::vec3 normal = seenNormal(volume, projection);

			struct PlacedLump {
				const HeadLump* lump = nullptr;
				LumpSeen		seen;
			};
			std::vector<PlacedLump> lumps;
			for (const HeadLump& lump : head.lumps) {
				lumps.push_back({.lump = &lump, .seen = lumpSeen(volume, lump.direction, lump.radii, lumpPoints, projection)});
				noteOutline(lumps.back().seen.outline);
				keepHull(lumps.back().seen.outline);
			}
			const bool	rims = draws(figure.body.headRimLod);
			const float rimWidthMeters = kLumpRimWidths * view.outlineHalfWidthMeters();
			const float rimInset = rims ? lineWidth(rimWidthMeters) / 2.0F : 0.0F;
			const auto	behind = [](const PlacedLump& placed) {
				 return !placed.seen.toward || placed.lump->behind;
			};
			// The head hides some of it but not all.
			const auto comingRound = [](const PlacedLump& placed) {
				return !placed.lump->behind && !placed.seen.runs.empty();
			};
			// What stands off the head (a bun, a crest) is over its cloth; hair that lies on it, and an ear, are under.
			const auto overCloth = [&](const PlacedLump& placed) {
				return !headCloth.empty() && placed.lump->hair && !placed.lump->blend;
			};
			const auto fillOf = [&](const PlacedLump& placed, std::span<const glm::vec2> within) {
				fillLump(placed.seen.outline, within, placed.lump->color, placed.lump->flat, figure.body.headToneLod);
			};
			// What is seen over the head of a lump, inside `within`: all of one that is toward the viewer, and of one coming
			// round what is between the line where it meets the head and the outside of the head's rim, or of the hat's. The half
			// of that line's own rim is left clear, and where the line has none the head's rim gives way to the lump bit by bit.
			const auto fillOver = [&](const PlacedLump& placed, std::span<const glm::vec2> within, bool openMeeting) {
				const LumpSeen& seen = placed.seen;
				if (seen.toward) {
					fillOf(placed, within);
					return;
				}
				const glm::vec2 middle = project(volume.centre);
				const float		off = openMeeting ? rimInset * seen.hidden : rimInset;
				const float		clear = rimInset * kPastRim + (overCloth(placed) ? headCloth.back().loose : 0.0F);
				for (const LumpSeen::Run& run : seen.runs) {
					for (size_t point = 0; point + 1 < run.meeting.size(); ++point) {
						const glm::vec2	 out = glm::normalize(run.edge[point] - middle);
						const glm::vec2	 nextOut = glm::normalize(run.edge[point + 1] - middle);
						const std::array strip{
							run.meeting[point] + out * off,
							run.edge[point] + out * clear,
							run.edge[point + 1] + nextOut * clear,
							run.meeting[point + 1] + nextOut * off
						};
						const Ring inside = clipConvex(strip, within);
						if (!inside.empty()) {
							fillOf(placed, inside);
						}
					}
				}
			};
			// Masses of hair drawn together are one shape: each is painted again inside its own rim, over the others'.
			const auto joinHair = [&](const auto& inGroup, const auto& fill) {
				if (!rims ||
					std::ranges::count_if(lumps, [&](const PlacedLump& placed) { return placed.lump->hair && inGroup(placed); }) < 2) {
					return;
				}
				for (const PlacedLump& placed : lumps) {
					const Box box = boxOf(placed.seen.outline);
					if (!placed.lump->hair || !inGroup(placed) ||
						std::min(box.high.x - box.low.x, box.high.y - box.low.y) < 4.0F * rimInset) {
						continue;
					}
					// Nothing is left inside the rim of a thin mass that lies aslant in its box.
					const Ring within = shrunk(placed.seen.outline, rimInset);
					if (!within.empty()) {
						fill(placed, within);
					}
				}
			};
			// The head is painted over these, so of a rim only what is outside its outline is seen.
			const std::vector<glm::vec2> outline = outlineOf(volume, lumpPoints, projection);
			for (const PlacedLump& placed : lumps) {
				if (placed.lump->rimUnder && rims) {
					strokeOutside(placed.seen.outline, outline, view.outlineColor, rimWidthMeters);
				}
				if (behind(placed)) {
					fillOf(placed, placed.seen.outline);
					if (rims && !placed.lump->rimUnder) {
						strokeOutside(placed.seen.outline, outline, view.outlineColor, rimWidthMeters);
					}
				}
			}
			joinHair(behind, fillOf);
			const std::vector<PartCloth> cloths = wrapHead(volume);
			for (const PartCloth& cloth : cloths) {
				for (const Ring& rim : cloth.rims) {
					noteOutline(rim);
					keepHull(rim);
				}
			}

			noteOutline(outline);
			keepHull(grown(outline, rimWidth));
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
							// Cut where the head turns away: slid to the edge, a coarse quad's far corner would cross the whole head.
							Ring shape;
							for (size_t corner = 0; corner < 4; ++corner) {
								const glm::vec3 from = paint.directions[quad + corner];
								const glm::vec3 to = paint.directions[quad + (corner + 1) % 4];
								const float		fromSeen = glm::dot(from, normal);
								const float		toSeen = glm::dot(to, normal);
								if (fromSeen >= 0.0F) {
									shape.push_back(place(from));
								}
								if ((fromSeen >= 0.0F) != (toSeen >= 0.0F)) {
									shape.push_back(place(glm::normalize(glm::mix(from, to, fromSeen / (fromSeen - toSeen)))));
								}
							}
							if (shape.size() >= 3) {
								appendConvexFill(shape, paint.color, work);
							}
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
				const float off = toneShift(outline, kCrescentShift, pixelsPerMeter);
				for (const Ring& piece : convexDifference(outline, shifted(outline, -kCrescentShare * off))) {
					appendConvexFill(piece, kCrescentColor, work);
				}
			}
			if (rims) {
				stroke(outline, view.outlineColor, rimWidthMeters, true);
			}
			// What is seen of a lump grows from the head's edge as it comes round, so nothing pops.
			const auto drawOver = [&](const PlacedLump& placed) {
				const LumpSeen& seen = placed.seen;
				if (!rims || placed.lump->rimUnder) {
					fillOver(placed, seen.outline, placed.lump->blend || placed.lump->rimUnder);
					return;
				}
				const Ring within = shrunk(seen.outline, rimInset);
				if (placed.lump->blend) {
					// All of it up to the head's rim, and past that what is inside its own, so the two rims run on as one.
					for (const Ring& part : {clipConvex(seen.outline, shrunk(outline, rimInset)), within}) {
						if (!part.empty()) {
							fillOver(placed, part, true);
						}
					}
					if (seen.toward) {
						strokeOutside(seen.outline, outline, view.outlineColor, rimWidthMeters);
					}
					return;
				}
				if (seen.toward) {
					fillOver(placed, seen.outline, false);
					stroke(seen.outline, view.outlineColor, rimWidthMeters, true);
					return;
				}
				// The rim of one coming round is there from behind the head, unless a hat went over it.
				if (overCloth(placed)) {
					fillOver(placed, seen.outline, false);
					strokeOutside(seen.outline, outline, view.outlineColor, rimWidthMeters);
				} else if (!within.empty()) {
					fillOver(placed, within, false);
				}
				for (const LumpSeen::Run& run : seen.runs) {
					stroke(run.meeting, view.outlineColor, rimWidthMeters, false);
				}
			};
			const auto drawFront = [&](bool over) {
				for (const PlacedLump& placed : lumps) {
					if (comingRound(placed) && overCloth(placed) == over) {
						drawOver(placed);
					}
				}
				for (const PlacedLump& placed : lumps) {
					if (!behind(placed) && overCloth(placed) == over) {
						drawOver(placed);
					}
				}
				joinHair(
					[&](const PlacedLump& placed) { return (!behind(placed) || comingRound(placed)) && overCloth(placed) == over; },
					[&](const PlacedLump& placed, const Ring& within) { fillOver(placed, within, false); }
				);
				// From above a mass behind the head stands well clear of it. At eye level little of it does, and the rims of the
				// head and of a mass in front would cover that, so what is past the head is painted again, clear of a hat unless
				// it is coming round over it.
				if (projection.steepCheats >= 1.0F || !rims) {
					return;
				}
				for (const PlacedLump& placed : lumps) {
					if (!placed.lump->hair || !behind(placed) || overCloth(placed) != over) {
						continue;
					}
					ScratchVector<Ring> past = convexDifference(shrunk(placed.seen.outline, rimInset), outline);
					if (!over || !comingRound(placed)) {
						for (const PartCloth& cloth : cloths) {
							past = convexDifference(std::move(past), cloth.rims);
						}
					}
					for (const Ring& piece : past) {
						fillOf(placed, piece);
					}
				}
			};
			drawFront(false);
			// Past the head a hat's outline is over the hair and ears under it, and leaves its openings as they are.
			if (rims) {
				for (const PartCloth& cloth : cloths) {
					for (const Ring& rim : cloth.rims) {
						for (const Ring& piece : convexDifference(rim, outline)) {
							appendConvexFill(piece, view.outlineColor, work);
						}
					}
				}
			}
			for (const PartCloth& cloth : cloths) {
				if (rims) {
					drawClothEdges(cloth.wrapped.nearSide);
				}
				paintCloth(cloth, nullptr);
			}
			if (!cloths.empty()) {
				drawFront(true);
			}
		}

		void Builder::arrange() {
			const FigureDef&   figure = args.figure;
			const FigureBody&  body = args.body;
			const SkeletonDef& skeleton = figure.skeleton;
			pose = poseOf(args);
			dressed = dressFigure(figure, body, args.outfit, pixelsPerMeter, args.clip);
			helmet = helmetOf(figure, args.outfit, pixelsPerMeter, args.clip);
			headCloth = dressHead(args.outfit, level, args.clip);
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

			const auto addPart = [&](size_t bone, glm::vec3 start, glm::vec3 end, bool trunk) -> OrderPart& {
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
			const std::vector<FigurePartSpan> spans = figurePartSpans(skeleton, pose);
			const auto hangs = [&](const FigurePartSpan& span) {
				return glm::normalize(span.start - span.end).z > std::lerp(kEyeLevelHanging, 2.0F, projection.steepCheats);
			};
			for (size_t index = 0; index < spans.size(); ++index) {
				const FigurePartSpan& span = spans[index];
				OrderPart&			  proxies = addPart(span.bone, span.start, span.end, span.trunk);
				proxies.spine = index == kTorsoPart || index == kNeckPart;
				if (index == kTorsoPart) {
					proxies.group = trunkGroup;
					proxies.torso = true;
					proxies.trunk = true;
					// The torso is wider than its bone: spheres across the chest, one at the belly, two at the hips.
					const auto onSpine = [&](float share, float across, float forward) {
						return hips + spineUp * (share * spineLength) + pose.across * across + pose.front * forward;
					};
					const float shoulder = body.value("shoulderOffset");
					const float hip = body.value("hipHalf");
					proxies.proxies.clear();
					for (const float side : {-0.5F, 0.0F, 0.5F}) {
						proxies.proxies.push_back({onSpine(0.66F, side * shoulder, 0.0F), 0.12F + 0.03F * body.girth});
					}
					proxies.proxies.push_back({onSpine(0.3F, 0.0F, 0.03F * body.girth), 0.13F + 0.05F * body.girth});
					for (const float side : {-0.4F, 0.4F}) {
						proxies.proxies.push_back({onSpine(0.0F, side * hip, 0.0F), 0.12F});
					}
				}
				if (!span.limb.has_value()) {
					continue;
				}
				const size_t limb = *span.limb;
				const bool	 arm = skeleton.limbs[limb].mount == skeleton.spineTopJoint;
				proxies.group = 1 + static_cast<int>(limb * 2 + span.side);
				proxies.arm = arm;
				proxies.trunk = !arm && span.limbBone == 0;
				if (proxies.trunk && hangs(span)) {
					order[kTorsoPart].after.push_back(index);
				}
				if (!arm && span.limbBone == 1 && hangs(span) && hangs(spans[index - 1])) {
					proxies.after.push_back(index - 1);
				}
				if (draws(skeleton.limbs[limb].bones[span.limbBone].seamLod)) {
					seams.push_back({
						.first = span.limbBone == 0 ? kTorsoPart : index - 1,
						.second = index,
						.point = span.start,
						.radius = body.seamRadii[span.bone] *
								  (span.limbBone == 0 ? std::lerp(kEyeLevelSeam, 1.0F, projection.steepCheats) : 1.0F),
						.masked = span.limbBone == 0,
					});
				}
			}
			for (size_t index = 0; index < parts.size(); ++index) {
				parts[index].dressed = &dressed[index];
			}

			// What the outfit adds to the parts: caps on joints, a pack on the back, a hang over the legs.
			garments = wearGarments({
				.figure = figure,
				.body = body,
				.outfit = args.outfit,
				.dressed = dressed,
				.pose = pose,
				.spans = spans,
				.pixelsPerMeter = pixelsPerMeter,
				.clip = args.clip,
				.steepCheats = projection.steepCheats,
			});
			for (size_t cap = 0; cap < garments.caps.size(); ++cap) {
				parts[garments.caps[cap].part].caps.push_back(cap);
			}
			const BodyPartDef* torsoDef = parts[kTorsoPart].def;
			const auto addGarmentPart = [&](LoftSpec spec, std::span<const SectionKey> partKeys, float exponent, cedar::Color color, const FigureWorn* worn,
											const std::vector<GarmentDecalDef>* decals, float from, float to, std::span<const OrderProxy> proxies,
											const BodyPartDef* def = nullptr, bool roundEnds = false) -> size_t {
				Part& part = parts.emplace_back();
				part.bone = SkeletonDef::kSpineBone;
				part.def = def != nullptr ? def : torsoDef;
				part.spec = spec;
				part.spec.keys = partKeys;
				part.spec.exponent = exponent;
				part.spec.roundStart = roundEnds;
				part.spec.roundEnd = roundEnds;
				part.whole =
					&garmentLayers.emplace_back(PartLayer{.standOff = {}, .color = color, .rank = 0, .worn = worn, .decals = decals});
				part.from = from;
				part.to = to;
				OrderPart& proxied = order.emplace_back();
				proxied.proxies.assign(proxies.begin(), proxies.end());
				return parts.size() - 1;
			};
			std::vector<size_t> packParts;
			for (const FigurePack& pack : garments.packs) {
				const size_t index = addGarmentPart(parts[kTorsoPart].spec, pack.keys, pack.squareness, pack.color, nullptr, &pack.trim, pack.from, pack.to, pack.proxies);
				parts[index].pack = &pack;
				packParts.push_back(index);
				// Of the trunk, as the hang is: an arm is in front of the back and what is on it, or behind both.
				order[index].group = trunkGroup;
				order[index].trunk = true;
			}
			for (const FigureHang& hang : garments.hangs) {
				const size_t index = addGarmentPart(
					loftOf(hang, pose, torsoDef->exponent), hang.keys, torsoDef->exponent, hang.color, hang.worn,
					hang.def != nullptr ? &hang.def->decals : nullptr, 0.0F, 1.0F, hang.proxies
				);
				parts[index].hang = hang.cloth != nullptr ? &hang : nullptr;
				parts[index].covered = true;
				hangParts.push_back(index);
				for (size_t under = 0; under < spans.size(); ++under) {
					const FigurePartSpan& span = spans[under];
					if (span.limb == hang.limb && (span.limbBone == 0 || (span.limbBone == 1 && hang.coversSecond))) {
						parts[under].covered = true;
					}
				}
				if (draws(skeleton.limbs[hang.limb].bones[0].seamLod)) {
					seams.push_back({
						.first = kTorsoPart,
						.second = index,
						.point = hang.start,
						.radius =
							hang.keys.front().width * kHangSeamReach + glm::distance(hang.start, hips) * (1.0F - projection.steepCheats),
						.masked = true,
					});
				}
			}

			// The hair's fall down the back, a part of its own. It stands off what the back wears where it ends.
			hairPart.rimLod = figure.body.headRimLod;
			hairPart.toneLod = figure.body.headToneLod;
			std::optional<size_t> fallPart;
			fall = hairFall({
				.figure = figure,
				.body = body,
				.pose = pose,
				.wornOnBack = dressed[SkeletonDef::kSpineBone].wornBetween(kFallRestsFrom, 1.0F),
				.covered = helmet.has_value() || underHeadCloth(headCloth, headDirection(180.0F, kNapeElevation)),
				.pixelsPerMeter = pixelsPerMeter,
			});
			if (fall.has_value()) {
				std::vector<OrderProxy> proxies;
				for (const float share : {0.0F, 0.5F, 1.0F}) {
					const LoftSection section = sectionAt(fall->keys, share);
					proxies.push_back({glm::mix(fall->start, fall->end, share), (section.width + section.depth) / 2.0F});
				}
				fallPart = addGarmentPart(
					makeLoftSpec(fall->start, fall->end, pose.across, pose.front, false), fall->keys, 2.0F, fall->color, nullptr, nullptr, 0.0F, 1.0F, proxies, &hairPart,
					true
				);
			}
			if (!hangParts.empty()) {
				addHangingEntries(spans);
			}
			if (fallPart.has_value()) {
				orderHairFall(
					order,
					*fallPart,
					kNeckPart,
					hangNear.has_value() ? std::span<const size_t>(&*hangNear, 1) : std::span<const size_t>(),
					packParts,
					glm::dot(pose.front, ray) < -kEdgeOn * (1.0F - projection.steepCheats)
				);
			}

			headIndex = order.size();
			// The neck's top is inside the head, so the head is over it at any pose: judged by their spheres, a sleeper with
			// his head up the screen had his neck drawn over his chin. A fall leaves the skull inside the head too.
			order.push_back({.proxies = {{pose.joints[kHeadJoint], 0.13F * body.headScale}}, .after = {kNeckPart}});
			if (fallPart.has_value()) {
				order[headIndex].after.push_back(*fallPart);
			}
			if (args.cloth != nullptr && args.clip.lying && !args.cloth->shapes.empty()) {
				// A cover is over every part but the neck, and the head is over it. Against the neck it stands as its
				// shapes' middles do.
				coverIndex = order.size();
				OrderPart& over = order.emplace_back();
				for (const CoverShape& shape : args.cloth->shapes) {
					std::vector<glm::vec3> points = shape.points;
					for (const std::vector<glm::vec3>& ring : shape.rings) {
						points.insert(points.end(), ring.begin(), ring.end());
					}
					glm::vec3 middle{0.0F};
					for (const glm::vec3 point : points) {
						middle += turned(point) / static_cast<float>(points.size());
					}
					float reach = 0.0F;
					for (const glm::vec3 point : points) {
						reach = std::max(reach, glm::distance(turned(point), middle));
					}
					over.proxies.push_back({middle, reach / 2.0F});
				}
				for (size_t index = 0; index < headIndex; ++index) {
					if (index != kNeckPart) {
						over.after.push_back(index);
					}
				}
				order[headIndex].after.push_back(*coverIndex);
				for (const size_t hidden : args.cloth->hides) {
					if (hidden < parts.size()) {
						parts[hidden].hidden = true;
					}
				}
				// Hanging cloth whose limbs are all under the cover is under it too.
				if (std::ranges::all_of(hangLegs, [&](size_t under) { return parts[under].hidden; })) {
					for (const size_t hang : hangParts) {
						parts[hang].hidden = true;
					}
				}
			}

			// What he carries is no part of the mesh, but it has a place in the order: the mesh is cut in two there.
			if (args.carried != nullptr && args.clip.hands == ClipHands::Holding) {
				const FigureCarried&  carried = *args.carried;
				const FigurePartSpan& torso = spans[kTorsoPart];
				const LoftSection	  chest = sectionAt(body.sections[SkeletonDef::kSpineBone], kCarriedAtChest);
				const float			  worn = dressed[SkeletonDef::kSpineBone].wornBetween(kCarriedAtChest - 0.01F, kCarriedAtChest + 0.01F);
				const glm::vec2		  flatFront{pose.front.x, pose.front.y};
				const glm::vec2		  ahead = glm::length(flatFront) > 0.0F ? glm::normalize(flatFront) : glm::vec2{0.0F, 1.0F};
				const glm::vec3 atChest = glm::mix(torso.start, torso.end, kCarriedAtChest);
				const float		chestFront = chest.forward + chest.depth + worn;
				std::vector<ArmParts> arms;
				float				  armHeight = 0.0F;
				float				  elbowRadius = 0.0F;
				float				  handOut = std::numeric_limits<float>::max();
				for (size_t index = 0; index < spans.size(); ++index) {
					const FigurePartSpan& span = spans[index];
					if (!span.limb.has_value() || span.limbBone != 0 || skeleton.limbs[*span.limb].mount != skeleton.spineTopJoint) {
						continue;
					}
					arms.push_back({.upper = index, .fore = index + 1, .hand = index + 2});
					armHeight += spans[index + 1].start.z + spans[index + 1].end.z;
					const SectionKey& elbow = body.sections[spans[index + 1].bone].front();
					elbowRadius = (elbow.width + elbow.depth) / 2.0F;
					const glm::vec3 hand = spans[index + 2].end - atChest;
					handOut = std::min(handOut, glm::dot(glm::vec2{hand.x, hand.y}, ahead) - chestFront);
				}
				if (!arms.empty()) {
					const glm::vec2 flat = glm::vec2{atChest.x, atChest.y} + ahead * (chestFront + kCarriedOutShare * carried.halfDepth);
					const glm::vec3 middle{flat.x, flat.y, armHeight / static_cast<float>(arms.size() * 2) + elbowRadius + kCarriedOverArms + carried.halfHeight};
					const glm::vec2 flatAcross{pose.across.x, pose.across.y};
					const glm::vec3 along = glm::length(flatAcross) > 0.0F ? glm::vec3{glm::normalize(flatAcross), 0.0F} : glm::vec3{1.0F, 0.0F, 0.0F};
					carriedIndex = order.size();
					carriedPoint = project(middle);
					OrderPart& held = order.emplace_back();
					for (const float share : {-0.8F, -0.4F, 0.0F, 0.4F, 0.8F}) {
						held.proxies.push_back({middle + along * (share * carried.halfWidth), carried.halfDepth});
					}
					// His hands are over something they reach past (a log), and under something deeper (a crate): past
					// its far face, which is its whole depth out from where its near face stands.
					carriedHandsOver = handOut > (kCarriedOutShare + 1.0F) * carried.halfDepth;
					orderCarried(order, *carriedIndex, arms, kNeckPart, headIndex, glm::dot(pose.front, ray) < 0.0F, carriedHandsOver);
				}
			}

			// Hanging cloth and what is under it are not sorted: the rest are, under their own numbers.
			constexpr size_t	   kUnsorted = std::numeric_limits<size_t>::max();
			std::vector<size_t>	   sortedAs(order.size(), kUnsorted);
			std::vector<size_t>	   entries;
			std::vector<OrderPart> sorting;
			for (size_t index = 0; index < order.size(); ++index) {
				if (index < parts.size() && parts[index].covered) {
					continue;
				}
				sortedAs[index] = entries.size();
				entries.push_back(index);
			}
			for (const size_t index : entries) {
				OrderPart& entry = sorting.emplace_back(order[index]);
				std::vector<size_t> after;
				for (const size_t other : entry.after) {
					if (sortedAs[other] != kUnsorted) {
						after.push_back(sortedAs[other]);
					}
				}
				entry.after = std::move(after);
			}
			const PartOrder sorted = orderParts(sorting, projection);
			loops += sorted.loops;
			for (const size_t entry : sorted.order) {
				drawOrder.push_back(entries[entry]);
			}
		}

		/// The two places hanging cloth has in the order, for all of it together: its far side with the legs in it, and
		/// its near side.
		void Builder::addHangingEntries(std::span<const FigurePartSpan> spans) {
			std::vector<OrderPart> legs;
			std::vector<size_t>	   legParts;
			OrderPart			   hanging{.group = order[kTorsoPart].group, .trunk = true};
			for (const size_t hang : hangParts) {
				hanging.proxies.insert(hanging.proxies.end(), order[hang].proxies.begin(), order[hang].proxies.end());
			}
			for (size_t part = 0; part < spans.size(); ++part) {
				if (parts[part].covered) {
					legParts.push_back(part);
					legs.push_back({.proxies = order[part].proxies, .group = order[part].group});
				}
			}
			if (std::ranges::none_of(hangParts, [&](size_t hang) { return parts[hang].hang != nullptr; })) {
				// A measured hang goes all the way round and has no far side to see: its legs go just before it.
				hangLegs = std::move(legParts);
				hangNear = order.size();
				order.push_back(std::move(hanging));
				return;
			}
			hangFar = order.size();
			hangNear = order.size() + 1;
			// What comes out below the cloth is past the plane its hem is in, so it is in front of the cloth or behind it as
			// the viewer is on that side of the plane or this one. Cloth over a seated lap falls from the knees, and its hem
			// is over the feet.
			const FigureHang& longest = *std::ranges::max_element(garments.hangs, {}, &FigureHang::hem);
			const bool		  hemFirst = !longest.fallsTo.has_value() && glm::dot(longest.end - longest.start, ray) > 0.0F;
			for (size_t part = 0; part < spans.size(); ++part) {
				if (parts[part].covered || spans[part].limb != longest.limb) {
					continue;
				}
				order[part].after.push_back(*hangFar);
				if (hemFirst) {
					order[part].after.push_back(*hangNear);
				} else {
					hanging.after.push_back(part);
				}
			}
			const PartOrder sorted = orderParts(legs, projection);
			loops += sorted.loops;
			for (const size_t leg : sorted.order) {
				hangLegs.push_back(legParts[leg]);
			}
			order.push_back({.proxies = hanging.proxies, .group = hanging.group, .trunk = true});
			hanging.after.push_back(*hangFar);
			order.push_back(std::move(hanging));
			order[kTorsoPart].after.push_back(*hangNear);
		}

		/// Cloth with no gap in it and its mouth turned from the viewer hides its own inside, that of any no longer under
		/// it, and the thighs.
		void Builder::leaveOutInside() {
			for (size_t outer = 0; outer < hangParts.size(); ++outer) {
				const FigureHang* hang = parts[hangParts[outer]].hang;
				if (hang == nullptr || glm::dot(hang->end - hang->start, ray) >= 0.0F ||
					!hang->cloth->slot->cuts[level]->closed) {
					continue;
				}
				for (size_t inner = 0; inner <= outer; ++inner) {
					Part& under = parts[hangParts[inner]];
					under.insideSeen = under.insideSeen && under.hang != nullptr && under.hang->hem > hang->hem;
				}
				// Down to the middle of the shin it has both knees well inside it.
				for (const size_t leg : hangLegs) {
					if (leg == args.figure.skeleton.limbPart(hang->limb, kLeftSide, 0) || leg == args.figure.skeleton.limbPart(hang->limb, kRightSide, 0)) {
						parts[leg].hidden = parts[leg].hidden || hang->marks.back() >= kLegsMidShin;
					}
				}
			}
		}

		void Builder::draw() {
			const FigureTessellation& tessellation = args.figure.tessellation;
			detail = {
				.roundEndRings = tessellation.roundEndRings[level],
				.midStations = tessellation.midStations[level],
			};
			rimWidth = lineWidth(view.outlineHalfWidthMeters());
			leaveOutInside();
			for (Part& part : parts) {
				if (part.dressed != nullptr) {
					cutPart(part, *part.dressed);
					wrapSlots(part);
				} else if (part.hang != nullptr) {
					wrapHang(part);
				} else {
					cutWhole(part, *part.whole, part.from, part.to);
				}
			}
			const auto drawn = [&](const std::vector<OrderProxy>& proxies, const auto& draw) {
				const size_t firstIndex = work.indices.size();
				const size_t firstHull = hulls.size();
				draw();
				pieces.push_back({
					.proxies = proxies,
					.firstIndex = firstIndex,
					.indexCount = work.indices.size() - firstIndex,
					.firstHull = firstHull,
					.hullCount = hulls.size() - firstHull,
				});
			};
			const auto drawLegs = [&] {
				for (const size_t leg : hangLegs) {
					if (!parts[leg].hidden) {
						drawn(order[leg].proxies, [&] { drawPart(leg); });
					}
				}
			};
			for (const size_t index : drawOrder) {
				if (index == carriedIndex) {
					carry = FigureCarry{
						.point = carriedPoint,
						.indexCount = static_cast<uint32_t>(work.indices.size()),
						.handsOver = carriedHandsOver,
					};
				} else if (index == headIndex) {
					drawn(order[index].proxies, [&] { drawHead(); });
				} else if (index == coverIndex) {
					drawn(order[index].proxies, [&] { drawCover(); });
				} else if (index == hangFar) {
					// From inside, the outermost is the furthest.
					bool outlined = false;
					for (const size_t hang : hangParts | std::views::reverse) {
						if (parts[hang].hidden) {
							continue;
						}
						drawn(order[hang].proxies, [&] {
							if (!std::exchange(outlined, true)) {
								outlineFarSides();
							}
							drawFarSide(parts[hang]);
						});
					}
					drawLegs();
				} else if (index == hangNear) {
					if (!hangFar.has_value()) {
						drawLegs();
					}
					bool outlined = false;
					for (const size_t hang : hangParts) {
						if (parts[hang].hidden) {
							continue;
						}
						drawn(order[hang].proxies, [&] {
							if (!std::exchange(outlined, true)) {
								paintHangOutlines(nullptr);
							}
							drawPart(hang);
						});
					}
				} else if (!parts[index].hidden) {
					drawn(order[index].proxies, [&] { drawPart(index); });
				}
			}
		}

	} // namespace

	FigurePose poseOf(const FigureMeshArgs& args) {
		const float	   girth = args.body.girth;
		FigureChannels channels = evaluateClip(args.figure, args.clip, args.phase - std::floor(args.phase), girth);
		if (args.posture != nullptr) {
			channels = layPosture(args.figure, args.clip, std::move(channels), *args.posture, girth);
		}
		return poseFigure(
			args.figure, args.body, args.clip, channels, args.pins, args.turnRadians, viewProjection(args.viewpoint, args.view).steepCheats
		);
	}

	int figureOrderLoops(const FigureMeshArgs& args) {
		Builder builder(args, args.level, false);
		builder.arrange();
		return builder.loops;
	}

	FigureMesh buildFigureMesh(const FigureMeshArgs& args) {
		FigureMesh result;
		if (args.level >= args.figure.detailLevels.size()) {
			result.error = "the figure has no detail level " + std::to_string(args.level);
			return result;
		}
		// A figure seated in an item is cut among its strips, his outline with him.
		const bool				 sliced = args.clip.seated && args.seat != nullptr && !args.seat->strips.empty();
		const FigureScratch::Use scratch;
		Builder					 builder(args, args.level, args.outlineHulls || sliced);
		builder.arrange();
		builder.draw();
		if (sliced) {
			SlicedFigure cut =
				sliceFigure(builder.work, builder.hulls, builder.pieces, *args.seat, viewProjection(args.viewpoint, args.view));
			builder.work = std::move(cut.work);
			builder.hulls = std::move(cut.hulls);
			result.slices = std::move(cut.slices);
			result.hullSlices = std::move(cut.hullSlices);
		}
		if (builder.work.positions.size() > std::numeric_limits<uint16_t>::max()) {
			if (args.level > 0) {
				FigureMeshArgs coarser = args;
				--coarser.level;
				return buildFigureMesh(coarser);
			}
			result.error = "the figure's mesh has " + std::to_string(builder.work.positions.size()) + " vertices, past the 65,535 one mesh holds";
			return result;
		}
		static std::atomic<uint64_t> numbered{0};
		result.number = ++numbered;
		// Copies, for their exact size: the vectors they grew in hold up to half as much again, and the mesh is kept.
		result.mesh.vertices = builder.work.positions;
		result.mesh.colors = builder.work.colors;
		result.mesh.indices.reserve(builder.work.indices.size());
		for (const uint32_t index : builder.work.indices) {
			result.mesh.indices.push_back(static_cast<uint16_t>(index));
		}
		result.carry = builder.carry;
		result.crown = builder.crown;
		result.frontGroundY = builder.frontGroundY;
		for (const auto& vertex : result.mesh.vertices) {
			result.minX = std::min(result.minX, vertex.x);
			result.maxX = std::max(result.maxX, vertex.x);
		}
		result.orderLoops = builder.loops;
		result.level = args.level;
		result.paintsPastOutline = builder.paintsPastOutline;
		if (args.outlineHulls) {
			const uint8_t reference = referenceDetailLevel(args.figure.detailLevels);
			if (reference == args.level) {
				result.outlineHulls = std::move(builder.hulls);
			} else {
				Builder outline(args, reference, true);
				outline.arrange();
				outline.draw();
				result.outlineHulls = std::move(outline.hulls);
				if (sliced) {
					// The reference level's hulls, each in the slice of this level's mesh that is keyed as its own is. A
					// part this level leaves out may be alone at its place: its hull goes with the last slice this
					// level draws no later than there, or with the first.
					SlicedFigure cut = sliceFigure(
						outline.work, result.outlineHulls, outline.pieces, *args.seat, viewProjection(args.viewpoint, args.view)
					);
					result.outlineHulls = std::move(cut.hulls);
					result.hullSlices.clear();
					for (const uint32_t slice : cut.hullSlices) {
						uint32_t mine = 0;
						for (uint32_t drawn = 0; drawn < result.slices.size() && result.slices[drawn].notAfter(cut.slices[slice]); ++drawn) {
							mine = drawn;
							if (result.slices[drawn].sameKey(cut.slices[slice])) {
								break;
							}
						}
						result.hullSlices.push_back(mine);
					}
				}
			}
		}
		return result;
	}

} // namespace assets
