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
#include <numbers>
#include <span>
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

		// Sight's millimetres to screen pixels: the upright box round the ground the camera shows, scaled and turned to the
		// viewport, which has the box's low corner at `originPixels`. That corner is the whole millimetre `originMm` and `originFractionMm` past it. A point is `offsetMm` from the whole
		// millimetre `anchorMm`, read as the copy of the anchor nearest that corner on a sheet that wraps; the anchor is
		// taken off the origin in integers, so only small numbers meet the doubles.
		// Where shapes in sight's millimetres are on the screen. A shape lies along the axes of the place it is anchored at,
		// as its meshes do, so what is drawn of it by points and by meshes turns alike.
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

	assets::DrawBound coverDrawBound(ecs::World& world, const assets::RenderFrame& frame) {
		const ecs::PlayerVisibilitySystem* visibility = ecs::PlayerVisibilitySystem::gate(world);
		if (visibility == nullptr) {
			return assets::DrawBound::everywhere();
		}
		// Seen boxes stand along the ground's axes: asked for and measured from the anchor's corner there.
		const world::WorldPoint		anchor(frame.anchor(), glm::dvec2{0.0});
		const assets::VisibleBounds view = frame.visibleIn(frame.anchor(), assets::entityCullMarginMeters(assets::AssetRegistry::Get().maxReachMeters()));
		std::vector<ecs::PlayerVisibilitySystem::SeenBox> boxes;
		visibility->appendSeenBoxes(
			anchor + glm::vec2{view.minX, view.minY}, glm::dvec2{view.maxX - view.minX, view.maxY - view.minY}, boxes
		);
		const float		  margin = kDrawBoundMarginPixels / frame.scale();
		assets::DrawBound bound;
		for (const ecs::PlayerVisibilitySystem::SeenBox& box : boxes) {
			const glm::vec2 low	 = world::offset(anchor, box.low);
			const glm::vec2 high = low + glm::vec2(box.size);
			bound.add(frame.boundsFrom(frame.anchor(), {low.x - margin, high.x + margin, low.y - margin, high.y + margin}));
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

	void VisibilityCoverRenderer::upload(const vision::SeenArea& seen, const geometry::Vec2i64& anchor) {
		triangles.clear();
		seen.appendTriangles(triangles);
		// The old meshes are released here; one a pending draw still names waits for the flush (docs/masks.md).
		meshes.clear();
		for (const cedar::TessellatedMesh& mesh : seenMeshes(triangles, anchor)) {
			meshes.push_back(cedar::Primitives::uploadInstancedMesh(mesh, 1));
		}
		uploadedAnchor = anchor;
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
		// kSeenMeshReanchorMm from where it was last uploaded about.
		const geometry::Vec2i64 cameraMm = vision::millimetersOf(camera.center());
		const geometry::Vec2i64 cameraCell{
			geometry::floorDiv(cameraMm.x, vision::kSeenBoxCellMm) * vision::kSeenBoxCellMm,
			geometry::floorDiv(cameraMm.y, vision::kSeenBoxCellMm) * vision::kSeenBoxCellMm
		};
		const geometry::Vec2i64 fromAnchor = vision::nearestCopy(cameraMm, uploadedAnchor) - uploadedAnchor;
		if (uploadedEpoch != visibility->epoch() || std::abs(fromAnchor.x) > kSeenMeshReanchorMm || std::abs(fromAnchor.y) > kSeenMeshReanchorMm) {
			upload(visibility->seenArea(), cameraCell);
		}
		const ecs::VisionSystem* vision = world.tryGetSystem<ecs::VisionSystem>();
		const std::int64_t featherMm = vision != nullptr ? vision->sightTunables().sightFeatherMm : vision::SightTunables{}.sightFeatherMm;

		// The upright box round the view from its low corner, in sight's millimetres rounded outward.
		const double			pixelsPerMetre = static_cast<double>(pixelsPerMeter) * static_cast<double>(camera.zoom());
		const world::GroundBox	shown		 = camera.visibleGround(viewportWidth, viewportHeight, pixelsPerMeter).boxFrom(camera.center());
		const world::WorldPoint viewLowPoint = camera.center() + shown.low;
		const geometry::Vec2i64 viewLow		 = vision::millimetersBelow(viewLowPoint);
		const geometry::Vec2i64 viewHigh	 = vision::nearestCopy(vision::millimetersAbove(viewLowPoint + shown.size), viewLow);
		const auto				mapAbout = [&](const geometry::Vec2i64& anchor) {
			   const world::WorldPoint place = vision::pointOf(anchor);
			   const world::Footing	   footing = camera.ground().footing(place);
			   const glm::dvec2		   fromCentre = footing.meters(place);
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
		// A camera moved by `anchor`, which draws a mesh built about it where it belongs, along the axes there.
		const auto cameraAbout = [&](const geometry::Vec2i64& anchor) {
			const world::WorldPoint place = vision::pointOf(anchor);
			const world::Footing	footing = camera.ground().footing(place);
			const glm::vec2			fromAnchor(footing.axes.toGround(-footing.meters(place)));
			return Primitives::WorldCamera{
				.position = {fromAnchor.x, fromAnchor.y}, .zoom = camera.zoom(), .pixelsPerMeter = pixelsPerMeter, .turn = static_cast<float>(footing.turn)
			};
		};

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
			const std::span<const cedar::Vec2> bright = addOnScreen(screenPoints, std::span<const geometry::Vec2i64>(*cover.bright), mapAbout(cover.featherAnchor));
			cover.brightOnScreen = bright;
			insideBrightShapes.push_back({{{.image = Primitives::MaskImage::polygon(bright)}}});
			Primitives::MaskElement group{.blend = Primitives::MixBlendMode::Darken};
			group.children.push_back({.points = bright, .paint = Primitives::MaskPaint::solid(0.0F)});
			const Primitives::WorldCamera followCamera = cameraAbout(cover.featherAnchor);
			for (const cedar::InstancedMeshHandle& mesh : *cover.followMeshes) {
				group.children.push_back({.mesh = {mesh, followCamera}, .mask = insideBrightShapes.back(), .blend = Primitives::MixBlendMode::Lighten});
			}
			for (std::size_t ring = 0; ring < DrawnShadows::kSoftRings; ++ring) {
				const Primitives::WorldCamera softCamera = cameraAbout((*cover.softAnchors)[ring]);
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
					.points = addOnScreen(screenPoints, std::span<const glm::dvec2>(grown), mapAbout(cluster->anchor)), .anchor = cluster->anchor, .low = grown.front(), .high = grown.front()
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
		std::vector<Primitives::MaskElement> unseenFeather;
		for (const SeenFeather::Cell* cell : feather.cellsInView()) {
			std::vector<Primitives::MaskLayer>& mask = outsidePendingFeather.emplace_back();
			for (const GrownOnScreen& grown : grownShapes) {
				const glm::dvec2 cellLow  = toDouble(cell->low - grown.anchor) - glm::dvec2{reachMm};
				const glm::dvec2 cellHigh = toDouble(cell->high - grown.anchor) + glm::dvec2{reachMm};
				if (grown.low.x <= cellHigh.x && cellLow.x <= grown.high.x && grown.low.y <= cellHigh.y && cellLow.y <= grown.high.y) {
					if (mask.empty()) {
						mask.push_back({.image = Primitives::MaskImage::rect(view), .composite = Primitives::MaskComposite::Subtract});
					}
					mask.push_back({.image = Primitives::MaskImage::polygon(grown.points)});
				}
			}
			const Primitives::WorldCamera cellCamera = cameraAbout(cell->anchor);
			for (const cedar::InstancedMeshHandle& mesh : cell->meshes) {
				unseenFeather.push_back({.mesh = {mesh, cellCamera}, .mask = mask, .blend = Primitives::MixBlendMode::Lighten});
			}
		}
		for (const SeenFeather::Cluster* cluster : feather.clustersInView()) {
			const Primitives::WorldCamera clusterCamera = cameraAbout(cluster->anchor);
			for (const cedar::InstancedMeshHandle& mesh : cluster->meshes) {
				unseenFeather.push_back({.mesh = {mesh, clusterCamera}, .blend = Primitives::MixBlendMode::Lighten});
			}
		}
		frameCounts.unseenElements = unseenFeather.size();

		std::vector<Primitives::MaskLayer> unseenMask;
		if (!unseenFeather.empty()) {
			unseenMask.push_back({.image = Primitives::MaskImage::svgMask(unseenFeather)});
		}
		unseenMask.push_back({.image = Primitives::MaskImage::rect(view), .composite = Primitives::MaskComposite::Subtract});
		const Primitives::WorldCamera recordCamera = cameraAbout(uploadedAnchor);
		for (const cedar::InstancedMeshHandle& mesh : meshes) {
			unseenMask.push_back({.image = Primitives::MaskImage::mesh(mesh, recordCamera)});
		}
		for (const std::vector<geometry::Vec2i64>* shape : feather.pendingInView()) {
			unseenMask.push_back({.image = Primitives::MaskImage::polygon(addOnScreen(screenPoints, std::span<const geometry::Vec2i64>(*shape), mapAbout(shape->front())))});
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
