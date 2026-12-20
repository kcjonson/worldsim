#include "MarkMarkers.h"

#include <assets/AssetRegistry.h>
#include <assets/placement/InstanceTransform.h>
#include <assets/placement/PlacementExecutor.h>
#include <ecs/InventoryMass.h>
#include <theme/Theme.h>
#include <theme/Tokens.h>

#include <cedar/primitives/Primitives.h>
#include <sitka/icons/IconService.h>
#include <sitka/theme/Theme.h>

#include <algorithm>
#include <cctype>
#include <cstddef>
#include <limits>
#include <vector>

namespace world_sim {

	namespace {
		namespace tokens = ::theme::tokens::theme;

		// Over the entities, the visibility cover and the blocked markers, under the selection indicator and the ui.
		constexpr int32_t kBadgeKey = 98;
		constexpr int32_t kIconKey = 99;
		constexpr int32_t kReasonKey = 102;
		constexpr float	  kRadiusUiPx = 11.0F;
		constexpr float	  kIconUiPx = 15.0F;
		// Between the thing's top and the badge's lower edge, so it never covers the thing's art.
		constexpr float kGapUiPx = 4.0F;
		// How much of its colour a waiting mark keeps; its plate stays solid so it still reads over the ground.
		constexpr float kDimmedAlpha = 0.45F;
		constexpr float kReasonTextScale = 0.75F;
		constexpr float kReasonPaddingUiPx = 4.0F;
		constexpr float kFontBaseSize = 16.0F;
		// The match a mark's place keeps with the placed thing's: its key is a 0.1 m cell, the thing's point exact.
		constexpr float kResolveMeters = 0.1F;
		// While an order tool is on, how much of their colour the other kinds' marks keep.
		constexpr float kOtherKindAlpha = 0.55F;
		// A preview badge's dashes round its rim, and how much of its colour a badge the release takes off keeps.
		constexpr float kPreviewDashUiPx = 3.0F;
		constexpr float kLosingAlpha = 0.6F;
		// The drag's rectangle: its outline and how much of the tool's colour fills it.
		constexpr int32_t kRectangleKey = 97;
		constexpr float kRectangleFillAlpha = 0.08F;
		// Where the count sits from the pointer, right and below, clear of the cursor.
		constexpr float kLabelOffsetUiPx = 18.0F;
		constexpr int32_t kLabelKey = 104;

		[[nodiscard]] cedar::Color faded(cedar::Color color, bool dimmed) {
			if (dimmed) {
				color.a *= kDimmedAlpha;
			}
			return color;
		}

		// A badge's disc with a dashed rim: a rect rounded to a circle, since a circle's border draws no dashes.
		void drawDashedBadge(cedar::Vec2 centre, float radius, cedar::Color fill, cedar::Color colour, const std::string& id, float uiScale) {
			const float dash = kPreviewDashUiPx * uiScale;
			cedar::Primitives::drawRect({
				.bounds = {centre.x - radius, centre.y - radius, 2.0F * radius, 2.0F * radius},
				.style =
					{.fill = fill,
					 .border =
						 cedar::BorderStyle{
							 .color = colour,
							 .width = 1.5F * uiScale,
							 .cornerRadius = radius,
							 .dash = cedar::DashPattern{.dash = dash, .gap = dash},
						 }},
				.id = id.c_str(),
				.key = kBadgeKey,
			});
		}

		struct PlatedText {
			std::string	 text;
			cedar::Vec2	 at;
			float		 scale = 1.0F;
			float		 pad = 0.0F;
			cedar::Color plate;
			cedar::Color rim;
			cedar::Color textColour;
			const char*	 id = "";
			int32_t		 key = 0;
			float		 uiScale = 1.0F;
		};

		// Text on the plate the placement refusal has.
		void drawPlatedText(const PlatedText& args) {
			if (const cedar::FontRenderer* fonts = cedar::Primitives::getFontRenderer()) {
				const glm::vec2 size = fonts->MeasureText(args.text, args.scale);
				cedar::Primitives::drawRect({
					.bounds = {args.at.x - args.pad, args.at.y - args.pad, size.x + 2.0F * args.pad, std::max(size.y, args.scale * kFontBaseSize) + 2.0F * args.pad},
					.style = {.fill = args.plate, .border = cedar::BorderStyle{.color = args.rim, .width = 1.0F * args.uiScale}},
					.id = args.id,
					.key = args.key,
				});
			}
			cedar::Primitives::drawText({
				.text = args.text,
				.position = args.at,
				.scale = args.scale,
				.color = args.textColour,
				.id = args.id,
				.key = args.key + 1,
			});
		}
	} // namespace

	MarkBadgeState markBadgeState(ecs::MarkWait wait, std::string_view toolType) {
		switch (wait) {
			case ecs::MarkWait::None:
				return {};
			case ecs::MarkWait::Unseen:
				return {.dimmed = true, .reason = "Not seen"};
			case ecs::MarkWait::NeedsTool: {
				if (toolType.empty()) {
					return {.dimmed = true, .reason = "Needs a tool"};
				}
				std::string tool(toolType);
				std::ranges::transform(tool, tool.begin(), [](unsigned char letter) { return static_cast<char>(std::tolower(letter)); });
				const bool vowel = std::string_view("aeiou").find(tool.front()) != std::string_view::npos;
				return {.dimmed = true, .reason = (vowel ? "Needs an " : "Needs a ") + tool};
			}
			case ecs::MarkWait::NotRipe:
				return {.dimmed = true, .reason = "Not ripe"};
			case ecs::MarkWait::Unreachable:
				return {.dimmed = true, .reason = "Can't reach"};
		}
		return {};
	}

	std::optional<glm::vec2> MarkMarkers::topOffset(
		const ecs::PlaceKey& target, world::WorldPoint position, uint32_t defNameId, const assets::PlacementExecutor& placement
	) {
		if (const auto found = tops.find(target); found != tops.end()) {
			return found->second;
		}
		assets::AssetRegistry& registry = assets::AssetRegistry::Get();
		const std::string&	   defName = registry.getDefName(defNameId);
		for (const assets::PlacementExecutor::PlacedHit& hit : placement.placedNear(position, kResolveMeters)) {
			const assets::PlacedEntity& thing = *hit.entity;
			if (thing.defName != defName || ecs::placeKey(thing.point, defNameId) != target) {
				continue;
			}
			// The silhouette's highest point as drawn, from the thing's point: its rings turned and scaled as the renderers place it.
			glm::vec2								top{0.0F, 0.0F};
			const assets::AssetSilhouette*			silhouette = registry.getSilhouette(thing.templateId);
			const assets::InstanceTransform			drawn({0.0F, 0.0F}, thing.rotation, thing.scale);
			float									highest = std::numeric_limits<float>::max();
			if (silhouette != nullptr && silhouette->valid) {
				for (const geometry::Ring& ring : silhouette->rings) {
					for (const geometry::Vec2i64& millimetres : ring) {
						const cedar::Vec2 local = geometry::dequantize(millimetres);
						highest = std::min(highest, drawn.toWorld({local.x, local.y}).y);
					}
				}
			}
			if (highest != std::numeric_limits<float>::max()) {
				top.y = highest;
			}
			// The offset is taken from the mark's place, which the thing's point rounds into.
			top += glm::vec2(world::offset(position, thing.point));
			tops.emplace(target, top);
			return top;
		}
		return std::nullopt;
	}

	std::optional<cedar::Vec2> MarkMarkers::badgeCentre(
		const RenderArgs& args, const ecs::PlaceKey& target, world::WorldPoint position, uint32_t defNameId, float radius
	) {
		const std::optional<glm::vec2> top = topOffset(target, position, defNameId, args.placement);
		if (!top.has_value()) {
			return std::nullopt;
		}
		cedar::Vec2 screen = args.camera.worldToScreen(position + *top, args.viewportW, args.viewportH, args.pixelsPerMeter);
		screen.y -= radius + kGapUiPx * args.uiScale;
		if (screen.x < -radius || screen.y < -radius || screen.x > static_cast<float>(args.viewportW) + radius ||
			screen.y > static_cast<float>(args.viewportH) + radius) {
			return std::nullopt;
		}
		return screen;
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

		std::vector<cedar::Color> colours;
		colours.reserve(args.entries.marks.size());
		for (const assets::MarkEntry& kind : args.entries.marks) {
			const std::optional<sitka::ColorToken> token = ::theme::colorNamed(kind.colour);
			colours.push_back(args.theme.get(token.has_value() ? *token : tokens::color::textBright));
		}
		const cedar::Color rim = args.theme.get(tokens::color::bgVoid);
		const cedar::Color plate = args.theme.get(tokens::color::bgPanelRaised);
		const cedar::Color reasonText = args.theme.get(tokens::color::textBright);
		if (dragging) {
			renderDrag(args, colours);
		}
		// The badges the release would take off.
		std::vector<ecs::PlaceKey> losing;
		if (dragging && args.preview->plan->change == OrderChange::Unmark) {
			for (const OrderThing& thing : args.preview->plan->things) {
				losing.push_back(ecs::placeKey(thing.point, thing.defNameId));
			}
			std::ranges::sort(losing);
		}

		const assets::AssetRegistry& registry = assets::AssetRegistry::Get();
		const float					 radius = kRadiusUiPx * args.uiScale;
		const float					 iconSize = kIconUiPx * args.uiScale;
		std::string					 hoveredReason;
		cedar::Vec2					 hoveredAt{};
		std::size_t					 index = 0;
		for (const auto& [target, mark] : args.marks.all()) {
			if (!mark.kind.valid() || mark.kind.index >= args.entries.marks.size()) {
				continue;
			}
			const std::optional<cedar::Vec2> centre = badgeCentre(args, target, mark.position, mark.defNameId, radius);
			if (!centre.has_value()) {
				continue;
			}
			const cedar::Vec2		 screen = *centre;
			const assets::MarkEntry& kind = args.entries.marks[mark.kind.index];
			const MarkBadgeState	 state = markBadgeState(mark.wait, ecs::toolToCut(registry.getDefinition(registry.getDefName(mark.defNameId))));
			cedar::Color			 colour = faded(colours[mark.kind.index], state.dimmed);
			if (args.preview != nullptr && !args.preview->tool.cancels() && args.preview->tool.kind != mark.kind) {
				colour.a *= kOtherKindAlpha;
			}
			const std::string id = "mark-badge-" + std::to_string(index++);
			if (std::ranges::binary_search(losing, target)) {
				colour.a *= kLosingAlpha;
				drawDashedBadge(screen, radius, rim, colour, id, args.uiScale);
			} else {
				cedar::Primitives::drawCircle(cedar::Primitives::CircleArgs{
					.center = screen,
					.radius = radius,
					.style = cedar::CircleStyle{.fill = rim, .border = cedar::BorderStyle{.color = colour, .width = 1.5F * args.uiScale}},
					.id = id.c_str(),
					.key = kBadgeKey,
				});
			}
			const std::optional<cedar::FontRenderer::GlyphQuad> icon = args.icons.quad(
				kind.icon, {screen.x - iconSize * 0.5F, screen.y - iconSize * 0.5F}, iconSize, {colour.r, colour.g, colour.b, colour.a}
			);
			if (icon.has_value()) {
				cedar::Primitives::drawGlyphs(&*icon, 1, kIconKey);
			}
			if (args.pointer.has_value() && !state.reason.empty()) {
				const glm::vec2 offset = *args.pointer - glm::vec2(screen.x, screen.y);
				if (offset.x * offset.x + offset.y * offset.y <= radius * radius) {
					hoveredReason = state.reason;
					hoveredAt = screen;
				}
			}
		}

		// The hovered badge's reason, beside it on the plate the placement refusal has.
		if (hoveredReason.empty()) {
			return;
		}
		const float scale = kReasonTextScale * args.uiScale;
		const float pad = kReasonPaddingUiPx * args.uiScale;
		drawPlatedText(
			{.text = hoveredReason,
			 .at = {hoveredAt.x + radius + 2.0F * pad, hoveredAt.y - scale * kFontBaseSize * 0.5F},
			 .scale = scale,
			 .pad = pad,
			 .plate = plate,
			 .rim = rim,
			 .textColour = reasonText,
			 .id = "mark-badge-reason",
			 .key = kReasonKey,
			 .uiScale = args.uiScale}
		);
	}

	void MarkMarkers::renderDrag(const RenderArgs& args, const std::vector<cedar::Color>& colours) {
		const OrderPreview& preview = *args.preview;
		const cedar::Color	rim = args.theme.get(tokens::color::bgVoid);
		const cedar::Color	tint = preview.tool.cancels() || preview.tool.kind.index >= colours.size()
										   ? args.theme.get(tokens::color::textBright)
										   : colours[preview.tool.kind.index];

		if (preview.rectangle.has_value()) {
			const glm::vec2 low = glm::min(preview.rectangle->first, preview.rectangle->second);
			const glm::vec2 high = glm::max(preview.rectangle->first, preview.rectangle->second);
			cedar::Color	fill = tint;
			fill.a *= kRectangleFillAlpha;
			cedar::Primitives::drawRect({
				.bounds = {low.x, low.y, high.x - low.x, high.y - low.y},
				.style = {.fill = fill, .border = cedar::BorderStyle{.color = tint, .width = 1.0F * args.uiScale}},
				.id = "order-drag-rectangle",
				.key = kRectangleKey,
			});
		}

		// A dashed badge over each thing the release would mark.
		if (preview.plan->change == OrderChange::Mark) {
			const float radius = kRadiusUiPx * args.uiScale;
			const float iconSize = kIconUiPx * args.uiScale;
			std::size_t index = 0;
			for (const OrderThing& thing : preview.plan->things) {
				if (thing.kind.index >= args.entries.marks.size()) {
					continue;
				}
				const std::optional<cedar::Vec2> centre =
					badgeCentre(args, ecs::placeKey(thing.point, thing.defNameId), thing.point, thing.defNameId, radius);
				if (!centre.has_value()) {
					continue;
				}
				const cedar::Color colour = colours[thing.kind.index];
				drawDashedBadge(*centre, radius, rim, colour, "order-preview-badge-" + std::to_string(index++), args.uiScale);
				const std::optional<cedar::FontRenderer::GlyphQuad> icon = args.icons.quad(
					args.entries.marks[thing.kind.index].icon,
					{centre->x - iconSize * 0.5F, centre->y - iconSize * 0.5F},
					iconSize,
					{colour.r, colour.g, colour.b, colour.a}
				);
				if (icon.has_value()) {
					cedar::Primitives::drawGlyphs(&*icon, 1, kIconKey);
				}
			}
		}

		if (preview.label.empty() || !args.pointer.has_value()) {
			return;
		}
		const float scale = kReasonTextScale * args.uiScale;
		drawPlatedText(
			{.text = preview.label,
			 .at = {args.pointer->x + kLabelOffsetUiPx * args.uiScale, args.pointer->y + kLabelOffsetUiPx * args.uiScale},
			 .scale = scale,
			 .pad = kReasonPaddingUiPx * args.uiScale,
			 .plate = args.theme.get(tokens::color::bgPanelRaised),
			 .rim = rim,
			 .textColour = args.theme.get(tokens::color::textBright),
			 .id = "order-count",
			 .key = kLabelKey,
			 .uiScale = args.uiScale}
		);
	}

} // namespace world_sim
