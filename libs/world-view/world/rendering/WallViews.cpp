#include "world/rendering/WallViews.h"

#include "world/rendering/TurnedShapes.h"

#include <assets/ConstructionRegistry.h>
#include <assets/DetailLevels.h>
#include <assets/TurnQuanta.h>
#include <cedar/primitives/Primitives.h>
#include <cedar/utils/Log.h>
#include <ecs/components/StructureBlueprint.h>
#include <ecs/systems/DoorSystem.h>
#include <ecs/systems/PlayerVisibilitySystem.h>
#include <utils/WorldHash.h>
#include <world/camera/GroundTurn.h>
#include <world/coordinates/WorldPoint.h>

#include <algorithm>
#include <cassert>
#include <cmath>
#include <cstring>
#include <limits>
#include <string>

namespace worldview {

	namespace {

		cedar::Color colorOf(const assets::StyleColor& color) {
			return {color.r, color.g, color.b, color.a};
		}

		/// A wall material's colour, its wall palette's front entry, or `fallback` without one.
		cedar::Color materialColor(const std::string& name, const assets::StyleColor& fallback) {
			const assets::MaterialDef* material = assets::ConstructionRegistry::Get().getMaterial(name);
			if (material != nullptr && !material->wallPattern.palette.empty()) {
				const auto& color = material->wallPattern.palette.front();
				return {static_cast<float>(color.r) / 255.0F, static_cast<float>(color.g) / 255.0F, static_cast<float>(color.b) / 255.0F, 1.0F};
			}
			return colorOf(fallback);
		}

		std::uint64_t hashFloat(std::uint64_t hash, float value) {
			std::uint32_t bits = 0;
			std::memcpy(&bits, &value, sizeof(bits));
			return foundation::hashCombine(hash, bits);
		}

		/// Past what a graph's strips draw, what the stream still takes of them: an anchor is the graph's origin in its
		/// chunk plus the cut's, rounded.
		constexpr float kAnchorSlackMeters = 0.05F;

		/// What a strip cut follows beside the footprint: the config keys the cutter reads.
		std::uint64_t stripCutKey(std::uint64_t footprintHash, const assets::ViewConfig& config) {
			std::uint64_t key = foundation::hashCombine(foundation::kFnvOffset, footprintHash);
			for (const float value : {config.depthStripWidthMeters, config.depthStripRiseMeters, config.depthStripMergeMeters, config.outlineHalfWidthMeters()}) {
				key = hashFloat(key, value);
			}
			return key;
		}

		/// A level's view, on a builder thread: the graph's snapshot at the level's own density.
		std::optional<WallView> buildLevel(const WallViewKey& key) {
			WallBuild build = *key.snapshot;
			build.pixelsPerMeter = key.pixelsPerMeter;
			return buildWallView(build);
		}

	} // namespace

	std::size_t WallViewKey::Hash::operator()(const WallViewKey& key) const noexcept {
		return static_cast<std::size_t>(foundation::hashCombine(foundation::hashCombine(key.graph, key.viewKey), key.level));
	}

	WallViews::WallViews()
		: builder(buildLevel) {}

	WallViews::WallViews(std::uint32_t chunkVertexBudget, std::uint32_t chunkVertexLimit)
		: chunkVertexBudget(chunkVertexBudget),
		  chunkVertexLimit(chunkVertexLimit),
		  builder(buildLevel) {
		assert(chunkVertexLimit <= kWallChunkVertexLimit);
	}

	WallViews::Graph* WallViews::graphOf(std::uint64_t serial) {
		const auto found = graphBySerial.find(serial);
		return found != graphBySerial.end() ? &graphs[found->second] : nullptr;
	}

	void WallViews::sync(const WallViewsSync& input) {
		const float heightMeters = assets::ConstructionRegistry::Get().constraints().wallHeightMeters;
		const float nextLift = wallLiftFor(input.look, input.config);
		// The look sets the lift and where an opening's notch stops (section 5.5), so a view follows both.
		const bool sameLook = input.look == look;
		look = input.look;
		// A step's reference view comes back from the builder here, so it is the graph's view before the committed pass
		// asks which graphs have none.
		collectFinished();
		// Section 9: at rest only the work on the walls is read, and a graph is keyed and built again where a wall
		// came to another step.
		if (input.world.version() == shapesVersion && input.viewRevision == shapesViewRevision && input.renderingRevision == keysRenderingRevision &&
			nextLift == lift && sameLook && heightMeters == keysHeightMeters) {
			bool moved = false;
			for (Graph& graph : graphs) {
				if (readSteps(graph, input)) {
					keyViews(graph, input);
					moved = true;
				}
			}
			if (moved) {
				listUndrawable();
			}
			layTurned(input);
			wantReferences();
			readDoors(input.entities);
			return;
		}
		lift = nextLift;
		keysRenderingRevision = input.renderingRevision;
		keysHeightMeters = heightMeters;
		fullHeightSteps = construction::wallFullHeightSteps(heightMeters, input.config.walls.heightStepMeters);
		// The level list may have moved, and with it which level is the reference: the next draw walks them all.
		nextReleaseFrame = 0;

		if (input.world.version() != shapesVersion || input.viewRevision != shapesViewRevision) {
			levels = input.config.walls.detailLevels;
			assert(!levels.empty() && levels.size() <= assets::kMaxDetailLevels);
			referenceLevel = assets::referenceDetailLevel(levels);
			// Each structure's shapes in its own frame; a shape's origin point places it.
			std::vector<construction::WallGraphShape> shapes;
			for (const construction::StructureGroup& structure : input.world.structures()) {
				for (construction::WallGraphShape& shape : construction::wallGraphShapes(input.world, structure, input.config.walls.taperFraction)) {
					shapes.push_back(std::move(shape));
				}
			}
			std::unordered_multimap<std::uint64_t, std::size_t> previous;
			for (std::size_t index = 0; index < graphs.size(); ++index) {
				previous.emplace(graphs[index].onGround.shapeHash, index);
			}
			std::vector<Graph> next;
			next.reserve(shapes.size());
			for (construction::WallGraphShape& shape : shapes) {
				const auto found = previous.find(shape.shapeHash);
				if (found != previous.end()) {
					next.push_back(std::move(graphs[found->second]));
					previous.erase(found);
				} else {
					next.emplace_back();
					next.back().serial = nextSerial++;
				}
				Graph& graph = next.back();
				graph.onGround = std::move(shape);
				const construction::WallSegment* const first = input.world.getSegment(graph.onGround.segments.front());
				const construction::Vertex* const	   end = first != nullptr ? input.world.getVertex(first->v0) : nullptr;
				graph.place = end != nullptr ? end->point : graph.onGround.originPoint;
				// A change of a wall's entity moves the world's version, so the entities are read here and kept.
				graph.entities.clear();
				for (const construction::SegmentId id : graph.onGround.segments) {
					const construction::WallSegment* segment = input.world.getSegment(id);
					graph.entities.push_back(segment != nullptr ? segment->entity : ecs::kInvalidEntity);
				}
			}
			graphs = std::move(next); // a graph gone releases its meshes here
			graphBySerial.clear();
			stretches.clear(); // they name uprights by graph, and the graphs moved
			for (std::size_t index = 0; index < graphs.size(); ++index) {
				Graph& graph = graphs[index];
				graphBySerial.emplace(graph.serial, index);
				// A graph that stood keeps the turn it was laid for, so a change of one building lays no other again.
				const double turn = graph.laid != nullptr ? graph.laid->turn : firstLaidTurn(input.frame, graph.place);
				layOut(graph, input.config, turn);
			}
			shapesVersion = input.world.version();
			shapesViewRevision = input.viewRevision;
			layNext = 0;
		}

		// Every graph is keyed again here, whether its steps moved or not: the lift, the look, or the config did.
		for (Graph& graph : graphs) {
			readSteps(graph, input);
			keyViews(graph, input);
		}
		listUndrawable();
		layTurned(input);
		wantReferences();
		readDoors(input.entities);
	}

	void WallViews::readDoors(ecs::World* entities) {
		DoorsRead now{.shapesVersion = shapesVersion};
		if (entities != nullptr) {
			now.seen = ecs::PlayerVisibilitySystem::gate(*entities);
			now.doors = entities->tryGetSystem<ecs::DoorSystem>();
			if (now.seen != nullptr) {
				now.revision = now.seen->doorsSeenRevision();
			} else if (now.doors != nullptr) {
				now.revision = now.doors->stateVersion();
			}
		}
		if (now == doorsRead) {
			return;
		}
		doorsRead = now;
		openDoors.clear();
		if (entities == nullptr) {
			return;
		}
		for (const Graph& graph : graphs) {
			for (const construction::WallNotchSpec& notch : graph.onGround.notches) {
				if (notch.door && notch.built && ecs::PlayerVisibilitySystem::showsDoorOpen(*entities, notch.opening)) {
					openDoors.insert(notch.opening);
				}
			}
		}
	}

	glm::vec2 WallViews::originIn(const assets::RenderFrame& frame, const world::Footing& footing, const Graph& graph, const WallLaid& laid) {
		return frame.meters(footing, graph.onGround.originPoint) - laid.origin;
	}

	bool WallViews::within(const Graph& graph, const WallLaid& laid, glm::vec2 origin, double apart, const assets::VisibleBounds& view) {
		glm::vec2 low = laid.low;
		glm::vec2 high = laid.high;
		if (apart != 0.0) {
			low = laid.origin - laid.reach;
			high = laid.origin + laid.reach;
		}
		low += origin - glm::vec2(graph.strokeReach, graph.strokeReach + graph.liftReach);
		high += origin + graph.strokeReach;
		return high.x >= view.minX && low.x <= view.maxX && high.y >= view.minY && low.y <= view.maxY;
	}

	void WallViews::layTurned(const WallViewsSync& input) {
		if (input.frame == nullptr) {
			return;
		}
		const world::GroundTurn&	ground = input.frame->ground();
		const assets::VisibleBounds near = input.frame->visible(kLayAheadMeters);
		LayingTime					time;
		// From where the last frame stopped, so every graph has its go however fast the view turns.
		for (std::size_t passed = 0; passed < graphs.size(); ++passed) {
			const std::size_t index = (layNext + passed) % graphs.size();
			Graph&			  graph = graphs[index];
			const world::Footing footing = ground.footing(graph.place);
			if (!ground.redrawDue(footing.turn, graph.laid->turn) ||
				!within(graph, *graph.laid, originIn(*input.frame, footing, graph, *graph.laid), world::turnPast(graph.laid->turn, footing.turn), near)) {
				continue;
			}
			if (!time.left()) {
				layNext = index;
				return;
			}
			layOut(graph, input.config, ground.laidFor(footing.turn));
			keyViews(graph, input);
			++timesLaidAgain;
		}
	}

	void WallViews::layOut(Graph& graph, const assets::ViewConfig& config, double turn) {
		graph.streamed = {}; // it was a stretch of the strips as they were
		const std::uint32_t turnQuanta = assets::turnQuantaFromRadians(static_cast<float>(turn));
		graph.shape = turnedShape(graph.onGround, turnQuanta);
		// Section 8.1: the strips follow the footprint, as turned, and the strip keys, nothing else.
		const std::uint64_t cutKey = stripCutKey(graph.shape.footprintHash, config);
		if (graph.laid != nullptr && graph.laid->cutKey == cutKey && graph.laid->turn == turn) {
			return;
		}
		auto laid = std::make_shared<WallLaid>();
		laid->turn = turn;
		laid->cutKey = cutKey;
		laid->cut = std::make_shared<const assets::StripCut>(wallStripCut(graph.shape, config));
		// Measured from the middle of the origin's chunk.
		laid->origin = world::ViewTurn(assets::turnRadiansFromQuanta(turnQuanta)).toView(glm::vec2(graph.shape.originPoint.metersFromMiddle()));
		laid->uprights.assign(laid->cut->strips.size(), {});
		for (std::size_t strip = 0; strip < laid->uprights.size(); ++strip) {
			assets::Upright& upright = laid->uprights[strip];
			upright.anchorY = laid->origin.y + laid->cut->strips[strip].anchorLocalY;
			upright.position = laid->origin;
			upright.strip = static_cast<std::uint32_t>(strip);
		}
		// Anchors ascend in the cut; adding the origin can round two apart ones together, never past each other.
		assert(std::is_sorted(laid->uprights.begin(), laid->uprights.end(), [](const assets::Upright& left, const assets::Upright& right) {
			return left.anchorY < right.anchorY;
		}));
		laid->low = glm::vec2(std::numeric_limits<float>::max());
		laid->high = glm::vec2(std::numeric_limits<float>::lowest());
		for (const geometry::OutlineEdge& edge : graph.shape.footprint) {
			const glm::vec2 fromOrigin{
				static_cast<float>(static_cast<double>(edge.from.x - graph.shape.origin.x) * 0.001),
				static_cast<float>(static_cast<double>(edge.from.y - graph.shape.origin.y) * 0.001)
			};
			laid->low = glm::min(laid->low, laid->origin + fromOrigin);
			laid->high = glm::max(laid->high, laid->origin + fromOrigin);
			laid->reach = std::max(laid->reach, glm::length(fromOrigin));
		}
		graph.laid = std::move(laid);
	}

	void WallViews::wantReferences() {
		// Asked for in every sync until it lands, in view or not: a request the builder is not asked for again is dropped.
		for (Graph& graph : graphs) {
			if (graph.referenceKey != graph.viewKeys[referenceLevel]) {
				want(graph, referenceLevel);
			} else {
				graph.asked[referenceLevel].reset(); // the view that stands is the walls' own: what was asked for is let go
			}
		}
	}

	void WallViews::want(Graph& graph, std::uint8_t level) {
		// A request stays the one wanted until it lands, whatever steps the walls take meanwhile, and the level's key
		// as it stands is asked for after it. Asked for anew at every step, a request would go to the back of the
		// builder's queue each time, and with more graphs under work than the builder builds at once the ones late in
		// the list would never be built. A request of another form would never be drawn, and one not wanted in the
		// frame before was dropped by the builder unless it had started: either is let go for the key that stands.
		std::optional<WallViewKey>& asked = graph.asked[level];
		if (asked.has_value() && (asked->formKey != graph.formKeys[level] || graph.askedFrame[level] + 1 < frame)) {
			asked.reset();
		}
		if (!asked.has_value()) {
			asked = WallViewKey{
				.graph = graph.serial,
				.viewKey = graph.viewKeys[level],
				.formKey = graph.formKeys[level],
				.level = level,
				.pixelsPerMeter = levels[level],
				.snapshot = graph.snapshot,
				.laid = graph.laid,
			};
		}
		graph.askedFrame[level] = frame;
		builder.want(*asked);
	}

	bool WallViews::readSteps(Graph& graph, const WallViewsSync& input) const {
		bool moved = graph.steps.size() != graph.shape.segments.size();
		graph.steps.resize(graph.shape.segments.size(), 0);
		graph.takenDown.resize(graph.shape.segments.size(), 0);
		for (std::size_t segment = 0; segment < graph.steps.size(); ++segment) {
			// Section 5.6: a blueprint stands as far as the work done on it, a built wall whole until its teardown
			// has begun, and then as far as the work still in it.
			const bool						built = graph.shape.built[segment] != 0U;
			const ecs::EntityID				entity = graph.entities[segment];
			const ecs::StructureBlueprint* work = input.entities != nullptr && entity != ecs::kInvalidEntity
													   ? input.entities->getComponent<ecs::StructureBlueprint>(entity)
													   : nullptr;
			std::uint16_t					steps = built ? fullHeightSteps : 0;
			if (work != nullptr && (!built || (work->demolishing && work->teardownBegun))) {
				steps = construction::wallHeightSteps(work->progress(), fullHeightSteps);
			}
			// Section 7.8: a blueprint ordered taken down again runs down as a built wall does, with no wireframe.
			const std::uint8_t takenDown = !built && work != nullptr && work->demolishing ? 1 : 0;
			moved = moved || steps != graph.steps[segment] || takenDown != graph.takenDown[segment];
			graph.steps[segment] = steps;
			graph.takenDown[segment] = takenDown;
		}
		return moved;
	}

	void WallViews::keyViews(Graph& graph, const WallViewsSync& input) {
		++keyComputations;
		std::uint64_t base = foundation::hashCombine(foundation::kFnvOffset, graph.onGround.shapeHash);
		base = foundation::hashCombine(base, stripCutKey(graph.onGround.footprintHash, input.config));
		base = hashFloat(base, lift);
		base = foundation::hashCombine(base, static_cast<std::uint64_t>(look));
		base = hashFloat(base, keysHeightMeters);
		std::uint64_t steps = foundation::hashBytes(
			graph.takenDown.data(),
			graph.takenDown.size(),
			foundation::hashBytes(graph.steps.data(), graph.steps.size() * sizeof(std::uint16_t), foundation::hashCombine(foundation::kFnvOffset, fullHeightSteps))
		);
		steps = foundation::hashCombine(steps, assets::turnQuantaFromRadians(static_cast<float>(graph.laid->turn)));
		bool moved = false;
		bool sameForm = true; // the reference level's
		for (std::size_t level = 0; level < assets::kMaxDetailLevels; ++level) {
			const bool			listed = level < levels.size();
			const std::uint64_t form = listed ? hashFloat(base, levels[level]) : 0;
			const std::uint64_t key = listed ? foundation::hashCombine(
												   foundation::hashCombine(foundation::hashCombine(form, steps), input.viewRevision), input.renderingRevision
											   )
											 : 0;
			if (form != graph.formKeys[level]) {
				sameForm = sameForm && level != referenceLevel;
				// Its meshes are another wall's shape. The reference level's stay until the view built below takes
				// their place at the next draw; another level's go, and the reference level draws.
				LevelView& levelView = graph.levelViews[level];
				std::vector<cedar::InstancedMeshHandle> kept;
				if (level == referenceLevel) {
					kept = std::move(levelView.handles);
				}
				levelView = LevelView{};
				levelView.handles = std::move(kept);
				levelView.laid = graph.laid;
			}
			moved = moved || key != graph.viewKeys[level];
			graph.formKeys[level] = form;
			graph.viewKeys[level] = key;
		}
		if (!moved) {
			return;
		}
		graph.regions = construction::wallRegions(graph.shape, graph.steps, graph.takenDown);
		// Section 9: a height step or a turn alone, on a graph with a view that stands. Building it here would cost the
		// frame the whole graph's view, so the builder builds it, and the view that stands draws until it lands.
		const bool standsMeanwhile = sameForm && graph.snapshot != nullptr && graph.viewRevision == input.viewRevision &&
							   graph.renderingRevision == input.renderingRevision && graph.view.error.empty() && !graph.view.chunks.empty();
		if (standsMeanwhile) {
			WallBuild build = *graph.snapshot;
			build.shape = graph.shape;
			build.strips = graph.laid->cut;
			build.regions = graph.regions;
			graph.snapshot = std::make_shared<const WallBuild>(std::move(build));
			return;
		}
		buildView(graph, input);
	}

	void WallViews::takeReference(Graph& graph, WallView view, std::uint64_t key, std::shared_ptr<WallLaid> laid) {
		graph.view = std::move(view);
		graph.viewLaid = std::move(laid);
		graph.referenceKey = key;
		++builds;
		if (!graph.view.error.empty()) {
			LOG_WARNING(Engine, "%s", graph.view.error.c_str());
		}
		if (!graph.view.warning.empty()) {
			LOG_WARNING(Engine, "%s", graph.view.warning.c_str());
		}
		if (graph.view.chunks.empty()) {
			// Nothing replaces the old views' meshes, so they go now, at every level.
			for (LevelView& levelView : graph.levelViews) {
				levelView = LevelView{};
			}
		}
	}

	void WallViews::listUndrawable() {
		std::vector<construction::SegmentId> segments;
		for (const Graph& graph : graphs) {
			if (!graph.view.error.empty()) {
				segments.insert(segments.end(), graph.shape.segments.begin(), graph.shape.segments.end());
			}
		}
		std::sort(segments.begin(), segments.end());
		undrawable = std::move(segments);
	}

	void WallViews::buildView(Graph& graph, const WallViewsSync& input) {
		const assets::ConstructionRegistry& registry = assets::ConstructionRegistry::Get();
		const assets::RenderingConfig&		rendering = registry.rendering();

		WallBuild build;
		build.shape = graph.shape;
		build.regions = graph.regions;
		build.config = input.config;
		build.look = look;
		build.wallLift = lift;
		build.pixelsPerMeter = levels[referenceLevel];
		build.wallHeightMeters = registry.constraints().wallHeightMeters;
		build.fullHeightSteps = fullHeightSteps;
		build.chunkVertexBudget = chunkVertexBudget;
		build.chunkVertexLimit = chunkVertexLimit;
		build.openingStyle = rendering.opening;
		build.strips = graph.laid->cut;
		build.blueprintLineColor = {
			rendering.blueprint.lineColor.r, rendering.blueprint.lineColor.g, rendering.blueprint.lineColor.b, rendering.blueprint.lineAlpha
		};
		build.blueprintLineWidthPixels = rendering.blueprint.lineWidth;
		for (const construction::SegmentId id : graph.shape.segments) {
			const construction::WallSegment* segment = input.world.getSegment(id);
			build.segmentColors.push_back(materialColor(segment != nullptr ? segment->material : std::string(), rendering.wall.fallbackColor));
		}
		for (const construction::WallNotchSpec& notch : graph.shape.notches) {
			WallOpeningLook				  look;
			const construction::Opening*  opening = input.world.getOpening(notch.opening);
			const assets::OpeningTypeDef* type = opening != nullptr ? registry.getOpeningType(opening->type) : nullptr;
			look.window = !notch.door;
			look.color = materialColor(type != nullptr ? type->material : std::string(), rendering.opening.doorFallbackColor);
			build.openings.push_back(look);
		}

		takeReference(graph, buildWallView(build), graph.viewKeys[referenceLevel], graph.laid);
		graph.viewRevision = input.viewRevision;
		graph.renderingRevision = input.renderingRevision;
		graph.liftReach = lift * build.wallHeightMeters;
		// Strokes are widest in metres at the coarsest level, and the box holds every level's view.
		graph.strokeReach = wallStrokeReachMeters(input.config, levels.front());
		graph.snapshot = std::make_shared<const WallBuild>(std::move(build));
	}

	void WallViews::upload(LevelView& levelView, const WallView& view) {
		std::vector<cedar::InstancedMeshHandle> handles;
		std::vector<cedar::InstancedMeshHandle> openHandles;
		for (const WallViewChunk& chunk : view.chunks) {
			handles.push_back(cedar::Primitives::uploadInstancedMesh(chunk.mesh, 1));
			openHandles.push_back(chunk.whenOpen.indices.empty() ? cedar::InstancedMeshHandle{} : cedar::Primitives::uploadInstancedMesh(chunk.whenOpen, 1));
		}
		levelView.handles = std::move(handles); // the old view's meshes are released as the new one takes their place
		levelView.openHandles = std::move(openHandles);
		levelView.strips = view.strips;
		levelView.doorPieces = view.doorPieces;
		measure(levelView);
	}

	void WallViews::release(LevelView& levelView) {
		levelView.handles.clear();
		levelView.openHandles.clear();
		levelView.strips.clear();
		levelView.doorPieces.clear();
		levelView.residentKey = 0;
	}

	void WallViews::measure(LevelView& levelView) {
		levelView.drawnNorth = 0.0F;
		levelView.drawnSouth = 0.0F;
		for (const WallViewStrip& strip : levelView.strips) {
			if (strip.range.indexCount == 0) {
				continue;
			}
			levelView.drawnNorth = std::max(levelView.drawnNorth, strip.range.anchorLocalY - strip.range.minY);
			levelView.drawnSouth = std::max(levelView.drawnSouth, strip.range.maxY - strip.range.anchorLocalY);
		}
	}

	void WallViews::collectFinished() {
		bool landed = false; // a reference view
		for (LevelBuilder<WallViewKey, WallView>::Finished& done : builder.takeFinished()) {
			Graph* graph = graphOf(done.key.graph);
			if (graph == nullptr) {
				continue; // the graph went while this built
			}
			std::optional<WallViewKey>& asked = graph->asked[done.key.level];
			if (!asked.has_value() || asked->viewKey != done.key.viewKey) {
				continue; // let go while it built (want, wantReferences, wantLevel)
			}
			asked.reset();
			if (graph->formKeys[done.key.level] != done.key.formKey) {
				continue; // the graph took another shape, cut, lift, or density while this built
			}
			// Keyed anew while it built (a wall came to another step, a config moved): the view is still newer than
			// the one the level draws, and goes up. Dropped, steps that come faster than a build takes would hold
			// the level at an old height for as long as they came. One request of a graph's level is with the builder
			// at a time: `want` asks for the same one until it lands, and the builder's endFrame drops a queued
			// request not wanted again in the frame. So a view never follows a newer one, and the key that stands is
			// asked for at the next sync or draw.
			const bool latest = graph->viewKeys[done.key.level] == done.key.viewKey;
			if (done.key.level == referenceLevel) {
				// A step's reference view. One that threw, the builder logged: the view that stands stays, and the
				// key is not asked for again. A graph built here since (a config moved) holds a newer view than this.
				if (graph->referenceKey == graph->viewKeys[referenceLevel]) {
					continue;
				}
				if (done.result.has_value()) {
					takeReference(*graph, std::move(*done.result), done.key.viewKey, done.key.laid);
					landed = true;
				} else if (latest) {
					graph->referenceKey = done.key.viewKey;
				}
				continue;
			}
			LevelView& levelView = graph->levelViews[done.key.level];
			if (!done.result.has_value() || !done.result->error.empty() || done.result->chunks.empty()) {
				if (!latest) {
					continue;
				}
				// A build that threw, the builder logged. The nearest level draws while this key stands, and a view the
				// level kept from an older config goes: nothing will take its place.
				if (done.result.has_value() && !done.result->error.empty()) {
					LOG_WARNING(Engine, "At %g px a metre: %s", static_cast<double>(done.key.pixelsPerMeter), done.result->error.c_str());
				}
				levelView.failedKey = done.key.viewKey;
				release(levelView);
				continue;
			}
			++levelBuilds;
			levelView.built = std::move(done.result);
			levelView.builtLaid = done.key.laid;
			levelView.builtKey = done.key.viewKey;
			uploadQueue.push_back({.graph = done.key.graph, .level = done.key.level});
		}
		if (landed) {
			listUndrawable();
		}
	}

	void WallViews::uploadWaiting(UploadBudget& uploads) {
		while (!uploadQueue.empty()) {
			const Waiting next = uploadQueue.front();
			Graph*		  graph = graphOf(next.graph);
			LevelView*	  levelView = graph != nullptr ? &graph->levelViews[next.level] : nullptr;
			if (levelView == nullptr || !levelView->built.has_value()) {
				// The graph went or took another form, or a view built since went up at an earlier place in the queue.
				uploadQueue.pop_front();
				continue;
			}
			if (!uploads.take(levelView->built->vertexCount + levelView->built->openVertexCount)) {
				break;
			}
			uploadQueue.pop_front();
			upload(*levelView, *levelView->built);
			levelView->laid = std::move(levelView->builtLaid);
			levelView->residentKey = levelView->builtKey;
			levelView->lastDrawnFrame = frame;
			levelView->built.reset();
			nextReleaseFrame = std::min(nextReleaseFrame, frame + kEvictAfterFrames + 1);
		}
	}

	void WallViews::wantLevel(Graph& graph, std::uint8_t level) {
		const LevelView&	levelView = graph.levelViews[level];
		const std::uint64_t key = graph.viewKeys[level];
		if (levelView.residentKey == key || levelView.failedKey == key || (levelView.built.has_value() && levelView.builtKey == key)) {
			graph.asked[level].reset(); // the level holds the walls' own view: what was asked for is let go
			return;
		}
		want(graph, level);
	}

	void WallViews::releaseUndrawn() {
		// Nothing can be due before the frame the last walk, or an upload since, set.
		if (frame < nextReleaseFrame) {
			return;
		}
		nextReleaseFrame = std::numeric_limits<std::uint64_t>::max();
		for (Graph& graph : graphs) {
			for (std::size_t level = 0; level < levels.size(); ++level) {
				LevelView& levelView = graph.levelViews[level];
				if (level == referenceLevel || levelView.handles.empty()) {
					continue;
				}
				if (frame - levelView.lastDrawnFrame > kEvictAfterFrames) {
					release(levelView);
				} else {
					nextReleaseFrame = std::min(nextReleaseFrame, levelView.lastDrawnFrame + kEvictAfterFrames + 1);
				}
			}
		}
	}

	std::span<const assets::WallStretch> WallViews::beginFrame(const WallViewsFrame& input) {
		++frame;
		stripsDrawn = 0;
		chunksDrawn = 0;
		levelsAwaited = 0;
		stretches.clear();
		// What the builder finished goes up first, so a level ready by this frame draws in it.
		collectFinished();
		uploadWaiting(input.uploads);

		cameraLevel = assets::detailLevelFor(levels, input.frame.scale());
		const assets::VisibleBounds view = input.frame.visible(0.0F);
		const world::GroundTurn&	ground = input.frame.ground();
		for (std::size_t index = 0; index < graphs.size(); ++index) {
			Graph& graph = graphs[index];
			graph.streamed = {};
			if (graph.view.chunks.empty()) {
				continue;
			}
			const world::Footing footing = ground.footing(graph.place);
			const double		 turn = footing.turn;
			if (!within(graph, *graph.viewLaid, originIn(input.frame, footing, graph, *graph.viewLaid), world::turnPast(graph.viewLaid->turn, turn), view)) {
				continue;
			}
			// The reference level is on the GPU before anything of the graph draws, outside the budget, so a wall is in
			// every frame from the one it is built in.
			LevelView& reference = graph.levelViews[referenceLevel];
			if (reference.residentKey != graph.referenceKey) {
				upload(reference, graph.view);
				reference.laid = graph.viewLaid;
				reference.residentKey = graph.referenceKey;
			}
			if (cameraLevel != referenceLevel) {
				wantLevel(graph, cameraLevel);
				const LevelView& wanted = graph.levelViews[cameraLevel];
				const std::uint64_t key = graph.viewKeys[cameraLevel];
				levelsAwaited += wanted.residentKey != key && wanted.failedKey != key ? 1U : 0U;
			}
			// One level draws: the camera's, or until that is uploaded the nearest that is, the finer of two as near.
			std::uint8_t ready = 0;
			for (std::size_t level = 0; level < levels.size(); ++level) {
				const LevelView& levelView = graph.levelViews[level];
				const bool		 draws = !levelView.handles.empty() && (level == referenceLevel || levelView.laid == graph.viewLaid ||
																  std::abs(world::turnPast(levelView.laid->turn, turn)) <= kKeptTurnRadians);
				ready = static_cast<std::uint8_t>(ready | (draws ? 1U << level : 0U));
			}
			graph.drawnLevel = assets::nearestReadyLevel(ready, cameraLevel).value_or(referenceLevel);
			graph.levelViews[graph.drawnLevel].lastDrawnFrame = frame;
			// No strip of the level drawn draws further from its anchor than the level's view measured, and the uprights
			// ascend by anchor, so the stream takes only the stretch of them whose anchors are within that of the view's
			// rows (section 8.3).
			const LevelView& drawn = graph.levelViews[graph.drawnLevel];
			WallLaid&		 laid = *drawn.laid;
			if (!laid.uprights.empty() && laid.uprights.front().wallGraph != index) {
				for (assets::Upright& upright : laid.uprights) {
					upright.wallGraph = static_cast<std::uint32_t>(index);
				}
			}
			const double	 apart = world::turnPast(laid.turn, turn);
			const glm::vec2	 graphOrigin = originIn(input.frame, footing, graph, laid);
			const float		 swept = laid.reach * static_cast<float>(std::abs(apart));
			const float		 northmost = view.minY - graphOrigin.y - drawn.drawnSouth - swept - kAnchorSlackMeters;
			const float		 southmost = view.maxY - graphOrigin.y + drawn.drawnNorth + swept + kAnchorSlackMeters;
			graph.drawnTurn = static_cast<float>(apart);
			const auto	first = std::lower_bound(laid.uprights.begin(), laid.uprights.end(), northmost, [](const assets::Upright& upright, float y) {
				 return upright.anchorY < y;
			 });
			const auto	last = std::upper_bound(first, laid.uprights.end(), southmost, [](float y, const assets::Upright& upright) {
				 return y < upright.anchorY;
			 });
			if (first != last) {
				const glm::vec2 middle = (laid.low + laid.high) * 0.5F - laid.origin;
				stretches.push_back(
					{.uprights = std::span<const assets::Upright>(first, last),
					 .origin = graphOrigin,
					 .turnedDown = graph.drawnTurn == 0.0F ? 0.0F : world::ViewTurn(static_cast<double>(graph.drawnTurn)).toView(middle).y - middle.y}
				);
				graph.streamed = {.first = first->strip, .count = static_cast<std::uint32_t>(last - first)};
			}
		}
		return stretches;
	}

	WallStripStretch WallViews::streamedStrips(std::uint32_t graph) const {
		return graph < graphs.size() ? graphs[graph].streamed : WallStripStretch{};
	}

	const WallViewStrip* WallViews::strip(std::uint32_t graph, std::uint32_t strip) const {
		if (graph >= graphs.size()) {
			return nullptr;
		}
		const LevelView& drawn = graphs[graph].levelViews[graphs[graph].drawnLevel];
		if (strip >= drawn.strips.size() || drawn.strips[strip].range.indexCount == 0 || drawn.strips[strip].chunk >= drawn.handles.size() ||
			!drawn.handles[drawn.strips[strip].chunk].isValid()) {
			return nullptr;
		}
		return &drawn.strips[strip];
	}

	WallStripsDrawn WallViews::drawStrips(
		std::uint32_t graph, std::uint32_t first, std::uint32_t count, const cedar::Primitives::WorldCamera& camera, cedar::Vec2 position
	) {
		assert(count > 0 && strip(graph, first) != nullptr && strip(graph, first + count - 1) != nullptr);
		Graph&				 drawing = graphs[graph];
		const LevelView&	 drawn = drawing.levelViews[drawing.drawnLevel];
		const std::size_t	 chunk = drawn.strips[first].chunk;
		assert(chunk == drawn.strips[first + count - 1].chunk && "a ranged draw stays in one chunk");
		const cedar::InstanceData instance(position, drawing.drawnTurn, 1.0F, cedar::Color{1.0F, 1.0F, 1.0F, 1.0F});
		wallDrawRanges(std::span(drawn.strips).subspan(first, count), drawn.doorPieces, openDoors, drawRanges);
		WallStripsDrawn made;
		for (const WallDrawRange& range : drawRanges) {
			const cedar::InstancedMeshHandle& mesh = range.open ? drawn.openHandles[chunk] : drawn.handles[chunk];
			cedar::Primitives::drawInstanced(mesh, &instance, 1, camera, {.first = range.firstIndex, .count = range.indexCount});
			made.triangles += range.indexCount / 3;
			++made.draws;
		}
		stripsDrawn += count;
		if (drawing.chunkFrames.size() < drawn.handles.size()) {
			drawing.chunkFrames.resize(drawn.handles.size(), 0);
		}
		if (drawing.chunkFrames[chunk] != frame) {
			drawing.chunkFrames[chunk] = frame;
			++chunksDrawn;
		}
		return made;
	}

	void WallViews::endFrame() {
		builder.endFrame();
		releaseUndrawn();
	}

	WallViewsReport WallViews::report() const {
		WallViewsReport report;
		report.look = look;
		report.lift = lift;
		report.stripsDrawn = stripsDrawn;
		report.chunksDrawn = chunksDrawn;
		report.viewBuilds = builds;
		report.levelBuilds = levelBuilds;
		report.viewKeys = keyComputations;
		report.pending = levelsAwaited;
		report.stepsBehind = static_cast<std::size_t>(std::count_if(graphs.begin(), graphs.end(), [&](const Graph& graph) {
			return graph.referenceKey != graph.viewKeys[referenceLevel];
		}));
		report.fullHeightSteps = fullHeightSteps;
		report.level = cameraLevel < levels.size() ? levels[cameraLevel] : 0.0F;
		for (const float density : levels) {
			report.levels.push_back({.pixelsPerMeter = density, .viewsResident = 0});
		}
		for (const Graph& graph : graphs) {
			std::size_t resident = 0;
			for (std::size_t level = 0; level < levels.size(); ++level) {
				if (!graph.levelViews[level].handles.empty()) {
					++resident;
					++report.levels[level].viewsResident;
				}
			}
			const std::uint8_t level = graph.levelViews[graph.drawnLevel].handles.empty() ? referenceLevel : graph.drawnLevel;
			const std::size_t  drawnChunks = graph.levelViews[level].handles.size();
			report.graphs.push_back({
				.segments = graph.shape.segments.size(),
				.chunks = drawnChunks != 0 ? drawnChunks : graph.view.chunks.size(),
				.strips = graph.laid->uprights.size(),
				.regions = graph.regions.size(),
				.level = level < levels.size() ? levels[level] : 0.0F,
				.viewsResident = resident,
				.turn = graph.laid->turn,
				.heightSteps = graph.steps,
			});
		}
		return report;
	}

	std::vector<const WallView*> WallViews::views() const {
		std::vector<const WallView*> out;
		for (const Graph& graph : graphs) {
			out.push_back(&graph.view);
		}
		return out;
	}

	std::vector<std::pair<std::uint64_t, std::uint64_t>> WallViews::viewRevisions() const {
		std::vector<std::pair<std::uint64_t, std::uint64_t>> out;
		for (const Graph& graph : graphs) {
			out.emplace_back(graph.viewRevision, graph.renderingRevision);
		}
		return out;
	}

} // namespace worldview
