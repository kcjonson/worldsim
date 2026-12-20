#include "MarkMarkers.h"

#include <assets/AssetMarks.h>
#include <assets/AssetRegistry.h>
#include <assets/placement/InstanceTransform.h>
#include <assets/placement/PlacementExecutor.h>
#include <predicates/Predicates.h>
#include <ecs/InventoryMass.h>
#include <ecs/WorldSource.h>
#include <ecs/components/Appearance.h>
#include <theme/Theme.h>
#include <theme/Tokens.h>

#include <cedar/primitives/Primitives.h>
#include <glm/geometric.hpp>
#include <sitka/icons/IconService.h>
#include <sitka/theme/Theme.h>

#include <algorithm>
#include <cctype>
#include <cstddef>
#include <limits>
#include <variant>
#include <vector>

namespace world_sim {

	namespace {
		namespace tokens = ::theme::tokens::theme;

		// Over the entities, the visibility cover and the blocked markers, under the selection indicator and the ui.
		constexpr int32_t kBadgeKey = 98;
		constexpr int32_t kIconKey = 99;
		constexpr int32_t kReasonKey = 102;
		constexpr float	  kRadiusUiPx = 14.0F;
		constexpr float	  kIconUiPx = 20.0F;
		constexpr float	  kRimUiPx = 2.0F;
		// Between the thing's top and the badge's lower edge, so it never covers the thing's art.
		constexpr float kGapUiPx = 4.0F;
		constexpr float kReasonTextScale = 0.75F;
		constexpr float kReasonPaddingUiPx = 4.0F;
		constexpr float kFontBaseSize = 16.0F;
		// The match a mark's place keeps with the placed thing's: its key is a 0.1 m cell, the thing's point exact.
		constexpr float kResolveMeters = 0.1F;

		// While an order tool is on, how much of their colour the other kinds' marks keep.
		constexpr float kOtherKindAlpha = 0.5F;
		// A pending change: the dash round its rim, and how much of the kind's colour a badge to be placed fills with.
		constexpr float kDashUiPx = 4.0F;
		constexpr float kPreviewPlateAlpha = 0.45F;
		// The drag's rectangle, under the badges: its outline and how much of the tool's colour fills it.
		constexpr int32_t kRectangleKey = 97;
		constexpr float	  kRectangleFillAlpha = 0.08F;
		// The count, right of and below the pointer, clear of the cursor, over the badges.
		constexpr float	  kCountOffsetUiPx = 18.0F;
		constexpr float	  kCountTextScale = 0.9F;
		constexpr float	  kCountPaddingUiPx = 6.0F;
		constexpr int32_t kCountKey = 104;


		[[nodiscard]] glm::vec4 vec4Of(cedar::Color color) { return {color.r, color.g, color.b, color.a}; }

		[[nodiscard]] cedar::Color withAlpha(cedar::Color color, float alpha) {
			color.a *= alpha;
			return color;
		}

		// A badge with a pending change: a disc with a dashed rim, drawn as a rect rounded to a circle, since a circle's
		// border draws no dashes.
		void drawPendingBadge(cedar::Vec2 centre, float radius, cedar::Color plate, cedar::Color rim, float rimWidth, float uiScale, const char* id) {
			const float dash = kDashUiPx * uiScale;
			cedar::Primitives::drawRect({
				.bounds = {centre.x - radius, centre.y - radius, 2.0F * radius, 2.0F * radius},
				.style =
					{.fill = plate,
					 .border =
						 cedar::BorderStyle{
							 .color = rim,
							 .width = rimWidth,
							 .cornerRadius = radius,
							 .dash = cedar::DashPattern{.dash = dash, .gap = dash},
						 }},
				.id = id,
				.key = kBadgeKey,
			});
		}

		[[nodiscard]] std::string badgeId(const ecs::PlaceKey& key) {
			return "mark-badge-" + std::to_string(key.column) + "-" + std::to_string(key.row) + "-" + std::to_string(key.defNameId);
		}
	} // namespace

	std::string markWaitReason(ecs::MarkWait wait, std::string_view toolType) {
		switch (wait) {
			case ecs::MarkWait::None:
				return {};
			case ecs::MarkWait::Unseen:
				return "Not seen";
			case ecs::MarkWait::NeedsTool:
				return toolType.empty() ? "Needs a tool" : "Needs: " + std::string(toolType);
			case ecs::MarkWait::NotRipe:
				return "Not ripe";
			case ecs::MarkWait::Unreachable:
				return "Can't reach";
		}
		return {};
	}

	bool markBadgeShows(
		const assets::AssetDefinition* def, std::string_view kind, float drawnHeight, const world::WorldCamera& camera, float pixelsPerMeter
	) {
		return def == nullptr || !assets::ownMarkReads(*def, kind, camera.worldDistanceToScreen(drawnHeight, pixelsPerMeter));
	}

	const MarkMarkers::Top*
	MarkMarkers::thingTop(const ecs::PlaceKey& target, world::WorldPoint position, uint32_t defNameId, const RenderArgs& args) {
		const uint64_t placementRevision = args.placement.indexRevision();
		const uint64_t spawnRevision = args.world.revisionOf<ecs::Appearance>();
		const auto	   cached = tops.find(target);
		if (cached != tops.end() && cached->second.placementRevision == placementRevision && cached->second.spawnRevision == spawnRevision) {
			return cached->second.offset.has_value() ? &cached->second : nullptr;
		}
		assets::AssetRegistry& registry = assets::AssetRegistry::Get();
		const std::string&	   defName = registry.getDefName(defNameId);
		Top top{.placementRevision = placementRevision, .spawnRevision = spawnRevision, .badgeId = badgeId(target)};
		std::optional<assets::PlacedEntity> found;
		for (const assets::PlacementExecutor::PlacedHit& hit : args.placement.placedNear(position, kResolveMeters)) {
			if (hit.entity->defName == defName && ecs::placeKey(hit.entity->point, defNameId) == target) {
				found = *hit.entity;
				break;
			}
		}
		if (!found.has_value()) {
			std::vector<ecs::SpawnedHarvestable> spawned;
			ecs::spawnedHarvestablesIn(args.world, registry, position + glm::dvec2(-kResolveMeters), glm::dvec2(2.0 * kResolveMeters), spawned);
			for (ecs::SpawnedHarvestable& each : spawned) {
				if (each.placed.defName == defName && ecs::placeKey(each.placed.point, defNameId) == target) {
					each.placed.templateId = registry.templateId(defName, each.placed.traits);
					found = std::move(each.placed);
					top.spawned = true;
					break;
				}
			}
		}
		if (found.has_value()) {
			const assets::PlacedEntity& thing = *found;
			top.templateId = thing.templateId;
			top.scale = thing.scale;
			top.rotation = thing.rotation;
			const bool sameDrawing = cached != tops.end() && cached->second.offset.has_value() &&
									 cached->second.templateId == thing.templateId && cached->second.scale == thing.scale &&
									 cached->second.rotation == thing.rotation;
			if (sameDrawing) {
				top.highest = cached->second.highest;
				top.lowest = cached->second.lowest;
			} else if (const assets::AssetSilhouette* silhouette = registry.getSilhouette(thing.templateId);
					   silhouette != nullptr && silhouette->valid) {
				// The silhouette's highest and lowest points as drawn, from the thing's point: its rings turned and
				// scaled as the renderers place it.
				const assets::InstanceTransform drawn({0.0F, 0.0F}, thing.rotation, thing.scale);
				float							highest = std::numeric_limits<float>::max();
				float							lowest = std::numeric_limits<float>::lowest();
				for (const geometry::Ring& ring : silhouette->rings) {
					for (const geometry::Vec2i64& millimetres : ring) {
						const cedar::Vec2 local = geometry::dequantize(millimetres);
						const float		  y = drawn.toWorld({local.x, local.y}).y;
						highest = std::min(highest, y);
						lowest = std::max(lowest, y);
					}
				}
				if (highest != std::numeric_limits<float>::max()) {
					top.highest = highest;
					top.lowest = lowest;
				}
			}
			// The offset is taken from the mark's place, which the thing's point rounds into.
			top.offset = glm::vec2(0.0F, top.highest) + glm::vec2(world::offset(position, thing.point));
		}
		const auto stored = tops.insert_or_assign(target, top).first;
		return stored->second.offset.has_value() ? &stored->second : nullptr;
	}

	void MarkMarkers::render(const RenderArgs& args) {
		const bool dragging = args.preview != nullptr && args.preview->plan != nullptr;
		if (args.marks.empty() && !dragging) {
			tops.clear();
			return;
		}
		if (topsVersion != args.marks.version()) {
			topsVersion = args.marks.version();
			std::erase_if(tops, [&](const auto& entry) { return !args.marks.marked(entry.first); });
		}
		if (kindColours.size() != args.entries.marks.size()) {
			kindColours.clear();
			for (const assets::MarkEntry& kind : args.entries.marks) {
				kindColours.push_back(*::theme::colorNamed(kind.colour));
			}
		}
		const cedar::Color dark = args.theme.get(tokens::color::bgVoid);
		const cedar::Color waitingPlate = args.theme.get(tokens::color::bgPanelRaised);
		const cedar::Color reasonText = args.theme.get(tokens::color::textBright);

		if (dragging) {
			renderDrag(args);
		}
		// The badges the drag's release would take off, gathered again only when its plan is worked out again.
		if (!dragging) {
			losing.clear();
			losingPlan.reset();
		} else if (losingPlan != args.preview->planRevision) {
			losingPlan = args.preview->planRevision;
			losing.clear();
			if (args.preview->plan->change == OrderChange::Unmark) {
				for (const OrderThing& thing : args.preview->plan->things) {
					losing.push_back(ecs::placeKey(thing.point, thing.defNameId));
				}
				std::ranges::sort(losing);
			}
		}

		const float			   radius = kRadiusUiPx * args.uiScale;
		const float			   iconSize = kIconUiPx * args.uiScale;
		const float			   rimWidth = kRimUiPx * args.uiScale;
		const float			   lift = radius + kGapUiPx * args.uiScale;
		const float			   width = static_cast<float>(args.viewportW);
		const float			   height = static_cast<float>(args.viewportH);
		assets::AssetRegistry& registry = assets::AssetRegistry::Get();
		const ecs::Mark*	   hovered = nullptr;
		cedar::Vec2			   hoveredAt{};
		// Of the marks under the pointer, the one whose anchor (badge, or the thing's point when its own mark stands in)
		// is nearest it, so overlapping canopies read the tree the pointer is closest to.
		float								 hoveredDistance = std::numeric_limits<float>::max();
		std::optional<world::WorldPoint>	 pointerWorld;
		if (args.pointer.has_value()) {
			pointerWorld = args.camera.screenToWorld(args.pointer->x, args.pointer->y, args.viewportW, args.viewportH, args.pixelsPerMeter);
		}
		for (const auto& [target, mark] : args.marks.all()) {
			if (!mark.kind.valid() || mark.kind.index >= args.entries.marks.size()) {
				continue;
			}
			// A creature's mark has no badge yet (WOR-1485).
			const auto* place = std::get_if<ecs::PlaceKey>(&target);
			if (place == nullptr) {
				continue;
			}
			// A kept top is a map lookup; a mark's thing is looked for only once each time the placed chunks change.
			const Top* top = thingTop(*place, mark.position, mark.defNameId, args);
			if (top == nullptr) {
				continue;
			}
			cedar::Vec2 screen = args.camera.worldToScreen(mark.position + *top->offset, args.viewportW, args.viewportH, args.pixelsPerMeter);
			screen.y -= lift;
			const assets::MarkEntry&	   kind = args.entries.marks[mark.kind.index];
			const bool					   waiting = mark.wait != ecs::MarkWait::None;
			const assets::AssetDefinition* def = registry.getDefinition(registry.getDefName(mark.defNameId));
			cedar::Color				   colour = args.theme.get(kindColours[mark.kind.index]);
			if (args.preview != nullptr && !args.preview->tool.cancels() && args.preview->tool.kind != mark.kind) {
				colour.a *= kOtherKindAlpha;
			}
			if (std::ranges::binary_search(losing, *place)) {
				// To be taken off: hollow, the dark plate faint under a dashed rim in the kind's colour. A pending change
				// is not a placed mark, so it shows even where the thing's own mark stands in for the badge.
				if (screen.x >= -radius && screen.y >= -radius && screen.x <= width + radius && screen.y <= height + radius) {
					drawPendingBadge(screen, radius, withAlpha(waitingPlate, kPreviewPlateAlpha), colour, rimWidth, args.uiScale, "mark-badge-losing");
					const std::optional<cedar::FontRenderer::GlyphQuad> icon = args.icons.quad(
						kind.icon, {screen.x - iconSize * 0.5F, screen.y - iconSize * 0.5F}, iconSize, vec4Of(withAlpha(colour, kPreviewPlateAlpha))
					);
					if (icon.has_value()) {
						cedar::Primitives::drawGlyphs(&*icon, 1, kIconKey);
					}
				}
				continue;
			}
			if (!top->spawned && !markBadgeShows(def, kind.id, top->lowest - top->highest, args.camera, args.pixelsPerMeter)) {
				// The thing's own mark stands in for the badge; the pointer over the thing (its silhouette's hit
				// region, as a click selects it) reads why it waits.
				if (waiting && pointerWorld.has_value()) {
					const glm::vec2					thingOffset = *top->offset - glm::vec2(0.0F, top->highest);
					const glm::vec2					fromThing = world::offset(mark.position, *pointerWorld) - thingOffset;
					const assets::InstanceTransform drawn({0.0F, 0.0F}, top->rotation, top->scale);
					const glm::vec2					local = drawn.toLocal(fromThing);
					const geometry::Vec2i64			localMm = geometry::quantize(cedar::Vec2{local.x, local.y});
					const assets::AssetSilhouette*	silhouette = registry.getSilhouette(top->templateId);
					const bool						over =
						silhouette != nullptr && silhouette->valid &&
						std::ranges::any_of(silhouette->hitRegion, [&](const geometry::Ring& ring) {
							return geometry::pointInPolygon(localMm, ring) == geometry::PointInPolygon::Inside;
						});
					const float distance = glm::length(fromThing) * args.camera.worldDistanceToScreen(1.0F, args.pixelsPerMeter);
					if (over && distance < hoveredDistance) {
						hovered = &mark;
						hoveredAt = screen;
						hoveredDistance = distance;
					}
				}
				continue;
			}
			if (screen.x < -radius || screen.y < -radius || screen.x > width + radius || screen.y > height + radius) {
				continue;
			}
			// Ready: the kind's colour fills the plate under a dark icon. Waiting: a dark plate, the kind's colour in
			// the rim and the icon, so the kind still reads and the two never look alike.
			cedar::Primitives::drawCircle(cedar::Primitives::CircleArgs{
				.center = screen,
				.radius = radius,
				.style =
					cedar::CircleStyle{
						.fill = waiting ? waitingPlate : colour,
						.border = cedar::BorderStyle{.color = waiting ? colour : dark, .width = rimWidth}
					},
				.id = top->badgeId.c_str(),
				.key = kBadgeKey,
			});
			const std::optional<cedar::FontRenderer::GlyphQuad> icon =
				args.icons.quad(kind.icon, {screen.x - iconSize * 0.5F, screen.y - iconSize * 0.5F}, iconSize, vec4Of(waiting ? colour : dark));
			if (icon.has_value()) {
				cedar::Primitives::drawGlyphs(&*icon, 1, kIconKey);
			}
			if (waiting && args.pointer.has_value()) {
				const glm::vec2 offset = *args.pointer - glm::vec2(screen.x, screen.y);
				const float distance = glm::length(offset);
				if (distance <= radius && distance < hoveredDistance) {
					hovered = &mark;
					hoveredAt = screen;
					hoveredDistance = distance;
				}
			}
		}

		// The hovered badge's reason, beside it on the plate the placement refusal has.
		if (hovered == nullptr) {
			return;
		}
		const std::string reason =
			markWaitReason(hovered->wait, ecs::toolToCut(registry.getDefinition(registry.getDefName(hovered->defNameId))));
		if (reason.empty()) {
			return;
		}
		const float		  scale = kReasonTextScale * args.uiScale;
		const float		  pad = kReasonPaddingUiPx * args.uiScale;
		const cedar::Vec2 at{hoveredAt.x + radius + 2.0F * pad, hoveredAt.y - scale * kFontBaseSize * 0.5F};
		if (const cedar::FontRenderer* fonts = cedar::Primitives::getFontRenderer()) {
			const glm::vec2 size = fonts->MeasureText(reason, scale);
			cedar::Primitives::drawRect({
				.bounds = {at.x - pad, at.y - pad, size.x + 2.0F * pad, std::max(size.y, scale * kFontBaseSize) + 2.0F * pad},
				.style = {.fill = waitingPlate, .border = cedar::BorderStyle{.color = dark, .width = 1.0F * args.uiScale}},
				.id = "mark-badge-reason",
				.key = kReasonKey,
			});
		}
		cedar::Primitives::drawText({
			.text = reason,
			.position = at,
			.scale = scale,
			.color = reasonText,
			.id = "mark-badge-reason",
			.key = kReasonKey + 1,
		});
	}

	void MarkMarkers::renderDrag(const RenderArgs& args) {
		const OrderPreview& preview = *args.preview;
		const cedar::Color	dark = args.theme.get(tokens::color::bgVoid);
		const cedar::Color	tint = preview.tool.cancels() || preview.tool.kind.index >= kindColours.size()
										   ? args.theme.get(tokens::color::textBright)
										   : args.theme.get(kindColours[preview.tool.kind.index]);

		if (preview.rectangle.has_value()) {
			const glm::vec2 low = glm::min(preview.rectangle->first, preview.rectangle->second);
			const glm::vec2 high = glm::max(preview.rectangle->first, preview.rectangle->second);
			cedar::Primitives::drawRect({
				.bounds = {low.x, low.y, high.x - low.x, high.y - low.y},
				.style = {.fill = withAlpha(tint, kRectangleFillAlpha), .border = cedar::BorderStyle{.color = tint, .width = 1.0F * args.uiScale}},
				.id = "order-drag-rectangle",
				.key = kRectangleKey,
			});
		}

		// To be placed: the kind's plate at preview strength under a dashed rim, the icon dark as on a placed badge.
		if (preview.plan->change == OrderChange::Mark) {
			const float radius = kRadiusUiPx * args.uiScale;
			const float iconSize = kIconUiPx * args.uiScale;
			const float rimWidth = kRimUiPx * args.uiScale;
			const float lift = radius + kGapUiPx * args.uiScale;
			const float width = static_cast<float>(args.viewportW);
			const float height = static_cast<float>(args.viewportH);
			std::size_t drawn = 0;
			for (const OrderThing& thing : preview.plan->things) {
				if (drawn == kPreviewBadgeCap) {
					break;
				}
				if (thing.kind.index >= args.entries.marks.size()) {
					continue;
				}
				// A preview is not a placed mark: its badge shows even up close, where the thing's own mark would stand in.
				const Top* top = thingTop(ecs::placeKey(thing.point, thing.defNameId), thing.point, thing.defNameId, args);
				if (top == nullptr) {
					continue;
				}
				cedar::Vec2 centre = args.camera.worldToScreen(thing.point + *top->offset, args.viewportW, args.viewportH, args.pixelsPerMeter);
				centre.y -= lift;
				if (centre.x < -radius || centre.y < -radius || centre.x > width + radius || centre.y > height + radius) {
					continue;
				}
				++drawn;
				const cedar::Color colour = args.theme.get(kindColours[thing.kind.index]);
				drawPendingBadge(centre, radius, withAlpha(colour, kPreviewPlateAlpha), colour, rimWidth, args.uiScale, "order-preview-badge");
				const std::optional<cedar::FontRenderer::GlyphQuad> icon = args.icons.quad(
					args.entries.marks[thing.kind.index].icon, {centre.x - iconSize * 0.5F, centre.y - iconSize * 0.5F}, iconSize, vec4Of(dark)
				);
				if (icon.has_value()) {
					cedar::Primitives::drawGlyphs(&*icon, 1, kIconKey);
				}
			}
		}

		// The count, on a solid panel plate with the tool's colour round it.
		if (preview.label.empty()) {
			return;
		}
		const float		  scale = kCountTextScale * args.uiScale;
		const float		  pad = kCountPaddingUiPx * args.uiScale;
		const cedar::Vec2 at{preview.pointer.x + kCountOffsetUiPx * args.uiScale, preview.pointer.y + kCountOffsetUiPx * args.uiScale};
		if (const cedar::FontRenderer* fonts = cedar::Primitives::getFontRenderer()) {
			const glm::vec2 size = fonts->MeasureText(preview.label, scale);
			cedar::Primitives::drawRect({
				.bounds = {at.x - pad, at.y - pad, size.x + 2.0F * pad, std::max(size.y, scale * kFontBaseSize) + 2.0F * pad},
				.style =
					{.fill = args.theme.get(tokens::color::bgPanel),
					 .border = cedar::BorderStyle{.color = tint, .width = 1.5F * args.uiScale, .cornerRadius = 3.0F * args.uiScale}},
				.id = "order-count",
				.key = kCountKey,
			});
		}
		cedar::Primitives::drawText({
			.text = preview.label,
			.position = at,
			.scale = scale,
			.color = args.theme.get(tokens::color::textBright),
			.id = "order-count",
			.key = kCountKey + 1,
		});
	}


} // namespace world_sim
