#include "InstancedEntityRenderer.h"

#include <assets/AssetRegistry.h>
#include <assets/figure/FigureMesh.h>
#include <assets/placement/InstanceTransform.h>
#include <cedar/primitives/Primitives.h>
#include <threading/TaskPool.h>
#include <cedar/utils/Log.h>
#include <cedar/vector/Types.h>

#include <glm/common.hpp>
#include <glm/geometric.hpp>

#include <algorithm>
#include <cassert>
#include <cmath>
#include <limits>
#include <unordered_set>

#if defined(_MSC_VER) && !defined(__clang__)
#include <intrin.h>
#endif

namespace worldview {

	namespace {
		size_t meshBytes(const cedar::TessellatedMesh& mesh, uint32_t capacity) {
			return (mesh.vertices.size() * (sizeof(cedar::Vec2) + sizeof(cedar::Color))) + (mesh.indices.size() * sizeof(uint16_t)) +
				   (static_cast<size_t>(capacity) * sizeof(cedar::InstanceData));
		}

		uint32_t useOf(std::vector<InstancedEntityRenderer::LevelStats::Use>& uses, float density) {
			auto use = std::find_if(uses.begin(), uses.end(), [&](const InstancedEntityRenderer::LevelStats::Use& entry) {
				return entry.pixelsPerMeter == density;
			});
			if (use == uses.end()) {
				use = uses.insert(uses.end(), InstancedEntityRenderer::LevelStats::Use{.pixelsPerMeter = density});
			}
			return static_cast<uint32_t>(use - uses.begin());
		}

		uint64_t runningRevision() {
			return assets::GameViewConfig::Get().revision();
		}

		/// The view config revision a template level is keyed by: the running one for a parts template or a garment's,
		/// which are built from the view config, and 0 for any other, so a config change never discards a tree's level under way.
		/// TemplateLevels::viewed is resolved with the template, so this looks nothing up.
		template <typename Levels>
		uint64_t templateRevision(const Levels& levels) {
			return levels.viewed ? runningRevision() : 0;
		}

		/// The upright box round one turned by `rotation` about its thing's place.
		struct TurnedBox {
			cedar::Vec2 low;
			cedar::Vec2 high;
		};
		TurnedBox turnedBox(cedar::Vec2 low, cedar::Vec2 high, float rotation) {
			if (rotation == 0.0F) {
				return {low, high};
			}
			const float		  cosine = std::cos(rotation);
			const float		  sine = std::sin(rotation);
			const cedar::Vec2 middle{(low.x + high.x) * 0.5F, (low.y + high.y) * 0.5F};
			const cedar::Vec2 half{(high.x - low.x) * 0.5F, (high.y - low.y) * 0.5F};
			const cedar::Vec2 centre{middle.x * cosine - middle.y * sine, middle.x * sine + middle.y * cosine};
			const cedar::Vec2 reach{
				std::abs(half.x * cosine) + std::abs(half.y * sine), std::abs(half.x * sine) + std::abs(half.y * cosine)
			};
			return {centre - reach, centre + reach};
		}

		/// Asks for the upright some items on. The stream goes through each chunk's list in order when the chunk is laid
		/// out at its turn, and hops about in it when it has turned since, by which a wide view waits on memory for
		/// milliseconds.
		void fetchAhead(const std::vector<assets::DepthSortItem>& items, const assets::DepthSortItem& item) {
			constexpr std::size_t kItemsAhead = 24;
			constexpr std::size_t kLineBytes = 64;
			const auto			  index = static_cast<std::size_t>(&item - items.data()) + kItemsAhead;
			if (index >= items.size()) {
				return;
			}
			const char* const upright = reinterpret_cast<const char*>(items[index].upright);
			for (std::size_t line = 0; line < sizeof(assets::Upright); line += kLineBytes) {
#if defined(_MSC_VER) && !defined(__clang__)
				_mm_prefetch(upright + line, _MM_HINT_T0);
#else
				__builtin_prefetch(upright + line);
#endif
			}
		}
	} // namespace

	InstancedEntityRenderer::InstancedEntityRenderer()
		: levelBuilder([](const TemplateLevelKey& key) {
			  assets::AssetRegistry::BuiltTemplate built = assets::AssetRegistry::Get().buildTemplateLevel(key.templateId, key.level);
			  return std::move(built.mesh);
		  }),
		  // Both builds read a def off the lock on the pool; AssetRegistry::generation says why that holds. A build reads
		  // the view config once, which stays valid after a change (GameViewConfig), and a result of a revision no longer
		  // running is dropped where it is collected.
		  viewBuilder([this](const ItemViewKey& key) -> std::optional<assets::ItemView> {
			  return buildView(assets::AssetRegistry::Get().templateRecord(key.templateId).def, key.templateId, key.turnQuanta, key.level);
		  }) {}

	InstancedEntityRenderer::TemplateLevels& InstancedEntityRenderer::levelsOf(uint32_t templateId) {
		if (templateId >= templateLevels.size()) {
			templateLevels.resize(static_cast<size_t>(templateId) + 1);
		}
		TemplateLevels& levels = templateLevels[templateId];
		if (!levels.resolved) {
			const assets::AssetRegistry::TemplateRecord record = assets::AssetRegistry::Get().templateRecord(templateId);
			levels.densities = assets::AssetRegistry::Get().detailLevels(templateId);
			levels.reference = assets::referenceDetailLevel(levels.densities);
			levels.mesh = record.mesh;
			levels.viewed = record.def != nullptr && (record.def->parts != nullptr || record.def->garment != nullptr);
			levels.resolved = true;
		}
		return levels;
	}

	assets::ItemView InstancedEntityRenderer::buildView(const assets::AssetDefinition* def, uint32_t templateId, uint32_t turnQuanta, uint8_t level) {
		if (def == nullptr) {
			// Refused as a build refuses a view.
			return {.error = "Template " + std::to_string(templateId) + " has no definition, so no item view"};
		}
		viewBuildCount.fetch_add(1, std::memory_order_relaxed);
		return assets::buildItemMesh(*def, turnQuanta, level, assets::GameViewConfig::Get().config());
	}

	void InstancedEntityRenderer::logRefusal(const assets::ItemView& view, uint32_t templateId, uint32_t turnQuanta, uint8_t level) {
		if (!view.error.empty()) {
			LOG_ERROR(Engine, "%s", view.error.c_str());
			return;
		}
		LOG_ERROR(Engine, "Template %u has no view at %u quanta, detail level %u: nothing drawn", templateId, turnQuanta, static_cast<unsigned>(level));
	}

	void InstancedEntityRenderer::followSources() {
		// A registry clear started template ids and layouts over, and freed the meshes and defs read through them: all that is
		// kept by them goes, with its waiting uploads.
		if (itemViews.follow(assets::AssetRegistry::Get().generation())) {
			viewSlots.clear();
			meshSlots.clear();
			templateLevels.clear();
			uploadQueue.clear();
		}
		const uint64_t revision = runningRevision();
		if (itemViews.followRevision(revision)) {
			// A replacement built for the revision before is not this one's.
			for (ViewSlot& slot : viewSlots) {
				slot.replacementMesh = {};
				slot.replacementStrips.clear();
			}
			std::erase_if(uploadQueue, [](const Upload& upload) { return upload.kind == UploadKind::Replacement; });
		}
		if (revision == followedRevision) {
			return;
		}
		followedRevision = revision;
		// A parts template is its turn-0 view (rotatable-placed-items 6.9), and a garment's its picture, which the
		// registry rebuilt in place: its reference level is uploaded again now, and its finer levels go, to be built
		// again, the reference drawing meanwhile.
		for (uint32_t templateId = 0; templateId < templateLevels.size(); ++templateId) {
			TemplateLevels& levels = templateLevels[templateId];
			if (!levels.resolved || !levels.viewed) {
				continue;
			}
			levels.resolved = false;
			const bool referenceDrawn = slotIndex(templateId, levels.reference) < meshSlots.size() &&
										meshSlots[slotIndex(templateId, levels.reference)].state == SlotState::Ready;
			for (uint8_t level = 0; level < assets::kMaxDetailLevels; ++level) {
				const uint32_t index = slotIndex(templateId, level);
				if (index < meshSlots.size() && meshSlots[index].state != SlotState::Absent) {
					release(index, SlotState::Absent);
				}
			}
			TemplateLevels& fresh = levelsOf(templateId);
			if (referenceDrawn && fresh.mesh != nullptr) {
				MeshSlot& slot = slotAt(slotIndex(templateId, fresh.reference));
				slot.registryMesh = fresh.mesh;
				slot.wantedFrame = frameIndex;
				upload(slotIndex(templateId, fresh.reference));
			}
		}
	}

	void InstancedEntityRenderer::wantReplacements() {
		if (!itemViews.pruneStale()) {
			return;
		}
		const uint64_t generation = assets::AssetRegistry::Get().generation();
		const uint64_t revision = runningRevision();
		for (const uint32_t slot : itemViews.staleSlots()) {
			ViewRecord& record = itemViews.view(slot);
			// Wanted every frame until it comes back, as the builder drops what a frame didn't want; a view waiting for its
			// upload is replaced once it is up.
			if ((record.state != ViewState::Ready && record.state != ViewState::Built) || record.replacement == ViewState::Waiting) {
				continue;
			}
			record.replacement = ViewState::Requested;
			viewBuilder.want({.templateId = record.templateId, .turnQuanta = record.turnQuanta, .level = record.level, .generation = generation, .revision = revision});
		}
	}

	InstancedEntityRenderer::MeshSlot& InstancedEntityRenderer::slotAt(uint32_t index) {
		if (index >= meshSlots.size()) {
			meshSlots.resize(static_cast<size_t>(index) + 1);
		}
		return meshSlots[index];
	}

	void InstancedEntityRenderer::want(uint32_t templateId, uint8_t level) {
		const uint32_t index = slotIndex(templateId, level);
		MeshSlot&	   slot = slotAt(index);
		if (slot.wantedFrame == frameIndex) {
			return;
		}
		slot.wantedFrame = frameIndex;
		if (slot.state == SlotState::Absent) {
			const TemplateLevels& levels = levelsOf(templateId);
			if (level == levels.reference) {
				// Uploaded now, outside the budget, so a template draws on the frame it first appears.
				slot.registryMesh = levels.mesh;
				upload(index);
				return;
			}
			slot.state = SlotState::Requested;
		}
		if (slot.state == SlotState::Requested) {
			levelBuilder.want(
				{.templateId = templateId,
				 .level = level,
				 .generation = assets::AssetRegistry::Get().generation(),
				 .revision = templateRevision(levelsOf(templateId))}
			);
		}
	}

	void InstancedEntityRenderer::collectAndUpload(UploadBudget& uploads) {
		const uint64_t revision = runningRevision();
		const uint64_t generation = assets::AssetRegistry::Get().generation();
		for (auto& done : levelBuilder.takeFinished()) {
			if (done.key.generation != generation) {
				continue; // from before a clear: its id may be another template's now
			}
			const uint32_t index = slotIndex(done.key.templateId, done.key.level);
			MeshSlot&	   slot = slotAt(index);
			if (slot.state != SlotState::Requested || done.key.revision != templateRevision(levelsOf(done.key.templateId))) {
				continue; // released, or built under a view config no longer running; wanted again, it is requested again
			}
			if (!done.result.has_value() || done.result->vertices.empty()) {
				LOG_ERROR(Engine, "Template %u has no mesh at detail level %u", done.key.templateId, static_cast<unsigned>(done.key.level));
				slot.state = SlotState::Failed;
				continue;
			}
			slot.builtMesh = std::move(done.result);
			slot.state = SlotState::Waiting;
			uploadQueue.push_back({.index = index, .kind = UploadKind::TemplateLevel});
		}

		for (auto& done : viewBuilder.takeFinished()) {
			const std::optional<uint32_t> slot = done.key.generation == generation && done.key.revision == revision
													 ? itemViews.findView(done.key.templateId, done.key.turnQuanta, done.key.level)
													 : std::nullopt;
			if (!slot.has_value()) {
				continue; // released, or from before a clear or a view config change
			}
			ViewRecord& record = itemViews.view(*slot);
			const bool	replacing = (record.state == ViewState::Ready || record.state == ViewState::Built) && record.replacement == ViewState::Requested;
			if (!replacing && record.state != ViewState::Requested) {
				continue;
			}
			if (!done.result.has_value() || !done.result->error.empty() || done.result->mesh.vertices.empty()) {
				// Logged once a build (a build that threw, the builder logged): the slot stays Failed while wanted; it is
				// released after evictAfter frames unwanted and built, and logged, again on a later want. A refused
				// replacement is the view under the running config, so it takes the old view's place.
				if (done.result.has_value()) {
					logRefusal(*done.result, done.key.templateId, done.key.turnQuanta, done.key.level);
				}
				if (replacing) {
					viewSlots[*slot] = ViewSlot{};
					record.replacement = ViewState::Absent;
					record.revision = revision;
				}
				itemViews.setState(*slot, ViewState::Failed);
				continue;
			}
			ViewSlot& view = viewSlots[*slot];
			if (replacing && record.state == ViewState::Built) {
				// Never on the GPU: the ghost draws the new mesh from now on.
				view.mesh = std::move(done.result->mesh);
				view.strips = std::move(done.result->strips);
				record.replacement = ViewState::Absent;
				record.revision = revision;
				continue;
			}
			if (replacing) {
				view.replacementMesh = std::move(done.result->mesh);
				view.replacementStrips = std::move(done.result->strips);
				record.replacement = ViewState::Waiting;
				uploadQueue.push_back({.index = *slot, .kind = UploadKind::Replacement});
				continue;
			}
			view.mesh = std::move(done.result->mesh);
			view.strips = std::move(done.result->strips);
			if (!record.streamWanted) {
				itemViews.setState(*slot, ViewState::Built); // the ghost's: uploaded once an item wants it
				continue;
			}
			itemViews.setState(*slot, ViewState::Waiting);
			uploadQueue.push_back({.index = *slot, .kind = UploadKind::View});
		}

		while (!uploadQueue.empty()) {
			const Upload next = uploadQueue.front();
			const bool	 gone = (next.kind == UploadKind::TemplateLevel && meshSlots[next.index].state != SlotState::Waiting) ||
							   (next.kind == UploadKind::View && itemViews.view(next.index).state != ViewState::Waiting) ||
							   (next.kind == UploadKind::Replacement && itemViews.view(next.index).replacement != ViewState::Waiting);
			if (gone) {
				uploadQueue.pop_front(); // released while it waited
				continue;
			}
			size_t vertices = 0;
			switch (next.kind) {
				case UploadKind::TemplateLevel:
					vertices = meshSlots[next.index].mesh()->vertices.size();
					break;
				case UploadKind::View:
					vertices = viewSlots[next.index].mesh.vertices.size();
					break;
				case UploadKind::Replacement:
					vertices = viewSlots[next.index].replacementMesh.vertices.size();
					break;
			}
			if (!uploads.take(vertices)) {
				break;
			}
			uploadQueue.pop_front();
			switch (next.kind) {
				case UploadKind::TemplateLevel:
					upload(next.index);
					break;
				case UploadKind::View:
					uploadView(next.index);
					break;
				case UploadKind::Replacement:
					uploadReplacement(next.index);
					break;
			}
		}
	}

	void InstancedEntityRenderer::upload(uint32_t index) {
		MeshSlot&						 slot = meshSlots[index];
		const cedar::TessellatedMesh& mesh = *slot.mesh();
		const uint32_t					 templateId = index / static_cast<uint32_t>(assets::kMaxDetailLevels);
		const auto						 level = static_cast<uint8_t>(index % assets::kMaxDetailLevels);
		slot.handle = cedar::Primitives::uploadInstancedMesh(mesh, kInitialInstanceCapacity);
		if (!slot.handle.isValid()) {
			LOG_ERROR(Engine, "Template %u failed to upload at detail level %u", templateId, static_cast<unsigned>(level));
			release(index, SlotState::Failed);
			return;
		}
		slot.capacity = kInitialInstanceCapacity;
		slot.triangles = static_cast<uint32_t>(mesh.getTriangleCount());
		slot.boundsMin = mesh.vertices.front();
		slot.boundsMax = mesh.vertices.front();
		slot.radius = 0.0F;
		for (const auto& v : mesh.vertices) {
			slot.boundsMin = {std::min(slot.boundsMin.x, v.x), std::min(slot.boundsMin.y, v.y)};
			slot.boundsMax = {std::max(slot.boundsMax.x, v.x), std::max(slot.boundsMax.y, v.y)};
			slot.radius = std::max(slot.radius, std::sqrt((v.x * v.x) + (v.y * v.y)));
		}
		slot.state = SlotState::Ready;
		slot.lastDrawnFrame = frameIndex;
		levelsOf(templateId).readyMask |= static_cast<uint8_t>(1U << level);
	}

	void InstancedEntityRenderer::release(uint32_t index, SlotState state) {
		MeshSlot& slot = meshSlots[index];
		slot.handle = {};
		slot.builtMesh.reset();
		slot.capacity = 0;
		slot.state = state;
		TemplateLevels& levels = templateLevels[index / assets::kMaxDetailLevels];
		levels.readyMask = static_cast<uint8_t>(levels.readyMask & ~(1U << (index % assets::kMaxDetailLevels)));
	}

	void InstancedEntityRenderer::evictStale() {
		uint32_t resident = 0;
		size_t	 bytes = 0;
		for (uint32_t index = 0; index < meshSlots.size(); ++index) {
			MeshSlot& slot = meshSlots[index];
			if (slot.state != SlotState::Ready || !slot.builtMesh.has_value()) {
				continue; // reference levels stay while the registry keeps their template
			}
			if (frameIndex - slot.lastDrawnFrame > kEvictAfterFrames) {
				release(index, SlotState::Absent);
				continue;
			}
			++resident;
			bytes += meshBytes(*slot.builtMesh, slot.capacity);
		}
		lastLevelStats.residentLevels = resident;
		lastLevelStats.residentBytes = bytes;

		// A reference view stays while the registry keeps its layout (AssetRegistry::releaseUnaskedLayouts): while an
		// installed item or a pending install stands at its template and turn, and for the turns a carried crate was
		// drawn at lately (FigureDrawing).
		assets::AssetRegistry& registry = assets::AssetRegistry::Get();
		for (const uint32_t slot : itemViews.releaseUnwanted(frameIndex, kEvictAfterFrames, [&](uint32_t templateId, uint32_t turnQuanta) {
				 return registry.keepsStripLayout(templateId, turnQuanta);
			 })) {
			viewSlots[slot] = ViewSlot{};
		}
		uint32_t views = 0;
		size_t	 viewBytes = 0;
		for (const ViewSlot& view : viewSlots) {
			if (view.handle.isValid()) {
				++views;
				viewBytes += meshBytes(view.mesh, view.capacity);
			}
		}
		lastLevelStats.residentViews = views;
		lastLevelStats.residentViewBytes = viewBytes;
	}

	void InstancedEntityRenderer::installView(uint32_t slot, assets::ItemView view) {
		const ViewRecord& record = itemViews.view(slot);
		if (!view.error.empty() || view.mesh.vertices.empty()) {
			// Logged once a build: the slot stays Failed while wanted; a level other than the reference is released after
			// evictAfter frames unwanted and built, and logged, again on a later want.
			logRefusal(view, record.templateId, record.turnQuanta, record.level);
			itemViews.setState(slot, ViewState::Failed);
			return;
		}
		viewSlots[slot].mesh = std::move(view.mesh);
		viewSlots[slot].strips = std::move(view.strips);
		if (!record.streamWanted) {
			itemViews.setState(slot, ViewState::Built); // the ghost draws it on the CPU; an item's first want uploads it
			return;
		}
		uploadView(slot);
	}

	void InstancedEntityRenderer::uploadView(uint32_t slot) {
		ViewSlot& view = viewSlots[slot];
		view.handle = cedar::Primitives::uploadInstancedMesh(view.mesh, kInitialViewInstanceCapacity);
		if (!view.handle.isValid()) {
			const ViewRecord& record = itemViews.view(slot);
			LOG_ERROR(Engine, "The view of template %u at %u quanta, detail level %u, failed to upload", record.templateId, record.turnQuanta, static_cast<unsigned>(record.level));
			viewSlots[slot] = ViewSlot{};
			itemViews.setState(slot, ViewState::Failed);
			return;
		}
		view.capacity = kInitialViewInstanceCapacity;
		itemViews.view(slot).drawnFrame = frameIndex;
		itemViews.setState(slot, ViewState::Ready);
	}

	void InstancedEntityRenderer::uploadReplacement(uint32_t slot) {
		ViewSlot&	view = viewSlots[slot];
		ViewRecord& record = itemViews.view(slot);
		record.replacement = ViewState::Absent;
		// The room the old view grew to, so a view drawn many times a frame isn't uploaded twice.
		const uint32_t				  capacity = std::max(view.capacity, kInitialViewInstanceCapacity);
		cedar::InstancedMeshHandle handle = cedar::Primitives::uploadInstancedMesh(view.replacementMesh, capacity);
		if (!handle.isValid()) {
			LOG_ERROR(
				Engine, "The rebuilt view of template %u at %u quanta, detail level %u, failed to upload", record.templateId, record.turnQuanta,
				static_cast<unsigned>(record.level)
			);
			view = ViewSlot{};
			record.revision = runningRevision();
			itemViews.setState(slot, ViewState::Failed);
			return;
		}
		// The old view's buffers go with its handle; every strip of the slot draws the new view from here on.
		view.handle = std::move(handle);
		view.mesh = std::move(view.replacementMesh);
		view.strips = std::move(view.replacementStrips);
		view.replacementMesh = {};
		view.replacementStrips.clear();
		view.capacity = capacity;
		record.revision = runningRevision();
	}

	void InstancedEntityRenderer::wantView(uint32_t templateId, uint32_t turnQuanta, uint8_t level, uint8_t reference, bool stream) {
		const auto [slot, isNew] = itemViews.viewSlot(templateId, turnQuanta, level, level == reference, frameIndex);
		if (slot >= viewSlots.size()) {
			viewSlots.resize(static_cast<size_t>(slot) + 1);
		}
		ViewRecord& record = itemViews.view(slot);
		record.wantedFrame = frameIndex;
		record.streamWanted = record.streamWanted || stream;
		if (record.state == ViewState::Absent) {
			if (level == reference) {
				// On this thread at its first want, uploaded at once, so the item draws on the frame it first appears
				// (rotatable-placed-items 10): one item's parts, a few dozen shapes.
				installView(slot, buildView(assets::AssetRegistry::Get().templateRecord(templateId).def, templateId, turnQuanta, level));
				return;
			}
			itemViews.setState(slot, ViewState::Requested);
		}
		if (record.state == ViewState::Built && stream) {
			uploadView(slot); // the ghost built it; an item draws it from now on, with no build
			return;
		}
		if (record.state == ViewState::Requested) {
			viewBuilder.want(
				{.templateId = templateId,
				 .turnQuanta = turnQuanta,
				 .level = level,
				 .generation = assets::AssetRegistry::Get().generation(),
				 .revision = runningRevision()}
			);
		}
	}

	uint32_t InstancedEntityRenderer::settleView(uint32_t templateId, uint32_t turnQuanta, float screenPixelsPerMeter, bool stream) {
		const TemplateLevels& levels = levelsOf(templateId);
		const uint8_t		  wanted = assets::detailLevelFor(levels.densities, screenPixelsPerMeter);
		wantView(templateId, turnQuanta, levels.reference, levels.reference, stream); // the fallback of last resort
		wantView(templateId, turnQuanta, wanted, levels.reference, stream);

		const std::optional<uint8_t> level = assets::nearestReadyLevel(itemViews.readyMask(templateId, turnQuanta), wanted);
		if (!level.has_value()) {
			return kNotAView;
		}
		const uint32_t slot = *itemViews.findView(templateId, turnQuanta, *level);
		itemViews.view(slot).drawnFrame = frameIndex;
		return slot;
	}

	const cedar::TessellatedMesh* InstancedEntityRenderer::ghostView(uint32_t templateId, uint32_t turnQuanta, float screenPixelsPerMeter) {
		followSources();
		const TemplateLevels& levels = levelsOf(templateId);
		const uint8_t		  wanted = assets::detailLevelFor(levels.densities, screenPixelsPerMeter);
		// The camera's level is asked for only at a turn wanted last frame too: a drag passing through a turn in one
		// frame builds its reference view alone.
		const std::optional<uint32_t> earlier = itemViews.findView(templateId, turnQuanta, levels.reference);
		const bool					  steady = earlier.has_value() && itemViews.view(*earlier).wantedFrame + 1 >= frameIndex;
		wantView(templateId, turnQuanta, levels.reference, levels.reference, false);
		if (steady) {
			wantView(templateId, turnQuanta, wanted, levels.reference, false);
		}
		// Drawn on the CPU, so a view built for the ghost alone (Built) draws as well as one on the GPU.
		const auto drawable = [&](uint8_t level) -> std::optional<uint32_t> {
			const std::optional<uint32_t> slot = itemViews.findView(templateId, turnQuanta, level);
			if (!slot.has_value() || (itemViews.view(*slot).state != ViewState::Ready && itemViews.view(*slot).state != ViewState::Built)) {
				return std::nullopt;
			}
			return slot;
		};
		std::optional<uint32_t> slot = drawable(wanted);
		if (!slot.has_value()) {
			slot = drawable(levels.reference);
		}
		if (!slot.has_value()) {
			return nullptr;
		}
		itemViews.view(*slot).drawnFrame = frameIndex;
		return &viewSlots[*slot].mesh;
	}

	std::optional<InstancedEntityRenderer::CachedView> InstancedEntityRenderer::cachedView(uint32_t templateId, uint32_t turnQuanta, uint8_t level) const {
		const std::optional<uint32_t> slot = itemViews.findView(templateId, turnQuanta, level);
		if (!slot.has_value()) {
			return std::nullopt;
		}
		const ViewRecord& record = itemViews.view(*slot);
		return CachedView{
			.state = record.state,
			.revision = record.revision,
			.mesh = record.state == ViewState::Ready || record.state == ViewState::Built ? &viewSlots[*slot].mesh : nullptr,
		};
	}

	void InstancedEntityRenderer::prepareFirstViews(const std::vector<assets::DepthSortItem>& items, float screenPixelsPerMeter) {
		struct Job {
			uint32_t					   slot = 0;
			uint32_t					   templateId = 0;
			const assets::AssetDefinition* def = nullptr;
			uint32_t					   turnQuanta = 0;
			uint8_t						   level = 0;
		};
		std::vector<Job>			 jobs;
		std::unordered_set<uint32_t> seenLayouts;
		for (const assets::DepthSortItem& item : items) {
			const assets::ItemLayout* layout = item.upright->itemLayout;
			if (layout == nullptr || !itemViews.readable(item.upright->layoutGeneration) || !seenLayouts.insert(layout->id).second) {
				continue;
			}
			const TemplateLevels&		   levels = levelsOf(layout->templateId);
			const assets::AssetDefinition* def = assets::AssetRegistry::Get().templateRecord(layout->templateId).def;
			for (const uint8_t level : {levels.reference, assets::detailLevelFor(levels.densities, screenPixelsPerMeter)}) {
				const auto [slot, isNew] = itemViews.viewSlot(layout->templateId, layout->turnQuanta, level, level == levels.reference, frameIndex);
				itemViews.view(slot).streamWanted = true;
				if (isNew) {
					jobs.push_back({.slot = slot, .templateId = layout->templateId, .def = def, .turnQuanta = layout->turnQuanta, .level = level});
				}
			}
		}
		if (jobs.empty()) {
			return;
		}
		viewSlots.resize(std::max<size_t>(viewSlots.size(), itemViews.slotBound()));
		std::vector<assets::ItemView> built(jobs.size());
		{
			foundation::TaskPool pool;
			pool.parallelFor(0, jobs.size(), 1, [&](size_t first, size_t last) {
				for (size_t i = first; i < last; ++i) {
					built[i] = buildView(jobs[i].def, jobs[i].templateId, jobs[i].turnQuanta, jobs[i].level);
				}
			});
		}
		for (size_t i = 0; i < jobs.size(); ++i) {
			installView(jobs[i].slot, std::move(built[i]));
		}
		LOG_DEBUG(Engine, "Built %zu item views for one frame on the task pool", jobs.size());
	}

	void InstancedEntityRenderer::emitAnimated(
		const assets::Upright&			 upright,
		const cedar::TessellatedMesh* mesh,
		glm::vec2 position, const assets::RenderFrame& frame,
		uint32_t& animVertexBase
	) {
		const auto& xforms = *upright.partTransforms;
		const bool	hasMeshColors = mesh->hasColors();

		// Copy the template verts, then deform each part's range by its transform.
		thread_local std::vector<cedar::Vec2> animVerts;
		animVerts.assign(mesh->vertices.begin(), mesh->vertices.end());
		for (size_t k = 0; k < mesh->parts.size() && k < xforms.size(); ++k) {
			const auto&	   part = mesh->parts[k];
			const uint32_t end = std::min<uint32_t>(part.vertexStart + part.vertexCount, static_cast<uint32_t>(animVerts.size()));
			for (uint32_t i = part.vertexStart; i < end; ++i) {
				const glm::vec2 r = xforms[k].apply({animVerts[i].x, animVerts[i].y});
				animVerts[i] = {r.x, r.y};
			}
		}

		const assets::InstanceTransform transform(position, upright.rotation, upright.scale);
		for (size_t i = 0; i < animVerts.size(); ++i) {
			animVertices.push_back(frame.toScreen(transform.toWorld({animVerts[i].x, animVerts[i].y})));
			if (hasMeshColors) {
				const auto& mc = mesh->colors[i];
				animColors.emplace_back(
					mc.r * upright.colorTint.r, mc.g * upright.colorTint.g, mc.b * upright.colorTint.b, mc.a * upright.colorTint.a
				);
			} else {
				animColors.emplace_back(upright.colorTint.r, upright.colorTint.g, upright.colorTint.b, upright.colorTint.a);
			}
		}
		for (const auto idx : mesh->indices) {
			animIndices.push_back(static_cast<uint16_t>(animVertexBase + idx));
		}
		animVertexBase += static_cast<uint32_t>(animVerts.size());
	}

	cedar::Primitives::IndexRange InstancedEntityRenderer::figureRange(const assets::Upright& upright) {
		const assets::FigureMesh& mesh = *upright.figureMesh;
		if (mesh.carry.has_value() && upright.figureSlice == assets::EntitySprite::kUnderCarried) {
			return {.first = 0, .count = mesh.carry->indexCount};
		}
		const auto indexCount = static_cast<uint32_t>(mesh.mesh.indices.size());
		if (mesh.carry.has_value() && upright.figureSlice == assets::EntitySprite::kOverCarried) {
			return {.first = mesh.carry->indexCount, .count = indexCount - mesh.carry->indexCount};
		}
		if (upright.figureSlice >= mesh.slices.size()) {
			return {.first = 0, .count = indexCount};
		}
		const assets::FigureSlice& slice = mesh.slices[upright.figureSlice];
		return {.first = slice.firstIndex, .count = slice.indexCount};
	}

	const cedar::InstancedMeshHandle& InstancedEntityRenderer::figureHandle(const assets::FigureMesh& mesh, LevelStats& levelStats) {
		const auto [found, added] = figureSlots.try_emplace(mesh.number);
		FigureSlot& slot = found->second;
		slot.lastDrawnFrame = frameIndex;
		if (added) {
			slot.handle = cedar::Primitives::uploadInstancedMesh(mesh.mesh, 1);
			slot.bytes = meshBytes(mesh.mesh, 1);
			++levelStats.figureUploads;
			if (!slot.handle.isValid()) {
				LOG_ERROR(Engine, "A figure's mesh of %zu vertices failed to upload; it is not drawn", mesh.mesh.vertices.size());
			}
		}
		return slot.handle;
	}

	void InstancedEntityRenderer::settleLevel(uint32_t templateId, TemplateLevels& levels, LevelStats& levelStats) {
		levels.frame = frameIndex;
		const uint8_t wanted = assets::detailLevelFor(levels.densities, levelStats.screenPixelsPerMeter);
		want(templateId, levels.reference); // the fallback of last resort
		want(templateId, wanted);

		const std::optional<uint8_t> level = assets::nearestReadyLevel(levels.readyMask, wanted);
		levels.drawSlot = level.has_value() ? slotIndex(templateId, *level) : kNoSlot;
		levels.use = kNoUse;
		if (!level.has_value()) {
			return;
		}
		MeshSlot& slot = meshSlots[levels.drawSlot];
		slot.lastDrawnFrame = frameIndex;
		levels.boundsMin = slot.boundsMin;
		levels.boundsMax = slot.boundsMax;
		levels.radius = slot.radius;
		if (!levels.densities.empty()) {
			levels.use = useOf(levelStats.uses, levels.densities[*level]);
		}
	}

	void InstancedEntityRenderer::drawOutlinePieces(size_t first, size_t count, const assets::RenderContext& ctx) {
		const SelectionOutline& outline = selectionOutline;
		const cedar::Color color{outline.rgba.r, outline.rgba.g, outline.rgba.b, outline.rgba.a};
		const glm::vec2			outlineOrigin = ctx.frame.origin(outline.origin);
		const auto				toScreen = [&](cedar::Vec2 point) { return ctx.frame.toScreen(glm::vec2{point.x, point.y} + outlineOrigin); };
		for (size_t index = first; index < first + count; ++index) {
			const SelectionOutline::Piece& piece = outline.pieces[index];
			for (const std::vector<cedar::Vec2>& line : piece.lines) {
				const size_t points = line.size();
				if (points < 2) {
					continue;
				}
				const size_t segments = piece.closed ? points : points - 1;
				for (size_t i = 0; i < segments; ++i) {
					const cedar::Vec2 from = toScreen(line[i]);
					const cedar::Vec2 to = toScreen(line[(i + 1) % points]);
					cedar::Primitives::drawLine(cedar::Primitives::LineArgs{
						.start = from, .end = to, .style = {.color = color, .width = outline.widthPx}, .id = "sel-outline", .key = 0
					});
				}
				// Filled dot per vertex for round joins (drawLine has butt caps); an open line's last end too.
				for (size_t i = 0; i < points; ++i) {
					cedar::Primitives::drawCircle(cedar::Primitives::CircleArgs{
						.center = toScreen(line[i]), .radius = outline.widthPx * 0.5F, .style = {.fill = color}, .id = "sel-join", .key = 0
					});
				}
			}
		}
		cedar::Primitives::flush(); // draw at this sorted position
	}

	void InstancedEntityRenderer::emitSorted(
		const std::vector<assets::DepthSortItem>& items,
		uint32_t								   stripUprights,
		const assets::RenderContext&			   ctx,
		RenderStats&							   stats,
		UploadBudget&							   uploads,
		WallViews&								   walls
	) {
		// GL state note: Primitives::drawInstanced() sets up its own GL state internally,
		// so we don't need to carry state from the baked path here.
		// NOTE: do NOT early-out on items.empty(). A selectable static below the tall-occluder
		// height (small rock/bush) is drawn by the baked path, so `items` can be empty while a
		// selection outline still needs stroking; the loop no-ops and the trailing outline draw runs.

		const assets::RenderFrame&			 frame = ctx.frame;
		const float							 scale = frame.scale();
		const cedar::Primitives::WorldCamera camera = frame.camera();

		++frameIndex;
		animVertices.clear();
		animColors.clear();
		animIndices.clear();
		uint32_t animVertexBase = 0;

		followSources();

		// Take what the level builders finished and upload it within budget first, so the walk below
		// draws every level that is ready: a level other than the reference first wanted in this
		// frame's walk draws from a later frame, and its template draws the nearest ready level until
		// then. A reference level uploads in the walk, the first time its template is drawn. A view's
		// replacement after a view config change takes its place here, before anything draws it.
		collectAndUpload(uploads);
		wantReplacements();
		// The first frame wants a view for every item in sight at once.
		if (frameIndex == 1) {
			prepareFirstViews(items, scale);
		}

		// The items were gathered before this, so every template they name has an id the registry
		// has handed out, and every slot the walk can draw is below this bound.
		const uint32_t		   slotBound = (assets::AssetRegistry::Get().templateCount() + 1) * static_cast<uint32_t>(assets::kMaxDetailLevels);
		LevelStats			   levelStats{.screenPixelsPerMeter = scale};
		const int		  shownWidth = frame.viewportWidth();
		const int		  shownHeight = frame.viewportHeight();
		const cedar::Vec2 screenOffset{
			(0.0F - frame.cameraPosition().x) * scale + static_cast<float>(shownWidth) * 0.5F,
			(0.0F - frame.cameraPosition().y) * scale + static_cast<float>(shownHeight) * 0.5F
		};
		// The strips' planner mesh ids go on from the template slots, and stripUprights bounds them: a layout numbers
		// its every strip at its first strip in the stream, where a whole item of it is (the gather keeps or culls an
		// item's strips together), and a wall graph numbers only the stretch of its strips the stream holds, never its
		// whole cut. So the count grows only with the strips in view (rotatable-placed-items 9.2, walls-with-height 8.3).
		planner.beginFrame(shownWidth, shownHeight, slotBound + stripUprights);
		uint32_t nextStripMesh = slotBound;
		runCount = 0;

		// The outline's pieces and their boxes on the screen, padded by the line's half width.
		outlineAnchors.clear();
		outlineBoxes.clear();
		const cedar::Vec2 outlineOrigin = frame.origin(selectionOutline.origin);
		if (selectionOutline.valid) {
			const float pad = selectionOutline.widthPx * 0.5F;
			for (const SelectionOutline::Piece& piece : selectionOutline.pieces) {
				ScreenBox box{.min = {std::numeric_limits<float>::max(), std::numeric_limits<float>::max()},
							  .max = {std::numeric_limits<float>::lowest(), std::numeric_limits<float>::lowest()}};
				for (const std::vector<cedar::Vec2>& line : piece.lines) {
					for (const cedar::Vec2& point : line) {
						const cedar::Vec2 pixel = ((point + outlineOrigin) * scale) + screenOffset;
						box.min = {std::min(box.min.x, pixel.x - pad), std::min(box.min.y, pixel.y - pad)};
						box.max = {std::max(box.max.x, pixel.x + pad), std::max(box.max.y, pixel.y + pad)};
					}
				}
				outlineAnchors.push_back(piece.anchorY + outlineOrigin.y);
				outlineBoxes.push_back(box);
			}
		}
		outlineCursor.begin(outlineAnchors, outlineBoxes, selectionOutline.behindOwner);

		// One ranged draw of `strips` consecutive depth strips of a view, from the run's strip on.
		auto drawStrips = [&](Run& run, uint32_t strips) {
			ViewSlot&  view = viewSlots[run.view];
			const auto count = static_cast<uint32_t>(run.instances.size());
			if (itemViews.view(run.view).state == ViewState::Ready && count > view.capacity) {
				uint32_t capacity = view.capacity;
				while (capacity < count) {
					capacity *= 2;
				}
				view.handle = cedar::Primitives::uploadInstancedMesh(view.mesh, capacity);
				view.capacity = capacity;
				if (!view.handle.isValid()) {
					LOG_ERROR(Engine, "Item view %u failed to grow to %u instances; it is dropped", run.view, capacity);
					view = ViewSlot{};
					itemViews.setState(run.view, ViewState::Failed);
				}
			}
			if (itemViews.view(run.view).state != ViewState::Ready) {
				return;
			}
			const assets::ViewStrip& first = view.strips[run.strip];
			const assets::ViewStrip& last = view.strips[run.strip + strips - 1];
			const uint32_t			 indices = last.firstIndex + last.indexCount - first.firstIndex;
			cedar::Primitives::drawInstanced(view.handle, run.instances.data(), count, camera, {.first = first.firstIndex, .count = indices});
			stats.uprightDrawCalls++;
			stats.itemDrawCalls++;
			stats.uprightTriangles += count * (indices / 3);
		};

		// drawInstanced draws immediately; the CPU triangle batch only draws when the
		// BatchRenderer is flushed. To keep depth order we draw every open run before an
		// interleaving animated entity (so the runs sit behind it), and force the anim batch
		// out (drawTriangles + flush) before the next instanced entity opens or joins a run
		// (so the anim sits behind it). Only one of the two kinds is ever pending at a time.
		auto flushRuns = [&]() {
			const std::span<const uint32_t> closing = planner.close();
			for (const uint32_t index : closing) {
				Run& run = runs[index];
				if (run.view != kNotAView) {
					run.itemsApart = !itemViews.frameOf(run.layout).itemsMeet;
				}
			}
			spanRuns(planner, closing, runs, runSpans);
			for (const RunSpan& span : runSpans) {
				Run& run = runs[closing[span.first]];
				if (run.wallGraph != assets::kNotAWall) {
					const WallStripsDrawn drawn = walls.drawStrips(run.wallGraph, run.strip, span.count, camera, run.wallPosition);
					stats.uprightTriangles += drawn.triangles;
					stats.uprightDrawCalls += drawn.draws;
					for (uint32_t i = 0; i < span.count; ++i) {
						runs[closing[span.first + i]].instances.clear();
					}
					continue;
				}
				if (run.view != kNotAView) {
					drawStrips(run, span.count);
					for (uint32_t i = 0; i < span.count; ++i) {
						runs[closing[span.first + i]].instances.clear();
					}
					continue;
				}
				MeshSlot&  slot = meshSlots[run.slot];
				const auto count = static_cast<uint32_t>(run.instances.size());
				if (slot.state == SlotState::Ready && count > slot.capacity) {
					uint32_t capacity = slot.capacity;
					while (capacity < count) {
						capacity *= 2;
					}
					slot.handle = cedar::Primitives::uploadInstancedMesh(*slot.mesh(), capacity);
					slot.capacity = capacity;
					if (!slot.handle.isValid()) {
						// Its template settles on another ready level from the next frame.
						LOG_ERROR(Engine, "Mesh slot %u failed to grow to %u instances; that level is dropped", run.slot, capacity);
						release(run.slot, SlotState::Failed);
					}
				}
				if (slot.state == SlotState::Ready) {
					cedar::Primitives::drawInstanced(slot.handle, run.instances.data(), count, camera);
					stats.uprightDrawCalls++;
					stats.uprightTriangles += count * slot.triangles;
				}
				run.instances.clear();
			}
		};

		auto flushAnim = [&]() {
			if (animIndices.empty()) {
				return;
			}
			stats.uprightDrawCalls++;
			// The batch renderer draws each submitted triangle as two (a quad with a repeated
			// corner) and counts it so; match that or this undercounts against the total.
			stats.uprightTriangles += static_cast<uint32_t>(animIndices.size() / 3) * 2;
			cedar::Primitives::drawTriangles(cedar::Primitives::TrianglesArgs{
				.vertices = animVertices.data(),
				.indices = animIndices.data(),
				.vertexCount = animVertices.size(),
				.indexCount = animIndices.size(),
				.colors = animColors.data()
			});
			cedar::Primitives::flush(); // draw now, at this sorted position
			animVertices.clear();
			animColors.clear();
			animIndices.clear();
			animVertexBase = 0;
		};

		// The outline pieces due before an upright at `anchorY` (OutlineCursor), stroked and flushed now, so
		// everything at or behind their depth draws first and everything nearer draws after, occluding them.
		auto injectOutline = [&](float anchorY, const std::optional<ScreenBox>& box, bool ownStrip) {
			const size_t first = outlineCursor.drawnSoFar();
			const size_t count = outlineCursor.before(anchorY, box, ownStrip);
			if (count == 0) {
				return;
			}
			flushRuns();
			flushAnim();
			drawOutlinePieces(first, count, ctx);
		};

		// One walk of the stream: each upright is classified, bounded on the screen by the level its
		// template draws this frame, and placed in a run as it comes.
		for (const assets::DepthSortItem& item : items) {
			fetchAhead(items, item);
			const assets::Upright& upright = *item.upright;

			// A wall's depth strip: drawn as an index range of its graph's view, placed like any instanced entity with
			// the strip as its mesh (walls-with-height 8.3).
			if (upright.wallGraph != assets::kNotAWall) {
				if (upright.wallGraph >= wallFrames.size()) {
					wallFrames.resize(upright.wallGraph + 1);
				}
				WallFrame& wall = wallFrames[upright.wallGraph];
				if (wall.frame != frameIndex) {
					// The graph's strips in the stream, in the stored order, ascending anchor, as the stream brings them, so
					// each strip ranks after the strips of its graph it shares cells with and stays in their layer.
					const WallStripStretch streamed = walls.streamedStrips(upright.wallGraph);
					wall.frame = frameIndex;
					wall.firstStrip = streamed.first;
					wall.firstMesh = nextStripMesh;
					planner.reserveOrders(wall.firstMesh, streamed.count);
					nextStripMesh += streamed.count;
				}
				const WallViewStrip* strip = walls.strip(upright.wallGraph, upright.strip);
				if (strip == nullptr) {
					continue;
				}
				// The drawn view's own box: strokes held at a width in pixels reach further at a coarser level.
				const cedar::Vec2 position = item.position;
				const float		  rotation = walls.drawnTurn(upright.wallGraph);
				const TurnedBox	  box = turnedBox({strip->range.minX, strip->range.minY}, {strip->range.maxX, strip->range.maxY}, rotation);
				const cedar::Vec2 pixelMin = ((position + box.low) * scale) + screenOffset;
				const cedar::Vec2 pixelMax = ((position + box.high) * scale) + screenOffset;
				if (pixelMax.x < 0.0F || pixelMax.y < 0.0F || pixelMin.x > static_cast<float>(shownWidth) || pixelMin.y > static_cast<float>(shownHeight)) {
					continue; // a graph in view is drawn by the strips of it in view
				}
				const bool small = std::max(pixelMax.x - pixelMin.x, pixelMax.y - pixelMin.y) <= kUnorderedFootprintPixels;
				injectOutline(item.anchorY, ScreenBox{.min = pixelMin, .max = pixelMax}, false);

				flushAnim(); // draw any pending anim behind this strip
				// Unsigned, so a strip north of the stretch fails this too: either would take another graph's mesh id.
				assert(
					upright.strip - wall.firstStrip < walls.streamedStrips(upright.wallGraph).count &&
					"a wall strip outside the stretch of its graph the frame streamed"
				);
				const uint32_t runIndex =
					planner.place(wall.firstMesh + (upright.strip - wall.firstStrip), planner.cellsOf(pixelMin, pixelMax), small);
				if (runIndex == runCount) {
					if (runCount == runs.size()) {
						runs.emplace_back();
					}
					Run& run = runs[runCount++];
					run.view = kNotAView;
					run.wallGraph = upright.wallGraph;
					run.wallChunk = strip->chunk;
					run.strip = upright.strip;
					run.wallPosition = position;
				}
				runs[runIndex].instances.emplace_back(position, rotation, 1.0F, cedar::Color{1.0F, 1.0F, 1.0F, 1.0F});
				continue;
			}

			// A parts item's depth strip: drawn as an index range of its view, placed like any instanced entity
			// with the strip as its mesh (rotatable-placed-items 9.2).
			if (upright.itemLayout != nullptr) {
				if (!itemViews.readable(upright.layoutGeneration)) {
					continue; // made before a registry clear, which freed its layout
				}
				const assets::ItemLayout& layout = *upright.itemLayout;
				LayoutFrame*			  settled = nullptr;
				if (itemViews.settle(layout, frameIndex, nextStripMesh, settled)) {
					settled->view = settleView(layout.templateId, layout.turnQuanta, levelStats.screenPixelsPerMeter, true);
					const TemplateLevels& levels = levelsOf(layout.templateId);
					if (settled->view != kNotAView) {
						ItemViewIndex::measure(*settled, viewSlots[settled->view].strips);
						if (!levels.densities.empty()) {
							settled->levelUse = useOf(levelStats.viewUses, levels.densities[itemViews.view(settled->view).level]);
						}
					}
					// In the stored order, ascending anchor, as the stream brings them, so each strip ranks after
					// the strips of its item it shares cells with and stays in their layer.
					planner.reserveOrders(settled->firstMesh, static_cast<uint32_t>(layout.layout.strips.size()));
				}
				// Strip 0 has the item's least anchor, so it comes first of its strips, and the gather keeps or culls
				// an item's strips together by its position: once an item.
				if (upright.strip == 0) {
					ItemViewIndex::noteItem(*settled, item.position);
					if (settled->levelUse != kNoLevelUse) {
						++levelStats.viewUses[settled->levelUse].instances;
					}
				}
				if (settled->view == kNotAView || upright.strip >= viewSlots[settled->view].strips.size() ||
					viewSlots[settled->view].strips[upright.strip].indexCount == 0) {
					continue;
				}
				// The drawn view's own box: after a view config change the old view draws until its replacement is up.
				const assets::ViewStrip& box = viewSlots[settled->view].strips[upright.strip];
				const cedar::Vec2	 position = item.position;
				const TurnedBox		 turned = turnedBox({box.minX, box.minY}, {box.maxX, box.maxY}, upright.rotation);
				const cedar::Vec2	 pixelMin = ((position + turned.low) * scale) + screenOffset;
				const cedar::Vec2	 pixelMax = ((position + turned.high) * scale) + screenOffset;
				const bool				 small = std::max(pixelMax.x - pixelMin.x, pixelMax.y - pixelMin.y) <= kUnorderedFootprintPixels;
				injectOutline(
					item.anchorY, ScreenBox{.min = pixelMin, .max = pixelMax},
					&layout == selectionOutline.itemLayout && position == selectionOutline.itemPosition + outlineOrigin
				);

				flushAnim(); // draw any pending anim behind this strip
				const uint32_t runIndex = planner.place(settled->firstMesh + upright.strip, planner.cellsOf(pixelMin, pixelMax), small);
				if (runIndex == runCount) {
					if (runCount == runs.size()) {
						runs.emplace_back();
					}
					Run& run = runs[runCount++];
					run.view = settled->view;
					run.wallGraph = assets::kNotAWall;
					run.layout = layout.id;
					run.strip = upright.strip;
				}
				runs[runIndex].instances.emplace_back(position, upright.rotation, 1.0F, upright.colorTint);
				stats.entities++;
				continue;
			}

			// A skeleton figure: its own mesh at its pose, one draw at its sorted position.
			if (upright.figureMesh != nullptr) {
				injectOutline(item.anchorY, std::nullopt, false);
				flushRuns(); // draw the open runs behind this figure
				flushAnim();
				const cedar::Primitives::IndexRange range = figureRange(upright);
				const cedar::InstanceData			instance(item.position, upright.rotation, 1.0F, cedar::Color{1.0F, 1.0F, 1.0F, 1.0F});
				cedar::Primitives::drawInstanced(figureHandle(*upright.figureMesh, levelStats), &instance, 1, camera, range);
				stats.entities++;
				stats.uprightDrawCalls++;
				stats.uprightTriangles += range.count / 3;
				// A seated figure is a record a slice, and one figure.
				levelStats.figuresDrawn += upright.figureSlice == assets::EntitySprite::kWholeFigure || upright.figureSlice == assets::EntitySprite::kUnderCarried ||
												   upright.figureSlice == 0
											   ? 1
											   : 0;
				levelStats.figureTriangles += range.count / 3;
				continue;
			}

			const uint32_t		   templateId = upright.templateId;
			TemplateLevels&		   levels =
				  templateId < templateLevels.size() && templateLevels[templateId].resolved ? templateLevels[templateId] : levelsOf(templateId);
			const cedar::TessellatedMesh* templateMesh = levels.mesh;
			if (templateMesh == nullptr) {
				continue;
			}
			if (upright.isAnimated && !templateMesh->parts.empty()) {
				injectOutline(item.anchorY, std::nullopt, false);
				// Animated entities carry per-part transforms; they can't be GPU-instanced
				// (each has unique deformed geometry), so emit them on the CPU triangle path.
				flushRuns(); // draw the open runs behind this actor
				// Keep the CPU batch inside the 16-bit index space.
				if (animVertexBase + static_cast<uint32_t>(templateMesh->vertices.size()) > 65535U) {
					flushAnim();
				}
				emitAnimated(upright, templateMesh, item.position, frame, animVertexBase);
				stats.entities++;
				continue;
			}

			if (levels.frame != frameIndex) {
				settleLevel(templateId, levels, levelStats);
			}
			if (levels.drawSlot == kNoSlot) {
				continue;
			}
			if (levels.use != kNoUse) {
				++levelStats.uses[levels.use].instances;
			}

			// The shader places a vertex at position + rotate(vertex * scale).
			const cedar::Vec2 position = item.position;
			cedar::Vec2	   worldMin;
			cedar::Vec2	   worldMax;
			if (upright.rotation == 0.0F) {
				const cedar::Vec2 a = levels.boundsMin * upright.scale;
				const cedar::Vec2 b = levels.boundsMax * upright.scale;
				worldMin = position + cedar::Vec2{std::min(a.x, b.x), std::min(a.y, b.y)};
				worldMax = position + cedar::Vec2{std::max(a.x, b.x), std::max(a.y, b.y)};
			} else {
				const float r = levels.radius * std::abs(upright.scale);
				worldMin = position - cedar::Vec2{r, r};
				worldMax = position + cedar::Vec2{r, r};
			}
			const cedar::Vec2 pixelMin = (worldMin * scale) + screenOffset;
			const cedar::Vec2 pixelMax = (worldMax * scale) + screenOffset;
			const bool			   small = std::max(pixelMax.x - pixelMin.x, pixelMax.y - pixelMin.y) <= kUnorderedFootprintPixels;
			injectOutline(item.anchorY, ScreenBox{.min = pixelMin, .max = pixelMax}, false);

			flushAnim(); // draw any pending anim behind this entity
			const uint32_t slot = levels.drawSlot;
			const uint32_t r = planner.place(slot, planner.cellsOf(pixelMin, pixelMax), small);
			if (r == runCount) {
				if (runCount == runs.size()) {
					runs.emplace_back();
				}
				Run& run = runs[runCount++];
				run.slot = slot;
				run.view = kNotAView;
				run.wallGraph = assets::kNotAWall;
			}
			runs[r].instances.emplace_back(position, upright.rotation, upright.scale, upright.colorTint);
			stats.entities++;
		}

		flushRuns();
		flushAnim();
		stats.uprightOverlapSplits += planner.splits();
		const size_t firstLeft = outlineCursor.drawnSoFar();
		if (const size_t left = outlineCursor.remaining(); left > 0) {
			drawOutlinePieces(firstLeft, left, ctx); // frontmost: drawn last, on top of everything
		}

		std::erase_if(figureSlots, [this](const auto& entry) { return entry.second.lastDrawnFrame != frameIndex; });
		for (const auto& [number, slot] : figureSlots) {
			levelStats.figureBytes += slot.bytes;
		}

		levelBuilder.endFrame();
		viewBuilder.endFrame();
		const auto byDensity = [](const LevelStats::Use& left, const LevelStats::Use& right) { return left.pixelsPerMeter < right.pixelsPerMeter; };
		std::sort(levelStats.uses.begin(), levelStats.uses.end(), byDensity);
		std::sort(levelStats.viewUses.begin(), levelStats.viewUses.end(), byDensity);
		levelStats.pendingRequests = static_cast<uint32_t>(levelBuilder.pending() + viewBuilder.pending() + uploadQueue.size());
		lastLevelStats = std::move(levelStats);
		evictStale();
	}

} // namespace worldview
