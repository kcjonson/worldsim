#include "ViewBakes.h"

#include "assets/AssetRegistry.h"
#include "world/chunk/ChunkHold.h"

#include <algorithm>
#include <cassert>
#include <cedar/utils/Log.h>
#include <exception>

namespace worldview {

	assets::TemplateLookup registryTemplates() {
		return [](const assets::PlacedEntity& entity) -> const cedar::TessellatedMesh* {
			if (assets::isGroundcoverDef(entity.defName)) {
				return nullptr; // groundcover renders via the instanced path, not baking
			}
			return assets::AssetRegistry::Get().getTemplate(entity.templateId);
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
		for (auto it = pending.begin(); it != pending.end();) {
			if (!it->second.done()) {
				++it;
				continue;
			}
			const world::ChunkCoordinate coordinate = it->first;
			world::ChunkJob<ViewBake>	 job = std::move(it->second);
			it = pending.erase(it);
			try {
				out.baked.push_back(job.take());
				drawnChunks.at(coordinate) = true;
			} catch (const std::exception& failure) {
				LOG_ERROR(Engine, "Baking chunk (%d, %d) failed: %s", coordinate.column(), coordinate.row(), failure.what());
			}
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
					// Placed again: what was drawn came from the placement before.
					drawnChunk->second = false;
					queueBake(change.coordinate);
					break;
				case world::ChunkChangeKind::GroundRebuilt:
					drawnChunk->second = false;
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
		std::vector<assets::PlacedEntity> statics;
		for (const assets::PlacedEntity* entity : index->all()) {
			if (baked(*entity)) {
				statics.push_back(*entity);
			}
		}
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

	void ViewBakes::waitAll() {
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
