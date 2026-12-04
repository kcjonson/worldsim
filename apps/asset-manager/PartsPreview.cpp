#include "PartsPreview.h"

#include <assets/AssetRegistry.h>
#include <assets/ConstructionRegistry.h>
#include <assets/TurnQuanta.h>
#include <assets/ViewConfig.h>
#include <font/FontRenderer.h>
#include <primitives/Primitives.h>
#include <utils/Log.h>

#include <algorithm>
#include <cmath>
#include <utility>

namespace asset_manager {

	namespace {
		// Room round the farthest thing drawn, so nothing touches the box's edge.
		constexpr float kFitMargin = 1.06F;
		// A preview at least this wide gives a refused view's note in full; a sheet cell gives a short one, smaller.
		constexpr float kFullNoteWidth = 240.0F;
		constexpr float kCellNoteScale = 0.75F;
		// How strongly a marked placement is washed with its colour: the art under it still reads.
		constexpr float kMarkedWashAlpha = 0.35F;
		// A mark's edge, in the footprint overlay's line widths: it shares that overlay's colour, so its weight is what
		// tells it from the footprint outlines when they are on. Lighter in a sheet cell, where a part is a few pixels.
		constexpr float kMarkedEdgeLarge = 4.0F;
		constexpr float kMarkedEdgeSheetCell = 2.5F;

		const assets::ItemOverlayStyle& look() {
			return assets::ConstructionRegistry::Get().rendering().itemOverlays;
		}
	} // namespace

	float partsFitRadiusMeters(const assets::AssetDefinition& def) {
		if (def.parts == nullptr) {
			return 1.0F;
		}
		float radius = assets::itemReachMeters(*def.parts, assets::GameViewConfig::Get().config());
		const auto reach = [&radius](const std::vector<assets::AreaPolygon>& polygons) {
			for (const assets::AreaPolygon& polygon : polygons) {
				for (const glm::vec2& point : polygon.outer) {
					radius = std::max(radius, std::hypot(point.x, point.y));
				}
			}
		};
		for (const assets::ItemArea& area : def.parts->useAreas) {
			reach(area.polygons);
		}
		reach(def.parts->clearance.polygons);
		return std::max(radius, 0.01F) * kFitMargin;
	}

	uint8_t partsPreviewLevel(const assets::AssetDefinition& def, std::optional<uint8_t> level) {
		const uint8_t finest = static_cast<uint8_t>(std::max<size_t>(def.detailLevels.size(), 1) - 1);
		return level.has_value() && *level <= finest ? *level : finest;
	}

	PartsPreview::PartsPreview(const Args& args)
		: defName(args.defName),
		  turnQuanta(args.turnQuanta),
		  overlays(args.overlays),
		  fixedLevel(args.level),
		  kind(args.kind),
		  marked(args.marked) {}

	void PartsPreview::setTurn(uint32_t value) {
		turnQuanta = value;
	}

	void PartsPreview::setOverlays(const PartsOverlays& value) {
		overlays = value;
	}

	void PartsPreview::setMarked(std::vector<uint32_t> placements) {
		marked = std::move(placements);
		markedStale = true;
	}

	const assets::AssetDefinition* PartsPreview::refresh() {
		// Re-resolved by name: a reload clears the registry, and a stored definition would dangle.
		const assets::AssetRegistry&   registry = assets::AssetRegistry::Get();
		const assets::AssetDefinition* def = registry.getDefinition(defName);
		if (def == nullptr || def->parts == nullptr || !assets::GameViewConfig::Get().loaded()) {
			hasView = false;
			return nullptr;
		}
		const uint64_t generation = registry.generation();
		const uint8_t  level = partsPreviewLevel(*def, fixedLevel);
		const bool	   fresh = hasView && builtGeneration == generation;
		const assets::ViewConfig& config = assets::GameViewConfig::Get().config();
		if (!fresh || built.turnQuanta != turnQuanta || built.level != level) {
			if (!fresh) {
				fitRadiusMeters = partsFitRadiusMeters(*def);
			}
			if (!fresh || geometry.turnQuanta != turnQuanta) {
				geometry = assets::itemOverlays(*def, turnQuanta, look().hatchSpacingMeters);
			}
			// A refused view is logged once while this turn, level, and load stay, and noted on the preview.
			built = assets::buildItemMesh(*def, turnQuanta, level, config);
			if (!built.error.empty()) {
				LOG_ERROR(Engine, "%s", built.error.c_str());
			}
			builtGeneration = generation;
			hasView = true;
			markedStale = true;
		}
		if (markedStale) {
			markedRegions.clear();
			for (const uint32_t placement : marked) {
				std::vector<glm::vec2> region = assets::placementRegion(*def->parts, placement, assets::turnRadiansFromQuanta(turnQuanta), config);
				if (region.size() >= 3) {
					markedRegions.push_back(std::move(region));
				}
			}
			markedStale = false;
		}
		return def;
	}

	void PartsPreview::render() {
		const Foundation::Vec2 size = getSize();
		if (size.x <= 0.0F || size.y <= 0.0F || refresh() == nullptr) {
			return;
		}
		const worldview::ItemScreenFrame frame{
			.pivot = {size.x * 0.5F, size.y * 0.5F}, .pixelsPerMeter = std::min(size.x, size.y) / (2.0F * fitRadiusMeters)
		};
		const worldview::ItemDrawStyle style{.opacity = opacity(), .labels = kind == Kind::Large, .key = drawKey()};
		worldview::drawItemOverlays(
			geometry, frame, {.useAreas = overlays.useAreas, .clearance = overlays.clearance, .footprints = false, .collider = false}, look(), style
		);
		worldview::drawItemView(built.mesh, frame, look(), style);
		drawMarked(frame);
		worldview::drawItemOverlays(
			geometry, frame, {.useAreas = false, .clearance = false, .footprints = overlays.footprints, .collider = overlays.collider}, look(), style
		);
		if (overlays.strips) {
			worldview::drawItemStrips(built, frame, fitRadiusMeters, look(), style);
		}
		if (!built.error.empty()) {
			drawRefusedNote(size);
		}
	}

	void PartsPreview::drawMarked(const worldview::ItemScreenFrame& frame) {
		if (markedRegions.empty()) {
			return;
		}
		// The footprint overlay's colour: a mark is a footprint, lifted to where its part draws. The theme's accent, which
		// picks the row out in the list, is an amber that is lost on wood.
		Foundation::Color edge = worldview::colorOf(look().footprintColor);
		edge.a = opacity();
		Foundation::Color wash = edge;
		wash.a *= kMarkedWashAlpha;
		const float					  width = look().footprintWidth * (kind == Kind::Large ? kMarkedEdgeLarge : kMarkedEdgeSheetCell);
		std::vector<Foundation::Vec2> points;
		std::vector<uint16_t>		  fan;
		for (const std::vector<glm::vec2>& region : markedRegions) {
			points.clear();
			fan.clear();
			for (const glm::vec2& point : region) {
				points.push_back(frame.toScreen(point));
			}
			// Convex, so a fan from its first corner fills it.
			for (size_t corner = 1; corner + 1 < points.size(); ++corner) {
				fan.insert(fan.end(), {uint16_t{0}, static_cast<uint16_t>(corner), static_cast<uint16_t>(corner + 1)});
			}
			Renderer::Primitives::drawTriangles({
				.vertices = points.data(),
				.indices = fan.data(),
				.vertexCount = points.size(),
				.indexCount = fan.size(),
				.color = wash,
				.id = "parts_preview_marked",
				.key = drawKey(),
			});
			Renderer::Primitives::drawPolyline(
				{.points = points, .width = width, .color = edge, .closed = true, .id = "parts_preview_marked", .key = drawKey()}
			);
		}
	}

	void PartsPreview::drawRefusedNote(Foundation::Vec2 size) {
		// The full reason is the validation list's and the log's; the preview says only why it is blank, shorter in a sheet cell.
		const std::string text = size.x >= kFullNoteWidth ? "No view at this turn: over " + std::to_string(assets::kMaxViewVertices) + " vertices" : "No view";
		const float		  scale = size.x >= kFullNoteWidth ? 1.0F : kCellNoteScale;
		glm::vec2		  measured{0.0F};
		if (const Renderer::FontRenderer* fonts = Renderer::Primitives::getFontRenderer()) {
			measured = fonts->MeasureText(text, scale);
		}
		Foundation::Color color = worldview::colorOf(look().refusedTint);
		color.a = opacity();
		Renderer::Primitives::drawText({
			.text = text,
			.position = {(size.x - measured.x) * 0.5F, (size.y - measured.y) * 0.5F},
			.scale = scale,
			.color = color,
			.id = "parts_preview_refused",
			.key = drawKey(),
		});
	}

} // namespace asset_manager
