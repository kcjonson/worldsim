#include "world/rendering/FloorViews.h"

#include "world/rendering/TurnedShapes.h"
#include "world/rendering/WallView.h"

#include <assets/ConstructionRegistry.h>
#include <assets/DetailLevels.h>
#include <assets/TurnQuanta.h>
#include <cedar/primitives/Primitives.h>
#include <utils/WorldHash.h>

#include <glm/common.hpp>
#include <glm/geometric.hpp>

#include <algorithm>
#include <cassert>
#include <cmath>
#include <cstring>
#include <string>
#include <utility>

namespace worldview {

	namespace {

		std::uint64_t hashFloat(std::uint64_t hash, float value) {
			std::uint32_t bits = 0;
			std::memcpy(&bits, &value, sizeof(bits));
			return foundation::hashCombine(hash, bits);
		}

		/// A level's view, on a builder thread: the group's snapshot at the level's own density.
		std::optional<FloorView> buildLevel(const FloorViewKey& key) {
			FloorBuild build = *key.snapshot;
			build.pixelsPerMeter = key.pixelsPerMeter;
			return buildFloorView(build);
		}

		bool sameMembers(const construction::FloorGroup& first, const construction::FloorGroup& second) {
			return std::equal(
				first.members.begin(), first.members.end(), second.members.begin(), second.members.end(),
				[](const construction::FloorMember& one, const construction::FloorMember& other) { return one.id == other.id; }
			);
		}

		/// A corner of the group's first floor.
		world::WorldPoint placeOf(const construction::ConstructionWorld& world, const construction::FloorGroup& group) {
			const construction::Foundation* const first = world.get(group.members.front().id);
			return first != nullptr ? first->ring.front() : group.originPoint;
		}

		std::vector<cedar::InstancedMeshHandle> upload(const FloorView& view) {
			std::vector<cedar::InstancedMeshHandle> handles;
			handles.reserve(view.chunks.size());
			for (const cedar::TessellatedMesh& chunk : view.chunks) {
				handles.push_back(cedar::Primitives::uploadInstancedMesh(chunk, 1));
			}
			return handles;
		}

	} // namespace

	std::size_t FloorViewKey::Hash::operator()(const FloorViewKey& key) const noexcept {
		return static_cast<std::size_t>(foundation::hashCombine(foundation::hashCombine(key.group, key.viewKey), key.level));
	}

	FloorViews::FloorViews()
		: builder(buildLevel) {}

	FloorViews::FloorViews(std::uint32_t chunkVertexBudget, std::uint32_t chunkVertexLimit)
		: chunkVertexBudget(chunkVertexBudget),
		  chunkVertexLimit(chunkVertexLimit),
		  builder(buildLevel) {
		assert(chunkVertexLimit <= kFloorChunkVertexLimit);
	}

	FloorViews::FloorViews(LevelBuilder<FloorViewKey, FloorView>::BuildFn build)
		: builder(std::move(build)) {}

	FloorViews::Group* FloorViews::groupOf(std::uint64_t serial) {
		const auto found = groupBySerial.find(serial);
		return found != groupBySerial.end() ? &groups[found->second] : nullptr;
	}

	void FloorViews::sync(const FloorViewsSync& input) {
		const float heightMeters = assets::ConstructionRegistry::Get().constraints().foundationHeightMeters;
		// At rest nothing here runs but a look at how each floor has turned.
		if (grouped && input.world.version() == seenVersion && input.viewRevision == groupsViewRevision &&
			input.patternRevision == keysPatternRevision && heightMeters == keysHeightMeters) {
			layTurned(input.frame);
			return;
		}
		// The world's version moves for walls, openings, and blueprints too: the groups follow the built floors alone.
		std::uint64_t floorsHash = groupsFloorsHash;
		if (!grouped || input.world.version() != seenVersion) {
			floorsHash = construction::builtFloorsHash(input.world);
			seenVersion = input.world.version();
		}
		const bool regroup = !grouped || floorsHash != groupsFloorsHash || input.viewRevision != groupsViewRevision || heightMeters != keysHeightMeters;
		if (!regroup && input.patternRevision == keysPatternRevision) {
			layTurned(input.frame);
			return;
		}
		if (config == nullptr || input.viewRevision != groupsViewRevision) {
			config = std::make_shared<const assets::ViewConfig>(input.config);
		}
		liftMicrometers = floorLiftMicrometers(heightMeters, *config);
		keysPatternRevision = input.patternRevision;
		keysHeightMeters = heightMeters;
		// The level list may have moved, and with it which level is the reference: the next draw walks them all.
		nextReleaseFrame = 0;

		if (regroup) {
			const bool floorsChanged = grouped && floorsHash != groupsFloorsHash;
			levels = config->walls.detailLevels;
			assert(!levels.empty() && levels.size() <= assets::kMaxDetailLevels);
			referenceLevel = assets::referenceDetailLevel(levels);
			// Each structure's groups in its own frame; a group's origin point places it.
			std::vector<construction::FloorGroup> shapes;
			for (const construction::StructureGroup& structure : input.world.structures()) {
				for (construction::FloorGroup& group : construction::floorGroups(input.world, structure, floorFaceReachMm(liftMicrometers, *config))) {
					shapes.push_back(std::move(group));
				}
			}
			++groupings;
			std::unordered_multimap<std::uint64_t, std::size_t> previous;
			// With the built floors as they were, every group has the members it had: one whose shape is another now
			// has other neighbours under the new face reach, and is found by its least member.
			std::unordered_map<construction::FoundationId, std::size_t> previousByLeastMember;
			for (std::size_t index = 0; index < groups.size(); ++index) {
				previous.emplace(groups[index].onGround->shapeHash, index);
				if (!floorsChanged) {
					previousByLeastMember.emplace(groups[index].onGround->members.front().id, index);
				}
			}
			std::vector<Group> next;
			next.reserve(shapes.size());
			for (construction::FloorGroup& shape : shapes) {
				const auto found = previous.find(shape.shapeHash);
				if (found != previous.end()) {
					next.push_back(std::move(groups[found->second])); // with its shape, which is this one
					previous.erase(found);
					continue;
				}
				const auto was = previousByLeastMember.find(shape.members.front().id);
				if (was != previousByLeastMember.end() && groups[was->second].onGround != nullptr && sameMembers(*groups[was->second].onGround, shape)) {
					// Its views go with it: the keying below releases all but the reference level's, which draws
					// until the view the builder makes of the new shape takes its place.
					next.push_back(std::move(groups[was->second]));
					next.back().onGround = std::make_shared<const construction::FloorGroup>(std::move(shape));
					next.back().shape = nullptr;
					continue;
				}
				next.emplace_back();
				next.back().serial = nextSerial++;
				next.back().dueFrame = floorsChanged ? frame + 1 : 0;
				next.back().onGround = std::make_shared<const construction::FloorGroup>(std::move(shape));
				next.back().laidTurn = firstLaidTurn(input.frame, placeOf(input.world, *next.back().onGround));
			}
			groups = std::move(next); // a group gone releases its meshes here
			groupBySerial.clear();
			for (std::size_t index = 0; index < groups.size(); ++index) {
				groups[index].place = placeOf(input.world, *groups[index].onGround);
				groupBySerial.emplace(groups[index].serial, index);
			}
			layNext = 0;
			groupsFloorsHash = floorsHash;
			groupsViewRevision = input.viewRevision;
			grouped = true;
		}

		for (Group& group : groups) {
			if (group.shape == nullptr) {
				layOut(group, group.laidTurn);
			}
			keyViews(group);
		}
		layTurned(input.frame);
	}

	void FloorViews::layOut(Group& group, double turn) {
		const std::uint32_t turnQuanta = assets::turnQuantaFromRadians(static_cast<float>(turn));
		group.laidTurn = turn;
		group.shape = turnQuanta == 0 ? group.onGround : std::make_shared<const construction::FloorGroup>(turnedShape(*group.onGround, turnQuanta));
	}

	bool FloorViews::within(const Group& group, double turn, glm::vec2 origin, const assets::VisibleBounds& view) {
		if (turn != group.laidTurn) {
			return origin.x + group.reach >= view.minX && origin.x - group.reach <= view.maxX && origin.y + group.reach >= view.minY &&
				   origin.y - group.reach <= view.maxY;
		}
		return origin.x + group.maxX >= view.minX && origin.x + group.minX <= view.maxX && origin.y + group.maxY >= view.minY &&
			   origin.y + group.minY <= view.maxY;
	}

	void FloorViews::layTurned(const assets::RenderFrame* frame) {
		if (frame == nullptr) {
			return;
		}
		const world::GroundTurn&	ground = frame->ground();
		const assets::VisibleBounds near = frame->visible(kLayAheadMeters);
		LayingTime					time;
		// From where the last frame stopped, so every group has its go however fast the view turns.
		for (std::size_t passed = 0; passed < groups.size(); ++passed) {
			const std::size_t index = (layNext + passed) % groups.size();
			Group&			  group = groups[index];
			const world::Footing footing = ground.footing(group.place);
			if (!ground.redrawDue(footing.turn, group.laidTurn) || !within(group, footing.turn, frame->meters(footing, group.onGround->originPoint), near)) {
				continue;
			}
			if (!time.left()) {
				layNext = index;
				return;
			}
			layOut(group, ground.laidFor(footing.turn));
			keyViews(group);
			++timesLaidAgain;
		}
	}

	void FloorViews::keyViews(Group& group) {
		const std::uint64_t base = foundation::hashCombine(
			foundation::hashCombine(foundation::kFnvOffset, group.onGround->shapeHash), static_cast<std::uint64_t>(liftMicrometers)
		);
		const std::uint32_t laidQuanta = assets::turnQuantaFromRadians(static_cast<float>(group.laidTurn));
		bool				moved = false;
		for (std::size_t level = 0; level < assets::kMaxDetailLevels; ++level) {
			const bool			listed = level < levels.size();
			const std::uint64_t form = listed ? hashFloat(base, levels[level]) : 0;
			const std::uint64_t key =
				listed ? foundation::hashCombine(foundation::hashCombine(foundation::hashCombine(form, laidQuanta), groupsViewRevision), keysPatternRevision)
					   : 0;
			if (form != group.formKeys[level]) {
				// Its meshes are another shape's, lift's, or density's. The reference level's draw on until the view
				// the builder makes takes their place; another level's go, and the reference level draws.
				LevelView& levelView = group.levelViews[level];
				LevelView  kept;
				if (level == referenceLevel) {
					kept.handles = std::move(levelView.handles);
					kept.counts = levelView.counts;
					kept.laidTurn = levelView.laidTurn;
				}
				levelView = std::move(kept);
			}
			moved = moved || key != group.viewKeys[level];
			group.formKeys[level] = form;
			group.viewKeys[level] = key;
		}
		if (moved) {
			takeSnapshot(group);
		}
	}

	void FloorViews::takeSnapshot(Group& group) {
		const assets::ConstructionRegistry& registry = assets::ConstructionRegistry::Get();
		FloorBuild							build;
		build.group = group.shape;
		build.config = config;
		build.floorLiftMicrometers = liftMicrometers;
		build.pixelsPerMeter = levels[referenceLevel];
		build.chunkVertexBudget = chunkVertexBudget;
		build.chunkVertexLimit = chunkVertexLimit;
		for (const construction::FloorMember& member : group.shape->members) {
			// A foundation is committed in a material the registry holds, and every material's floor palette is one
			// colour (validatePatterns), at load and at each reload.
			const assets::MaterialDef* material = registry.getMaterial(member.material);
			assert(material != nullptr && !material->floorPattern.palette.empty());
			const assets::PatternColor& color = material->floorPattern.palette.front();
			build.patterns.push_back(material->floorPattern);
			build.colors.push_back(
				{static_cast<float>(color.r) / 255.0F, static_cast<float>(color.g) / 255.0F, static_cast<float>(color.b) / 255.0F, 1.0F}
			);
		}
		group.snapshot = std::make_shared<const FloorBuild>(std::move(build));

		// Strokes are widest in metres at the coarsest level, and the box holds every level's view.
		const float reach = wallStrokeReachMeters(*config, levels.front());
		const float deepest = static_cast<float>(static_cast<double>(floorFaceReachMm(liftMicrometers, *config)) * 0.001);
		float		minX = std::numeric_limits<float>::max();
		float		minY = std::numeric_limits<float>::max();
		float		maxX = std::numeric_limits<float>::lowest();
		float		maxY = std::numeric_limits<float>::lowest();
		// The box is measured from the group's origin, as its view is.
		const geometry::Vec2i64 origin = group.shape->origin;
		for (const geometry::RegionPolygon& piece : group.shape->floor) {
			for (const geometry::Vec2i64& point : piece.outer) {
				const auto x = static_cast<float>(static_cast<double>(point.x - origin.x) * 0.001);
				const auto y = static_cast<float>(static_cast<double>(point.y - origin.y) * 0.001);
				minX = std::min(minX, x);
				maxX = std::max(maxX, x);
				minY = std::min(minY, y);
				maxY = std::max(maxY, y);
			}
		}
		group.minX = minX - reach;
		group.maxX = maxX + reach;
		group.minY = minY - reach;
		group.maxY = maxY + reach + deepest;
		group.reach = glm::length(glm::max(glm::abs(glm::vec2(group.minX, group.minY)), glm::abs(glm::vec2(group.maxX, group.maxY))));
	}

	void FloorViews::collectFinished() {
		for (LevelBuilder<FloorViewKey, FloorView>::Finished& done : builder.takeFinished()) {
			Group* group = groupOf(done.key.group);
			if (group == nullptr || group->viewKeys[done.key.level] != done.key.viewKey) {
				continue; // the group went, or was keyed anew while this built; wanted again, it is asked for again
			}
			LevelView& levelView = group->levelViews[done.key.level];
			if (!done.result.has_value() || done.result->chunks.empty()) {
				// A build that threw, the builder logged, and it is not asked for again while this key stands. The
				// reference level keeps the view it draws, so the floor stays; another level's view from an older
				// config goes, and the nearest level draws in its place.
				levelView.failedKey = done.key.viewKey;
				if (done.key.level != referenceLevel) {
					levelView.handles.clear();
					levelView.residentKey = 0;
				}
				continue;
			}
			if (done.key.level == referenceLevel) {
				++builds;
			} else {
				++levelBuilds;
			}
			levelView.built = std::move(done.result);
			levelView.builtTurn = done.key.laidTurn;
			levelView.builtKey = done.key.viewKey;
			uploadQueue.push_back({.group = done.key.group, .level = done.key.level});
		}
	}

	void FloorViews::uploadBuilt(UploadBudget& uploads) {
		while (!uploadQueue.empty()) {
			const Waiting next = uploadQueue.front();
			Group*		  group = groupOf(next.group);
			LevelView*	  levelView = group != nullptr ? &group->levelViews[next.level] : nullptr;
			if (levelView == nullptr || !levelView->built.has_value() || levelView->builtKey != group->viewKeys[next.level]) {
				// The group went, or was keyed anew while the view waited; a view keyed since has its own place in the queue.
				if (levelView != nullptr && levelView->builtKey != group->viewKeys[next.level]) {
					levelView->built.reset();
				}
				uploadQueue.pop_front();
				continue;
			}
			if (!uploads.take(levelView->built->vertexCount)) {
				break;
			}
			uploadQueue.pop_front();
			levelView->handles = upload(*levelView->built); // a view under an older config goes as this one takes its place
			levelView->residentKey = levelView->builtKey;
			levelView->laidTurn = levelView->builtTurn;
			levelView->counts = {.joints = levelView->built->joints, .faceEdges = levelView->built->faceEdges, .seams = levelView->built->seams};
			levelView->lastDrawnFrame = frame;
			levelView->built.reset();
			nextReleaseFrame = std::min(nextReleaseFrame, frame + kEvictAfterFrames + 1);
		}
	}

	void FloorViews::wantLevel(Group& group, std::uint8_t level) {
		const LevelView&	levelView = group.levelViews[level];
		const std::uint64_t key = group.viewKeys[level];
		if (levelView.residentKey == key || levelView.failedKey == key || (levelView.built.has_value() && levelView.builtKey == key)) {
			return;
		}
		builder.want({.group = group.serial, .viewKey = key, .level = level, .pixelsPerMeter = levels[level], .snapshot = group.snapshot, .laidTurn = group.laidTurn});
	}

	void FloorViews::releaseUndrawn() {
		// Nothing can be due before the frame the last walk, or an upload since, set.
		if (frame < nextReleaseFrame) {
			return;
		}
		nextReleaseFrame = std::numeric_limits<std::uint64_t>::max();
		for (Group& group : groups) {
			for (std::size_t level = 0; level < levels.size(); ++level) {
				LevelView& levelView = group.levelViews[level];
				if (level == referenceLevel || levelView.handles.empty()) {
					continue;
				}
				if (frame - levelView.lastDrawnFrame > kEvictAfterFrames) {
					levelView.handles.clear();
					levelView.residentKey = 0;
				} else {
					nextReleaseFrame = std::min(nextReleaseFrame, levelView.lastDrawnFrame + kEvictAfterFrames + 1);
				}
			}
		}
	}

	void FloorViews::draw(const FloorViewsDraw& input) {
		++frame;
		chunksDrawn = 0;
		builtThisFrame = 0;
		// What the builder finished goes up first, so a level ready by this frame draws in it.
		collectFinished();
		if (input.uploadsFirst) {
			uploadBuilt(input.uploads);
		}
		if (groups.empty()) {
			builder.endFrame();
			return;
		}

		cameraLevel = assets::detailLevelFor(levels, input.frame.scale());
		const assets::VisibleBounds			 view = input.frame.visible(0.0F);
		const cedar::Primitives::WorldCamera camera = input.frame.camera();
		for (Group& group : groups) {
			const world::Footing footing = input.frame.ground().footing(group.place);
			const double		 turn = footing.turn;
			// The group's box and view are measured from its origin, which is here in the render frame.
			const glm::vec2 origin = input.frame.meters(footing, group.onGround->originPoint);
			if (!within(group, turn, origin, view)) {
				continue;
			}
			std::uint8_t ready = 0;
			for (std::size_t level = 0; level < levels.size(); ++level) {
				const LevelView& levelView = group.levelViews[level];
				const bool		 draws = !levelView.handles.empty() &&
										 (level == referenceLevel || std::abs(world::turnPast(levelView.laidTurn, turn)) <= kKeptTurnRadians);
				ready = static_cast<std::uint8_t>(ready | (draws ? 1U << level : 0U));
			}
			LevelView&			reference = group.levelViews[referenceLevel];
			const std::uint64_t referenceKey = group.viewKeys[referenceLevel];
			if (reference.residentKey != referenceKey) {
				if (ready != 0) {
					// Something of the group draws: its reference view comes from the builder as any level does.
					wantLevel(group, referenceLevel);
				} else if (reference.failedKey != referenceKey && (builtThisFrame < kFloorBuildVertexBudget || group.dueFrame == frame)) {
					// Nothing of it is on the GPU: it is built and uploaded here, so a floor is in the frame its
					// foundation is built. Past the frame's allowance a group no change made this frame waits.
					const FloorView view = buildFloorView(*group.snapshot);
					++builds;
					builtThisFrame += std::max<std::uint32_t>(view.vertexCount, 1);
					if (view.chunks.empty()) {
						reference.failedKey = referenceKey;
					} else {
						reference.handles = upload(view);
						reference.residentKey = referenceKey;
						reference.laidTurn = group.laidTurn;
						reference.counts = {.joints = view.joints, .faceEdges = view.faceEdges, .seams = view.seams};
						ready = static_cast<std::uint8_t>(ready | (1U << referenceLevel));
					}
				}
			}
			if (ready == 0) {
				continue;
			}
			if (cameraLevel != referenceLevel) {
				wantLevel(group, cameraLevel);
			}
			// One level draws: the camera's, or until that is uploaded the nearest that is, the finer of two as near.
			group.drawnLevel = assets::nearestReadyLevel(ready, cameraLevel).value_or(referenceLevel);
			LevelView& drawn = group.levelViews[group.drawnLevel];
			drawn.lastDrawnFrame = frame;
			const cedar::InstanceData instance(
				origin, static_cast<float>(world::turnPast(drawn.laidTurn, turn)), 1.0F, cedar::Color{1.0F, 1.0F, 1.0F, 1.0F}
			);
			for (const cedar::InstancedMeshHandle& handle : drawn.handles) {
				if (handle.isValid()) {
					cedar::Primitives::drawInstanced(handle, &instance, 1, camera);
					++chunksDrawn;
				}
			}
		}
		builder.endFrame();
		releaseUndrawn();
	}

	FloorViewsReport FloorViews::report() const {
		FloorViewsReport report;
		report.lift = static_cast<float>(static_cast<double>(liftMicrometers) * 1.0e-6);
		report.chunksDrawn = chunksDrawn;
		report.viewBuilds = builds;
		report.levelBuilds = levelBuilds;
		report.groupings = groupings;
		for (const Group& group : groups) {
			std::size_t resident = 0;
			for (std::size_t level = 0; level < levels.size(); ++level) {
				resident += group.levelViews[level].handles.empty() ? 0U : 1U;
			}
			const bool		   drawn = !group.levelViews[group.drawnLevel].handles.empty();
			const std::uint8_t level = drawn ? group.drawnLevel : referenceLevel;
			const LevelView&   levelView = group.levelViews[level];
			report.groups.push_back({
				.foundations = group.shape->members.size(),
				.chunks = levelView.handles.size(),
				.level = level < levels.size() ? levels[level] : 0.0F,
				.joints = levelView.counts.joints,
				.faceEdges = levelView.counts.faceEdges,
				.seams = levelView.counts.seams,
				.viewsResident = resident,
			});
		}
		return report;
	}

	std::vector<std::vector<cedar::Color>> FloorViews::memberColors() const {
		std::vector<std::vector<cedar::Color>> colors;
		for (const Group& group : groups) {
			colors.push_back(group.snapshot != nullptr ? group.snapshot->colors : std::vector<cedar::Color>{});
		}
		return colors;
	}

} // namespace worldview
