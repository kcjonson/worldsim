#include "MarkMarkers.h"

#include <assets/AssetMarks.h>
#include <assets/AssetRegistry.h>
#include <assets/placement/InstanceTransform.h>
#include <assets/placement/PlacementExecutor.h>
#include <predicates/Predicates.h>
#include <ecs/InventoryMass.h>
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

		[[nodiscard]] glm::vec4 vec4Of(cedar::Color color) { return {color.r, color.g, color.b, color.a}; }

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
	MarkMarkers::placedTop(const ecs::Mark& mark, const ecs::PlaceKey& place, const assets::PlacementExecutor& placement) {
		const auto cached = tops.find(place);
		if (cached != tops.end() && cached->second.placementRevision == placement.indexRevision()) {
			return cached->second.offset.has_value() ? &cached->second : nullptr;
		}
		assets::AssetRegistry& registry = assets::AssetRegistry::Get();
		const std::string&	   defName = registry.getDefName(mark.defNameId);
		Top					   top{.placementRevision = placement.indexRevision(), .badgeId = badgeId(place)};
		for (const assets::PlacementExecutor::PlacedHit& hit : placement.placedNear(mark.position, kResolveMeters)) {
			const assets::PlacedEntity& thing = *hit.entity;
			if (thing.defName != defName || ecs::placeKey(thing.point, mark.defNameId) != place) {
				continue;
			}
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
			top.offset = glm::vec2(0.0F, top.highest) + glm::vec2(world::offset(mark.position, thing.point));
			break;
		}
		const auto stored = tops.insert_or_assign(place, top).first;
		return stored->second.offset.has_value() ? &stored->second : nullptr;
	}

	void MarkMarkers::render(const RenderArgs& args) {
		if (args.marks.empty()) {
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
			const Top* top = placedTop(mark, *place, args.placement);
			if (top == nullptr) {
				continue;
			}
			cedar::Vec2 screen = args.camera.worldToScreen(mark.position + *top->offset, args.viewportW, args.viewportH, args.pixelsPerMeter);
			screen.y -= lift;
			const assets::MarkEntry&	   kind = args.entries.marks[mark.kind.index];
			const bool					   waiting = mark.wait != ecs::MarkWait::None;
			const assets::AssetDefinition* def = registry.getDefinition(registry.getDefName(mark.defNameId));
			if (!markBadgeShows(def, kind.id, top->lowest - top->highest, args.camera, args.pixelsPerMeter)) {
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
			const cedar::Color colour = args.theme.get(kindColours[mark.kind.index]);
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

} // namespace world_sim
