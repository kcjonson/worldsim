#include "ViewBakes.h"

#include "assets/AssetRegistry.h"
#include "world/chunk/ChunkHold.h"

#include <algorithm>
#include <cassert>
#include <cedar/utils/Log.h>
#include <exception>
#include <optional>

namespace worldview {

	assets::TemplateLookup registryTemplates() {
		return [](const assets::PlacedEntity& entity) -> const cedar::TessellatedMesh* {
			const assets::AssetRegistry::TemplateRecord record = assets::AssetRegistry::Get().templateRecord(entity.templateId);
			return record.def != nullptr && record.def->role == assets::AssetRole::Groundcover ? nullptr : record.mesh;
		};
	}

	ViewBakes::ViewBakes(world::ChunkManager& chunks, const assets::PlacementExecutor& executor, assets::TemplateLookup templates)
		: chunks(chunks),
		  executor(executor),
		  templates(std::move(templates)),
		  changes(chunks.subscribe()) {}

	ViewDrawingChanges ViewBakes::update() {
		ViewDrawingChanges out;
		followChanges(out);
		followView(out);
		followRetries();
		for (auto it = pending.begin(); it != pending.end();) {
			if (!it->second.done()) {
				++it;
				continue;
			}
			const world::ChunkCoordinate coordinate = it->first;
			world::ChunkJob<ViewBake>	 job = std::move(it->second);
			it = pending.erase(it);
			std::optional<ViewBake> bake;
			try {
				bake = job.take();
			} catch (const std::exception& failure) {
				bakeFailed(coordinate, failure.what());
				continue;
			}
			retries.erase(coordinate);
			drawnChunks.at(coordinate) = true;
			out.baked.push_back(std::move(*bake));
		}
		return out;
	}

	void ViewBakes::followChanges(ViewDrawingChanges& out) {
		for (const world::ChunkChange& change : changes->take()) {
			const auto drawnChunk = drawnChunks.find(change.coordinate);
			if (drawnChunk == drawnChunks.end() || change.kind == world::ChunkChangeKind::GroundReady) {
				continue;
			}
			cancelBake(change.coordinate);
			out.dropped.push_back(change.coordinate);
			switch (change.kind) {
				case world::ChunkChangeKind::Placed:
				case world::ChunkChangeKind::GroundRebuilt:
					// What was drawn came from the placement before. A chunk only in the trail is forgotten, to be baked when
					// it enters the view again.
					if (!inView(change.coordinate)) {
						drawnChunks.erase(drawnChunk);
						break;
					}
					drawnChunk->second = false;
					if (change.kind == world::ChunkChangeKind::Placed) {
						queueBake(change.coordinate);
					}
					break;
				case world::ChunkChangeKind::Unloaded:
					// The camera's last update gave the chunk back: it left the trail before followView saw it go.
					drawnChunks.erase(drawnChunk);
					break;
				case world::ChunkChangeKind::GroundReady:
					break;
			}
		}
	}

	void ViewBakes::followRetries() {
		for (auto retry = retries.begin(); retry != retries.end();) {
			if (retry->second.framesLeft == 0 || --retry->second.framesLeft > 0) {
				++retry;
				continue;
			}
			const world::ChunkCoordinate coordinate = retry->first;
			if (inView(coordinate) && chunks.placed(coordinate)) {
				queueBake(coordinate);
				++retry;
				continue;
			}
			// Gone to the trail while it waited: it is baked afresh when it enters the view again.
			drawnChunks.erase(coordinate);
			retry = retries.erase(retry);
		}
	}

	void ViewBakes::bakeFailed(world::ChunkCoordinate coordinate, const char* reason) {
		BakeRetry& retry = retries[coordinate];
		++retry.attempts;
		if (retry.attempts >= kBakeAttempts) {
			LOG_ERROR(Engine, "Baking chunk (%d, %d) failed %d times, giving up; it draws without its short statics: %s", coordinate.column(), coordinate.row(), retry.attempts, reason);
			retries.erase(coordinate);
			// Counted as baked, so the loading scene's hand-over doesn't wait on it.
			drawnChunks.at(coordinate) = true;
			return;
		}
		retry.framesLeft = retry.attempts == 1 ? 30 : 60;
		LOG_ERROR(Engine, "Baking chunk (%d, %d) failed, trying again in %d frames: %s", coordinate.column(), coordinate.row(), retry.framesLeft, reason);
	}

	bool ViewBakes::inView(world::ChunkCoordinate coordinate) const {
		return std::ranges::find(chunks.viewChunks(), coordinate) != chunks.viewChunks().end();
	}

	size_t ViewBakes::jobCount() const {
		return pending.size() + static_cast<size_t>(std::ranges::count_if(retries, [](const auto& retry) { return retry.second.framesLeft > 0; }));
	}

	void ViewBakes::followView(ViewDrawingChanges& out) {
		const std::vector<world::ChunkCoordinate>& inView = chunks.viewChunks();
		const ViewShape shape{
			.first = inView.empty() ? world::ChunkCoordinate{} : inView.front(),
			.last = inView.empty() ? world::ChunkCoordinate{} : inView.back(),
			.chunkCount = inView.size(),
			.loadRadius = chunks.loadRadius(),
			.unloadRadius = chunks.unloadRadius()
		};
		if (lastView == shape) {
			return;
		}
		lastView = shape;
		for (auto drawnChunk = drawnChunks.begin(); drawnChunk != drawnChunks.end();) {
			if (chunks.heldBy(drawnChunk->first, world::HoldKind::View)) {
				++drawnChunk;
				continue;
			}
			cancelBake(drawnChunk->first);
			out.dropped.push_back(drawnChunk->first);
			drawnChunk = drawnChunks.erase(drawnChunk);
		}
		for (const world::ChunkCoordinate& coordinate : inView) {
			if (drawnChunks.try_emplace(coordinate, false).second && chunks.placed(coordinate)) {
				queueBake(coordinate);
			}
		}
	}

	void ViewBakes::queueBake(world::ChunkCoordinate coordinate) {
		const assets::SpatialIndex* index = executor.getChunkIndex(coordinate);
		assert(index != nullptr && "a placed chunk has its placement index");
		if (index == nullptr) {
			return;
		}
		// The index changes on this thread, so the job takes a copy of what it bakes.
		// Only what the bake reads, so a grass tuft costs a test and a static no copy of its name.
		std::vector<assets::PlacedEntity> statics;
		index->forEach([&](const assets::PlacedEntity& entity) {
			if (!baked(entity)) {
				return;
			}
			assets::PlacedEntity& copy = statics.emplace_back();
			copy.offset = entity.offset;
			copy.rotation = entity.rotation;
			copy.scale = entity.scale;
			copy.colorTint = entity.colorTint;
			copy.templateId = entity.templateId;
		});
		const assets::PlacementExecutor::StaticEdits* edits = executor.staticEdits(coordinate);
		pending.emplace_back(
			coordinate,
			chunks.jobs().submit<ViewBake>(
				world::ChunkJobPriority::View,
				[coordinate, statics = std::move(statics), edits = edits != nullptr ? edits->baked : assets::PlacementExecutor::SubRegionCounts{}, lookup = templates]() {
					std::vector<const assets::PlacedEntity*> entities;
					entities.reserve(statics.size());
					for (const assets::PlacedEntity& entity : statics) {
						entities.push_back(&entity);
					}
					return ViewBake{.coordinate = coordinate, .mesh = assets::bakeChunkEntities(entities, lookup), .edits = edits};
				}
			)
		);
		++queuedTotal;
	}

	void ViewBakes::cancelBake(world::ChunkCoordinate coordinate) {
		retries.erase(coordinate);
		const auto found = std::find_if(pending.begin(), pending.end(), [&](const auto& bake) { return bake.first == coordinate; });
		if (found == pending.end()) {
			return;
		}
		// A job already running finishes into a handle nobody holds.
		static_cast<void>(chunks.jobs().cancel(found->second));
		pending.erase(found);
	}

	bool ViewBakes::baked(const assets::PlacedEntity& entity) {
		if (entity.isTallOccluder || entity.templateId == 0) {
			return false;
		}
		const assets::AssetRegistry& registry = assets::AssetRegistry::Get();
		if (registry.generation() != templateGeneration) {
			templateGeneration = registry.generation();
			templateKinds.clear();
		}
		if (entity.templateId >= templateKinds.size()) {
			templateKinds.resize(static_cast<size_t>(entity.templateId) + 1, TemplateKind::Unknown);
		}
		TemplateKind& kind = templateKinds[entity.templateId];
		if (kind == TemplateKind::Unknown) {
			const assets::AssetDefinition* def = registry.templateRecord(entity.templateId).def;
			kind = def != nullptr && def->role == assets::AssetRole::Groundcover ? TemplateKind::Groundcover : TemplateKind::Baked;
		}
		return kind == TemplateKind::Baked;
	}

	void ViewBakes::waitAll() const {
		for (const auto& bake : pending) {
			bake.second.wait();
		}
	}

	bool ViewBakes::viewBaked() const {
		return std::ranges::all_of(chunks.viewChunks(), [this](const world::ChunkCoordinate& coordinate) {
			if (!chunks.placed(coordinate)) {
				return true;
			}
			const auto drawnChunk = drawnChunks.find(coordinate);
			return drawnChunk != drawnChunks.end() && drawnChunk->second;
		});
	}

} // namespace worldview
