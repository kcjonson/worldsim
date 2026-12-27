#include "VisibilityCoverRenderer.h"

#include "assets/AssetRegistry.h"
#include "assets/ConstructionRegistry.h"
#include "assets/ViewConfig.h"
#include "assets/placement/RenderContext.h"

#include <construction/ConstructionWorld.h>
#include <construction/WallShape.h>
#include <ecs/World.h>
#include <ecs/ColonyMembership.h>
#include <ecs/components/Location.h>
#include <ecs/components/Memory.h>
#include <ecs/systems/PlayerVisibilitySystem.h>
#include <ecs/systems/VisionSystem.h>

#include <core/Int128.h>
#include <core/IntegerDivision.h>
#include <globe/Place.h>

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
#include <optional>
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
		// A block of the record out of view for this many frames is let go.
		constexpr std::uint64_t kBlockKeptFrames = 240;

		// What the partial masks need of the window (salal docs/masks.md).
		constexpr GLint kAlphaBitsNeeded = 8;
		constexpr GLint kDepthBitsNeeded = 24;

		cedar::Vec2 toWorldMeters(const geometry::Vec2i64& millimetres) {
			return {
				static_cast<float>(static_cast<double>(millimetres.x) / static_cast<double>(geometry::kMillimetersPerMeter)),
				static_cast<float>(static_cast<double>(millimetres.y) / static_cast<double>(geometry::kMillimetersPerMeter))
			};
		}

		constexpr double kMillimeters = static_cast<double>(geometry::kMillimetersPerMeter);

		glm::dvec2 toDouble(const geometry::Vec2i64& point) { return {static_cast<double>(point.x), static_cast<double>(point.y)}; }
		glm::dvec2 toDouble(glm::dvec2 point) { return point; }

		double microsecondsSince(std::chrono::steady_clock::time_point start) {
			return std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - start).count();
		}

		// Where shapes in a frame's millimetres are on the screen, for its footing.
		struct ScreenMap {
			double			pixelsPerMm = 1.0;
			world::ViewTurn turn;
			glm::dvec2		originPixels{0.0};

			template <typename Point>
			[[nodiscard]] cedar::Vec2 operator()(const Point& point) const {
				const glm::dvec2 pixel = turn.toView(toDouble(point) * pixelsPerMm) + originPixels;
				return {static_cast<float>(pixel.x), static_cast<float>(pixel.y)};
			}
		};

		// How what is measured in `frame` stands as part of what stands at `place`: the ground a colonist sees by is drawn
		// with the building he is in.
		world::Footing footingWith(const world::GroundTurn& ground, const world::WorldPoint& place, const world::Frame& frame) {
			const world::Footing whole = ground.footing(place);
			const double		 turn = whole.turn + frame.turnTo(whole.frame);
			return {.turn = turn, .axes = world::ViewTurn(turn), .frame = frame, .pivotMeters = whole.meters(frame.origin())};
		}

		// The box in space of the ground a view shows.
		geometry::globe::SpaceBox viewBox(const geometry::globe::Planet& planet, const world::GroundTurn& ground, glm::dvec2 halfView) {
			const auto corner = [&](double across, double down) {
				return ground.placeFromMiddle(halfView * glm::dvec2{across, down}).place();
			};
			const std::array corners{corner(-1.0, -1.0), corner(1.0, -1.0), corner(1.0, 1.0), corner(-1.0, 1.0)};
			return geometry::globe::boxRound(planet, corners);
		}

		// Triangles are taken from one and a half times this to each side of a block's middle, along the planet's axes
		// (appendSeenTriangles), which reaches its corners.
		constexpr std::int64_t kBlockReachMm = kSeenBlockCells * geometry::globe::SeenCells::kCellMillimeters / 2 + 8'000;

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

		// Per segment of a shape, its built doors and windows that sight passes through, a door while it is open, up to where the
		// wall view draws them.
		std::vector<std::vector<WallOpening>> openingsSeenThrough(
			const construction::ConstructionWorld& construction, const construction::WallGraphShape& shape, WallLook look, double heightMm
		) {
			std::vector<std::vector<WallOpening>> openings(shape.segments.size());
			for (const construction::WallNotchSpec& notch : shape.notches) {
				if (!notch.built) {
					continue;
				}
				const assets::OpeningTypeDef* type = assets::ConstructionRegistry::Get().getOpeningType(construction.getOpening(notch.opening)->type);
				if (type == nullptr || (!type->transparentToSight && !type->pathable)) {
					continue;
				}
				const auto segment = std::ranges::lower_bound(shape.segments, notch.segment) - shape.segments.begin();
				// Over an opening in a short wall no wall is drawn (wall-look.md, Doors and windows).
				openings[static_cast<std::size_t>(segment)].push_back(
					{.from = toDouble(notch.from),
					 .to = toDouble(notch.to),
					 .sill = static_cast<double>(notch.sillMm) / heightMm,
					 .head = look == WallLook::ShortWalls ? 1.0 : static_cast<double>(notch.headMm) / heightMm,
					 .door = type->transparentToSight ? construction::kInvalidOpening : notch.opening}
				);
			}
			return openings;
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

	std::vector<cedar::TessellatedMesh> seenMeshes(std::span<const geometry::globe::FlatTriangle> triangles) {
		constexpr std::size_t				kTrianglesPerMesh = kSeenMeshVertexLimit / kTriangleVertices;
		std::vector<cedar::TessellatedMesh> meshes;
		for (std::size_t first = 0; first < triangles.size(); first += kTrianglesPerMesh) {
			const std::size_t		count = std::min(kTrianglesPerMesh, triangles.size() - first);
			cedar::TessellatedMesh& mesh = meshes.emplace_back();
			mesh.vertices.reserve(count * kTriangleVertices);
			mesh.indices.reserve(count * kTriangleVertices);
			for (const geometry::globe::FlatTriangle& triangle : triangles.subspan(first, count)) {
				for (const geometry::Vec2i64& corner : triangle) {
					mesh.indices.push_back(static_cast<std::uint16_t>(mesh.vertices.size()));
					const glm::vec2 meters(toDouble(corner) / kMillimeters);
					mesh.vertices.push_back({meters.x, meters.y});
				}
			}
			mesh.colors.assign(mesh.vertices.size(), cedar::Color::white());
		}
		return meshes;
	}

	namespace {
		// The upright box, in metres of the frame at the middle of the view, round the ground in a box in space. Within
		// one the ground is flat to a millimetre.
		std::optional<assets::VisibleBounds> groundIn(const geometry::globe::SpaceBox& box, const geometry::globe::Frame& view, double radius) {
			const glm::dvec3					 low(box.low);
			const glm::dvec3					 high(box.high);
			const glm::dvec3					 up = glm::normalize((low + high) * 0.5);
			std::optional<assets::VisibleBounds> bounds;
			for (int axis = 0; axis < 3; ++axis) {
				const int second = (axis + 1) % 3;
				const int third = (axis + 2) % 3;
				for (int edge = 0; edge < 4; ++edge) {
					glm::dvec3 from = low;
					from[second] = (edge & 1) != 0 ? high[second] : low[second];
					from[third] = (edge & 2) != 0 ? high[third] : low[third];
					glm::dvec3 to = from;
					to[axis] = high[axis];
					const double fromHeight = glm::dot(from, up) - radius;
					const double toHeight = glm::dot(to, up) - radius;
					if ((fromHeight < 0.0) == (toHeight < 0.0)) {
						continue;
					}
					const glm::dvec3 offset =
						(from + (to - from) * (fromHeight / (fromHeight - toHeight)) - view.up() * radius) / kMillimeters;
					const glm::vec2 at(glm::dot(offset, view.east()), glm::dot(offset, view.south()));
					if (!bounds.has_value()) {
						bounds = assets::VisibleBounds{at.x, at.x, at.y, at.y};
					}
					bounds = {std::min(bounds->minX, at.x), std::max(bounds->maxX, at.x), std::min(bounds->minY, at.y), std::max(bounds->maxY, at.y)};
				}
			}
			return bounds;
		}
	} // namespace

	namespace {
		// The farthest from seen ground that anything stands and still shows over it.
		float showsFromMeters(float pixelsPerMeter) {
			return assets::entityCullMarginMeters(assets::AssetRegistry::Get().maxReachMeters()) + kDrawBoundMarginPixels / pixelsPerMeter;
		}

		std::int64_t madeFromMillimeters(float pixelsPerMeter) {
			return std::llround((static_cast<double>(showsFromMeters(pixelsPerMeter)) + kSeenLeadMeters) * kMillimeters);
		}
	} // namespace

	globe::CanShow groundThatCanShow(ecs::World& world, float pixelsPerMeter) {
		const ecs::PlayerVisibilitySystem* visibility = ecs::PlayerVisibilitySystem::gate(world);
		if (visibility == nullptr) {
			return {};
		}
		const std::int64_t reach = madeFromMillimeters(pixelsPerMeter);
		return {
			.version = {.source = visibility, .epoch = visibility->epoch(), .reachMillimeters = reach},
			.lasting = [visibility, reach](const geometry::globe::SpaceBox& box) {
				return visibility->seenArea().record().anySeenBox(box.grown(reach), {});
			},
			// A walk under way grows without a new epoch.
			.passing = [visibility, reach](const geometry::globe::SpaceBox& box) {
				return visibility->seenArea().anyPendingBox(box.grown(reach));
			},
		};
	}

	globe::CanShow groundThatCanShow(world::WorldPoint landing, float seenMeters, float pixelsPerMeter) {
		const geometry::globe::SpaceBox seen =
			geometry::globe::boxAt(world::WorldGrid::active().planet(), geometry::globe::directionOf(landing.place()))
				.grown(std::llround(static_cast<double>(seenMeters) * kMillimeters));
		const std::int64_t reach = madeFromMillimeters(pixelsPerMeter);
		return {
			.version = {.reachMillimeters = reach},
			.lasting = [seen, reach](const geometry::globe::SpaceBox& box) { return seen.meets(box.grown(reach)); },
			.passing = {},
		};
	}

	assets::DrawBound coverDrawBound(ecs::World& world, const assets::RenderFrame& frame) {
		const ecs::PlayerVisibilitySystem* visibility = ecs::PlayerVisibilitySystem::gate(world);
		if (visibility == nullptr) {
			return assets::DrawBound::everywhere();
		}
		const geometry::globe::Planet& planet = visibility->seenArea().globe();
		const glm::dvec2 halfView = glm::dvec2(frame.viewportWidth(), frame.viewportHeight()) * (0.5 / static_cast<double>(frame.scale()));
		const float		 margin = kDrawBoundMarginPixels / frame.scale();
		const float		 reach = showsFromMeters(frame.scale());
		std::vector<geometry::globe::SpaceBox> boxes;
		visibility->appendSeenBoxes(viewBox(planet, frame.ground(), halfView).grown(std::llround(static_cast<double>(reach) * kMillimeters)), boxes);
		const geometry::globe::Frame view(planet, frame.ground().placeFromMiddle(glm::dvec2(0.0)).place());
		constexpr std::int64_t		 kGroundMm = 10; // past what the ground in a box bends and its corners are rounded by
		assets::DrawBound			 bound;
		for (const geometry::globe::SpaceBox& box : boxes) {
			if (const auto ground = groundIn(box.grown(kGroundMm), view, static_cast<double>(planet.radiusMillimeters()))) {
				const glm::vec2 middle = frame.cameraPosition();
				bound.add({
					middle.x + ground->minX - margin, middle.x + ground->maxX + margin, middle.y + ground->minY - margin, middle.y + ground->maxY + margin
				});
			}
		}
		return bound;
	}

	// A mesh the GPU may still be drawing from is let go a few frames later: deleting its buffers at once
	// can stall the frame until the GPU is done with them.
	void VisibilityCoverRenderer::retire(std::vector<cedar::InstancedMeshHandle>& uploaded) {
		if (!uploaded.empty()) {
			retired.emplace_back(frameNumber, std::move(uploaded));
		}
		uploaded.clear();
	}

	// The blocks near the view, each taken again when the record has changed near it: at once, since a pending shape that has
	// gone into the record is no longer drawn for itself.
	void VisibilityCoverRenderer::updateBlocks(const vision::globe::SeenArea& seen) {
		std::erase_if(blocks, [this](const auto& entry) {
			return std::ranges::any_of(changed, [&](const geometry::globe::SpaceBox& change) { return change.meets(entry.second.box); });
		});
		const geometry::globe::SeenCells cells(seen.globe(), seen.record());
		for (const geometry::globe::SeenCell& cell : feather.cellsReached()) {
			const geometry::globe::SeenCell name{
				cell.face, static_cast<std::int32_t>(geometry::floorDiv(cell.first, kSeenBlockCells)), static_cast<std::int32_t>(geometry::floorDiv(cell.second, kSeenBlockCells))
			};
			RecordBlock& block = blocks[name];
			block.frameNumber = frameNumber;
			if (block.built) {
				continue;
			}
			const std::int32_t first = name.first * kSeenBlockCells + kSeenBlockCells / 2;
			const std::int32_t second = name.second * kSeenBlockCells + kSeenBlockCells / 2;
			const auto		   middleOf = [&](std::int32_t back) {
				return geometry::globe::directionOf(cells.frame({name.face, first - back, second - back}).origin());
			};
			block.frame = world::Frame::at(geometry::globe::placeToward(seen.globe(), middleOf(0) + middleOf(1)));
			block.box = geometry::globe::boxAt(seen.globe(), geometry::globe::directionOf(block.frame.origin().place()))
							.grown(kBlockReachMm + kBlockReachMm / 2);
			triangles.clear();
			geometry::globe::appendSeenTriangles(seen.record(), seen.globe(), block.frame.globe(), kBlockReachMm, triangles);
			for (const cedar::TessellatedMesh& mesh : seenMeshes(triangles)) {
				block.meshes.push_back(cedar::Primitives::uploadInstancedMesh(mesh, 1));
			}
			block.built = true;
			++uploadCount;
		}
		std::erase_if(blocks, [this](const auto& entry) { return frameNumber - entry.second.frameNumber > kBlockKeptFrames; });
	}

	void VisibilityCoverRenderer::uploadPieces(std::span<const ValueTriangle> pieces, std::vector<cedar::InstancedMeshHandle>& into) {
		retire(into);
		const auto start = std::chrono::steady_clock::now();
		for (const cedar::TessellatedMesh& mesh : valueMeshes(pieces)) {
			into.push_back(cedar::Primitives::uploadInstancedMesh(mesh, 1));
			++frameCounts.meshUploads;
		}
		frameCounts.uploadMicroseconds += microsecondsSince(start);
	}

	// Each colonist in view: his bright shape and the feather on its rim sides, built in its frame
	// and uploaded with his bands when either changes; then his due soft bodies, over every
	// colonist in view, the most turned first (waiting counted as turn), up to kDrawnShadowPiecesPerFrame pieces;
	// and what is drawn of the walls they see (updateWalls).
	void VisibilityCoverRenderer::gather(
		ecs::World&					 world,
		ecs::PlayerVisibilitySystem& visibility,
		const world::WorldCamera&	 camera,
		int							 viewportWidth,
		int							 viewportHeight,
		float						 pixelsPerMeter,
		float						 frameSeconds,
		WallLook					 wallLook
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

		for (auto [entity, member, location, memory] : world.view<ecs::ColonyMember, ecs::Location, ecs::Memory>()) {
			// A colonist whose sight misses the view draws nothing in it.
			const cedar::Vec2 stands = camera.worldToScreen(location.point, viewportWidth, viewportHeight, pixelsPerMeter);
			const float		  reach	 = camera.worldDistanceToScreen(memory.sightRadius, pixelsPerMeter);
			if (!std::isfinite(stands.x) || !std::isfinite(stands.y) || stands.x + reach < view.x || stands.y + reach < view.y || stands.x - reach > view.x + view.width || stands.y - reach > view.y + view.height) {
				continue;
			}
			const auto											   brightStart = std::chrono::steady_clock::now();
			const ecs::PlayerVisibilitySystem::DrawnShape* const drawn		 = visibility.drawnVisible(entity);
			frameCounts.brightMicroseconds += microsecondsSince(brightStart);
			if (drawn == nullptr) {
				continue;
			}
			ColonistState& state = states[entity];
			const double   walkedMm =
				state.lastStanding.isSomewhere() && state.lastStanding != location.point ? world::distanceMeters(state.lastStanding, location.point) * kMillimeters : 0.0;
			state.lastStanding = location.point;
			const bool movedUnseen = walkedMm > 0.0 && state.lastDrawnFrame + 1 != frameNumber;
			state.lastDrawnFrame = frameNumber;

			// The feather: the same shape in the frame where he stands needs nothing new, and moves with him.
			InView colonistInView{.entity = entity, .state = &state, .standing = location.point, .moved = walkedMm > 0.0};
			if (!state.featherBuilt || drawn->outline != state.bright || drawn->rim != state.rim || state.featherWidthMm != tunables.sightFeatherMm) {
				state.bright = drawn->outline;
				state.rim = drawn->rim;
				edgeScratch.clear();
				appendRimEdges(state.bright, state.rim, edgeScratch);
				state.featherPieces.clear();
				appendFeather(edgeScratch, featherMm, 0.0, state.featherPieces);
				state.featherBuilt				= true;
				state.featherWidthMm			= tunables.sightFeatherMm;
				colonistInView.featherChanged	= true;
				frameCounts.piecesBuilt += state.featherPieces.size();
			}

			state.bodies = drawn->bodies;

			if (state.wallsRevision != drawn->wallsRevision) {
				state.walls = drawn->walls;
				state.wallsRevision = drawn->wallsRevision;
				colonistInView.wallsChanged = true;
			}

			ColonistCover cover{
				.colonist = entity,
				.frame = drawn->frame,
				.bright = &state.bright,
				.bodies = &state.bodies,
				.rim = &state.rim,
				.feather = &state.featherPieces
			};
			cover.rimSides = static_cast<std::size_t>(std::ranges::count(state.rim, true));
			if (const vision::globe::SightFeed* feed = visibility.feedOf(entity)) {
				if (const std::optional<vision::SideOffsets> offsets = feed->drawnOffsets()) {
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
				// His shadows are worked in the frame at his build's eye, where his bodies are.
				state.brightAtBuild = drawn->frame == *bodies->eye
										  ? state.bright
										  : geometry::globe::carried(drawn->frame.globe(), bodies->eye->globe(), state.bright);
				const glm::dvec2 standing = toDouble(drawn->frame.millimeters(location.point));
				double			 brightReachMm = 0.0;
				for (const geometry::Vec2i64& point : state.bright) {
					brightReachMm = std::max(brightReachMm, glm::length(toDouble(point) - standing));
				}
				state.shadows.update(
					*bodies, sight->buildRevision, bodies->eye->millimeters(location.point), walkedMm, movedUnseen, static_cast<double>(frameSeconds), state.brightAtBuild, brightReachMm, pixelsPerMm, tunables, frameNumber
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
					state.softFrames[ring] = state.shadows.frame();
					uploadPieces(state.shadows.rings()[ring].pieces, state.softMeshes[ring]);
				}
			}
			// His feather and his bands, in his bright shape's frame, go up together: both change on the frames he
			// walks, and a band he stands still beside changes on none.
			if (colonist.featherChanged || bands) {
				pieceScratch.assign(state.featherPieces.begin(), state.featherPieces.end());
				if (colonist.hasBodies) {
					const world::Frame&	  from = state.shadows.frame();
					const world::ViewTurn turn(from.turnTo(cover.frame));
					const glm::dvec2	  offset = cover.frame.metersExact(from.origin()) * kMillimeters;
					for (ValueTriangle piece : state.shadows.bandPieces()) {
						for (glm::dvec2& point : piece.points) {
							point = turn.toView(point) + offset;
						}
						pieceScratch.push_back(piece);
					}
				}
				uploadPieces(pieceScratch, state.followMeshes);
				++frameCounts.featherRebuilds;
			}
			frameCounts.bandRebuilds += bands ? 1 : 0;
			frameCounts.piecesBuilt += bands ? state.shadows.bandPieces().size() : 0;
			cover.followMeshes = &state.followMeshes;
			cover.softMeshes   = &state.softMeshes;
			cover.softFrames   = &state.softFrames;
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
		// view where he was builds nothing.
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
		updateWalls(world, visibility, camera.ground(), featherMm, wallLook);
	}

	// The walls the colonists in view see, each reading the least any of them gives it. A colonist's own are worked out
	// again when he moves or what he sees does, and the pieces built again only when that changes a reading, the walls are
	// drawn otherwise, or a door in them shows open or shut that did not.
	void VisibilityCoverRenderer::updateWalls(
		ecs::World& world, const ecs::PlayerVisibilitySystem& visibility, const world::GroundTurn& ground, double featherMm, WallLook wallLook
	) {
		wallScratch.clear();
		for (const InView& colonist : inView) {
			wallScratch.insert(wallScratch.end(), colonist.state->walls.begin(), colonist.state->walls.end());
		}
		std::ranges::sort(wallScratch);
		wallScratch.erase(std::unique(wallScratch.begin(), wallScratch.end()), wallScratch.end());
		const construction::ConstructionWorld* construction = visibility.construction();
		if (wallScratch.empty() || construction == nullptr) {
			retire(seenWalls.meshes);
			seenWalls = SeenWalls{};
			return;
		}
		const assets::ViewConfig& viewConfig = assets::GameViewConfig::Get().config();
		const double heightMm = static_cast<double>(assets::ConstructionRegistry::Get().constraints().wallHeightMeters) * kMillimeters;
		const double liftMm = static_cast<double>(wallLiftFor(wallLook, viewConfig)) * heightMm;
		const bool	 otherShapes = seenWalls.version != construction->version() || seenWalls.look != wallLook;
		const bool	 otherWalls = otherShapes || wallScratch != seenWalls.walls;
		if (otherWalls) {
			if (otherShapes) {
				seenWalls.structures.clear();
			}
			seenWalls.walls = wallScratch;
			seenWalls.version = construction->version();
			seenWalls.look = wallLook;
			std::vector<std::size_t> holding;
			for (const construction::StructureGroup& structure : construction->structures()) {
				if (std::ranges::none_of(seenWalls.walls, [&structure](construction::SegmentId wall) { return structure.holdsWall(wall); })) {
					continue;
				}
				const auto known = std::ranges::find(seenWalls.structures, structure.id, &StandingStructure::id);
				holding.push_back(static_cast<std::size_t>(known - seenWalls.structures.begin()));
				if (known != seenWalls.structures.end()) {
					continue;
				}
				StandingStructure& standing = seenWalls.structures.emplace_back(StandingStructure{.id = structure.id, .frame = structure.frame, .runs = {}});
				for (const construction::WallGraphShape& shape :
					 construction::wallGraphShapes(*construction, structure, static_cast<double>(viewConfig.walls.taperFraction))) {
					standing.runs.push_back(standingRun(shape, openingsSeenThrough(*construction, shape, wallLook, heightMm)));
					++frameCounts.wallRuns;
				}
			}
			seenWalls.runs.clear();
			for (const std::size_t index : holding) {
				const StandingStructure& structure = seenWalls.structures[index];
				for (const StandingRun& run : structure.runs) {
					if (!run.holdsAny(seenWalls.walls)) {
						continue;
					}
					if (seenWalls.runs.empty()) {
						seenWalls.place = structure.frame.point(run.pieces.front().ring.front());
						seenWalls.frame = world::Frame::at(seenWalls.place);
					}
					seenWalls.runs.push_back(
						{.run = &run,
						 .walls = seenWalls.walls,
						 .turn = world::ViewTurn(structure.frame.turnTo(seenWalls.frame)),
						 .offsetMm = seenWalls.frame.metersExact(structure.frame.origin()) * kMillimeters}
					);
				}
			}
		}
		// The sight is up to a few frames older than the walls, which may all be gone.
		if (seenWalls.runs.empty()) {
			retire(seenWalls.meshes);
			seenWalls.standing = {};
			return;
		}
		// The first wall's own building's, so that it lies on that building as drawn.
		const glm::dvec2 lift = footingWith(ground, seenWalls.place, seenWalls.frame).axes.toGround(glm::dvec2{0.0, -liftMm});
		// Turned less than a millimetre at the top, it is the same lift.
		const bool otherLift = glm::distance(seenWalls.lift, lift) > 1.0;
		const bool otherColonists = !std::ranges::equal(seenWalls.colonists, inView, {}, {}, &InView::entity);
		const bool otherLight =
			otherColonists || std::ranges::any_of(inView, [](const InView& colonist) { return colonist.featherChanged || colonist.moved; });
		bool isRemade = false;
		if (otherWalls || otherLift || otherLight) {
			std::vector<std::vector<glm::dvec2>> lit;
			for (std::size_t index = 0; index < inView.size(); ++index) {
				const world::Frame&	  his = frameColonists[index].frame;
				const world::ViewTurn turn(his.turnTo(seenWalls.frame));
				const glm::dvec2	  offset = seenWalls.frame.metersExact(his.origin()) * kMillimeters;
				const auto			  add = [&](const geometry::Ring& ring) {
					   std::ranges::transform(ring, std::back_inserter(lit.emplace_back()), [&](const geometry::Vec2i64& point) {
						   return turn.toView(toDouble(point)) + offset;
					   });
				};
				add(inView[index].state->bright);
				std::ranges::for_each(inView[index].state->bodies, add);
			}
			for (SeenRun& run : seenWalls.runs) {
				isRemade = run.cover(lift, lit) || isRemade;
			}
			if (isRemade) {
				seenWalls.standing = StandingWalls(seenWalls.runs);
				++seenWallsMade;
			}
		}

		bool otherDoors = false;
		if (isRemade || seenWalls.doorsRevision != visibility.doorsSeenRevision()) {
			seenWalls.doorsRevision = visibility.doorsSeenRevision();
			doorScratch.clear();
			std::ranges::copy_if(seenWalls.standing.doors(), std::back_inserter(doorScratch), [&world](construction::OpeningId door) {
				return ecs::PlayerVisibilitySystem::showsDoorOpen(world, door);
			});
			otherDoors = doorScratch != seenWalls.openDoors;
			std::swap(seenWalls.openDoors, doorScratch);
		}

		bool changedDarkness = isRemade || otherColonists;
		for (std::size_t index = 0; index < inView.size(); ++index) {
			const InView&  colonist = inView[index];
			ColonistState& state = *colonist.state;
			const bool	   bands = colonist.hasBodies && state.shadows.counts().bandsRebuilt;
			if (state.wallDarknessOf == seenWallsMade && !colonist.wallsChanged && !colonist.moved && !colonist.featherChanged && !bands) {
				continue;
			}
			changedDarkness = changedDarkness || colonist.wallsChanged || !state.walls.empty();
			state.wallDarkness.assign(seenWalls.standing.readings().size(), 1.0);
			state.wallDarknessOf = seenWallsMade;
			if (state.walls.empty()) {
				continue;
			}
			edgeScratch.clear();
			appendRimEdges(state.bright, state.rim, edgeScratch);
			// Walls in sight put him on the polygon path, where his bright shape is in the frame his shadows are.
			DrawnGround beside{.bright = state.bright, .rim = edgeScratch, .featherMm = featherMm, .bands = {}};
			if (colonist.hasBodies) {
				std::ranges::transform(state.shadows.edges(), std::back_inserter(beside.bands), &DrawnShadows::EdgeDrawn::band);
			}
			const world::Frame&	  his = frameColonists[index].frame;
			const world::ViewTurn turn(seenWalls.frame.turnTo(his));
			const glm::dvec2	  offset = his.metersExact(seenWalls.place) * kMillimeters;
			const glm::dvec2	  eye = seenWalls.frame.metersExact(colonist.standing) * kMillimeters;
			for (std::size_t wall = 0; wall < seenWalls.standing.size(); ++wall) {
				if (!seenWalls.standing.isAnyOf(wall, state.walls)) {
					continue;
				}
				const auto [first, last] = seenWalls.standing.readingsOf(wall);
				for (std::size_t index = first; index < last; ++index) {
					const WallReading& reading = seenWalls.standing.readings()[index];
					const double	   hidden = reading.hiddenFrom(eye);
					state.wallDarkness[index] = hidden >= 1.0 ? 1.0 : std::max(hidden, beside.darknessAt(turn.toView(reading.ground) + offset));
				}
				frameCounts.wallReadings += last - first;
			}
		}

		if (!changedDarkness && !otherLift && !otherDoors) {
			return;
		}
		seenWalls.colonists.clear();
		darknessScratch.assign(seenWalls.standing.readings().size(), 1.0);
		for (const InView& colonist : inView) {
			seenWalls.colonists.push_back(colonist.entity);
			for (std::size_t reading = 0; reading < darknessScratch.size(); ++reading) {
				darknessScratch[reading] = std::min(darknessScratch[reading], colonist.state->wallDarkness[reading]);
			}
		}
		if (!isRemade && !otherLift && !otherDoors && darknessScratch == seenWalls.darkness) {
			return;
		}
		seenWalls.lift = lift;
		std::swap(seenWalls.darkness, darknessScratch);
		pieceScratch.clear();
		seenWalls.standing.append(seenWalls.darkness, seenWalls.openDoors, lift, pieceScratch);
		uploadPieces(pieceScratch, seenWalls.meshes);
		frameCounts.wallPieces = pieceScratch.size();
		frameCounts.piecesBuilt += pieceScratch.size();
	}

	void VisibilityCoverRenderer::render(
		ecs::World&				  world,
		const world::WorldCamera& camera,
		int						  viewportWidth,
		int						  viewportHeight,
		float					  pixelsPerMeter,
		float					  frameSeconds,
		WallLook				  wallLook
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
		const world::GroundTurn& ground = camera.ground();
		const ecs::VisionSystem* vision = world.tryGetSystem<ecs::VisionSystem>();
		const std::int64_t featherMm = vision != nullptr ? vision->sightTunables().sightFeatherMm : vision::SightTunables{}.sightFeatherMm;

		const double pixelsPerMetre = static_cast<double>(pixelsPerMeter) * static_cast<double>(camera.zoom());
		const auto	 mapOf = [&](const world::Footing& footing) {
			  return ScreenMap{
				  .pixelsPerMm = pixelsPerMetre / kMillimeters,
				  .turn = footing.axes,
				  .originPixels = footing.pivotMeters * pixelsPerMetre + glm::dvec2{viewportWidth, viewportHeight} * 0.5,
			  };
		};

		const auto seenStart = std::chrono::steady_clock::now();
		changed.clear();
		visibility->takeChangedBoxes(changed);
		const vision::globe::SeenArea&	seen = visibility->seenArea();
		const geometry::globe::SpaceBox shown =
			viewBox(seen.globe(), ground, glm::dvec2(viewportWidth, viewportHeight) * (0.5 / pixelsPerMetre));
		feather.update(seen, changed, shown, camera.center().place(), featherMm);
		updateBlocks(seen);
		frameCounts.seenMicroseconds = microsecondsSince(seenStart);

		const auto buildStart = std::chrono::steady_clock::now();
		gather(world, *visibility, camera, viewportWidth, viewportHeight, pixelsPerMeter, frameSeconds, wallLook);
		frameCounts.buildMicroseconds = microsecondsSince(buildStart);

		const auto			   composeStart = std::chrono::steady_clock::now();
		const cedar::Rect view{
			-kCoverOverhangPixels,
			-kCoverOverhangPixels,
			static_cast<float>(viewportWidth) + 2.0F * kCoverOverhangPixels,
			static_cast<float>(viewportHeight) + 2.0F * kCoverOverhangPixels
		};
		// The camera for a mesh in the metres of a footing's frame.
		const auto cameraOf = [&](const world::Footing& footing) {
			const glm::vec2 position(footing.axes.toGround(-footing.pivotMeters));
			return Primitives::WorldCamera{
				.position = {position.x, position.y}, .zoom = camera.zoom(), .pixelsPerMeter = pixelsPerMeter, .turn = static_cast<float>(footing.turn)
			};
		};

		// Every point the masks name, reserved whole before any span into it is taken.
		std::size_t pointCount = 4;
		for (const ColonistCover& cover : frameColonists) {
			pointCount += cover.bright->size();
			for (const geometry::Ring& body : *cover.bodies) {
				pointCount += body.size();
			}
		}
		for (const SeenFeather::Cluster* cluster : feather.clustersInView()) {
			for (const std::vector<glm::dvec2>& grown : cluster->grown) {
				pointCount += grown.size();
			}
		}
		for (const geometry::globe::SeenShape* shape : feather.pendingInView()) {
			pointCount += shape->outline.size();
		}
		screenPoints.clear();
		screenPoints.reserve(pointCount);
		// The tint (7.5): the view at 1, then a group a colonist, darkened in, holding his bright shape and the solid
		// things he sees at 0, and over it his feather and drawn shadows, each clipped to his bright shape. What is drawn of the
		// walls they see comes last and takes the place of all of it: a wall stands over ground lit otherwise than it is.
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
			const world::WorldPoint			   standing = inView[static_cast<std::size_t>(&cover - frameColonists.data())].standing;
			const world::Footing			   footing = footingWith(ground, standing, cover.frame);
			const std::span<const cedar::Vec2> bright =
				addOnScreen(screenPoints, std::span<const geometry::Vec2i64>(*cover.bright), mapOf(footing));
			cover.brightOnScreen = bright;
			insideBrightShapes.push_back({{{.image = Primitives::MaskImage::polygon(bright)}}});
			Primitives::MaskElement group{.blend = Primitives::MixBlendMode::Darken};
			group.children.push_back({.points = bright, .paint = Primitives::MaskPaint::solid(0.0F)});
			for (const geometry::Ring& body : *cover.bodies) {
				group.children.push_back(
					{.points = addOnScreen(screenPoints, std::span<const geometry::Vec2i64>(body), mapOf(footing)),
					 .paint = Primitives::MaskPaint::solid(0.0F),
					 .blend = Primitives::MixBlendMode::Lighten}
				);
			}
			const std::size_t firstPiece = group.children.size();
			const Primitives::WorldCamera followCamera = cameraOf(footing);
			for (const cedar::InstancedMeshHandle& mesh : *cover.followMeshes) {
				group.children.push_back({.mesh = {mesh, followCamera}, .mask = insideBrightShapes.back(), .blend = Primitives::MixBlendMode::Lighten});
			}
			for (std::size_t ring = 0; ring < DrawnShadows::kSoftRings; ++ring) {
				if ((*cover.softMeshes)[ring].empty()) {
					continue;
				}
				const Primitives::WorldCamera softCamera = cameraOf(footingWith(ground, standing, (*cover.softFrames)[ring]));
				for (const cedar::InstancedMeshHandle& mesh : (*cover.softMeshes)[ring]) {
					group.children.push_back({.mesh = {mesh, softCamera}, .mask = insideBrightShapes.back(), .blend = Primitives::MixBlendMode::Lighten});
				}
			}
			frameCounts.tintElements += group.children.size();
			frameTint.groups += 1;
			frameTint.bodies += cover.bodies->size();
			frameTint.everyGroupDarkens = frameTint.everyGroupDarkens && group.blend == Primitives::MixBlendMode::Darken;
			for (std::size_t child = firstPiece; child < group.children.size(); ++child) {
				frameTint.everyPieceInsideItsBrightShape = frameTint.everyPieceInsideItsBrightShape &&
														   group.children[child].mask.data() == insideBrightShapes.back().data() &&
														   group.children[child].blend == Primitives::MixBlendMode::Lighten;
			}
			tint.push_back(std::move(group));
		}
		if (!seenWalls.meshes.empty()) {
			const Primitives::WorldCamera wallCamera = cameraOf(footingWith(ground, seenWalls.place, seenWalls.frame));
			for (const cedar::InstancedMeshHandle& mesh : seenWalls.meshes) {
				tint.push_back({.mesh = {mesh, wallCamera}});
			}
			frameCounts.tintElements += seenWalls.meshes.size();
			frameTint.walls = seenWalls.standing.size();
		}
		frameLayers.brightShapes = frameColonists.size();

		// The unseen fill (7.5): the record's cells and the pending pieces, combined by lighten, over the
		// view less the record and the pending shapes. The cells give way to the pending pieces inside the
		// pending shapes grown by the feather: each cell is masked to outside those its pieces can reach,
		// and a cell that reaches none draws whole.
		struct GrownOnScreen {
			std::span<const cedar::Vec2> points;
			const world::Frame*			 frame = nullptr; // its cluster's
			glm::dvec2						  low{0.0};
			glm::dvec2						  high{0.0};
		};
		std::vector<GrownOnScreen> grownShapes;
		for (const SeenFeather::Cluster* cluster : feather.clustersInView()) {
			const ScreenMap map = mapOf(ground.footing(cluster->frame));
			for (const std::vector<glm::dvec2>& grown : cluster->grown) {
				GrownOnScreen shape{
					.points = addOnScreen(screenPoints, std::span<const glm::dvec2>(grown), map),
					.frame = &cluster->frame,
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
		std::vector<std::vector<Primitives::MaskLayer>> outsidePendingFeather;
		outsidePendingFeather.reserve(feather.cellsInView().size());
		std::vector<Primitives::MaskElement> unseenFeather;
		for (const SeenFeather::Cell* cell : feather.cellsInView()) {
			std::vector<Primitives::MaskLayer>& mask = outsidePendingFeather.emplace_back();
			const world::Frame*					inFrame = nullptr;
			glm::dvec2							middle{0.0}; // of the cell, in the millimetres of inFrame
			for (const GrownOnScreen& grown : grownShapes) {
				if (grown.frame != inFrame) {
					inFrame = grown.frame;
					middle = inFrame->metersExact(cell->frame.origin()) * kMillimeters;
				}
				const glm::dvec2 low = middle - cell->reachMm;
				const glm::dvec2 high = middle + cell->reachMm;
				if (grown.low.x <= high.x && low.x <= grown.high.x && grown.low.y <= high.y && low.y <= grown.high.y) {
					if (mask.empty()) {
						mask.push_back({.image = Primitives::MaskImage::rect(view), .composite = Primitives::MaskComposite::Subtract});
					}
					mask.push_back({.image = Primitives::MaskImage::polygon(grown.points)});
				}
			}
			const Primitives::WorldCamera cellCamera = cameraOf(ground.footing(cell->frame));
			for (const cedar::InstancedMeshHandle& mesh : cell->meshes) {
				unseenFeather.push_back({.mesh = {mesh, cellCamera}, .mask = mask, .blend = Primitives::MixBlendMode::Lighten});
			}
		}
		for (const SeenFeather::Cluster* cluster : feather.clustersInView()) {
			const Primitives::WorldCamera clusterCamera = cameraOf(ground.footing(cluster->frame));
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
		for (const auto& [name, block] : blocks) {
			if (block.frameNumber != frameNumber || block.meshes.empty()) {
				continue;
			}
			const Primitives::WorldCamera blockCamera = cameraOf(ground.footing(block.frame));
			for (const cedar::InstancedMeshHandle& mesh : block.meshes) {
				unseenMask.push_back({.image = Primitives::MaskImage::mesh(mesh, blockCamera)});
			}
		}
		for (const geometry::globe::SeenShape* shape : feather.pendingInView()) {
			const ScreenMap map = mapOf(ground.footing(world::Frame::at(shape->frame.origin())));
			unseenMask.push_back(
				{.image = Primitives::MaskImage::polygon(addOnScreen(screenPoints, std::span<const geometry::Vec2i64>(shape->outline), map))}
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
