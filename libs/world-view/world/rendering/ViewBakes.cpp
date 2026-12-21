#include "ViewBakes.h"

#include "assets/AssetRegistry.h"

#include <algorithm>
#include <cassert>
#include <cedar/utils/Log.h>
#include <exception>
#include <optional>

namespace worldview {

	namespace {
		/// Groundcover is instanced by GroundcoverRenderer, never baked.
		bool instanced(const assets::AssetDefinition* def) {
			return def != nullptr && def->role == assets::AssetRole::Groundcover;
		}
	} // namespace

	assets::TemplateLookup registryTemplates() {
		return [](const assets::PlacedEntity& entity) -> const cedar::TessellatedMesh* {
			const assets::AssetRegistry::TemplateRecord record = assets::AssetRegistry::Get().templateRecord(entity.templateId);
			return instanced(record.def) ? nullptr : record.mesh;
		};
	}

	ViewBakes::ViewBakes(world::ChunkManager& chunks, const assets::PlacementExecutor& executor, assets::TemplateLookup templates)
		: chunks(chunks),
		  executor(executor),
		  templates(std::move(templates)),
		  changes(chunks.subscribe()) {}

	ViewBakes::~ViewBakes() {
		for (auto& [coordinate, job] : pending) {
			static_cast<void>(chunks.jobs().cancel(job));
		}
	}

	ViewDrawingChanges ViewBakes::update() {
		ViewDrawingChanges out;
		followChanges(out);
		followRetries();
		queueWaiting();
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
			drawnChunks.at(coordinate) = BakeState::Baked;
			out.baked.push_back(std::move(*bake));
		}
		return out;
	}

	void ViewBakes::followChanges(ViewDrawingChanges& out) {
		for (const world::ChunkChange& change : changes->take()) {
			switch (change.kind) {
				case world::ChunkChangeKind::ViewEntered:
					if (drawnChunks.try_emplace(change.coordinate, BakeState::Unbaked).second) {
						unbaked.insert(change.coordinate);
					}
					break;
				case world::ChunkChangeKind::ViewLeft:
				case world::ChunkChangeKind::Unloaded:
					if (drawnChunks.erase(change.coordinate) > 0) {
						cancelBake(change.coordinate);
						unbaked.erase(change.coordinate);
						out.dropped.push_back(change.coordinate);
					}
					break;
				case world::ChunkChangeKind::Placed:
				case world::ChunkChangeKind::GroundRebuilt:
					// What was drawn came from the placement before; the new one is baked once it is placed and in view.
					if (drawnChunks.contains(change.coordinate)) {
						cancelBake(change.coordinate);
						markUnbaked(change.coordinate);
						out.dropped.push_back(change.coordinate);
					}
					break;
				case world::ChunkChangeKind::GroundReady:
					break;
			}
		}
	}

	void ViewBakes::queueWaiting() {
		if (unbaked.empty()) {
			return;
		}
		int32_t snapshotsLeft = kSnapshotsPerFrame;
		for (const world::ChunkCoordinate& coordinate : chunks.viewChunks()) {
			if (snapshotsLeft == 0) {
				return;
			}
			if (!unbaked.contains(coordinate) || !chunks.placed(coordinate)) {
				continue;
			}
			const auto retry = retries.find(coordinate);
			if (retry != retries.end() && retry->second.framesLeft > 0) {
				continue;
			}
			unbaked.erase(coordinate);
			queueBake(coordinate);
			--snapshotsLeft;
		}
	}

	void ViewBakes::markUnbaked(world::ChunkCoordinate coordinate) {
		drawnChunks.at(coordinate) = BakeState::Unbaked;
		unbaked.insert(coordinate);
	}

	void ViewBakes::followRetries() {
		for (auto& [coordinate, retry] : retries) {
			if (retry.framesLeft > 0) {
				--retry.framesLeft;
			}
		}
	}

	void ViewBakes::bakeFailed(world::ChunkCoordinate coordinate, const char* reason) {
		BakeRetry& retry = retries[coordinate];
		++retry.attempts;
		if (retry.attempts >= world::ChunkManager::kRetryAttempts) {
			LOG_ERROR(Engine, "Baking chunk (%d, %d) failed %d times, giving up; it draws without its short statics: %s", coordinate.column(), coordinate.row(), retry.attempts, reason);
			retries.erase(coordinate);
			// Counted as baked, so the loading scene's hand-over doesn't wait on it.
			drawnChunks.at(coordinate) = BakeState::Baked;
			return;
		}
		retry.framesLeft = world::ChunkManager::retryWaitFrames(retry.attempts);
		markUnbaked(coordinate);
		LOG_ERROR(Engine, "Baking chunk (%d, %d) failed, trying again in %d frames: %s", coordinate.column(), coordinate.row(), retry.framesLeft, reason);
	}

	size_t ViewBakes::jobCount() const {
		return pending.size() + static_cast<size_t>(std::ranges::count_if(retries, [](const auto& retry) { return retry.second.framesLeft > 0; }));
	}

	void ViewBakes::queueBake(world::ChunkCoordinate coordinate) {
		const assets::SpatialIndex* index = executor.getChunkIndex(coordinate);
		assert(index != nullptr && "a placed chunk has its placement index");
		// The index changes on this thread, so the job takes a copy of what it bakes.
		// Only what the bake reads, so a grass tuft costs a test and a static no copy of its name.
		std::vector<assets::PlacedEntity> statics;
		index->forEach([&](const assets::PlacedEntity& entity) {
			if (!bakesStatic(entity)) {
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
		drawnChunks.at(coordinate) = BakeState::Queued;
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

	bool ViewBakes::bakesStatic(const assets::PlacedEntity& entity) {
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
			kind = instanced(registry.templateRecord(entity.templateId).def) ? TemplateKind::Groundcover : TemplateKind::Baked;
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
			return drawnChunk != drawnChunks.end() && drawnChunk->second == BakeState::Baked;
		});
	}

} // namespace worldview
