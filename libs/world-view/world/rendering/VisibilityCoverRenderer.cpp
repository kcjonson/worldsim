#include "VisibilityCoverRenderer.h"

#include "assets/AssetRegistry.h"
#include "assets/placement/RenderContext.h"

#include <ecs/World.h>
#include <ecs/ColonyMembership.h>
#include <ecs/components/Location.h>
#include <ecs/components/Memory.h>
#include <ecs/systems/PlayerVisibilitySystem.h>
#include <ecs/systems/VisionSystem.h>
#include <vision/SightPoints.h>

#include <core/IntegerDivision.h>
#include <core/Period.h>

#include <cedar/primitives/MaskImage.h>
#include <cedar/primitives/Primitives.h>
#include <cedar/primitives/WorldCamera.h>

#include <GL/glew.h>
#include <glm/geometric.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <deque>
#include <numbers>
#include <span>
#include <type_traits>
#include <unordered_map>
#include <utility>

namespace worldview {

	namespace {

		namespace Primitives = cedar::Primitives;

		// The fills reach this far past the view, so their own anti-aliased edges fall outside it.
		constexpr float kCoverOverhangPixels = 4.0F;

		constexpr std::size_t kTriangleVertices = 3;

		// How many frames a replaced mesh is kept before its buffers go.
		constexpr std::uint64_t kRetiredMeshFrames = 3;

		// What the partial masks need of the window (salal docs/masks.md).
		constexpr GLint kAlphaBitsNeeded = 8;
		constexpr GLint kDepthBitsNeeded = 24;

		cedar::Vec2 toWorldMeters(const geometry::Vec2i64& millimetres) {
			return {
				static_cast<float>(static_cast<double>(millimetres.x) / static_cast<double>(geometry::kMillimetersPerMeter)),
				static_cast<float>(static_cast<double>(millimetres.y) / static_cast<double>(geometry::kMillimetersPerMeter))
			};
		}

		glm::dvec2 toDouble(const geometry::Vec2i64& point) { return {static_cast<double>(point.x), static_cast<double>(point.y)}; }

		double microsecondsSince(std::chrono::steady_clock::time_point start) {
			return std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - start).count();
		}

		// Where shapes in sight's millimetres are on the screen, for one footing: what is drawn by points and by meshes about
		// one anchor turns alike.
		struct ScreenMap {
			geometry::Vec2i64 anchorMm{0, 0};
			double			  pixelsPerMm = 1.0;
			world::ViewTurn	  turn;
			glm::dvec2		  anchorPixels{0.0};
			std::int64_t	  periodMm = 0;

			/// `point` less the anchor.
			[[nodiscard]] cedar::Vec2 operator()(glm::dvec2 point) const {
				const glm::dvec2 pixel = turn.toView(point * pixelsPerMm) + anchorPixels;
				return {static_cast<float>(pixel.x), static_cast<float>(pixel.y)};
			}
			[[nodiscard]] cedar::Vec2 operator()(const geometry::Vec2i64& point) const {
				const std::int64_t shift = geometry::liftShift(point.x, anchorMm.x, periodMm);
				return (*this)(toDouble({point.x + shift - anchorMm.x, point.y - anchorMm.y}));
			}
		};

		// The points appended to `screen`, which the caller reserved for every point of the frame, so the
		// spans the mask elements hold stay put until the draws read them.
		template <typename Point>
		std::span<const cedar::Vec2> addOnScreen(std::vector<cedar::Vec2>& screen, std::span<const Point> points, const ScreenMap& map) {
			const std::size_t first = screen.size();
			for (const Point& point : points) {
				screen.push_back(map(point));
			}
			return {screen.data() + first, points.size()};
		}

		// The corner of the chunk that holds a point, and the chunk with that corner.
		geometry::Vec2i64 chunkCornerOf(glm::dvec2 point) {
			constexpr auto kCell = static_cast<double>(vision::kSeenBoxCellMm);
			return {
				static_cast<std::int64_t>(std::floor(point.x / kCell)) * vision::kSeenBoxCellMm,
				static_cast<std::int64_t>(std::floor(point.y / kCell)) * vision::kSeenBoxCellMm
			};
		}
		world::ChunkCoordinate chunkAt(const geometry::Vec2i64& corner) {
			return vision::pointOf(corner + geometry::Vec2i64{vision::kSeenBoxCellMm / 2, vision::kSeenBoxCellMm / 2}).chunk();
		}

		// How far, in metres, the ground in view can lie outside the upright box round the view's four corners: each chunk
		// stands turned by its own, and the corners' are turned the most.
		double boxSlackMeters(const world::GroundTurn& ground, glm::dvec2 halfViewMeters) {
			if (ground.flat()) {
				return 0.0;
			}
			double most = 0.0;
			for (const glm::dvec2 side : {glm::dvec2{-1.0, -1.0}, glm::dvec2{1.0, -1.0}, glm::dvec2{1.0, 1.0}, glm::dvec2{-1.0, 1.0}}) {
				const world::WorldPoint corner = ground.placeFromMiddle(halfViewMeters * side);
				most = std::max(most, std::abs(world::turnPast(ground.view(), ground.of(corner.chunk()))));
			}
			return 1.0 + 2.0 * most * static_cast<double>(world::kChunkWorldSize);
		}

		// A convex ring cut down to low <= x, y <= high. A side is cut from the same end whichever way it runs, so two
		// triangles that share it cut it at one point.
		void cutToSquare(std::vector<glm::dvec2>& ring, double low, double high, std::vector<glm::dvec2>& spare) {
			for (const int axis : {0, 1}) {
				for (const auto& [line, above] : {std::pair{low, true}, std::pair{high, false}}) {
					spare.clear();
					for (std::size_t index = 0; index < ring.size(); ++index) {
						const glm::dvec2 from = ring[index];
						const glm::dvec2 to = ring[(index + 1) % ring.size()];
						const double	 fromSide = above ? from[axis] - line : line - from[axis];
						const double	 toSide = above ? to[axis] - line : line - to[axis];
						if (fromSide >= 0.0) {
							spare.push_back(from);
						}
						if ((fromSide > 0.0 && toSide < 0.0) || (fromSide < 0.0 && toSide > 0.0)) {
							const bool		 swapped = to.x < from.x || (to.x == from.x && to.y < from.y);
							const glm::dvec2 start = swapped ? to : from;
							const glm::dvec2 end = swapped ? from : to;
							spare.push_back(start + (end - start) * ((line - start[axis]) / (end[axis] - start[axis])));
							spare.back()[axis] = line;
						}
					}
					std::swap(ring, spare);
				}
			}
		}

		// A shape's rim sides as edges with its inside on the left, into `out`. Its doubled area is taken about its first
		// corner, exactly.
		void appendRimEdges(std::span<const geometry::Vec2i64> outline, const std::vector<bool>& rim, std::vector<DirectedEdge>& out) {
			const std::size_t count = outline.size();
			geometry::Int128  doubled{0};
			for (std::size_t corner = 1; corner + 1 < count; ++corner) {
				doubled = doubled + geometry::cross(outline[corner] - outline.front(), outline[corner + 1] - outline.front());
			}
			const bool counterClockwise = doubled.sign() >= 0;
			for (std::size_t side = 0; side < count; ++side) {
				if (rim[side]) {
					const geometry::Vec2i64& from = outline[side];
					const geometry::Vec2i64& to	  = outline[(side + 1) % count];
					out.emplace_back(counterClockwise ? from : to, counterClockwise ? to : from);
				}
			}
		}

	} // namespace

	bool coverTargetHoldsPartialMasks() {
		// The window's own framebuffer, whatever target is bound when this is asked: the cover draws there.
		GLint bound = 0;
		glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &bound);
		glBindFramebuffer(GL_DRAW_FRAMEBUFFER, 0);
		GLint alpha = 0;
		GLint depth = 0;
		glGetFramebufferAttachmentParameteriv(GL_DRAW_FRAMEBUFFER, GL_BACK_LEFT, GL_FRAMEBUFFER_ATTACHMENT_ALPHA_SIZE, &alpha);
		glGetFramebufferAttachmentParameteriv(GL_DRAW_FRAMEBUFFER, GL_DEPTH, GL_FRAMEBUFFER_ATTACHMENT_DEPTH_SIZE, &depth);
		glBindFramebuffer(GL_DRAW_FRAMEBUFFER, static_cast<GLuint>(bound));
		return alpha >= kAlphaBitsNeeded && depth >= kDepthBitsNeeded;
	}

	std::vector<cedar::TessellatedMesh> seenMeshes(const std::vector<vision::SeenArea::Triangle>& triangles, const geometry::Vec2i64& anchor) {
		constexpr std::size_t				kTrianglesPerMesh = kSeenMeshVertexLimit / kTriangleVertices;
		std::vector<cedar::TessellatedMesh> meshes;
		for (std::size_t first = 0; first < triangles.size(); first += kTrianglesPerMesh) {
			const std::size_t		count = std::min(kTrianglesPerMesh, triangles.size() - first);
			cedar::TessellatedMesh& mesh  = meshes.emplace_back();
			mesh.vertices.reserve(count * kTriangleVertices);
			mesh.indices.reserve(count * kTriangleVertices);
			for (std::size_t index = first; index < first + count; ++index) {
				const geometry::Vec2i64 lead = vision::nearestCopy(triangles[index].corners[0], anchor);
				for (const geometry::Vec2i64& corner : triangles[index].corners) {
					mesh.indices.push_back(static_cast<std::uint16_t>(mesh.vertices.size()));
					mesh.vertices.push_back(toWorldMeters(vision::nearestCopy(corner, lead) - anchor));
				}
			}
			mesh.colors.assign(mesh.vertices.size(), cedar::Color::white());
		}
		return meshes;
	}

	namespace {
		// The box of the chunks' corners a triangle's pieces are in.
		struct CornerBox {
			geometry::Vec2i64 first;
			geometry::Vec2i64 last;
		};
		CornerBox chunksOf(const vision::SeenArea::Triangle& triangle) {
			geometry::Vec2i64 low = triangle.corners[0];
			geometry::Vec2i64 high = low;
			for (const geometry::Vec2i64& corner : triangle.corners) {
				low = {std::min(low.x, corner.x), std::min(low.y, corner.y)};
				high = {std::max(high.x, corner.x), std::max(high.y, corner.y)};
			}
			constexpr glm::dvec2 kLap{static_cast<double>(kSeenPieceLapMm)};
			return {.first = chunkCornerOf(toDouble(low) - kLap), .last = chunkCornerOf(toDouble(high) + kLap)};
		}

		// A convex ring less its piece's corner, in millimetres, onto the piece's mesh.
		void appendFan(const std::vector<glm::dvec2>& ring, cedar::TessellatedMesh& mesh) {
			const std::size_t base = mesh.vertices.size();
			for (const glm::dvec2 point : ring) {
				const glm::vec2 meters(point / static_cast<double>(geometry::kMillimetersPerMeter));
				mesh.vertices.push_back({meters.x, meters.y});
				mesh.colors.push_back(cedar::Color::white());
			}
			for (std::size_t vertex = 2; vertex < ring.size(); ++vertex) {
				for (const std::size_t index : {base, base + vertex - 1, base + vertex}) {
					mesh.indices.push_back(static_cast<std::uint16_t>(index));
				}
			}
		}
	} // namespace

	std::vector<SeenPiece> seenPieces(const std::vector<vision::SeenArea::Triangle>& triangles) {
		constexpr auto											kLow = static_cast<double>(-kSeenPieceLapMm);
		constexpr auto											kHigh = static_cast<double>(vision::kSeenBoxCellMm + kSeenPieceLapMm);
		std::vector<SeenPiece>									pieces;
		std::unordered_map<world::ChunkCoordinate, std::size_t> pieceOf;
		std::vector<glm::dvec2>									ring;
		std::vector<glm::dvec2>									spare;
		for (const vision::SeenArea::Triangle& triangle : triangles) {
			const auto [first, last] = chunksOf(triangle);
			for (std::int64_t cornerY = first.y; cornerY <= last.y; cornerY += vision::kSeenBoxCellMm) {
				for (std::int64_t cornerX = first.x; cornerX <= last.x; cornerX += vision::kSeenBoxCellMm) {
					const geometry::Vec2i64 corner{cornerX, cornerY};
					ring.clear();
					for (const geometry::Vec2i64& point : triangle.corners) {
						ring.push_back(toDouble(point - corner));
					}
					if (first != last) {
						cutToSquare(ring, kLow, kHigh, spare);
					}
					if (ring.size() < kTriangleVertices) {
						continue;
					}
					const world::ChunkCoordinate chunk = chunkAt(corner);
					const auto [at, fresh] = pieceOf.try_emplace(chunk, pieces.size());
					if (fresh) {
						pieces.push_back({.corner = vision::millimetersOf(world::WorldPoint(chunk, glm::dvec2{0.0})), .meshes = {}});
					}
					std::vector<cedar::TessellatedMesh>& meshes = pieces[at->second].meshes;
					if (meshes.empty() || meshes.back().vertices.size() + ring.size() > kSeenMeshVertexLimit) {
						meshes.emplace_back();
					}
					appendFan(ring, meshes.back());
				}
			}
		}
		return pieces;
	}

	assets::DrawBound coverDrawBound(ecs::World& world, const assets::RenderFrame& frame) {
		const ecs::PlayerVisibilitySystem* visibility = ecs::PlayerVisibilitySystem::gate(world);
		if (visibility == nullptr) {
			return assets::DrawBound::everywhere();
		}
		// Seen boxes stand along the ground's axes: asked for and measured from the anchor's corner there.
		const world::WorldPoint		anchor(frame.anchor(), glm::dvec2{0.0});
		const glm::dvec2 halfView = glm::dvec2(frame.viewportWidth(), frame.viewportHeight()) * (0.5 / static_cast<double>(frame.scale()));
		const float		 slack = static_cast<float>(boxSlackMeters(frame.ground(), halfView));
		const assets::VisibleBounds view =
			frame.visibleIn(frame.anchor(), assets::entityCullMarginMeters(assets::AssetRegistry::Get().maxReachMeters()) + slack);
		std::vector<ecs::PlayerVisibilitySystem::SeenBox> boxes;
		visibility->appendSeenBoxes(
			anchor + glm::vec2{view.minX, view.minY}, glm::dvec2{view.maxX - view.minX, view.maxY - view.minY}, boxes
		);
		const float		  margin = kDrawBoundMarginPixels / frame.scale();
		assets::DrawBound bound;
		for (const ecs::PlayerVisibilitySystem::SeenBox& box : boxes) {
			const glm::vec2 low	 = world::offset(anchor, box.low);
			const glm::vec2 high = low + glm::vec2(box.size);
			if (frame.ground().flat()) {
				bound.add(frame.boundsFrom(frame.anchor(), {low.x - margin, high.x + margin, low.y - margin, high.y + margin}));
				continue;
			}
			// Each chunk's part of it stands as the chunk does.
			const geometry::Vec2i64 lowMm = vision::millimetersOf(box.low);
			const geometry::Vec2i64 highMm =
				lowMm + geometry::Vec2i64{std::llround(box.size.x * 1000.0), std::llround(box.size.y * 1000.0)};
			const geometry::Vec2i64 first = chunkCornerOf(toDouble(lowMm));
			for (std::int64_t cornerY = first.y; cornerY == first.y || cornerY < highMm.y; cornerY += vision::kSeenBoxCellMm) {
				for (std::int64_t cornerX = first.x; cornerX == first.x || cornerX < highMm.x; cornerX += vision::kSeenBoxCellMm) {
					const glm::vec2 partLow = glm::max(toWorldMeters(lowMm - geometry::Vec2i64{cornerX, cornerY}), glm::vec2{0.0F});
					const glm::vec2 partHigh =
						glm::min(toWorldMeters(highMm - geometry::Vec2i64{cornerX, cornerY}), glm::vec2{world::kChunkWorldSize});
					bound.add(frame.boundsFrom(
						chunkAt({cornerX, cornerY}), {partLow.x - margin, partHigh.x + margin, partLow.y - margin, partHigh.y + margin}
					));
				}
			}
		}
		return bound;
	}

	float drawBoundMarginMeters(const world::WorldCamera& camera, float pixelsPerMeter) {
		return kDrawBoundMarginPixels / (pixelsPerMeter * camera.zoom());
	}

	bool cameraLoadsChunk(ecs::World& world, const world::WorldCamera& camera, float pixelsPerMeter, world::ChunkCoordinate coord) {
		const ecs::PlayerVisibilitySystem* visibility = ecs::PlayerVisibilitySystem::gate(world);
		if (visibility == nullptr) {
			return true;
		}
		const float reach =
			assets::entityCullMarginMeters(assets::AssetRegistry::Get().maxReachMeters()) + drawBoundMarginMeters(camera, pixelsPerMeter);
		const world::WorldPoint low = world::WorldPoint(coord, glm::dvec2{0.0}) + glm::dvec2{-static_cast<double>(reach)};
		return visibility->anySeenBox(low, glm::dvec2{static_cast<double>(world::kChunkWorldSize) + 2.0 * static_cast<double>(reach)});
	}

	// A mesh the GPU may still be drawing from is let go a few frames later: deleting its buffers at once
	// can stall the frame until the GPU is done with them.
	void VisibilityCoverRenderer::retire(std::vector<cedar::InstancedMeshHandle>& uploaded) {
		if (!uploaded.empty()) {
			retired.emplace_back(frameNumber, std::move(uploaded));
		}
		uploaded.clear();
	}

	void VisibilityCoverRenderer::upload(const vision::SeenArea& seen, const geometry::Vec2i64& anchor, bool byChunk) {
		triangles.clear();
		seen.appendTriangles(triangles);
		// The old meshes are released here; one a pending draw still names waits for the flush (docs/masks.md).
		meshes.clear();
		if (byChunk) {
			for (const SeenPiece& piece : seenPieces(triangles)) {
				for (const cedar::TessellatedMesh& mesh : piece.meshes) {
					meshes.push_back({.handle = cedar::Primitives::uploadInstancedMesh(mesh, 1), .anchor = piece.corner});
				}
			}
		} else {
			for (const cedar::TessellatedMesh& mesh : seenMeshes(triangles, anchor)) {
				meshes.push_back({.handle = cedar::Primitives::uploadInstancedMesh(mesh, 1), .anchor = anchor});
			}
		}
		uploadedAnchor = anchor;
		uploadedByChunk = byChunk;
		uploadedEpoch = seen.epoch();
		++uploadCount;
	}

	void VisibilityCoverRenderer::uploadPieces(std::span<const ValueTriangle> pieces, glm::dvec2 anchorMm, std::vector<cedar::InstancedMeshHandle>& into) {
		retire(into);
		const auto start = std::chrono::steady_clock::now();
		for (const cedar::TessellatedMesh& mesh : valueMeshes(pieces, anchorMm)) {
			into.push_back(cedar::Primitives::uploadInstancedMesh(mesh, 1));
			++frameCounts.meshUploads;
		}
		frameCounts.uploadMicroseconds += microsecondsSince(start);
	}

	// Each colonist in view: his bright shape and the feather on its rim sides, built about where he
	// stands and uploaded with his bands when either changes; then his due soft bodies, over every
	// colonist in view, the most turned first (waiting counted as turn), up to kDrawnShadowPiecesPerFrame pieces.
	void VisibilityCoverRenderer::gather(
		ecs::World&					 world,
		ecs::PlayerVisibilitySystem& visibility,
		const world::WorldCamera&	 camera,
		int							 viewportWidth,
		int							 viewportHeight,
		float						 pixelsPerMeter,
		float						 frameSeconds
	) {
		const cedar::Rect view{0.0F, 0.0F, static_cast<float>(viewportWidth), static_cast<float>(viewportHeight)};
		frameColonists.clear();
		inView.clear();
		const ecs::VisionSystem* vision = world.tryGetSystem<ecs::VisionSystem>();
		if (vision == nullptr) {
			return;
		}
		const vision::SightTunables& tunables	 = vision->sightTunables();
		const double				 featherMm	 = static_cast<double>(tunables.sightFeatherMm);
		const double				 pixelsPerMm = static_cast<double>(pixelsPerMeter) * static_cast<double>(camera.zoom()) / 1000.0;

		for (auto [entity, location, member, memory] : world.view<ecs::Location, ecs::ColonyMember, ecs::Memory>()) {
			// A colonist whose sight misses the view draws nothing in it.
			const cedar::Vec2 stands = camera.worldToScreen(location.point, viewportWidth, viewportHeight, pixelsPerMeter);
			const float		  reach	 = camera.worldDistanceToScreen(memory.sightRadius, pixelsPerMeter);
			if (stands.x + reach < view.x || stands.y + reach < view.y || stands.x - reach > view.x + view.width || stands.y - reach > view.y + view.height) {
				continue;
			}
			const auto											   brightStart = std::chrono::steady_clock::now();
			const ecs::PlayerVisibilitySystem::DrawnShape* const drawn		 = visibility.drawnVisible(entity);
			frameCounts.brightMicroseconds += microsecondsSince(brightStart);
			if (drawn == nullptr) {
				continue;
			}
			ColonistState&			state	 = states[entity];
			const geometry::Vec2i64 standing = vision::millimetersOf(location.point);
			const double			walkedMm = state.placed ? glm::length(toDouble(standing - vision::nearestCopy(state.lastStanding, standing))) : 0.0;
			state.placed					 = true;
			state.lastStanding				 = standing;
			state.bright.assign(drawn->outline.begin(), drawn->outline.end());
			state.rim.assign(drawn->rim.begin(), drawn->rim.end());

			// The feather: the same shape about where he stands needs nothing new, and moves with him.
			shapeScratch.clear();
			for (const geometry::Vec2i64& point : state.bright) {
				shapeScratch.push_back(point - standing);
			}
			InView colonistInView{.entity = entity, .state = &state, .standing = standing};
			if (!state.featherBuilt || shapeScratch != state.featherShape || state.rim != state.featherRim || state.featherWidthMm != tunables.sightFeatherMm) {
				edgeScratch.clear();
				appendRimEdges(shapeScratch, state.rim, edgeScratch);
				state.featherPieces.clear();
				appendFeather(edgeScratch, featherMm, state.featherPieces);
				std::swap(state.featherShape, shapeScratch);
				state.featherRim				= state.rim;
				state.featherBuilt				= true;
				state.featherWidthMm			= tunables.sightFeatherMm;
				colonistInView.featherChanged	= true;
				frameCounts.piecesBuilt += state.featherPieces.size();
			}

			ColonistCover cover{.colonist = entity, .bright = &state.bright, .rim = &state.rim, .featherAnchor = standing, .feather = &state.featherPieces};
			cover.rimSides = static_cast<std::size_t>(std::ranges::count(state.rim, true));
			if (const vision::SightFeed* feed = visibility.feedOf(entity)) {
				if (const std::optional<vision::SightFeed::SideOffsets> offsets = feed->drawnOffsets()) {
					if (state.hasOffsets) {
						for (std::size_t side = 0; side < offsets->size(); ++side) {
							cover.rimMovedMm = std::max(cover.rimMovedMm, std::abs((*offsets)[side] - state.lastOffsets[side]));
						}
					}
					state.lastOffsets.assign(offsets->begin(), offsets->end());
					state.hasOffsets = true;
				}
			}

			const std::optional<ecs::VisionSystem::SightShape>	sight  = vision->sightShape(entity);
			const std::optional<ecs::VisionSystem::SightBodies> bodies = vision->sightBodies(entity);
			if (sight.has_value() && bodies.has_value() && bodies->bodies != nullptr && bodies->shadowEdges != nullptr) {
				// His bodies are in his build's copy, so his shadows are worked there, measured from the build's eye, and
				// drawn about where he stands.
				const std::int64_t toBuild = geometry::liftShift(standing.x, bodies->eyeCentre.x, vision::periodMillimeters());
				colonistInView.standingAtBuild = {standing.x + toBuild, standing.y};
				state.brightAtBuild.resize(state.bright.size());
				std::ranges::transform(state.bright, state.brightAtBuild.begin(), [toBuild](const geometry::Vec2i64& point) {
					return geometry::Vec2i64{point.x + toBuild, point.y};
				});
				double brightReachMm = 0.0;
				for (const geometry::Vec2i64& point : state.brightAtBuild) {
					brightReachMm = std::max(brightReachMm, glm::length(toDouble(point - colonistInView.standingAtBuild)));
				}
				state.shadows.update(
					*bodies, sight->buildRevision, colonistInView.standingAtBuild, walkedMm, static_cast<double>(frameSeconds), state.brightAtBuild, brightReachMm, pixelsPerMm, tunables, frameNumber
				);
				colonistInView.hasBodies = true;
				cover.shadows			 = &state.shadows;
			}
			inView.push_back(colonistInView);
			frameColonists.push_back(cover);
		}

		// The due rings of soft bodies, the most turned first (waiting counted as turn), up to the budget.
		due.clear();
		for (std::size_t index = 0; index < inView.size(); ++index) {
			if (!inView[index].hasBodies) {
				continue;
			}
			dueOfOne.clear();
			inView[index].state->shadows.appendDue(dueOfOne);
			for (const DrawnShadows::Due& body : dueOfOne) {
				due.push_back({.due = body, .colonist = index});
			}
		}
		// The ring turned most first: his walk since it was built over its nearest distance, so a near ring
		// goes before a far one that has waited as long. Waiting counts as turning, kDueTurnAFrame a frame,
		// so a ring due with no turn (a stop, a change while he stands) is built within a bounded wait, and
		// the longer waiting goes first at an equal rank.
		const auto rank = [this](const DueBody& body) {
			return body.due.turn + static_cast<double>(frameNumber - body.due.since) * kDueTurnAFrame;
		};
		std::ranges::sort(due, [&rank](const DueBody& first, const DueBody& second) {
			const double firstRank	= rank(first);
			const double secondRank = rank(second);
			return firstRank != secondRank ? firstRank > secondRank : first.due.since < second.due.since;
		});
		frameCounts.softRingsDue		= due.size();
		for (const DueBody& body : due) {
			frameCounts.softOldestDueFrames = std::max(frameCounts.softOldestDueFrames, frameNumber - body.due.since);
		}
		std::size_t budget				= kDrawnShadowPiecesPerFrame;
		std::size_t next				= 0;
		for (; next < due.size(); ++next) {
			const DueBody& body = due[next];
			if (body.due.pieces > budget && frameCounts.softRingsBuilt > 0) {
				break;
			}
			const std::size_t built = inView[body.colonist].state->shadows.build(body.due.ring);
			frameCounts.softPiecesBuilt += built;
			frameCounts.piecesBuilt += built;
			budget -= std::min(budget, built);
			++frameCounts.softRingsBuilt;
		}
		// How far past its cadence the most turned ring left waiting has turned.
		const double cadence = std::asin(static_cast<double>(tunables.softShadowRebuildPercent) / 100.0);
		for (; next < due.size(); ++next) {
			const double past = std::asin(std::min(1.0, due[next].due.turn)) - cadence;
			frameCounts.softMostTurnDegrees = std::max(frameCounts.softMostTurnDegrees, past * 180.0 / std::numbers::pi);
		}

		for (std::size_t index = 0; index < inView.size(); ++index) {
			const InView&  colonist = inView[index];
			ColonistState& state	= *colonist.state;
			ColonistCover& cover	= frameColonists[index];
			const bool	   bands	= colonist.hasBodies && state.shadows.counts().bandsRebuilt;
			for (std::size_t ring = 0; ring < DrawnShadows::kSoftRings; ++ring) {
				if (!colonist.hasBodies) {
					retire(state.softMeshes[ring]);
				} else if ((state.shadows.counts().softChangedRings & (1U << ring)) != 0U) {
					state.softAnchors[ring] = colonist.standing;
					uploadPieces(state.shadows.rings()[ring].pieces, toDouble(colonist.standingAtBuild - state.shadows.origin()), state.softMeshes[ring]);
				}
			}
			// His feather and his bands, about where he stands, go up together: both change on the frames he
			// walks, and a band he stands still beside changes on none.
			if (colonist.featherChanged || bands) {
				pieceScratch.assign(state.featherPieces.begin(), state.featherPieces.end());
				if (colonist.hasBodies) {
					const glm::dvec2 standing = toDouble(colonist.standingAtBuild - state.shadows.origin());
					for (ValueTriangle piece : state.shadows.bandPieces()) {
						for (glm::dvec2& point : piece.points) {
							point -= standing;
						}
						pieceScratch.push_back(piece);
					}
				}
				uploadPieces(pieceScratch, {0.0, 0.0}, state.followMeshes);
				++frameCounts.featherRebuilds;
			}
			frameCounts.bandRebuilds += bands ? 1 : 0;
			frameCounts.piecesBuilt += bands ? state.shadows.bandPieces().size() : 0;
			cover.followMeshes = &state.followMeshes;
			cover.softMeshes   = &state.softMeshes;
			cover.softAnchors  = &state.softAnchors;
			frameCounts.featherPieces += state.featherPieces.size();
			if (colonist.hasBodies) {
				frameCounts.softBodies += state.shadows.softBodyCount();
				frameCounts.softBodiesBuilt += state.shadows.counts().bodiesBuilt;
				frameCounts.shadowEdges += state.shadows.edges().size();
				frameCounts.softPieces += state.shadows.softPieceCount();
				frameCounts.bandPieces += state.shadows.bandPieces().size();
			}
		}

		// A colonist's pieces are kept while he is a colony member, in view or out of it, so coming back into
		// view builds nothing and no ease starts again.
		for (auto it = states.begin(); it != states.end();) {
			if (!ecs::isColonyMember(world, it->first)) {
				retire(it->second.followMeshes);
				for (std::vector<cedar::InstancedMeshHandle>& ring : it->second.softMeshes) {
					retire(ring);
				}
				it = states.erase(it);
			} else {
				++it;
			}
		}
		frameCounts.colonists = frameColonists.size();
	}

	void VisibilityCoverRenderer::render(
		ecs::World&				  world,
		const world::WorldCamera& camera,
		int						  viewportWidth,
		int						  viewportHeight,
		float					  pixelsPerMeter,
		float					  frameSeconds
	) {
		++frameNumber;
		frameCounts = Counts{};
		frameTint	= TintShape{};
		frameLayers = Layers{};
		while (!retired.empty() && frameNumber - retired.front().first >= kRetiredMeshFrames) {
			retired.pop_front();
		}
		ecs::PlayerVisibilitySystem* visibility = world.tryGetSystem<ecs::PlayerVisibilitySystem>();
		frameLayers.drawn						= visibility != nullptr && !visibility->revealed();
		if (!frameLayers.drawn) {
			frameColonists.clear();
			return;
		}
		// The record is uploaded about the camera's cell when it changes, and again when the camera has gone
		// kSeenMeshReanchorMm from where it was last uploaded about. Where each chunk stands turned by its own it is uploaded
		// a piece a chunk, about their own corners, and only when it changes.
		const geometry::Vec2i64 cameraMm = vision::millimetersOf(camera.center());
		const geometry::Vec2i64 cameraCell{
			geometry::floorDiv(cameraMm.x, vision::kSeenBoxCellMm) * vision::kSeenBoxCellMm,
			geometry::floorDiv(cameraMm.y, vision::kSeenBoxCellMm) * vision::kSeenBoxCellMm
		};
		const geometry::Vec2i64 fromAnchor = vision::nearestCopy(cameraMm, uploadedAnchor) - uploadedAnchor;
		const world::GroundTurn& ground = camera.ground();
		const bool				 byChunk = !ground.flat();
		const bool farOff = !byChunk && (std::abs(fromAnchor.x) > kSeenMeshReanchorMm || std::abs(fromAnchor.y) > kSeenMeshReanchorMm);
		if (uploadedEpoch != visibility->epoch() || uploadedByChunk != byChunk || farOff) {
			upload(visibility->seenArea(), cameraCell, byChunk);
		}
		const ecs::VisionSystem* vision = world.tryGetSystem<ecs::VisionSystem>();
		const std::int64_t featherMm = vision != nullptr ? vision->sightTunables().sightFeatherMm : vision::SightTunables{}.sightFeatherMm;

		// The upright box round the view from its low corner, in sight's millimetres rounded outward.
		const double			pixelsPerMetre = static_cast<double>(pixelsPerMeter) * static_cast<double>(camera.zoom());
		const world::GroundBox	shown		 = camera.visibleGround(viewportWidth, viewportHeight, pixelsPerMeter).boxFrom(camera.center());
		const double			slack = boxSlackMeters(ground, glm::dvec2(viewportWidth, viewportHeight) * (0.5 / pixelsPerMetre));
		const world::WorldPoint viewLowPoint = camera.center() + (shown.low - slack);
		const geometry::Vec2i64 viewLow		 = vision::millimetersBelow(viewLowPoint);
		const geometry::Vec2i64 viewHigh =
			vision::nearestCopy(vision::millimetersAbove(viewLowPoint + (shown.size + 2.0 * slack)), viewLow);
		const auto mapAbout = [&](const geometry::Vec2i64& anchor, const world::Footing& footing) {
			const glm::dvec2 fromCentre = footing.meters(vision::pointOf(anchor));
			return ScreenMap{
				.anchorMm = anchor,
				.pixelsPerMm = pixelsPerMetre / static_cast<double>(geometry::kMillimetersPerMeter),
				.turn = footing.axes,
				.anchorPixels = fromCentre * pixelsPerMetre + glm::dvec2{viewportWidth, viewportHeight} * 0.5,
				.periodMm = vision::periodMillimeters(),
			};
		};

		const auto seenStart = std::chrono::steady_clock::now();
		changed.clear();
		visibility->takeChangedBoxes(changed);
		feather.update(visibility->seenArea(), changed, viewLow, viewHigh, featherMm);
		frameCounts.seenMicroseconds = microsecondsSince(seenStart);

		const auto buildStart = std::chrono::steady_clock::now();
		gather(world, *visibility, camera, viewportWidth, viewportHeight, pixelsPerMeter, frameSeconds);
		frameCounts.buildMicroseconds = microsecondsSince(buildStart);

		const auto			   composeStart = std::chrono::steady_clock::now();
		const cedar::Rect view{
			-kCoverOverhangPixels,
			-kCoverOverhangPixels,
			static_cast<float>(viewportWidth) + 2.0F * kCoverOverhangPixels,
			static_cast<float>(viewportHeight) + 2.0F * kCoverOverhangPixels
		};
		// A camera moved by `anchor`, which draws a mesh built about it where it belongs, along the axes of `footing`.
		const auto cameraAbout = [&](const geometry::Vec2i64& anchor, const world::Footing& footing) {
			const glm::vec2 fromAnchor(footing.axes.toGround(-footing.meters(vision::pointOf(anchor))));
			return Primitives::WorldCamera{
				.position = {fromAnchor.x, fromAnchor.y}, .zoom = camera.zoom(), .pixelsPerMeter = pixelsPerMeter, .turn = static_cast<float>(footing.turn)
			};
		};

		// What is seen lies on the open ground, which stands chunk by chunk. What reaches past a chunk's border is drawn once
		// a chunk it meets, as each stands, inside that chunk's square on the screen.
		struct StandingChunk {
			world::Footing			   footing;
			std::array<cedar::Vec2, 4> square;
		};
		std::unordered_map<world::ChunkCoordinate, StandingChunk> standingChunks;
		const auto standingChunk = [&](const geometry::Vec2i64& corner) -> const StandingChunk& {
			const world::ChunkCoordinate chunk = chunkAt(corner);
			const auto [found, fresh] = standingChunks.try_emplace(chunk);
			if (fresh) {
				found->second.footing = ground.footing(chunk);
				const ScreenMap map = mapAbout(corner, found->second.footing);
				constexpr auto	kLow = static_cast<double>(-kSeenPieceLapMm);
				constexpr auto	kHigh = static_cast<double>(vision::kSeenBoxCellMm + kSeenPieceLapMm);
				found->second.square = {
					map(glm::dvec2{kLow, kLow}), map(glm::dvec2{kHigh, kLow}), map(glm::dvec2{kHigh, kHigh}), map(glm::dvec2{kLow, kHigh})
				};
			}
			return found->second;
		};
		const auto squareOf = [](const StandingChunk& chunk) {
			return Primitives::MaskImage::polygon(chunk.square);
		};
		const world::Footing viewFooting = ground.footing(camera.center().chunk());

		// Every point the masks name, reserved whole before any span into it is taken.
		std::size_t pointCount = 4;
		for (const ColonistCover& cover : frameColonists) {
			pointCount += cover.bright->size();
		}
		for (const SeenFeather::Cluster* cluster : feather.clustersInView()) {
			for (const std::vector<glm::dvec2>& grown : cluster->grown) {
				pointCount += grown.size();
			}
		}
		for (const std::vector<geometry::Vec2i64>* shape : feather.pendingInView()) {
			pointCount += shape->size();
		}
		screenPoints.clear();
		screenPoints.reserve(pointCount);
		// An outline less `anchor` on the screen. On ground that stands chunk by chunk a side is cut at each border it
		// crosses, and each part placed as its chunk stands: where two part, the outline goes from the one to the other.
		std::deque<std::vector<cedar::Vec2>> outlinesByChunk;
		const auto							 outlineOnScreen =
			[&]<typename Point>(std::span<const Point> outline, const geometry::Vec2i64& anchor) -> std::span<const cedar::Vec2> {
			if (!byChunk) {
				return addOnScreen(screenPoints, outline, mapAbout(anchor, viewFooting));
			}
			std::vector<cedar::Vec2>& points = outlinesByChunk.emplace_back();
			std::vector<double>		  cuts;
			const auto				  fromAnchor = [&](const Point& point) {
				   if constexpr (std::is_same_v<Point, glm::dvec2>) {
					   return point;
				   } else {
					   return toDouble(point - anchor);
				   }
			};
			for (std::size_t side = 0; side < outline.size(); ++side) {
				const glm::dvec2 from = fromAnchor(outline[side]);
				const glm::dvec2 to = fromAnchor(outline[(side + 1) % outline.size()]);
				cuts.assign({0.0, 1.0});
				for (const int axis : {0, 1}) {
					const double   base = axis == 0 ? static_cast<double>(anchor.x) : static_cast<double>(anchor.y);
					constexpr auto kCell = static_cast<double>(vision::kSeenBoxCellMm);
					const double   low = base + std::min(from[axis], to[axis]);
					const double   high = base + std::max(from[axis], to[axis]);
					for (double border = (std::floor(low / kCell) + 1.0) * kCell; border < high; border += kCell) {
						cuts.push_back((border - base - from[axis]) / (to[axis] - from[axis]));
					}
				}
				std::ranges::sort(cuts);
				for (std::size_t part = 0; part + 1 < cuts.size(); ++part) {
					const glm::dvec2		middle = from + (to - from) * ((cuts[part] + cuts[part + 1]) * 0.5);
					const geometry::Vec2i64 corner = chunkCornerOf(toDouble(anchor) + middle);
					const ScreenMap			map = mapAbout(anchor, standingChunk(corner).footing);
					for (const double along : {cuts[part], cuts[part + 1]}) {
						const cedar::Vec2 at = map(from + (to - from) * along);
						if (points.empty() || points.back().x != at.x || points.back().y != at.y) {
							points.push_back(at);
						}
					}
				}
			}
			return points;
		};

		// The tint (7.5): the view at 1, then a group a colonist, darkened in, holding his bright shape at 0
		// and over it his feather and drawn shadows, each clipped to his bright shape.
		const std::array<cedar::Vec2, 4> viewCorners = {
			cedar::Vec2{view.x, view.y}, cedar::Vec2{view.x + view.width, view.y}, cedar::Vec2{view.x + view.width, view.y + view.height},
			cedar::Vec2{view.x, view.y + view.height}
		};
		const std::size_t viewFirst = screenPoints.size();
		screenPoints.insert(screenPoints.end(), viewCorners.begin(), viewCorners.end());
		std::vector<Primitives::MaskElement> tint = {
			{.points = std::span<const cedar::Vec2>(screenPoints.data() + viewFirst, viewCorners.size()), .paint = Primitives::MaskPaint::solid(1.0F)}
		};
		std::vector<std::array<Primitives::MaskLayer, 1>> insideBrightShapes;
		insideBrightShapes.reserve(frameColonists.size());
		for (ColonistCover& cover : frameColonists) {
			const std::span<const cedar::Vec2> bright = addOnScreen(
				screenPoints,
				std::span<const geometry::Vec2i64>(*cover.bright),
				mapAbout(cover.featherAnchor, ground.footing(vision::pointOf(cover.featherAnchor)))
			);
			cover.brightOnScreen = bright;
			insideBrightShapes.push_back({{{.image = Primitives::MaskImage::polygon(bright)}}});
			Primitives::MaskElement group{.blend = Primitives::MixBlendMode::Darken};
			group.children.push_back({.points = bright, .paint = Primitives::MaskPaint::solid(0.0F)});
			const Primitives::WorldCamera followCamera =
				cameraAbout(cover.featherAnchor, ground.footing(vision::pointOf(cover.featherAnchor)));
			for (const cedar::InstancedMeshHandle& mesh : *cover.followMeshes) {
				group.children.push_back({.mesh = {mesh, followCamera}, .mask = insideBrightShapes.back(), .blend = Primitives::MixBlendMode::Lighten});
			}
			for (std::size_t ring = 0; ring < DrawnShadows::kSoftRings; ++ring) {
				const Primitives::WorldCamera softCamera =
					cameraAbout((*cover.softAnchors)[ring], ground.footing(vision::pointOf((*cover.softAnchors)[ring])));
				for (const cedar::InstancedMeshHandle& mesh : (*cover.softMeshes)[ring]) {
					group.children.push_back({.mesh = {mesh, softCamera}, .mask = insideBrightShapes.back(), .blend = Primitives::MixBlendMode::Lighten});
				}
			}
			frameCounts.tintElements += group.children.size();
			frameTint.groups += 1;
			frameTint.everyGroupDarkens = frameTint.everyGroupDarkens && group.blend == Primitives::MixBlendMode::Darken;
			for (std::size_t child = 1; child < group.children.size(); ++child) {
				frameTint.everyPieceInsideItsBrightShape = frameTint.everyPieceInsideItsBrightShape &&
														   group.children[child].mask.data() == insideBrightShapes.back().data() &&
														   group.children[child].blend == Primitives::MixBlendMode::Lighten;
			}
			tint.push_back(std::move(group));
		}
		frameLayers.brightShapes = frameColonists.size();

		// The unseen fill (7.5): the record's cells and the pending pieces, combined by lighten, over the
		// view less the record and the pending shapes. The cells give way to the pending pieces inside the
		// pending shapes grown by the feather: each cell is masked to outside those its pieces can reach,
		// and a cell that reaches none draws whole. A grown shape's box is less its cluster's anchor.
		struct GrownOnScreen {
			std::span<const cedar::Vec2> points;
			geometry::Vec2i64				  anchor{0, 0};
			glm::dvec2						  low{0.0};
			glm::dvec2						  high{0.0};
		};
		std::vector<GrownOnScreen> grownShapes;
		for (const SeenFeather::Cluster* cluster : feather.clustersInView()) {
			for (const std::vector<glm::dvec2>& grown : cluster->grown) {
				GrownOnScreen shape{
					.points = outlineOnScreen(std::span<const glm::dvec2>(grown), cluster->anchor),
					.anchor = cluster->anchor,
					.low = grown.front(),
					.high = grown.front()
				};
				for (const glm::dvec2 point : grown) {
					shape.low  = glm::min(shape.low, point);
					shape.high = glm::max(shape.high, point);
				}
				grownShapes.push_back(shape);
			}
		}
		const double									reachMm = static_cast<double>(featherMm);
		std::vector<std::vector<Primitives::MaskLayer>> outsidePendingFeather;
		outsidePendingFeather.reserve(feather.cellsInView().size());
		std::deque<std::vector<Primitives::MaskLayer>> insideChunks;
		const auto									   withinChunk = [](glm::dvec2 low, glm::dvec2 high) {
			return low.x >= 0.0 && low.y >= 0.0 && high.x <= static_cast<double>(vision::kSeenBoxCellMm) &&
				   high.y <= static_cast<double>(vision::kSeenBoxCellMm);
		};
		std::vector<Primitives::MaskElement> unseenFeather;
		for (const SeenFeather::Cell* cell : feather.cellsInView()) {
			std::vector<Primitives::MaskLayer>& mask = outsidePendingFeather.emplace_back();
			// Its pieces reach past the cell with the edges they lie along, and the cells across the border draw theirs.
			const geometry::Vec2i64 corner = chunkCornerOf(toDouble(cell->anchor));
			const world::Footing&	footing = byChunk ? standingChunk(corner).footing : viewFooting;
			const bool				crosses =
				byChunk &&
				!withinChunk(cell->drawnLow + toDouble(cell->anchor - corner), cell->drawnHigh + toDouble(cell->anchor - corner));
			const Primitives::MaskImage everywhere = crosses ? squareOf(standingChunk(corner)) : Primitives::MaskImage::rect(view);
			for (const GrownOnScreen& grown : grownShapes) {
				const glm::dvec2 cellLow  = toDouble(cell->low - grown.anchor) - glm::dvec2{reachMm};
				const glm::dvec2 cellHigh = toDouble(cell->high - grown.anchor) + glm::dvec2{reachMm};
				if (grown.low.x <= cellHigh.x && cellLow.x <= grown.high.x && grown.low.y <= cellHigh.y && cellLow.y <= grown.high.y) {
					if (mask.empty()) {
						mask.push_back({.image = everywhere, .composite = Primitives::MaskComposite::Subtract});
					}
					mask.push_back({.image = Primitives::MaskImage::polygon(grown.points)});
				}
			}
			if (crosses && mask.empty()) {
				mask.push_back({.image = everywhere});
			}
			const Primitives::WorldCamera cellCamera = cameraAbout(cell->anchor, footing);
			for (const cedar::InstancedMeshHandle& mesh : cell->meshes) {
				unseenFeather.push_back({.mesh = {mesh, cellCamera}, .mask = mask, .blend = Primitives::MixBlendMode::Lighten});
			}
		}
		for (const SeenFeather::Cluster* cluster : feather.clustersInView()) {
			const auto drawAs = [&](const world::Footing& footing, std::span<const Primitives::MaskLayer> mask) {
				const Primitives::WorldCamera clusterCamera = cameraAbout(cluster->anchor, footing);
				for (const cedar::InstancedMeshHandle& mesh : cluster->meshes) {
					unseenFeather.push_back({.mesh = {mesh, clusterCamera}, .mask = mask, .blend = Primitives::MixBlendMode::Lighten});
				}
			};
			if (!byChunk) {
				drawAs(viewFooting, {});
				continue;
			}
			const geometry::Vec2i64 first = chunkCornerOf(toDouble(cluster->low));
			const geometry::Vec2i64 last = chunkCornerOf(toDouble(cluster->high));
			for (std::int64_t cornerY = first.y; cornerY <= last.y; cornerY += vision::kSeenBoxCellMm) {
				for (std::int64_t cornerX = first.x; cornerX <= last.x; cornerX += vision::kSeenBoxCellMm) {
					const StandingChunk& chunk = standingChunk({cornerX, cornerY});
					drawAs(
						chunk.footing,
						first == last ? std::span<const Primitives::MaskLayer>{}
									  : insideChunks.emplace_back(1, Primitives::MaskLayer{.image = squareOf(chunk)})
					);
				}
			}
		}
		frameCounts.unseenElements = unseenFeather.size();

		std::vector<Primitives::MaskLayer> unseenMask;
		if (!unseenFeather.empty()) {
			unseenMask.push_back({.image = Primitives::MaskImage::svgMask(unseenFeather)});
		}
		unseenMask.push_back({.image = Primitives::MaskImage::rect(view), .composite = Primitives::MaskComposite::Subtract});
		const geometry::Vec2i64 chunkSize{vision::kSeenBoxCellMm, vision::kSeenBoxCellMm};
		for (const RecordMesh& mesh : meshes) {
			if (byChunk) {
				const geometry::Vec2i64 corner = vision::nearestCopy(mesh.anchor, viewLow);
				const geometry::Vec2i64 beyond = corner + chunkSize;
				if (corner.x > viewHigh.x || corner.y > viewHigh.y || beyond.x < viewLow.x || beyond.y < viewLow.y) {
					continue;
				}
			}
			unseenMask.push_back(
				{.image = Primitives::MaskImage::mesh(
					 mesh.handle, cameraAbout(mesh.anchor, byChunk ? standingChunk(mesh.anchor).footing : viewFooting)
				 )}
			);
		}
		for (const std::vector<geometry::Vec2i64>* shape : feather.pendingInView()) {
			unseenMask.push_back(
				{.image = Primitives::MaskImage::polygon(outlineOnScreen(std::span<const geometry::Vec2i64>(*shape), shape->front()))}
			);
		}
		frameLayers.pendingShapes = feather.pendingInView().size();

		// Batched draws still pending would sort with the cover by key; everything before it is under it.
		Primitives::flush();
		const std::array<Primitives::MaskLayer, 1> tintMask = {{{.image = Primitives::MaskImage::svgMask(tint)}}};
		Primitives::drawRect(
			{.bounds = view, .style = {.fill = {0.0F, 0.0F, 0.0F, kSeenDimAlpha}}, .mask = tintMask, .id = "visibility-tint", .key = kCoverTintKey}
		);
		Primitives::drawRect(
			{.bounds = view, .style = {.fill = kUnseenColor}, .mask = unseenMask, .id = "visibility-unseen", .key = kCoverUnseenKey}
		);
		frameCounts.composeMicroseconds = microsecondsSince(composeStart);
	}

} // namespace worldview
