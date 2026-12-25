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

	ViewBakes::ViewBakes(world::globe::GroundKeeper& ground, const assets::PlacementExecutor& executor, assets::TemplateLookup templates)
		: ground(ground),
		  executor(executor),
		  templates(std::move(templates)),
		  changes(ground.subscribe(world::globe::GroundScope::View)) {}

	ViewBakes::~ViewBakes() {
		for (auto& [coordinate, job] : pending) {
			static_cast<void>(ground.jobs().cancel(job));
		}
	}

	ViewDrawingChanges ViewBakes::update(std::span<const world::ChunkCoordinate> inView) {
		ViewDrawingChanges out;
		followChanges(out);
		followRetries();
		queueWaiting(inView);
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
		using world::globe::GroundChangeKind;
		for (const world::globe::GroundChange& change : changes->take()) {
			switch (change.kind) {
				case GroundChangeKind::Ready:
					if (drawnChunks.try_emplace(change.name, BakeState::Unbaked).second) {
						unbaked.insert(change.name);
					}
					break;
				case GroundChangeKind::Dropped:
					if (drawnChunks.erase(change.name) > 0) {
						cancelBake(change.name);
						unbaked.erase(change.name);
						out.dropped.push_back(change.name);
					}
					break;
				case GroundChangeKind::Placed:
				case GroundChangeKind::Remade:
					// What was drawn came from the placement before; the new one is baked once it is placed and in view.
					if (drawnChunks.contains(change.name)) {
						cancelBake(change.name);
						markUnbaked(change.name);
						out.dropped.push_back(change.name);
					}
					break;
			}
		}
	}

	void ViewBakes::queueWaiting(std::span<const world::ChunkCoordinate> inView) {
		if (unbaked.empty()) {
			return;
		}
		int32_t snapshotsLeft = kSnapshotsPerFrame;
		for (const world::ChunkCoordinate& coordinate : inView) {
			if (snapshotsLeft == 0) {
				return;
			}
			if (!unbaked.contains(coordinate) || !ground.isPlaced(coordinate, world::globe::GroundScope::View)) {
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
		if (retry.attempts >= world::globe::ChunkLoader::kAttempts) {
			LOG_ERROR(Engine, "Baking chunk %s failed %d times, giving up; it draws without its short statics: %s", world::chunkText(coordinate).c_str(), retry.attempts, reason);
			retries.erase(coordinate);
			// Counted as baked, so the loading scene's hand-over doesn't wait on it.
			drawnChunks.at(coordinate) = BakeState::Baked;
			return;
		}
		retry.framesLeft = world::globe::ChunkLoader::updatesToNextTry(retry.attempts);
		markUnbaked(coordinate);
		LOG_ERROR(Engine, "Baking chunk %s failed, trying again in %d frames: %s", world::chunkText(coordinate).c_str(), retry.framesLeft, reason);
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
			ground.jobs().submit<ViewBake>(
				world::ChunkJobPriority::View,
				[coordinate, statics = std::move(statics), edits = edits != nullptr ? edits->baked : assets::PlacementExecutor::SubRegionCounts{}, lookup = templates]() {
					std::vector<const assets::PlacedEntity*> entities;
					entities.reserve(statics.size());
					for (const assets::PlacedEntity& entity : statics) {
						entities.push_back(&entity);
					}
					return ViewBake{.coordinate = coordinate, .flora = bakeChunkFlora(entities, lookup), .edits = edits};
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
		static_cast<void>(ground.jobs().cancel(found->second));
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

	bool ViewBakes::viewBaked(std::span<const world::ChunkCoordinate> inView) const {
		return std::ranges::all_of(inView, [this](const world::ChunkCoordinate& coordinate) {
			if (!ground.isPlaced(coordinate, world::globe::GroundScope::View)) {
				return true;
			}
			const auto drawnChunk = drawnChunks.find(coordinate);
			return drawnChunk != drawnChunks.end() && drawnChunk->second == BakeState::Baked;
		});
	}

} // namespace worldview
