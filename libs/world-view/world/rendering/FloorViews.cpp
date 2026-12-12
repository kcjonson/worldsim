#include "world/rendering/FloorViews.h"

#include "world/rendering/WallView.h"

#include <assets/ConstructionRegistry.h>
#include <assets/DetailLevels.h>
#include <cedar/graphics/Rect.h>
#include <cedar/primitives/Primitives.h>
#include <utils/WorldHash.h>

#include <algorithm>
#include <cassert>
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

	FloorViews::Group* FloorViews::groupOf(std::uint64_t serial) {
		const auto found = groupBySerial.find(serial);
		return found != groupBySerial.end() ? &groups[found->second] : nullptr;
	}

	void FloorViews::sync(const FloorViewsSync& input) {
		const float heightMeters = assets::ConstructionRegistry::Get().constraints().foundationHeightMeters;
		// At rest nothing here runs.
		if (input.world.version() == groupsVersion && input.viewRevision == groupsViewRevision && input.renderingRevision == keysRenderingRevision &&
			heightMeters == keysHeightMeters) {
			return;
		}
		const bool regroup = input.world.version() != groupsVersion || input.viewRevision != groupsViewRevision || heightMeters != keysHeightMeters;
		lift = floorLiftFor(heightMeters, input.config);
		keysRenderingRevision = input.renderingRevision;
		keysHeightMeters = heightMeters;
		// The level list may have moved, and with it which level is the reference: the next draw walks them all.
		nextReleaseFrame = 0;

		if (regroup) {
			levels = input.config.walls.detailLevels;
			assert(!levels.empty() && levels.size() <= assets::kMaxDetailLevels);
			referenceLevel = assets::referenceDetailLevel(levels);
			std::vector<construction::FloorGroup> shapes = construction::floorGroups(input.world, floorFaceReachMm(lift, input.config));
			std::unordered_multimap<std::uint64_t, std::size_t> previous;
			for (std::size_t index = 0; index < groups.size(); ++index) {
				previous.emplace(groups[index].shape.shapeHash, index);
			}
			std::vector<Group> next;
			next.reserve(shapes.size());
			for (construction::FloorGroup& shape : shapes) {
				const auto found = previous.find(shape.shapeHash);
				if (found != previous.end()) {
					next.push_back(std::move(groups[found->second]));
					previous.erase(found);
				} else {
					next.emplace_back();
					next.back().serial = nextSerial++;
				}
				next.back().shape = std::move(shape);
			}
			groups = std::move(next); // a group gone releases its meshes here
			groupBySerial.clear();
			for (std::size_t index = 0; index < groups.size(); ++index) {
				groupBySerial.emplace(groups[index].serial, index);
			}
			groupsVersion = input.world.version();
			groupsViewRevision = input.viewRevision;
		}

		for (Group& group : groups) {
			const std::uint64_t base = hashFloat(foundation::hashCombine(foundation::kFnvOffset, group.shape.shapeHash), lift);
			bool				moved = false;
			for (std::size_t level = 0; level < assets::kMaxDetailLevels; ++level) {
				const bool			listed = level < levels.size();
				const std::uint64_t form = listed ? hashFloat(base, levels[level]) : 0;
				const std::uint64_t key =
					listed ? foundation::hashCombine(foundation::hashCombine(form, input.viewRevision), input.renderingRevision) : 0;
				if (form != group.formKeys[level]) {
					// Its meshes are another floor's shape. The reference level's stay until the view built below takes
					// their place at the next draw; another level's go, and the reference level draws.
					LevelView&								levelView = group.levelViews[level];
					std::vector<cedar::InstancedMeshHandle> kept;
					if (level == referenceLevel) {
						kept = std::move(levelView.handles);
					}
					levelView = LevelView{};
					levelView.handles = std::move(kept);
				}
				moved = moved || key != group.viewKeys[level];
				group.formKeys[level] = form;
				group.viewKeys[level] = key;
			}
			if (moved) {
				buildView(group, input);
			}
		}
	}

	void FloorViews::buildView(Group& group, const FloorViewsSync& input) {
		const assets::ConstructionRegistry& registry = assets::ConstructionRegistry::Get();
		const assets::StyleColor&			fallback = registry.rendering().foundation.fallbackColor;

		FloorBuild build;
		build.group = group.shape;
		build.config = input.config;
		build.floorLift = lift;
		build.pixelsPerMeter = levels[referenceLevel];
		build.chunkVertexBudget = chunkVertexBudget;
		build.chunkVertexLimit = chunkVertexLimit;
		for (const construction::FloorMember& member : group.shape.members) {
			const assets::MaterialDef* material = registry.getMaterial(member.material);
			build.patterns.push_back(material != nullptr ? material->floorPattern : assets::PatternDef{});
			const std::vector<assets::PatternColor>& palette = build.patterns.back().palette;
			build.colors.push_back(
				palette.empty()
					? cedar::Color{fallback.r, fallback.g, fallback.b, 1.0F}
					: cedar::Color{
						  static_cast<float>(palette.front().r) / 255.0F,
						  static_cast<float>(palette.front().g) / 255.0F,
						  static_cast<float>(palette.front().b) / 255.0F,
						  1.0F,
					  }
			);
		}

		group.view = buildFloorView(build);
		++builds;
		group.snapshot = std::make_shared<const FloorBuild>(std::move(build));

		// Strokes are widest in metres at the coarsest level, and the box holds every level's view.
		const float reach = wallStrokeReachMeters(input.config, levels.front());
		const float deepest = static_cast<float>(static_cast<double>(floorFaceReachMm(lift, input.config)) * 0.001);
		float		minX = std::numeric_limits<float>::max();
		float		minY = std::numeric_limits<float>::max();
		float		maxX = std::numeric_limits<float>::lowest();
		float		maxY = std::numeric_limits<float>::lowest();
		for (const geometry::RegionPolygon& piece : group.shape.floor) {
			for (const geometry::Vec2i64& point : piece.outer) {
				const auto x = static_cast<float>(static_cast<double>(point.x) * 0.001);
				const auto y = static_cast<float>(static_cast<double>(point.y) * 0.001);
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
	}

	void FloorViews::collectFinished() {
		for (LevelBuilder<FloorViewKey, FloorView>::Finished& done : builder.takeFinished()) {
			Group* group = groupOf(done.key.group);
			if (group == nullptr || group->viewKeys[done.key.level] != done.key.viewKey) {
				continue; // the group went, or was keyed anew while this built; wanted again, it is asked for again
			}
			LevelView& levelView = group->levelViews[done.key.level];
			if (!done.result.has_value() || done.result->chunks.empty()) {
				// A build that threw, the builder logged. The nearest level draws while this key stands, and a view the
				// level kept from an older config goes: nothing will take its place.
				levelView.failedKey = done.key.viewKey;
				levelView.handles.clear();
				levelView.residentKey = 0;
				continue;
			}
			++levelBuilds;
			levelView.built = std::move(done.result);
			levelView.builtKey = done.key.viewKey;
			uploadQueue.push_back({.group = done.key.group, .level = done.key.level});
		}
	}

	void FloorViews::uploadWaiting(UploadBudget& uploads) {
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
		builder.want({.group = group.serial, .viewKey = key, .level = level, .pixelsPerMeter = levels[level], .snapshot = group.snapshot});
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
		// What the builder finished goes up first, so a level ready by this frame draws in it.
		collectFinished();
		uploadWaiting(input.uploads);
		if (groups.empty()) {
			builder.endFrame();
			return;
		}

		cameraLevel = assets::detailLevelFor(levels, input.pixelsPerMeter * input.camera.zoom());
		const cedar::Rect					 visible = input.camera.getVisibleRect(input.viewportWidth, input.viewportHeight, input.pixelsPerMeter);
		const cedar::Primitives::WorldCamera camera{
			.position = {input.camera.position().x, input.camera.position().y},
			.zoom = input.camera.zoom(),
			.pixelsPerMeter = input.pixelsPerMeter,
		};
		for (Group& group : groups) {
			if (group.view.chunks.empty()) {
				continue;
			}
			if (group.maxX < visible.x || group.minX > visible.x + visible.width || group.maxY < visible.y || group.minY > visible.y + visible.height) {
				continue;
			}
			// The reference level is on the GPU before anything of the group draws, outside the budget, so a floor is in
			// every frame from the one its foundation is built in.
			LevelView& reference = group.levelViews[referenceLevel];
			if (reference.residentKey != group.viewKeys[referenceLevel]) {
				reference.handles = upload(group.view); // the old view's meshes are released as the new one takes their place
				reference.residentKey = group.viewKeys[referenceLevel];
				reference.counts = {.joints = group.view.joints, .faceEdges = group.view.faceEdges, .seams = group.view.seams};
			}
			if (cameraLevel != referenceLevel) {
				wantLevel(group, cameraLevel);
			}
			// One level draws: the camera's, or until that is uploaded the nearest that is, the finer of two as near.
			std::uint8_t ready = 0;
			for (std::size_t level = 0; level < levels.size(); ++level) {
				ready = static_cast<std::uint8_t>(ready | (group.levelViews[level].handles.empty() ? 0U : 1U << level));
			}
			group.drawnLevel = assets::nearestReadyLevel(ready, cameraLevel).value_or(referenceLevel);
			LevelView& drawn = group.levelViews[group.drawnLevel];
			drawn.lastDrawnFrame = frame;
			const cedar::InstanceData instance(
				{static_cast<float>(static_cast<double>(group.shape.origin.x) * 0.001), static_cast<float>(static_cast<double>(group.shape.origin.y) * 0.001)},
				0.0F,
				1.0F,
				cedar::Color{1.0F, 1.0F, 1.0F, 1.0F}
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
		report.lift = lift;
		report.chunksDrawn = chunksDrawn;
		report.viewBuilds = builds;
		report.levelBuilds = levelBuilds;
		for (const Group& group : groups) {
			std::size_t resident = 0;
			for (std::size_t level = 0; level < levels.size(); ++level) {
				resident += group.levelViews[level].handles.empty() ? 0U : 1U;
			}
			const bool		   drawn = !group.levelViews[group.drawnLevel].handles.empty();
			const std::uint8_t level = drawn ? group.drawnLevel : referenceLevel;
			const LevelView&   levelView = group.levelViews[level];
			// The reference view stays on the CPU; another level's counts were kept when it was uploaded.
			const bool reference = level == referenceLevel;
			report.groups.push_back({
				.foundations = group.shape.members.size(),
				.chunks = reference ? group.view.chunks.size() : levelView.handles.size(),
				.level = level < levels.size() ? levels[level] : 0.0F,
				.joints = reference ? group.view.joints : levelView.counts.joints,
				.faceEdges = reference ? group.view.faceEdges : levelView.counts.faceEdges,
				.seams = reference ? group.view.seams : levelView.counts.seams,
				.viewsResident = resident,
			});
		}
		return report;
	}

	std::vector<const FloorView*> FloorViews::views() const {
		std::vector<const FloorView*> out;
		for (const Group& group : groups) {
			out.push_back(&group.view);
		}
		return out;
	}

} // namespace worldview
