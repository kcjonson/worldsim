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

		[[nodiscard]] cedar::Color faded(cedar::Color color, bool dimmed) {
			if (dimmed) {
				color.a *= kDimmedAlpha;
			}
			return color;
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

	std::optional<glm::vec2> MarkMarkers::topOffset(const ecs::Mark& mark, const assets::PlacementExecutor& placement) {
		if (const auto found = tops.find(mark.target); found != tops.end()) {
			return found->second;
		}
		assets::AssetRegistry& registry = assets::AssetRegistry::Get();
		const std::string&	   defName = registry.getDefName(mark.defNameId);
		for (const assets::PlacementExecutor::PlacedHit& hit : placement.placedNear(mark.position, kResolveMeters)) {
			const assets::PlacedEntity& thing = *hit.entity;
			if (thing.defName != defName || ecs::placeKey(thing.point, mark.defNameId) != mark.target) {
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
			top += glm::vec2(world::offset(mark.position, thing.point));
			tops.emplace(mark.target, top);
			return top;
		}
		return std::nullopt;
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

		std::vector<cedar::Color> colours;
		colours.reserve(args.entries.marks.size());
		for (const assets::MarkEntry& kind : args.entries.marks) {
			const std::optional<sitka::ColorToken> token = ::theme::colorNamed(kind.colour);
			colours.push_back(args.theme.get(token.has_value() ? *token : tokens::color::textBright));
		}
		const cedar::Color rim = args.theme.get(tokens::color::bgVoid);
		const cedar::Color plate = args.theme.get(tokens::color::bgPanelRaised);
		const cedar::Color reasonText = args.theme.get(tokens::color::textBright);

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
			const std::optional<glm::vec2> top = topOffset(mark, args.placement);
			if (!top.has_value()) {
				continue;
			}
			cedar::Vec2 screen = args.camera.worldToScreen(mark.position + *top, args.viewportW, args.viewportH, args.pixelsPerMeter);
			screen.y -= radius + kGapUiPx * args.uiScale;
			if (screen.x < -radius || screen.y < -radius || screen.x > static_cast<float>(args.viewportW) + radius ||
				screen.y > static_cast<float>(args.viewportH) + radius) {
				continue;
			}
			const assets::MarkEntry& kind = args.entries.marks[mark.kind.index];
			const MarkBadgeState	 state = markBadgeState(mark.wait, ecs::toolToCut(registry.getDefinition(registry.getDefName(mark.defNameId))));
			const cedar::Color		 colour = faded(colours[mark.kind.index], state.dimmed);
			const std::string		 id = "mark-badge-" + std::to_string(index++);
			cedar::Primitives::drawCircle(cedar::Primitives::CircleArgs{
				.center = screen,
				.radius = radius,
				.style = cedar::CircleStyle{.fill = rim, .border = cedar::BorderStyle{.color = colour, .width = 1.5F * args.uiScale}},
				.id = id.c_str(),
				.key = kBadgeKey,
			});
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
		const float		  scale = kReasonTextScale * args.uiScale;
		const float		  pad = kReasonPaddingUiPx * args.uiScale;
		const cedar::Vec2 at{hoveredAt.x + radius + 2.0F * pad, hoveredAt.y - scale * kFontBaseSize * 0.5F};
		if (const cedar::FontRenderer* fonts = cedar::Primitives::getFontRenderer()) {
			const glm::vec2 size = fonts->MeasureText(hoveredReason, scale);
			cedar::Primitives::drawRect({
				.bounds = {at.x - pad, at.y - pad, size.x + 2.0F * pad, std::max(size.y, scale * kFontBaseSize) + 2.0F * pad},
				.style = {.fill = plate, .border = cedar::BorderStyle{.color = rim, .width = 1.0F * args.uiScale}},
				.id = "mark-badge-reason",
				.key = kReasonKey,
			});
		}
		cedar::Primitives::drawText({
			.text = hoveredReason,
			.position = at,
			.scale = scale,
			.color = reasonText,
			.id = "mark-badge-reason",
			.key = kReasonKey + 1,
		});
	}

} // namespace world_sim
