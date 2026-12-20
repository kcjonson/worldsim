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
#include <cmath>
#include <cstddef>
#include <limits>
#include <string>
#include <tuple>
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
		// A merged badge's count, in the icon's place: its text size, shrunk to fit inside the rim when it holds many.
		constexpr float kClusterCountTextScale = 0.8F;
		constexpr float kClusterCountPaddingUiPx = 2.0F;
		constexpr uint32_t kUnmerged = std::numeric_limits<uint32_t>::max();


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

	void BadgeClusters::build(std::span<const BadgePoint> points, float diameter) {
		current.clear();
		pointCluster.clear();
		for (uint32_t index = 0; index < points.size(); ++index) {
			current.push_back({.centre = points[index].centre, .group = points[index].group, .count = 1, .first = index});
			pointCluster.push_back(index);
		}
		if (!(diameter > 0.0F)) {
			return;
		}
		const float limit = diameter * diameter;
		// Cells a diameter wide only find the neighbours: everything within the diameter of a badge is in its cell or the
		// eight round it, wherever the cells' edges fall.
		const auto cellOf = [diameter](glm::vec2 centre) {
			return std::pair{static_cast<int64_t>(std::floor(centre.x / diameter)), static_cast<int64_t>(std::floor(centre.y / diameter))};
		};
		const auto before = [](const Cell& left, const Cell& right) {
			return std::tie(left.group, left.column, left.row) < std::tie(right.group, right.column, right.row);
		};
		while (true) {
			cells.clear();
			for (uint32_t index = 0; index < current.size(); ++index) {
				const auto [column, row] = cellOf(current[index].centre);
				cells.push_back({.column = column, .row = row, .group = current[index].group, .cluster = index});
			}
			std::ranges::sort(cells, before);
			mergedInto.assign(current.size(), kUnmerged);
			next.clear();
			for (uint32_t index = 0; index < current.size(); ++index) {
				if (mergedInto[index] != kUnmerged) {
					continue;
				}
				const Cluster& seed = current[index];
				const auto	   target = static_cast<uint32_t>(next.size());
				mergedInto[index] = target;
				glm::vec2 sum = seed.centre * static_cast<float>(seed.count);
				uint32_t  count = seed.count;
				const auto [column, row] = cellOf(seed.centre);
				for (int64_t columnStep = -1; columnStep <= 1; ++columnStep) {
					for (int64_t rowStep = -1; rowStep <= 1; ++rowStep) {
						const Cell probe{.column = column + columnStep, .row = row + rowStep, .group = seed.group};
						const auto [low, high] = std::equal_range(cells.begin(), cells.end(), probe, before);
						for (auto cell = low; cell != high; ++cell) {
							const Cluster& other = current[cell->cluster];
							const glm::vec2 apart = other.centre - seed.centre;
							if (mergedInto[cell->cluster] != kUnmerged || glm::dot(apart, apart) >= limit) {
								continue;
							}
							mergedInto[cell->cluster] = target;
							sum += other.centre * static_cast<float>(other.count);
							count += other.count;
						}
					}
				}
				next.push_back({.centre = sum / static_cast<float>(count), .group = seed.group, .count = count, .first = seed.first});
			}
			for (uint32_t& cluster : pointCluster) {
				cluster = mergedInto[cluster];
			}
			const bool merged = next.size() != current.size();
			std::swap(current, next);
			if (!merged) {
				return;
			}
		}
	}

	bool markBadgeShows(
		const assets::AssetDefinition* def, std::string_view kind, float drawnHeight, const world::WorldCamera& camera, float pixelsPerMeter
	) {
		return def == nullptr || !assets::ownMarkReads(*def, kind, camera.worldDistanceToScreen(drawnHeight, pixelsPerMeter));
	}

	const MarkMarkers::Top*
	MarkMarkers::thingTop(const ecs::PlaceKey& target, world::WorldPoint position, uint32_t defNameId, const RenderArgs& args) {
		const uint64_t placementRevision = args.placement.indexRevision();
		const uint64_t spawnedVersion = args.spawned.version();
		const auto	   cached = tops.find(target);
		if (cached != tops.end() && cached->second.placementRevision == placementRevision && cached->second.spawnedVersion == spawnedVersion) {
			return cached->second.offset.has_value() ? &cached->second : nullptr;
		}
		assets::AssetRegistry& registry = assets::AssetRegistry::Get();
		const std::string&	   defName = registry.getDefName(defNameId);
		Top top{.placementRevision = placementRevision, .spawnedVersion = spawnedVersion, .badgeId = badgeId(target)};
		std::optional<assets::PlacedEntity> found;
		for (const assets::PlacementExecutor::PlacedHit& hit : args.placement.placedNear(position, kResolveMeters)) {
			if (hit.entity->defName == defName && ecs::placeKey(hit.entity->point, defNameId) == target) {
				found = *hit.entity;
				break;
			}
		}
		if (!found.has_value()) {
			if (const ecs::SpawnedHarvestables::Entry* spawned = args.spawned.find(target)) {
				found = spawned->placed;
				found->templateId = registry.templateId(defName, found->traits);
				top.spawned = true;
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

		// The drag draws first, with the badge storage, which the marks then take over.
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
		const float			   lift = radius + kGapUiPx * args.uiScale;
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
		badges.clear();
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
			const Badge badge{.centre = screen, .mark = &mark, .top = top, .kindIndex = mark.kind.index, .colour = colour};
			if (std::ranges::binary_search(losing, *place)) {
				// A pending change is not a placed mark, so it shows even where the thing's own mark stands in for the badge.
				badges.push_back(badge);
				badges.back().look = Look::Losing;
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
			badges.push_back(badge);
			badges.back().look = waiting ? Look::Waiting : Look::Worked;
		}
		// Badges are gathered off the screen too and merged before the view culls them, so a pan never changes a cluster.
		std::string reason;
		if (const std::optional<uint32_t> cluster = drawBadges(args, std::numeric_limits<std::size_t>::max(), hoveredDistance)) {
			hoveredAt = {clusters.clusters()[*cluster].centre.x, clusters.clusters()[*cluster].centre.y};
			reason = clusterReason(*cluster);
		} else if (hovered != nullptr) {
			reason = markWaitReason(hovered->wait, ecs::toolToCut(registry.getDefinition(registry.getDefName(hovered->defNameId))));
		}

		// The hovered badge's reason, beside it on the plate the placement refusal has.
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

	std::optional<uint32_t> MarkMarkers::drawBadges(const RenderArgs& args, std::size_t cap, float& hoveredDistance) {
		const float		   radius = kRadiusUiPx * args.uiScale;
		const float		   iconSize = kIconUiPx * args.uiScale;
		const float		   rimWidth = kRimUiPx * args.uiScale;
		const float		   width = static_cast<float>(args.viewportW);
		const float		   height = static_cast<float>(args.viewportH);
		const cedar::Color dark = args.theme.get(tokens::color::bgVoid);
		const cedar::Color waitingPlate = args.theme.get(tokens::color::bgPanelRaised);

		badgePoints.clear();
		for (const Badge& badge : badges) {
			badgePoints.push_back({.centre = {badge.centre.x, badge.centre.y}, .group = badge.kindIndex * kLooks + static_cast<uint32_t>(badge.look)});
		}
		clusters.build(badgePoints, 2.0F * radius);

		std::optional<uint32_t>				   hovered;
		std::size_t							   drawn = 0;
		const std::span<const BadgeClusters::Cluster> all = clusters.clusters();
		for (uint32_t index = 0; index < all.size() && drawn < cap; ++index) {
			const BadgeClusters::Cluster& cluster = all[index];
			const cedar::Vec2			  centre{cluster.centre.x, cluster.centre.y};
			if (centre.x < -radius || centre.y < -radius || centre.x > width + radius || centre.y > height + radius) {
				continue;
			}
			++drawn;
			const Badge&  badge = badges[cluster.first];
			const bool	  merged = cluster.count > 1;
			const char*	  id = merged ? "mark-badge-cluster" : badge.top->badgeId.c_str();
			cedar::Color  content = dark;
			switch (badge.look) {
				// Worked: the kind's colour fills the plate under a dark icon. Waiting: a dark plate, the kind's colour
				// in the rim and the icon, so the kind still reads and the two never look alike.
				case Look::Worked:
				case Look::Waiting: {
					const bool waiting = badge.look == Look::Waiting;
					cedar::Primitives::drawCircle(cedar::Primitives::CircleArgs{
						.center = centre,
						.radius = radius,
						.style =
							cedar::CircleStyle{
								.fill = waiting ? waitingPlate : badge.colour,
								.border = cedar::BorderStyle{.color = waiting ? badge.colour : dark, .width = rimWidth}
							},
						.id = id,
						.key = kBadgeKey,
					});
					content = waiting ? badge.colour : dark;
					break;
				}
				// To be taken off: hollow, the dark plate faint under a dashed rim in the kind's colour.
				case Look::Losing:
					drawPendingBadge(
						centre, radius, withAlpha(waitingPlate, kPreviewPlateAlpha), badge.colour, rimWidth, args.uiScale, merged ? id : "mark-badge-losing"
					);
					content = merged ? badge.colour : withAlpha(badge.colour, kPreviewPlateAlpha);
					break;
				// To be placed: the kind's plate at preview strength under a dashed rim, the icon dark as on a placed badge.
				case Look::Placing:
					drawPendingBadge(
						centre, radius, withAlpha(badge.colour, kPreviewPlateAlpha), badge.colour, rimWidth, args.uiScale, merged ? id : "order-preview-badge"
					);
					break;
			}
			if (merged) {
				// The count in the icon's place and colour (full strength on a hollow plate, where a faint number would not
				// read), shrunk to fit inside the rim.
				const std::string count = std::to_string(cluster.count);
				float			  scale = kClusterCountTextScale * args.uiScale;
				if (const cedar::FontRenderer* fonts = cedar::Primitives::getFontRenderer()) {
					const float room = 2.0F * (radius - rimWidth - kClusterCountPaddingUiPx * args.uiScale);
					const float textWidth = fonts->MeasureText(count, scale).x;
					if (textWidth > room) {
						scale *= room / textWidth;
					}
				}
				cedar::Primitives::drawText({
					.text = count,
					.position = {centre.x - radius, centre.y - radius},
					.scale = scale,
					.color = content,
					.hAlign = cedar::HorizontalAlign::Center,
					.vAlign = cedar::VerticalAlign::Middle,
					.boxWidth = 2.0F * radius,
					.boxHeight = 2.0F * radius,
					.id = id,
					.key = kIconKey,
				});
			} else {
				const std::optional<cedar::FontRenderer::GlyphQuad> icon = args.icons.quad(
					args.entries.marks[badge.kindIndex].icon, {centre.x - iconSize * 0.5F, centre.y - iconSize * 0.5F}, iconSize, vec4Of(content)
				);
				if (icon.has_value()) {
					cedar::Primitives::drawGlyphs(&*icon, 1, kIconKey);
				}
			}
			if (badge.look == Look::Waiting && args.pointer.has_value()) {
				const float distance = glm::length(*args.pointer - cluster.centre);
				if (distance <= radius && distance < hoveredDistance) {
					hovered = index;
					hoveredDistance = distance;
				}
			}
		}
		return hovered;
	}

	std::string MarkMarkers::clusterReason(uint32_t cluster) const {
		assets::AssetRegistry& registry = assets::AssetRegistry::Get();
		std::string			   shared;
		bool				   mixed = false;
		uint32_t			   count = 0;
		for (std::size_t index = 0; index < badges.size(); ++index) {
			if (clusters.clusterOf(index) != cluster) {
				continue;
			}
			const ecs::Mark&  mark = *badges[index].mark;
			const std::string reason = markWaitReason(mark.wait, ecs::toolToCut(registry.getDefinition(registry.getDefName(mark.defNameId))));
			if (count == 0) {
				shared = reason;
			} else if (reason != shared) {
				mixed = true;
			}
			++count;
		}
		// A shared reason reads as it does on a single badge; mixed ones, how many wait.
		return mixed ? std::to_string(count) + " waiting" : shared;
	}

	void MarkMarkers::renderDrag(const RenderArgs& args) {
		const OrderPreview& preview = *args.preview;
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
			const float lift = (kRadiusUiPx + kGapUiPx) * args.uiScale;
			badges.clear();
			for (const OrderThing& thing : preview.plan->things) {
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
				badges.push_back({
					.centre = centre,
					.top = top,
					.kindIndex = thing.kind.index,
					.look = Look::Placing,
					.colour = args.theme.get(kindColours[thing.kind.index]),
				});
			}
			float noHover = 0.0F;
			drawBadges(args, kPreviewBadgeCap, noHover);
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
