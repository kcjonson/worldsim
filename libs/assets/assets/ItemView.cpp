#include "assets/ItemView.h"

#include "assets/DetailLevels.h"
#include "assets/PointTurn.h"

#include <boolean/RingBoolean.h>
#include <core/Vec2i64.h>
#include <silhouette/Silhouette.h>
#include <vector/SVGLoader.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <limits>
#include <map>
#include <numbers>
#include <optional>
#include <span>

namespace assets {

	namespace {

		constexpr float kInfinity = std::numeric_limits<float>::infinity();

		Foundation::Color shaded(Foundation::Color color, float shade) {
			return {std::min(color.r * shade, 1.0F), std::min(color.g * shade, 1.0F), std::min(color.b * shade, 1.0F), color.a};
		}

		/// Triangles with 32-bit indices while a view is put together; it becomes a 16-bit mesh at the end.
		struct WorkMesh {
			std::vector<glm::vec2>		   positions;
			std::vector<Foundation::Color> colors;
			std::vector<uint32_t>		   indices;
			/// A shape of a drawing that came back from tessellation without its fill or stroke, as the refusal names it.
			std::optional<std::string> lostShape;

			uint32_t add(glm::vec2 position, Foundation::Color color) {
				positions.push_back(position);
				colors.push_back(color);
				return static_cast<uint32_t>(positions.size() - 1);
			}

			void append(const renderer::TessellatedMesh& mesh) {
				const auto base = static_cast<uint32_t>(positions.size());
				for (size_t i = 0; i < mesh.vertices.size(); ++i) {
					add(mesh.vertices[i], mesh.hasColors() ? mesh.colors[i] : Foundation::Color::white());
				}
				for (const uint16_t index : mesh.indices) {
					indices.push_back(base + index);
				}
			}
		};

		/// The points `inward` of a line through `point` (distance >= 0) are kept.
		struct HalfPlane {
			glm::vec2 point{0.0F};
			glm::vec2 inward{0.0F};

			[[nodiscard]] float distance(glm::vec2 position) const { return (position.x - point.x) * inward.x + (position.y - point.y) * inward.y; }
		};

		constexpr uint32_t kNone = std::numeric_limits<uint32_t>::max();

		/// A vertex of a triangle being clipped. A source vertex has `from` its index in the source and `to` kNone. A cut
		/// vertex made on a source edge (a band edge's exact cut) is on the edge from `from` to `to`; one made by
		/// interpolating a polygon edge lies on an earlier plane's line instead and is not on a source edge.
		enum class Place : uint8_t { Source, OnSourceEdge, OnPlane };

		struct ClipVertex {
			glm::vec2		  position{0.0F};
			Foundation::Color color;
			uint32_t		  from = kNone;
			uint32_t		  to = kNone;
			Place			  place = Place::Source;
		};

		Foundation::Color mixed(const Foundation::Color& from, const Foundation::Color& to, float along) {
			const auto mix = [&](float first, float second) { return first + (second - first) * along; };
			return {mix(from.r, to.r), mix(from.g, to.g), mix(from.b, to.b), mix(from.a, to.a)};
		}

		/// The source edge a polygon edge lies along, when it lies along one: both ends source vertices (an edge of the
		/// triangle), a source vertex and a cut on an edge of its own, or two cuts on the same source edge.
		std::optional<std::pair<uint32_t, uint32_t>> sourceEdgeOf(const ClipVertex& current, const ClipVertex& following) {
			const bool currentSource = current.place == Place::Source;
			const bool followingSource = following.place == Place::Source;
			if (currentSource && followingSource) {
				return std::make_pair(current.from, following.from);
			}
			if (currentSource || followingSource) {
				const ClipVertex& vertex = currentSource ? current : following;
				const ClipVertex& cut = currentSource ? following : current;
				if (cut.place == Place::OnSourceEdge && (vertex.from == cut.from || vertex.from == cut.to)) {
					return std::make_pair(cut.from, cut.to);
				}
				return std::nullopt;
			}
			if (current.place == Place::OnSourceEdge && following.place == Place::OnSourceEdge && std::minmax(current.from, current.to) == std::minmax(following.from, following.to)) {
				return std::make_pair(current.from, current.to);
			}
			return std::nullopt;
		}

		/// Where the edge from `current` to `following` crosses a half-plane's line. On a vertical line (a band edge) an
		/// edge along a source edge is cut from that source edge, its ends in a fixed order, at exactly the line's x, so the
		/// strips either side of a band edge make bit-identical vertices and no hairline opens between them. Any other
		/// cut interpolates the polygon edge and is marked as on no source edge.
		ClipVertex cutBetween(const ClipVertex& current, const ClipVertex& following, float currentSide, float followingSide, const HalfPlane& plane,
							  const WorkMesh& source) {
			const std::optional<std::pair<uint32_t, uint32_t>> edge = plane.inward.y == 0.0F ? sourceEdgeOf(current, following) : std::nullopt;
			if (edge.has_value() && source.positions[edge->first].x != source.positions[edge->second].x) {
				auto [first, second] = *edge;
				const glm::vec2& firstPosition = source.positions[first];
				const glm::vec2& secondPosition = source.positions[second];
				if (secondPosition.x < firstPosition.x || (secondPosition.x == firstPosition.x && secondPosition.y < firstPosition.y)) {
					std::swap(first, second);
				}
				const glm::dvec2 low(source.positions[first]);
				const glm::dvec2 high(source.positions[second]);
				const double	 along = (static_cast<double>(plane.point.x) - low.x) / (high.x - low.x);
				return {
					{plane.point.x, static_cast<float>(low.y + (high.y - low.y) * along)},
					mixed(source.colors[first], source.colors[second], static_cast<float>(along)),
					first,
					second,
					Place::OnSourceEdge,
				};
			}
			const float along = currentSide / (currentSide - followingSide);
			return {current.position + (following.position - current.position) * along, mixed(current.color, following.color, along), kNone, kNone, Place::OnPlane};
		}

		/// Appends `source`'s triangles clipped to the intersection of `planes`. A triangle wholly inside keeps its
		/// vertices (shared with its neighbours); a cut one is a convex piece fanned back into triangles, its colours
		/// interpolated linearly along the cut edges.
		void clipInto(const WorkMesh& source, std::span<const HalfPlane> planes, WorkMesh& out) {
			std::vector<uint32_t>	kept(source.positions.size(), kNone);
			std::vector<ClipVertex> polygon;
			std::vector<ClipVertex> next;
			for (size_t t = 0; t + 2 < source.indices.size(); t += 3) {
				const std::array<uint32_t, 3> corners = {source.indices[t], source.indices[t + 1], source.indices[t + 2]};
				// Nothing strictly inside one plane (for a band, its x range misses the band's or only touches its edge):
				// no area to keep, so nothing to clip, and a corner merely on the line doesn't become a triangle.
				bool outside = false;
				bool inside = true;
				for (const HalfPlane& plane : planes) {
					int insideCount = 0;
					int strictlyInsideCount = 0;
					for (const uint32_t index : corners) {
						const float distance = plane.distance(source.positions[index]);
						insideCount += distance >= 0.0F ? 1 : 0;
						strictlyInsideCount += distance > 0.0F ? 1 : 0;
					}
					outside = outside || strictlyInsideCount == 0;
					inside = inside && insideCount == 3;
				}
				if (outside) {
					continue;
				}
				if (inside) {
					for (const uint32_t index : corners) {
						if (kept[index] == kNone) {
							kept[index] = out.add(source.positions[index], source.colors[index]);
						}
						out.indices.push_back(kept[index]);
					}
					continue;
				}
				polygon.clear();
				for (const uint32_t index : corners) {
					polygon.push_back({source.positions[index], source.colors[index], index, kNone, Place::Source});
				}
				for (const HalfPlane& plane : planes) {
					next.clear();
					for (size_t i = 0; i < polygon.size(); ++i) {
						const ClipVertex& current = polygon[i];
						const ClipVertex& following = polygon[(i + 1) % polygon.size()];
						const float		  currentSide = plane.distance(current.position);
						const float		  followingSide = plane.distance(following.position);
						if (currentSide >= 0.0F) {
							next.push_back(current);
						}
						// Only an edge from strictly one side to strictly the other is cut: an end on the line is kept as
						// itself, so no cut repeats it and a triangle touching the region at a point leaves no piece.
						if ((currentSide > 0.0F && followingSide < 0.0F) || (currentSide < 0.0F && followingSide > 0.0F)) {
							next.push_back(cutBetween(current, following, currentSide, followingSide, plane, source));
						}
					}
					std::swap(polygon, next);
					if (polygon.size() < 3) {
						break;
					}
				}
				if (polygon.size() < 3) {
					continue;
				}
				const uint32_t first = out.add(polygon[0].position, polygon[0].color);
				uint32_t	   previous = out.add(polygon[1].position, polygon[1].color);
				for (size_t i = 2; i < polygon.size(); ++i) {
					const uint32_t current = out.add(polygon[i].position, polygon[i].color);
					out.indices.insert(out.indices.end(), {first, previous, current});
					previous = current;
				}
			}
		}

		/// The half-planes of a convex polygon, whichever way it is wound.
		std::vector<HalfPlane> halfPlanesOf(const std::vector<glm::vec2>& polygon) {
			float doubledArea = 0.0F;
			for (size_t i = 0; i < polygon.size(); ++i) {
				const glm::vec2& from = polygon[i];
				const glm::vec2& to = polygon[(i + 1) % polygon.size()];
				doubledArea += from.x * to.y - to.x * from.y;
			}
			const float			   sign = doubledArea >= 0.0F ? 1.0F : -1.0F;
			std::vector<HalfPlane> planes;
			for (size_t i = 0; i < polygon.size(); ++i) {
				const glm::vec2 along = polygon[(i + 1) % polygon.size()] - polygon[i];
				planes.push_back({polygon[i], glm::vec2{-along.y, along.x} * sign});
			}
			return planes;
		}

		std::vector<HalfPlane> bandPlanes(float minX, float maxX) {
			std::vector<HalfPlane> planes;
			if (std::isfinite(minX)) {
				planes.push_back({{minX, 0.0F}, {1.0F, 0.0F}});
			}
			if (std::isfinite(maxX)) {
				planes.push_back({{maxX, 0.0F}, {-1.0F, 0.0F}});
			}
			return planes;
		}

		/// A closed stroke round `ring`, built in screen space.
		void appendClosedStroke(const std::vector<glm::vec2>& ring, Foundation::Color color, float width, WorkMesh& out) {
			renderer::LoadedSVGShape shape;
			shape.paths.emplace_back(ring, true);
			shape.hasFill = false;
			shape.hasStroke = true;
			shape.strokeColor = color;
			shape.strokeWidth = width;
			renderer::TessellatedMesh mesh;
			renderer::appendShapeMesh(shape, mesh);
			out.append(mesh);
		}

		void appendConvexFill(const std::vector<glm::vec2>& ring, Foundation::Color color, WorkMesh& out) {
			if (ring.size() < 3) {
				return;
			}
			const uint32_t first = out.add(ring[0], color);
			uint32_t	   previous = out.add(ring[1], color);
			for (size_t i = 2; i < ring.size(); ++i) {
				const uint32_t current = out.add(ring[i], color);
				out.indices.insert(out.indices.end(), {first, previous, current});
				previous = current;
			}
		}

		/// Whether a shape's fill has area to draw: a subpath of three or more points enclosing some. A fill along a line
		/// (an open polyline filled by default) draws nothing, and that is no loss.
		bool fillHasArea(const renderer::LoadedSVGShape& shape) {
			constexpr double kLeastArea = 1.0e-10; // square metres
			return shape.hasFill && std::any_of(shape.paths.begin(), shape.paths.end(), [](const renderer::VectorPath& path) {
					   double doubled = 0.0;
					   for (size_t i = 0; i < path.vertices.size(); ++i) {
						   const Foundation::Vec2& from = path.vertices[i];
						   const Foundation::Vec2& to = path.vertices[(i + 1) % path.vertices.size()];
						   doubled += static_cast<double>(from.x) * to.y - static_cast<double>(to.x) * from.y;
					   }
					   return path.vertices.size() >= 3 && std::abs(doubled) * 0.5 > kLeastArea;
				   });
		}

		/// Whether a shape's stroke has a segment to draw.
		bool strokeHasLength(const renderer::LoadedSVGShape& shape) {
			constexpr float kLeastLength = 1.0e-5F; // metres, well over salal's cutoff for a degenerate segment
			return shape.hasStroke && shape.strokeWidth > 0.0F && std::any_of(shape.paths.begin(), shape.paths.end(), [](const renderer::VectorPath& path) {
					   for (size_t i = 0; i + 1 < path.vertices.size(); ++i) {
						   if (std::hypot(path.vertices[i + 1].x - path.vertices[i].x, path.vertices[i + 1].y - path.vertices[i].y) >= kLeastLength) {
							   return true;
						   }
					   }
					   return false;
				   });
		}

		/// A drawing's shapes kept at a level's density, appended to `art` one at a time: each is tessellated into a mesh of its
		/// own, so salal's 16-bit index space bounds one shape (which rule 13 bounds too), never the drawing they make together.
		/// A shape whose fill or stroke comes back empty (salal drops one it can't tessellate, or one past its index space,
		/// with only a warning) is named in `art.lostShape`, and the view is refused rather than drawn without it. A shape
		/// with both is tessellated as two, so each part's loss shows.
		void appendDrawing(const ItemDrawing& drawing, float pixelsPerMeter, const renderer::ShapeMeshArgs& args, WorkMesh& art) {
			for (size_t index = 0; index < drawing.shapes.size(); ++index) {
				const renderer::LoadedSVGShape& shape = drawing.shapes[index].shape;
				if (drawing.shapes[index].minPixelsPerMeter > pixelsPerMeter) {
					continue;
				}
				const bool fills = fillHasArea(shape);
				const bool strokes = strokeHasLength(shape);
				const auto lose = [&](const char* what) {
					if (!art.lostShape.has_value()) {
						art.lostShape = "shape " + std::to_string(index + 1) + " of drawing '" + drawing.file + "' tessellates to no " + what;
					}
				};
				if (fills && strokes) {
					renderer::LoadedSVGShape fillOnly = shape;
					fillOnly.hasStroke = false;
					renderer::LoadedSVGShape strokeOnly = shape;
					strokeOnly.hasFill = false;
					renderer::TessellatedMesh fill;
					renderer::TessellatedMesh stroke;
					renderer::appendShapeMesh(fillOnly, fill, args);
					renderer::appendShapeMesh(strokeOnly, stroke, args);
					if (fill.vertices.empty()) {
						lose("fill");
					}
					if (stroke.vertices.empty()) {
						lose("stroke");
					}
					art.append(fill);
					art.append(stroke);
					continue;
				}
				renderer::TessellatedMesh one;
				renderer::appendShapeMesh(shape, one, args);
				if (one.vertices.empty() && (fills || strokes)) {
					lose(fills ? "fill" : "stroke");
				}
				art.append(one);
			}
		}

		/// One placement's visible sides, top, and outline (section 6.6), in that order.
		WorkMesh placementMesh(
			const PartsAsset& parts, uint32_t placementIndex, float turnRadians, float pixelsPerMeter, std::span<const VisibleFace> faces,
			const ViewConfig& config
		) {
			WorkMesh			  out;
			const PartPlacement&  placement = parts.placements[placementIndex];
			const PartDefinition& part = parts.parts[placement.part];
			const float			  ratio = config.heightRatio;
			const float			  height = part.topMeters - part.bottomMeters;

			for (const VisibleFace& face : faces) {
				if (face.placement != placementIndex) {
					continue;
				}
				const PartFace&					   partFace = part.faces[face.face];
				const Foundation::AffineTransform2D& matrix = face.matrix;
				const std::vector<glm::vec2>	   corners = {
					  matrix.applyToPoint({0.0F, 0.0F}),
					  matrix.applyToPoint({partFace.lengthMeters, 0.0F}),
					  matrix.applyToPoint({partFace.lengthMeters, height}),
					  matrix.applyToPoint({0.0F, height}),
				};
				if (!face.drawsArt) {
					// A face too narrow for its drawing takes the drawing's average colour, so it doesn't pop to another one.
					const Foundation::Color plain = partFace.drawing.has_value() ? parts.drawings[*partFace.drawing].averageColor : part.sideColor;
					appendConvexFill(corners, shaded(plain, face.shade), out);
					continue;
				}
				WorkMesh art;
				appendDrawing(
					parts.drawings[*partFace.drawing], pixelsPerMeter,
					{.transform = matrix, .vectorEffect = renderer::VectorEffect::NonScalingStroke, .brightness = face.shade}, art
				);
				if (art.lostShape.has_value() && !out.lostShape.has_value()) {
					out.lostShape = art.lostShape;
				}
				clipInto(art, halfPlanesOf(corners), out);
			}

			// The top: drawn over the footprint's bounding box, turned with the placement and the item, lifted, and clipped
			// to the lifted footprint, as a side's art is clipped to its face.
			const std::vector<glm::vec2> footprint = turnedFootprint(parts, placementIndex, turnRadians);
			const glm::vec2				 lift{0.0F, -part.topMeters * ratio};
			std::vector<glm::vec2>		 top;
			for (const glm::vec2& point : footprint) {
				top.push_back(point + lift);
			}
			if (part.topDrawing.has_value()) {
				const float		composed = turnRadians + placement.turnRadians;
				const glm::vec2 origin =
					turnedPoint(turnedPoint(part.boundsMin, placement.turnRadians) + placement.offsetMeters, turnRadians) + lift;
				const Foundation::AffineTransform2D matrix{
					.a = std::cos(composed), .b = std::sin(composed), .c = -std::sin(composed), .d = std::cos(composed), .e = origin.x, .f = origin.y
				};
				WorkMesh art;
				appendDrawing(parts.drawings[*part.topDrawing], pixelsPerMeter, {.transform = matrix, .vectorEffect = renderer::VectorEffect::NonScalingStroke}, art);
				if (art.lostShape.has_value() && !out.lostShape.has_value()) {
					out.lostShape = art.lostShape;
				}
				clipInto(art, halfPlanesOf(top), out);
			} else {
				appendConvexFill(top, part.topColor, out);
			}

			// The outline: round the footprint projected at its bottom and its top, then round the top.
			if (!part.outlined) {
				return out;
			}
			std::vector<glm::vec2> projected;
			for (const glm::vec2& point : footprint) {
				projected.push_back(point + glm::vec2{0.0F, -part.bottomMeters * ratio});
				projected.push_back(point + lift);
			}
			appendClosedStroke(convexHull(std::move(projected)), config.outlineColor, config.outlineWidthMeters, out);
			appendClosedStroke(top, config.outlineTopColor, config.outlineTopWidthMeters, out);
			return out;
		}

		// ─── The strip layout ───────────────────────────────────────────────────────────────────────────

		struct Edge {
			glm::vec2 from{0.0F};
			glm::vec2 to{0.0F};

			[[nodiscard]] float yAt(float x) const { return from.y + (to.y - from.y) * (x - from.x) / (to.x - from.x); }
		};

		/// A collider edge at the turn: southern when its ring lies north of it.
		struct ColliderEdge {
			Edge edge;
			bool south = false;
		};

		/// One interval of the collider within a band: the trapezoid between a northern edge and the next southern one.
		struct Interval {
			Edge  north;
			Edge  south;
			float anchor = 0.0F;
			float rise = 0.0F; ///< how far the southern edge rises across the band
		};

		struct Band {
			float				  minX = 0.0F;
			float				  maxX = 0.0F;
			std::vector<Interval> intervals;
		};

		/// A part's piece in a band, in the interval holding the middle of the piece, with its y range.
		struct Cell {
			size_t	 band = 0;
			size_t	 interval = 0;
			uint32_t placement = 0;
			float	 minY = 0.0F;
			float	 maxY = 0.0F;
		};

		/// A strip while the layout is being made: a run of one interval in each of consecutive bands.
		struct Run {
			size_t									firstBand = 0;
			size_t									lastBand = 0;
			Interval								lastInterval;
			float									leastAnchor = 0.0F;
			float									greatestAnchor = 0.0F;
			float									minY = kInfinity;
			float									maxY = -kInfinity;
			std::map<uint32_t, std::vector<size_t>> bandsByPlacement;
		};

		constexpr float kNoOverlap = 1.0e-6F;

		/// The y range of a convex polygon between two x values.
		std::pair<float, float> yRangeBetween(const std::vector<glm::vec2>& ring, float minX, float maxX) {
			float	   low = kInfinity;
			float	   high = -kInfinity;
			const auto take = [&](float y) {
				low = std::min(low, y);
				high = std::max(high, y);
			};
			for (const glm::vec2& point : ring) {
				if (point.x >= minX && point.x <= maxX) {
					take(point.y);
				}
			}
			for (const float x : {minX, maxX}) {
				const auto [top, bottom] = ySpanAt(ring, x);
				if (top <= bottom) {
					take(top);
					take(bottom);
				}
			}
			return {low, high};
		}

		std::pair<float, float> xRangeOf(const std::vector<glm::vec2>& ring) {
			const auto [lowest, highest] = std::minmax_element(ring.begin(), ring.end(), [](glm::vec2 left, glm::vec2 right) { return left.x < right.x; });
			return {lowest->x, highest->x};
		}

		bool flatOnGround(const PartDefinition& part) {
			return part.flat() && part.bottomMeters <= 0.0F;
		}

		/// The def's collider rings turned, as edges, and every ring vertex's x.
		std::vector<ColliderEdge> colliderEdges(const AssetDefinition& def, float turnRadians, std::vector<float>& vertexX) {
			std::vector<ColliderEdge> edges;
			for (const CollisionShape& collider : def.partsColliders) {
				std::vector<glm::vec2> ring;
				float				   doubledArea = 0.0F;
				for (const glm::vec2& point : collider.pointsMeters) {
					ring.push_back(turnedPoint(point, turnRadians));
					vertexX.push_back(ring.back().x);
				}
				for (size_t i = 0; i < ring.size(); ++i) {
					doubledArea += ring[i].x * ring[(i + 1) % ring.size()].y - ring[(i + 1) % ring.size()].x * ring[i].y;
				}
				for (size_t i = 0; i < ring.size(); ++i) {
					const Edge edge{ring[i], ring[(i + 1) % ring.size()]};
					// The ring lies to the left of travel turned by +90 degrees, (-along.y, along.x), times the winding's sign.
					const float along = edge.to.x - edge.from.x;
					edges.push_back({edge, (doubledArea >= 0.0F ? along : -along) < 0.0F});
				}
			}
			return edges;
		}

		bool crosses(const Edge& edge, float x) {
			return (edge.from.x - x) * (edge.to.x - x) < 0.0F;
		}

		/// The collider's intervals between two x values with no collider vertex between them, north to south.
		std::vector<Interval> intervalsBetween(const std::vector<ColliderEdge>& edges, float minX, float maxX) {
			const float										   middle = (minX + maxX) * 0.5F;
			std::vector<std::pair<float, const ColliderEdge*>> crossing;
			for (const ColliderEdge& entry : edges) {
				if (crosses(entry.edge, middle)) {
					crossing.emplace_back(entry.edge.yAt(middle), &entry);
				}
			}
			std::sort(crossing.begin(), crossing.end(), [](const auto& left, const auto& right) { return left.first < right.first; });
			std::vector<Interval> intervals;
			const Edge*			  open = nullptr;
			for (const auto& [y, entry] : crossing) {
				if (!entry->south) {
					open = &entry->edge;
				} else if (open != nullptr) {
					const Edge& south = entry->edge;
					intervals.push_back(
						{.north = *open,
						 .south = south,
						 .anchor = std::max(south.yAt(minX), south.yAt(maxX)),
						 .rise = std::abs(south.yAt(maxX) - south.yAt(minX))}
					);
					open = nullptr;
				}
			}
			return intervals;
		}

		/// The gap between an interval and the next one south of it, at x.
		float gapAt(const Interval& north, const Interval& south, float x) {
			return south.north.yAt(x) - north.south.yAt(x);
		}

		/// How far in y an outline `halfWidth` either side of an edge reaches across it: the half width over the edge's
		/// cosine. An edge spanning a band always runs some way in x; one so near vertical that its reach passes any
		/// collider (its cosine under kNearVertical) reaches across everything, so a gap beside it is always joined,
		/// which is right: the band it spans is then far narrower than the outline.
		float reachAcross(const Edge& edge, float halfWidth) {
			constexpr float kNearVertical = 1.0e-6F;
			const glm::vec2 along = edge.to - edge.from;
			const float		length = std::hypot(along.x, along.y);
			const float		cosine = length > 0.0F ? std::abs(along.x) / length : 0.0F;
			return cosine < kNearVertical ? kInfinity : halfWidth / cosine;
		}

		/// Two neighbouring intervals' facing edges are closer than the outline's whole width, measured across the gap,
		/// while their vertical gap is under this: each edge's outline reaches its half width across it, which in y is
		/// the more the steeper the edge. For parallel edges it is a perpendicular distance under twice the half width.
		float joinGap(const Interval& north, const Interval& south, float halfWidth) {
			return reachAcross(north.south, halfWidth) + reachAcross(south.north, halfWidth);
		}

		/// Bands: boundaries at every collider vertex x and wherever the gap between two intervals reaches their join gap,
		/// each span split evenly into the fewest bands no wider than depthStripWidthMeters across which no southern edge
		/// rises by more than depthStripRiseMeters; and each band's intervals, two neighbours whose gap is under their
		/// join gap across the band taken as one with the southern one's anchor.
		std::vector<Band>
		bandsOf(const std::vector<ColliderEdge>& edges, std::vector<float> vertexX, float halfWidth, const ViewConfig& config) {
			constexpr float kSameX = 1.0e-5F;
			std::sort(vertexX.begin(), vertexX.end());
			vertexX.erase(std::unique(vertexX.begin(), vertexX.end(), [](float left, float right) { return right - left < kSameX; }), vertexX.end());
			std::vector<float> boundaries;
			for (size_t span = 0; span + 1 < vertexX.size(); ++span) {
				const float from = vertexX[span];
				const float to = vertexX[span + 1];
				boundaries.push_back(from);
				const std::vector<Interval> intervals = intervalsBetween(edges, from, to);
				std::vector<float>			cuts;
				for (size_t i = 0; i + 1 < intervals.size(); ++i) {
					const float join = joinGap(intervals[i], intervals[i + 1], halfWidth);
					const float atFrom = gapAt(intervals[i], intervals[i + 1], from) - join;
					const float atTo = gapAt(intervals[i], intervals[i + 1], to) - join;
					// The gap is straight across the span, so it reaches the join gap at one x at most; with no crossing
					// inside the span the whole span is joined or none of it.
					if ((atFrom < 0.0F) != (atTo < 0.0F)) {
						const float x = from + (to - from) * atFrom / (atFrom - atTo);
						if (std::isfinite(x) && x - from > kSameX && to - x > kSameX) {
							cuts.push_back(x);
						}
					}
				}
				std::sort(cuts.begin(), cuts.end());
				boundaries.insert(boundaries.end(), cuts.begin(), cuts.end());
			}
			if (!vertexX.empty()) {
				boundaries.push_back(vertexX.back());
			}
			std::vector<Band> bands;
			for (size_t span = 0; span + 1 < boundaries.size(); ++span) {
				const float from = boundaries[span];
				const float to = boundaries[span + 1];
				const float width = to - from;
				const float middle = (from + to) * 0.5F;
				float		steepest = 0.0F;
				for (const ColliderEdge& entry : edges) {
					if (entry.south && crosses(entry.edge, middle)) {
						steepest = std::max(steepest, std::abs((entry.edge.to.y - entry.edge.from.y) / (entry.edge.to.x - entry.edge.from.x)));
					}
				}
				// The slack keeps a span that is a whole number of bands (a 3 m bench, twelve 0.25 m bands) from taking one more.
				constexpr double kSlack = 1.0e-4;
				const double	 byWidth = std::ceil(static_cast<double>(width) / config.depthStripWidthMeters - kSlack);
				const double	 byRise = std::ceil(static_cast<double>(width) * steepest / config.depthStripRiseMeters - kSlack);
				const auto		 count = static_cast<size_t>(std::max({1.0, byWidth, byRise}));
				for (size_t i = 0; i < count; ++i) {
					Band band;
					band.minX = from + width * static_cast<float>(i) / static_cast<float>(count);
					band.maxX = i + 1 == count ? to : from + width * static_cast<float>(i + 1) / static_cast<float>(count);
					band.intervals = intervalsBetween(edges, band.minX, band.maxX);
					// Facing edges closer than the outline's whole width across the gap: their outlines can meet on the screen,
					// and nothing can stand between them, so the two sides are one strip, sorted from the south. Between
					// kept cuts the gap is on one side of the join gap throughout, so the band's middle decides, with no
					// slack, and it agrees with the cuts even where a cut a hair from a span end was dropped.
					const float middleX = (band.minX + band.maxX) * 0.5F;
					for (size_t index = 0; index + 1 < band.intervals.size();) {
						Interval&		north = band.intervals[index];
						const Interval& south = band.intervals[index + 1];
						if (gapAt(north, south, middleX) < joinGap(north, south, halfWidth)) {
							north = {.north = north.north, .south = south.south, .anchor = south.anchor, .rise = south.rise};
							band.intervals.erase(band.intervals.begin() + static_cast<std::ptrdiff_t>(index) + 1);
						} else {
							++index;
						}
					}
					bands.push_back(std::move(band));
				}
			}
			return bands;
		}

		/// Each part with height (or raised and flat) meets a band in one convex piece, which lies in one interval.
		std::vector<Cell> cellsOf(
			const PartsAsset& parts, const std::vector<std::vector<glm::vec2>>& footprints, const std::vector<Band>& bands, const ViewConfig& config
		) {
			const float		  pad = config.outlineHalfWidthMeters();
			std::vector<Cell> cells;
			for (uint32_t placement = 0; placement < parts.placements.size(); ++placement) {
				const PartDefinition& part = parts.parts[parts.placements[placement].part];
				if (footprints[placement].empty() || flatOnGround(part)) {
					continue;
				}
				// The outline reaches pad past the footprint's x ends, and each band that reach meets takes the part's
				// triangles there in its own strip, drawn in parts order with whatever covers that band.
				const auto [lowest, highest] = xRangeOf(footprints[placement]);
				for (size_t band = 0; band < bands.size(); ++band) {
					const float from = band == 0 ? lowest - pad : std::max(bands[band].minX, lowest - pad);
					const float to = band + 1 == bands.size() ? highest + pad : std::min(bands[band].maxX, highest + pad);
					if (to - from <= kNoOverlap || bands[band].intervals.empty()) {
						continue;
					}
					// Past the footprint's end, the interval its edge touches: the one nearest the middle of the footprint's
					// y span at its end x, the northern of two equally near.
					const float x = std::clamp((from + to) * 0.5F, lowest, highest);
					const auto [top, bottom] = ySpanAt(footprints[placement], x);
					const float y = (top + bottom) * 0.5F;
					size_t		best = 0;
					float		bestDistance = kInfinity;
					for (size_t index = 0; index < bands[band].intervals.size(); ++index) {
						const Interval& interval = bands[band].intervals[index];
						const float		distance = std::max({interval.north.yAt(x) - y, y - interval.south.yAt(x), 0.0F});
						if (distance < bestDistance) {
							bestDistance = distance;
							best = index;
						}
					}
					// The outline reaches pad past the footprint in any direction, so across a steep edge it reaches further
					// than pad in y: the footprint's y range is taken over the piece widened by pad, then padded.
					const auto [minY, maxY] = yRangeBetween(footprints[placement], from - pad, to + pad);
					cells.push_back({.band = band, .interval = best, .placement = placement, .minY = minY - part.topMeters * config.heightRatio - pad, .maxY = maxY + pad});
				}
			}
			return cells;
		}

		/// Strips, merged left to right: a strip joins the run of the strip beside it in the band to its left when each
		/// is the only strip of its band the other's interval touches, the southern edges of both rise by no more than
		/// depthStripMergeMeters across their bands, and the run's anchors with its own spread by no more than
		/// depthStripMergeMeters. Merging so happens only where the southern edge is near flat, never across a peak.
		std::vector<Run> runsOf(const std::vector<Band>& bands, const std::vector<Cell>& cells, const ViewConfig& config) {
			const float merge = config.depthStripMergeMeters;
			const auto	touches = [](const Interval& left, const Interval& right, float x) {
				 return std::min(left.south.yAt(x), right.south.yAt(x)) - std::max(left.north.yAt(x), right.north.yAt(x)) > kNoOverlap;
			};
			std::vector<Run>	runs;
			std::vector<size_t> previousRuns; // the runs ending in the band before
			for (size_t band = 0; band < bands.size(); ++band) {
				std::vector<size_t> currentRuns;
				std::vector<size_t> intervalRun(bands[band].intervals.size(), std::numeric_limits<size_t>::max());
				const float			boundary = bands[band].minX;
				for (size_t index = 0; index < bands[band].intervals.size(); ++index) {
					if (std::none_of(cells.begin(), cells.end(), [&](const Cell& cell) { return cell.band == band && cell.interval == index; })) {
						continue;
					}
					const Interval&		interval = bands[band].intervals[index];
					std::vector<size_t> touching;
					for (const size_t run : previousRuns) {
						if (touches(runs[run].lastInterval, interval, boundary)) {
							touching.push_back(run);
						}
					}
					bool joined = false;
					if (touching.size() == 1) {
						Run&	   left = runs[touching.front()];
						const auto alsoTouching = std::count_if(bands[band].intervals.begin(), bands[band].intervals.end(), [&](const Interval& other) {
							return touches(left.lastInterval, other, boundary);
						});
						const float spread = std::max(left.greatestAnchor, interval.anchor) - std::min(left.leastAnchor, interval.anchor);
						if (alsoTouching == 1 && interval.rise <= merge && left.lastInterval.rise <= merge && spread <= merge) {
							left.lastBand = band;
							left.lastInterval = interval;
							left.leastAnchor = std::min(left.leastAnchor, interval.anchor);
							left.greatestAnchor = std::max(left.greatestAnchor, interval.anchor);
							intervalRun[index] = touching.front();
							currentRuns.push_back(touching.front());
							joined = true;
						}
					}
					if (!joined) {
						runs.push_back(
							{.firstBand = band, .lastBand = band, .lastInterval = interval, .leastAnchor = interval.anchor, .greatestAnchor = interval.anchor}
						);
						intervalRun[index] = runs.size() - 1;
						currentRuns.push_back(runs.size() - 1);
					}
				}
				for (const Cell& cell : cells) {
					if (cell.band == band) {
						Run& run = runs[intervalRun[cell.interval]];
						run.minY = std::min(run.minY, cell.minY);
						run.maxY = std::max(run.maxY, cell.maxY);
						run.bandsByPlacement[cell.placement].push_back(band);
					}
				}
				previousRuns = std::move(currentRuns);
			}
			return runs;
		}

		/// Each run as a strip. A placement's consecutive bands in it are one piece, cut at the band edges; the first and
		/// last band take everything beyond the collider.
		std::vector<ItemStrip> stripsOf(
			const std::vector<Run>& runs, const std::vector<Band>& bands, const std::vector<std::vector<glm::vec2>>& footprints, const ViewConfig& config
		) {
			const float			   pad = config.outlineHalfWidthMeters();
			std::vector<ItemStrip> strips;
			for (const Run& run : runs) {
				ItemStrip strip;
				strip.anchorLocalY = run.greatestAnchor;
				strip.minX = bands[run.firstBand].minX - (run.firstBand == 0 ? pad : 0.0F);
				strip.maxX = bands[run.lastBand].maxX + (run.lastBand + 1 == bands.size() ? pad : 0.0F);
				strip.minY = run.minY;
				strip.maxY = run.maxY;
				strip.bandMinX = run.firstBand == 0 ? -kInfinity : bands[run.firstBand].minX;
				strip.bandMaxX = run.lastBand + 1 == bands.size() ? kInfinity : bands[run.lastBand].maxX;
				for (const auto& [placement, runBands] : run.bandsByPlacement) {
					for (size_t i = 0; i < runBands.size();) {
						size_t last = i;
						while (last + 1 < runBands.size() && runBands[last + 1] == runBands[last] + 1) {
							++last;
						}
						const size_t from = runBands[i];
						const size_t to = runBands[last];
						StripPiece	 piece{
							  .placement = placement,
							  .minX = from == 0 ? -kInfinity : bands[from].minX,
							  .maxX = to + 1 == bands.size() ? kInfinity : bands[to].maxX
						  };
						// A band with no collider in it (a gap between two bodies) holds no strip, so the outline reaching
						// into it stays with this piece: nothing but outlines reaching from either side is drawn there. Only
						// the body on that side of the gap takes it; an outline that crossed a narrow gap is cut at its edge.
						const auto [extentMin, extentMax] = xRangeOf(footprints[placement]);
						if (from > 0 && bands[from - 1].intervals.empty() && extentMin >= bands[from - 1].minX) {
							piece.minX = std::max(bands[from - 1].minX, extentMin - pad);
							strip.minX = std::min(strip.minX, piece.minX);
						}
						if (to + 1 < bands.size() && bands[to + 1].intervals.empty() && extentMax <= bands[to + 1].maxX) {
							piece.maxX = std::min(bands[to + 1].maxX, extentMax + pad);
							strip.maxX = std::max(strip.maxX, piece.maxX);
						}
						strip.pieces.push_back(piece);
						i = last + 1;
					}
				}
				strips.push_back(std::move(strip));
			}
			return strips;
		}

		/// A polygon clipped to minX <= x <= maxX (Sutherland-Hodgman against the two lines).
		std::vector<glm::vec2> clippedToColumn(const std::vector<glm::vec2>& polygon, float minX, float maxX) {
			std::vector<glm::vec2> clipped = polygon;
			for (const float sign : {1.0F, -1.0F}) {
				const float			   bound = sign > 0.0F ? minX : maxX;
				const std::vector<glm::vec2> input = std::move(clipped);
				clipped.clear();
				if (!std::isfinite(bound)) {
					clipped = input;
					continue;
				}
				for (size_t i = 0; i < input.size(); ++i) {
					const glm::vec2 from = input[i];
					const glm::vec2 to = input[(i + 1) % input.size()];
					const bool		fromInside = sign * (from.x - bound) >= 0.0F;
					const bool		toInside = sign * (to.x - bound) >= 0.0F;
					if (fromInside) {
						clipped.push_back(from);
					}
					if (fromInside != toInside) {
						const float fraction = (bound - from.x) / (to.x - from.x);
						clipped.push_back(from + ((to - from) * fraction));
					}
				}
			}
			return clipped;
		}

		/// How far a point lies outside a convex polygon; 0 inside or on it.
		float distanceOutside(const std::vector<glm::vec2>& convex, glm::vec2 point) {
			if (convex.empty()) {
				return kInfinity;
			}
			float nearest = kInfinity;
			bool  left = false;
			bool  right = false;
			for (size_t i = 0; i < convex.size(); ++i) {
				const glm::vec2 from = convex[i];
				const glm::vec2 to = convex[(i + 1) % convex.size()];
				const glm::vec2 along = to - from;
				const float		side = (along.x * (point.y - from.y)) - (along.y * (point.x - from.x));
				left = left || side > 0.0F;
				right = right || side < 0.0F;
				const float lengthSquared = (along.x * along.x) + (along.y * along.y);
				const float fraction = lengthSquared > 0.0F ? std::clamp(((point.x - from.x) * along.x + (point.y - from.y) * along.y) / lengthSquared, 0.0F, 1.0F) : 0.0F;
				const glm::vec2 closest = from + (along * fraction);
				nearest = std::min(nearest, std::hypot(point.x - closest.x, point.y - closest.y));
			}
			return left && right ? nearest : 0.0F;
		}

		/// The silhouette's rings cut at every strip's band edges into open lines, each given to the strip whose band
		/// holds it; in a band of several strips (a notch's two sides, or the flat strip), to the strip with the nearest
		/// region (stripRegions), equal distances going to the strip with the lesser anchor. A cut lies about half a
		/// stroke outside every region, since the rings include the outline. Consecutive cuts given to one strip stay one
		/// line.
		std::vector<std::vector<std::vector<glm::vec2>>> stripLinesOf(
			const PartsAsset& parts, const StripLayout& layout, float turnRadians, const ViewConfig& config, const std::vector<geometry::Ring>& rings
		) {
			std::vector<std::vector<std::vector<glm::vec2>>> lines(layout.strips.size());
			if (layout.strips.empty()) {
				return lines;
			}
			std::vector<float> cuts;
			for (const ItemStrip& strip : layout.strips) {
				for (const float x : {strip.bandMinX, strip.bandMaxX}) {
					if (std::isfinite(x)) {
						cuts.push_back(x);
					}
				}
			}
			std::sort(cuts.begin(), cuts.end());
			cuts.erase(std::unique(cuts.begin(), cuts.end()), cuts.end());
			const std::vector<std::vector<std::vector<glm::vec2>>> regions = stripRegions(parts, layout, turnRadians, config);

			std::vector<uint32_t> candidates;
			const auto			  ownerAt = [&](glm::vec2 point) {
				   candidates.clear();
				   for (uint32_t strip = 0; strip < layout.strips.size(); ++strip) {
					   if (point.x >= layout.strips[strip].bandMinX && point.x <= layout.strips[strip].bandMaxX && !layout.strips[strip].pieces.empty()) {
						   candidates.push_back(strip);
					   }
				   }
				   if (candidates.size() == 1) {
					   return candidates.front();
				   }
				   // Candidates come in layout order, ascending anchor, so the strict comparison keeps the lesser anchor.
				   uint32_t best = candidates.empty() ? 0 : candidates.front();
				   float	bestDistance = kInfinity;
				   for (const uint32_t strip : candidates) {
					   const float distance = distanceOutsideStrip(regions[strip], point);
					   if (distance < bestDistance) {
						   bestDistance = distance;
						   best = strip;
					   }
				   }
				   return best;
			};

			struct Cut {
				glm::vec2 from;
				glm::vec2 to;
				uint32_t  strip = 0;
			};
			for (const geometry::Ring& ring : rings) {
				if (ring.size() < 2) {
					continue;
				}
				std::vector<Cut> pieces;
				for (size_t i = 0; i < ring.size(); ++i) {
					const Foundation::Vec2 fromMetres = geometry::dequantize(ring[i]);
					const Foundation::Vec2 toMetres = geometry::dequantize(ring[(i + 1) % ring.size()]);
					const glm::vec2		   from{fromMetres.x, fromMetres.y};
					const glm::vec2		   to{toMetres.x, toMetres.y};
					const float			   lowX = std::min(from.x, to.x);
					const float			   highX = std::max(from.x, to.x);
					auto				   cut = std::upper_bound(cuts.begin(), cuts.end(), lowX);
					std::vector<glm::vec2> stops{from};
					std::vector<glm::vec2> inner;
					for (; cut != cuts.end() && *cut < highX; ++cut) {
						const float fraction = (*cut - from.x) / (to.x - from.x);
						inner.push_back(from + ((to - from) * fraction));
					}
					if (from.x > to.x) {
						std::reverse(inner.begin(), inner.end());
					}
					stops.insert(stops.end(), inner.begin(), inner.end());
					stops.push_back(to);
					for (size_t stop = 0; stop + 1 < stops.size(); ++stop) {
						pieces.push_back({.from = stops[stop], .to = stops[stop + 1], .strip = ownerAt((stops[stop] + stops[stop + 1]) * 0.5F)});
					}
				}
				// Start where the owner changes, so no line wraps round the ring's first point; a ring all one strip's
				// is one line that closes on itself.
				size_t start = 0;
				for (size_t i = 0; i < pieces.size(); ++i) {
					if (pieces[i].strip != pieces[(i + pieces.size() - 1) % pieces.size()].strip) {
						start = i;
						break;
					}
				}
				std::vector<glm::vec2>* line = nullptr;
				uint32_t				lineStrip = 0;
				for (size_t step = 0; step < pieces.size(); ++step) {
					const Cut& piece = pieces[(start + step) % pieces.size()];
					if (line == nullptr || piece.strip != lineStrip) {
						line = &lines[piece.strip].emplace_back(std::vector<glm::vec2>{piece.from});
						lineStrip = piece.strip;
					}
					line->push_back(piece.to);
				}
			}
			return lines;
		}

		/// A refused view's one log line, for whoever made the def. Under the logger's 255 characters for a def name up to
		/// about 70.
		std::string refusalText(const AssetDefinition& def, uint32_t turnQuanta, uint8_t level) {
			std::array<char, 256> text{};
			std::snprintf(
				text.data(),
				text.size(),
				"%s: view at %g degrees, %s, has over %u vertices, the most a view holds; nothing draws there. Cut drawing detail or lower the "
				"finest level's density; the asset manager shows failing views.",
				def.defName.c_str(),
				static_cast<double>(turnQuanta) * kTurnQuantumDegrees,
				detailLevelName(def, level).c_str(),
				kMaxViewVertices
			);
			return text.data();
		}

		/// A view refused for a shape that tessellated to nothing, as its one log line.
		std::string lostShapeText(const AssetDefinition& def, uint32_t turnQuanta, uint8_t level, const std::string& shape) {
			std::array<char, 256> text{};
			std::snprintf(
				text.data(),
				text.size(),
				"%s: view at %g degrees, %s: %s, so nothing draws there. Simplify it: an outline crossing itself may not tessellate.",
				def.defName.c_str(),
				static_cast<double>(turnQuanta) * kTurnQuantumDegrees,
				detailLevelName(def, level).c_str(),
				shape.c_str()
			);
			return text.data();
		}

	} // namespace

	std::string detailLevelName(const AssetDefinition& def, uint8_t level) {
		if (def.detailLevels.empty() || level >= def.detailLevels.size()) {
			return "its one level";
		}
		std::array<char, 32> text{};
		std::snprintf(text.data(), text.size(), "%g px/m", static_cast<double>(def.detailLevels[level]));
		return text.data();
	}

	namespace {
		/// A piece of a part's turned footprint lifted as the view lifts it, from the part's bottom to its top, as one convex
		/// polygon.
		std::vector<glm::vec2> liftedRegion(const std::vector<glm::vec2>& ring, const PartDefinition& part, const ViewConfig& config) {
			std::vector<glm::vec2> lifted;
			lifted.reserve(ring.size() * 2);
			for (const glm::vec2& point : ring) {
				lifted.emplace_back(point.x, point.y - part.bottomMeters * config.heightRatio);
				lifted.emplace_back(point.x, point.y - part.topMeters * config.heightRatio);
			}
			return convexHull(std::move(lifted));
		}
	} // namespace

	std::vector<std::vector<std::vector<glm::vec2>>> stripRegions(const PartsAsset& parts, const StripLayout& layout, float turnRadians, const ViewConfig& config) {
		std::vector<std::vector<std::vector<glm::vec2>>> regions(layout.strips.size());
		for (size_t strip = 0; strip < layout.strips.size(); ++strip) {
			for (const StripPiece& piece : layout.strips[strip].pieces) {
				const PartDefinition& part = parts.parts[parts.placements[piece.placement].part];
				regions[strip].push_back(liftedRegion(clippedToColumn(turnedFootprint(parts, piece.placement, turnRadians), piece.minX, piece.maxX), part, config));
			}
		}
		return regions;
	}

	std::vector<glm::vec2> placementRegion(const PartsAsset& parts, size_t placement, float turnRadians, const ViewConfig& config) {
		if (placement >= parts.placements.size() || placement >= parts.placedFootprints.size() || parts.placedFootprints[placement].empty()) {
			return {};
		}
		return liftedRegion(turnedFootprint(parts, placement, turnRadians), parts.parts[parts.placements[placement].part], config);
	}

	float distanceOutsideStrip(const std::vector<std::vector<glm::vec2>>& region, glm::vec2 point) {
		float nearest = kInfinity;
		for (const std::vector<glm::vec2>& polygon : region) {
			nearest = std::min(nearest, distanceOutside(polygon, point));
		}
		return nearest;
	}

	float sideShade(glm::vec2 normal, const ViewConfig& config) {
		const double azimuth = static_cast<double>(config.lightAzimuthDegrees) * std::numbers::pi / 180.0;
		const double elevation = static_cast<double>(config.lightElevationDegrees) * std::numbers::pi / 180.0;
		const double toward = static_cast<double>(normal.x) * std::sin(azimuth) - static_cast<double>(normal.y) * std::cos(azimuth);
		const double wrap = config.wrap;
		const double lit = std::max(0.0, (toward + wrap) / (1.0 + wrap));
		return static_cast<float>(config.ambient + config.diffuse * lit * std::cos(elevation));
	}

	std::vector<VisibleFace> visibleFaces(const PartsAsset& parts, float turnRadians, const ViewConfig& config) {
		std::vector<VisibleFace> faces;
		for (uint32_t placementIndex = 0; placementIndex < parts.placements.size(); ++placementIndex) {
			const PartDefinition& part = parts.parts[parts.placements[placementIndex].part];
			if (part.flat() || part.faces.empty()) {
				continue;
			}
			const std::vector<glm::vec2> footprint = turnedFootprint(parts, placementIndex, turnRadians);
			for (uint32_t index = 0; index < footprint.size(); ++index) {
				const glm::vec2 start = footprint[index];
				const glm::vec2 end = footprint[(index + 1) % footprint.size()];
				const glm::vec2 along = end - start;
				const float		length = std::hypot(along.x, along.y);
				const glm::vec2 normal = glm::vec2{along.y, -along.x} / length;
				if (!(normal.y > 1.0e-6F)) {
					continue;
				}
				// Seen from outside, the left end is the edge's end vertex: named by the winding, never by comparing x.
				const glm::vec2 left = end;
				const glm::vec2 right = start;
				const glm::vec2 unit = (right - left) / length;
				const glm::vec2 leftTop{left.x, left.y - part.topMeters * config.heightRatio};
				VisibleFace		face;
				face.placement = placementIndex;
				face.face = index;
				face.left = left;
				face.right = right;
				face.normal = normal;
				face.matrix = {.a = unit.x, .b = unit.y, .c = 0.0F, .d = config.heightRatio, .e = leftTop.x, .f = leftTop.y};
				face.shade = sideShade(normal, config);
				face.drawsArt = part.faces[index].drawing.has_value() && std::abs(right.x - left.x) >= config.faceDetailMinWidthMeters;
				faces.push_back(face);
			}
		}
		return faces;
	}

	std::vector<uint32_t> rule12Turns(const PartsAsset& parts, const ViewConfig& config) {
		std::vector<uint32_t> turns;
		for (uint32_t turn = 0; turn < kTurnQuantaPerTurn; turn += kRule12StopQuanta) {
			turns.push_back(turn);
		}
		// A face draws its art while its edge, turned, runs leftward at least the width: along.x(t) = length cos(t + angle) at
		// most -width (visibleFaces). It starts and stops where that is equal.
		constexpr double   kFullTurn = 2.0 * std::numbers::pi;
		const double	   width = config.faceDetailMinWidthMeters;
		std::vector<double> changes;
		for (size_t placement = 0; placement < parts.placements.size(); ++placement) {
			const PartDefinition&		  part = parts.parts[parts.placements[placement].part];
			const std::vector<glm::vec2>& footprint = parts.placedFootprints[placement];
			if (part.flat() || footprint.empty()) {
				continue;
			}
			for (size_t face = 0; face < part.faces.size() && face < footprint.size(); ++face) {
				const glm::dvec2 along(footprint[(face + 1) % footprint.size()] - footprint[face]);
				const double	 length = std::hypot(along.x, along.y);
				if (!part.faces[face].drawing.has_value() || length <= width) {
					continue;
				}
				const double angle = std::atan2(along.y, along.x);
				const double edge = std::acos(-width / length);
				for (const double turn : {edge - angle, -edge - angle}) {
					changes.push_back(std::fmod(std::fmod(turn, kFullTurn) + kFullTurn, kFullTurn));
				}
			}
		}
		std::sort(changes.begin(), changes.end());
		for (size_t index = 0; index < changes.size(); ++index) {
			const double from = changes[index];
			const double to = index + 1 < changes.size() ? changes[index + 1] : changes.front() + kFullTurn;
			turns.push_back(turnQuantaFromRadians(static_cast<float>(std::fmod((from + to) * 0.5, kFullTurn))));
		}
		std::sort(turns.begin(), turns.end());
		turns.erase(std::unique(turns.begin(), turns.end()), turns.end());
		return turns;
	}

	float itemReachMeters(const PartsAsset& parts, const ViewConfig& config) {
		float reach = 0.0F;
		for (size_t i = 0; i < parts.placements.size(); ++i) {
			const float lift = parts.parts[parts.placements[i].part].topMeters * config.heightRatio;
			for (const glm::vec2& point : parts.placedFootprints[i]) {
				reach = std::max(reach, std::hypot(point.x, point.y) + lift);
			}
		}
		return reach + config.outlineHalfWidthMeters();
	}

	StripLayout stripLayout(const AssetDefinition& def, uint32_t turnQuanta, const ViewConfig& config) {
		StripLayout layout{.turnQuanta = turnQuanta, .strips = {}};
		if (def.parts == nullptr) {
			return layout;
		}
		const PartsAsset& parts = *def.parts;
		const float		  turnRadians = turnRadiansFromQuanta(turnQuanta);
		const float		  pad = config.outlineHalfWidthMeters();

		std::vector<std::vector<glm::vec2>> footprints(parts.placements.size());
		for (size_t i = 0; i < parts.placements.size(); ++i) {
			footprints[i] = turnedFootprint(parts, i, turnRadians);
		}
		std::vector<float>				vertexX;
		const std::vector<ColliderEdge> edges = colliderEdges(def, turnRadians, vertexX);

		// The flat strip: every flat part on the ground, or the whole item when it has no body.
		ItemStrip flatStrip{
			.anchorLocalY = std::numeric_limits<float>::lowest(), .minX = kInfinity, .maxX = -kInfinity, .minY = kInfinity, .maxY = -kInfinity, .bandMinX = -kInfinity, .bandMaxX = kInfinity, .flat = true, .pieces = {}
		};
		for (uint32_t i = 0; i < parts.placements.size(); ++i) {
			const PartDefinition& part = parts.parts[parts.placements[i].part];
			if (footprints[i].empty() || (!edges.empty() && !flatOnGround(part))) {
				continue;
			}
			flatStrip.pieces.push_back({.placement = i, .minX = -kInfinity, .maxX = kInfinity});
			for (const glm::vec2& point : footprints[i]) {
				flatStrip.minX = std::min(flatStrip.minX, point.x - pad);
				flatStrip.maxX = std::max(flatStrip.maxX, point.x + pad);
				flatStrip.minY = std::min(flatStrip.minY, point.y - part.topMeters * config.heightRatio - pad);
				flatStrip.maxY = std::max(flatStrip.maxY, point.y + pad);
			}
		}
		if (!flatStrip.pieces.empty()) {
			layout.strips.push_back(std::move(flatStrip));
		}
		if (edges.empty()) {
			return layout;
		}

		const std::vector<Band> bands = bandsOf(edges, std::move(vertexX), pad, config);
		const std::vector<Cell> cells = cellsOf(parts, footprints, bands, config);
		const std::vector<Run>	runs = runsOf(bands, cells, config);
		const size_t			firstStrip = layout.strips.size();
		for (ItemStrip& strip : stripsOf(runs, bands, footprints, config)) {
			layout.strips.push_back(std::move(strip));
		}
		std::stable_sort(layout.strips.begin() + static_cast<std::ptrdiff_t>(firstStrip), layout.strips.end(), [](const ItemStrip& left, const ItemStrip& right) {
			return left.anchorLocalY != right.anchorLocalY ? left.anchorLocalY < right.anchorLocalY : left.minX < right.minX;
		});
		return layout;
	}

	ItemView buildItemMesh(const AssetDefinition& def, uint32_t turnQuanta, uint8_t level, const ViewConfig& config) {
		ItemView view;
		view.turnQuanta = turnQuanta;
		view.level = level;
		if (def.parts == nullptr) {
			view.error = def.defName + " is not a parts def";
			view.refusal = ViewRefusal::Unbuildable;
			return view;
		}
		if (level >= std::max<size_t>(def.detailLevels.size(), 1)) {
			view.error = def.defName + " has no detail level " + std::to_string(level);
			view.refusal = ViewRefusal::Unbuildable;
			return view;
		}
		const PartsAsset& parts = *def.parts;
		const float		  turnRadians = turnRadiansFromQuanta(turnQuanta);
		const float		  pixelsPerMeter = def.detailLevels.empty() ? kInfinity : def.detailLevels[level];
		const StripLayout layout = stripLayout(def, turnQuanta, config);
		const std::vector<uint32_t>	   order = partsDrawOrder(parts, turnRadians);
		const std::vector<VisibleFace> faces = visibleFaces(parts, turnRadians, config);

		view.reachMeters = itemReachMeters(parts, config);
		// The build stops as soon as it passes the limit, so a def past it pays for no full build or mesh. The assembled
		// view holds at least every placement mesh's vertices (each triangle lands in a strip, cut ones split), so their
		// running sum is a bound from below. It is not quite one in two cases, each a few vertices at most: an outline
		// triangle past the far edge of a gap narrower than the outline, which the strip there clips away, and a
		// zero-area triangle lying exactly on a band line, which no strip keeps; a view that close under the limit is
		// refused as past it.
		const auto refused = [&](size_t vertices) {
			view.vertexCount = static_cast<uint32_t>(std::min<size_t>(vertices, std::numeric_limits<uint32_t>::max()));
			view.strips.clear();
			view.refusal = ViewRefusal::PastLimit;
			view.error = refusalText(def, turnQuanta, level);
			return view;
		};
		const auto lost = [&](const std::string& shape) {
			view.strips.clear();
			view.refusal = ViewRefusal::LostShape;
			view.error = lostShapeText(def, turnQuanta, level, shape);
			return view;
		};
		std::vector<WorkMesh> placementMeshes(parts.placements.size());
		size_t				  placedVertices = 0;
		for (const uint32_t placement : order) {
			if (!parts.placedFootprints[placement].empty()) {
				placementMeshes[placement] = placementMesh(parts, placement, turnRadians, pixelsPerMeter, faces, config);
				if (placementMeshes[placement].lostShape.has_value()) {
					return lost(*placementMeshes[placement].lostShape);
				}
				placedVertices += placementMeshes[placement].positions.size();
				if (placedVertices > kMaxViewVertices) {
					return refused(placedVertices);
				}
			}
		}

		// Each strip's triangles in one contiguous index range, the parts order kept within it.
		WorkMesh assembled;
		for (const ItemStrip& strip : layout.strips) {
			ViewStrip& out = view.strips.emplace_back();
			out.firstIndex = static_cast<uint32_t>(assembled.indices.size());
			for (const uint32_t placement : order) {
				for (const StripPiece& piece : strip.pieces) {
					if (piece.placement == placement) {
						clipInto(placementMeshes[placement], bandPlanes(piece.minX, piece.maxX), assembled);
						if (assembled.positions.size() > kMaxViewVertices) {
							return refused(assembled.positions.size());
						}
					}
				}
			}
			out.indexCount = static_cast<uint32_t>(assembled.indices.size()) - out.firstIndex;
			out.anchorLocalY = strip.anchorLocalY;
			out.minX = strip.minX;
			out.maxX = strip.maxX;
			out.minY = strip.minY;
			out.maxY = strip.maxY;
			out.flat = strip.flat;
		}

		view.vertexCount = static_cast<uint32_t>(assembled.positions.size());
		renderer::TessellatedMesh& mesh = view.mesh;
		mesh.vertices = std::move(assembled.positions);
		mesh.colors = std::move(assembled.colors);
		mesh.indices.reserve(assembled.indices.size());
		for (const uint32_t index : assembled.indices) {
			mesh.indices.push_back(static_cast<uint16_t>(index));
		}
		return view;
	}

	ItemSilhouette buildItemSilhouette(const AssetDefinition& def, uint32_t turnQuanta, const ViewConfig& config) {
		ItemSilhouette silhouette;
		if (def.parts == nullptr) {
			return silhouette;
		}
		const PartsAsset&  parts = *def.parts;
		const float		   turnRadians = turnRadiansFromQuanta(turnQuanta);
		// A millimetre more for rounding the footprints to millimetres and another for the one union's simplification,
		// either of which may cut that far inside, so the outline's stroke stays within the silhouette.
		const std::int64_t pad = geometry::quantize(Foundation::Vec2{config.outlineHalfWidthMeters(), 0.0F}).x + 1 + geometry::kBooleanSimplifyEpsMm;
		std::vector<geometry::Ring> shapes;
		for (uint32_t placement = 0; placement < parts.placements.size(); ++placement) {
			const std::vector<glm::vec2> footprint = turnedFootprint(parts, placement, turnRadians);
			if (footprint.empty()) {
				continue;
			}
			const PartDefinition&  part = parts.parts[parts.placements[placement].part];
			std::vector<geometry::Vec2i64> lifted;
			for (const glm::vec2& point : footprint) {
				lifted.push_back(geometry::quantize(Foundation::Vec2{point.x, point.y - part.bottomMeters * config.heightRatio}));
				lifted.push_back(geometry::quantize(Foundation::Vec2{point.x, point.y - part.topMeters * config.heightRatio}));
			}
			shapes.push_back(geometry::dilateConvex(geometry::convexHull(std::move(lifted)), pad));
		}
		silhouette.silhouette = silhouetteOfShapes(std::move(shapes));
		silhouette.stripLines = stripLinesOf(parts, stripLayout(def, turnQuanta, config), turnRadians, config, silhouette.silhouette.rings);
		return silhouette;
	}

} // namespace assets
