#include "MarkMarkers.h"

#include <assets/AssetMarks.h>
#include <assets/AssetRegistry.h>
#include <assets/placement/InstanceTransform.h>
#include <assets/placement/PlacementExecutor.h>
#include <predicates/Predicates.h>
#include <ecs/InventoryMass.h>
#include <ecs/components/Location.h>
#include <ecs/components/Packaged.h>
#include <theme/Theme.h>
#include <theme/Tokens.h>

#include <cedar/primitives/Primitives.h>
#include <world/rendering/DrawnMovers.h>
#include <world/rendering/ViewFrame.h>
#include <glm/geometric.hpp>
#include <sitka/icons/IconService.h>
#include <sitka/theme/Theme.h>

#include <algorithm>
#include <cctype>
#include <cstddef>
#include <limits>
#include <string>
#include <variant>
#include <vector>

namespace world_sim {

	namespace {
		namespace tokens = ::theme::tokens::theme;

		// Over the entities, the visibility cover and the blocked markers, under the selection indicator and the ui.
		constexpr int32_t kBadgeKey = 98;
		constexpr int32_t kIconKey = 99;
		constexpr int32_t kReasonKey = 102;
		constexpr float kReasonTextScale = 0.75F;
		constexpr float kReasonPaddingUiPx = 4.0F;
		constexpr float kFontBaseSize = 16.0F;
		// The match a mark's place keeps with the placed thing's: its key is a 0.1 m cell, the thing's point exact.
		constexpr float kResolveMeters = 0.1F;

		// While an order tool is on, how much of their colour the other kinds' marks keep.
		constexpr float kOtherKindAlpha = 0.5F;
		// A pending change: the dash round its rim, and how much of the kind's colour a badge to be placed fills with.
		constexpr float kDashUiPx = 2.0F;
		constexpr float kPreviewPlateAlpha = 0.45F;
		// The drag's rectangle, under the badges: its outline and how much of the tool's colour fills it.
		constexpr int32_t kRectangleKey = 97;
		constexpr float	  kRectangleFillAlpha = 0.08F;
		// The count, right of and below the pointer, clear of the cursor, over the badges.
		constexpr float	  kCountOffsetUiPx = 18.0F;
		constexpr float	  kCountTextScale = 0.9F;
		constexpr float	  kCountPaddingUiPx = 6.0F;
		constexpr int32_t kCountKey = 104;
		// A merged badge's count, in the icon's place: its text size, shrunk to fit inside the rim, and the most it spells
		// out before reading "99+".
		constexpr float	   kClusterCountTextScale = 0.65F;
		constexpr float	   kClusterCountPaddingUiPx = 0.5F;
		constexpr uint32_t kClusterCountMost = 99;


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
			return "mark-badge-" + key.text() + "-" + std::to_string(key.defNameId);
		}

		// Whether `crate` is still drawn lying, packaged, where it was marked. Its mark stays while it is carried, and until
		// its site next looks once it is set down elsewhere, installed, or gone.
		[[nodiscard]] bool
		crateLiesAt(const ecs::World& world, const worldview::DrawnMovers& movers, ecs::EntityID crate, const ecs::PlaceKey& marked) {
			const auto* location = world.getComponent<ecs::Location>(crate);
			return world.hasComponent<ecs::Packaged>(crate) && !movers.carries(crate) && location != nullptr &&
				   ecs::placeKey(location->point, marked.defNameId) == marked;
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
			case ecs::MarkWait::NoSpot:
				return "Nowhere to set it down";
		}
		return {};
	}

	bool markBadgeShows(
		const assets::AssetDefinition* def, std::string_view kind, float drawnHeight, const world::WorldCamera& camera, float pixelsPerMeter
	) {
		return def == nullptr || !assets::ownMarkReads(*def, kind, camera.worldDistanceToScreen(drawnHeight, pixelsPerMeter));
	}

	world::WorldPoint MarkMarkers::Top::place(const world::GroundTurn& ground) const {
		return *stands + worldview::ViewFrame(*stands, ground).at(*stands).axes().toGround(glm::vec2(0.0F, highest));
	}

	const MarkMarkers::Top*
	MarkMarkers::thingTop(const ecs::PlaceKey& target, world::WorldPoint position, uint32_t defNameId, const RenderArgs& args) {
		const uint64_t placementRevision = args.placement.indexRevision();
		const uint64_t spawnedVersion = args.spawned.version();
		const auto	   cached = tops.find(target);
		if (cached != tops.end() && cached->second.placementRevision == placementRevision && cached->second.spawnedVersion == spawnedVersion) {
			return cached->second.stands.has_value() ? &cached->second : nullptr;
		}
		assets::AssetRegistry& registry = assets::AssetRegistry::Get();
		const std::string&	   defName = registry.getDefName(defNameId);
		Top top{.placementRevision = placementRevision, .spawnedVersion = spawnedVersion, .badgeId = badgeId(target)};
		std::optional<assets::PlacedEntity> found;
		world::WorldPoint					foundAt;
		for (const assets::PlacementExecutor::PlacedHit& hit : args.placement.placedNear(position, kResolveMeters)) {
			if (hit.entity->defName == defName && ecs::placeKey(hit.point, defNameId) == target) {
				found = *hit.entity;
				foundAt = hit.point;
				break;
			}
		}
		if (!found.has_value()) {
			if (const ecs::SpawnedHarvestables::Entry* spawned = args.spawned.find(target)) {
				found = spawned->placed;
				foundAt = spawned->point;
				found->templateId = registry.templateId(defName, found->traits);
				top.spawned = true;
			}
		}
		// Neither placed nor spawned, a region's mark is on a loose pile or a crate, drawn as the thing it holds.
		const ecs::Mark* mark = args.marks.find(target);
		const bool		 crate = mark != nullptr && mark->crate != ecs::kInvalidEntity;
		if (!found.has_value() && (crate || registry.hasCapability(defNameId, assets::CapabilityType::Carryable))) {
			found = assets::PlacedEntity{.defName = defName};
			foundAt = position;
			found->templateId = registry.templateId(defName, found->traits);
			top.spawned = true;
		}
		if (found.has_value()) {
			const assets::PlacedEntity& thing = *found;
			top.templateId = thing.templateId;
			top.scale = thing.scale;
			top.rotation = thing.rotation;
			const bool sameDrawing = cached != tops.end() && cached->second.stands.has_value() &&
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
			top.stands = foundAt;
		}
		const auto stored = tops.insert_or_assign(target, top).first;
		return stored->second.stands.has_value() ? &stored->second : nullptr;
	}

	const std::string& MarkMarkers::creatureBadgeId(const ecs::AnimalKey& creature) {
		auto [found, added] = creatureBadgeIds.try_emplace(creature);
		if (added) {
			found->second = "mark-badge-creature-" + world::chunkText(creature.chunk) + "-" + std::to_string(creature.group) + "-" +
							std::to_string(creature.number);
		}
		return found->second;
	}

	void MarkMarkers::render(const RenderArgs& args) {
		const bool dragging = args.preview != nullptr && args.preview->plan != nullptr;
		if (args.marks.empty() && !dragging) {
			tops.clear();
			creatureBadgeIds.clear();
			return;
		}
		if (topsVersion != args.marks.version()) {
			topsVersion = args.marks.version();
			std::erase_if(tops, [&](const auto& entry) { return !args.marks.marked(entry.first); });
			std::erase_if(creatureBadgeIds, [&](const auto& entry) { return !args.marks.marked(entry.first); });
		}
		if (kindColours.size() != args.entries.marks.size()) {
			kindColours.clear();
			for (const assets::MarkEntry& kind : args.entries.marks) {
				kindColours.push_back(*::theme::colorNamed(kind.colour));
			}
		}
		BadgeStyle style{
			.radius = badgeRadiusPx(args.uiScale),
			.iconSize = kBadgeIconUiPx * args.uiScale,
			.rimWidth = kBadgeRimUiPx * args.uiScale,
			.lift = badgeLiftPx(args.uiScale),
			.dark = args.theme.get(tokens::color::bgVoid),
			.waitingPlate = args.theme.get(tokens::color::bgPanelRaised),
		};
		const float screenPixelsPerMeter = args.camera.worldDistanceToScreen(1.0F, args.pixelsPerMeter);
		style.cellMeters = badgeCellMeters(kBadgeSpacingUiPx * args.uiScale, screenPixelsPerMeter);
		style.spacingMeters = kBadgeSpacingUiPx * args.uiScale / screenPixelsPerMeter;
		style.diameterMeters = 2.0F * style.radius / screenPixelsPerMeter;

		if (dragging) {
			renderDrag(args, style);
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
					losing.push_back(thing.target);
				}
				std::ranges::sort(losing);
			}
		}

		assets::AssetRegistry& registry = assets::AssetRegistry::Get();
		const ecs::Mark*	   hovered = nullptr;
		cedar::Vec2			   hoveredAt{};
		// Of the marks under the pointer, the one whose anchor (badge, or the thing's point when its own mark stands in)
		// is nearest it, so overlapping canopies read the tree the pointer is closest to.
		float							 hoveredDistance = std::numeric_limits<float>::max();
		std::optional<world::WorldPoint> pointerWorld;
		if (args.pointer.has_value()) {
			pointerWorld = args.camera.screenToWorld(args.pointer->x, args.pointer->y, args.viewportW, args.viewportH, args.pixelsPerMeter);
		}
		badges.clear();
		for (const auto& [target, mark] : args.marks.all()) {
			if (!mark.kind.valid() || mark.kind.index >= args.entries.marks.size()) {
				continue;
			}
			const bool	 waiting = mark.wait != ecs::MarkWait::None;
			cedar::Color colour = args.theme.get(kindColours[mark.kind.index]);
			if (args.preview != nullptr && !args.preview->tool.cancels() && args.preview->tool.kind != mark.kind) {
				colour.a *= kOtherKindAlpha;
			}
			const Look look = std::ranges::binary_search(losing, target) ? Look::Losing : waiting ? Look::Waiting : Look::Worked;
			// A creature draws no mark of its own, so its badge shows wherever the player has seen it: over it as it moves
			// in sight, held where he last saw it out of sight, and not at all before he first sees it.
			if (const ecs::AnimalKey* creature = mark.creature()) {
				const std::optional<world::WorldPoint> top = args.sightings.lastSeen(*creature);
				if (!top.has_value()) {
					continue;
				}
				badges.push_back(
					{.place = *top,
					 .mark = &mark,
					 .id = creatureBadgeId(*creature).c_str(),
					 .kindIndex = mark.kind.index,
					 .look = look,
					 .colour = colour}
				);
				continue;
			}
			const ecs::PlaceKey& place = std::get<ecs::PlaceKey>(target);
			if (mark.crate != ecs::kInvalidEntity && !crateLiesAt(args.world, args.movers, mark.crate, place)) {
				continue;
			}
			// A kept top is a map lookup; a mark's thing is looked for only once each time the placed chunks change.
			const Top* top = thingTop(place, mark.position, mark.defNameId, args);
			if (top == nullptr) {
				continue;
			}
			const assets::MarkEntry& kind = args.entries.marks[mark.kind.index];
			const world::WorldPoint	 badgePlace = top->place(args.camera.ground());
			if (look == Look::Losing) {
				// A pending change is not a placed mark, so it shows even where the thing's own mark stands in for the badge.
				badges.push_back(
					{.place = badgePlace, .mark = &mark, .id = top->badgeId.c_str(), .kindIndex = mark.kind.index, .look = look, .colour = colour}
				);
				continue;
			}
			const assets::AssetDefinition* def = registry.getDefinition(registry.getDefName(mark.defNameId));
			if (!top->spawned && !markBadgeShows(def, kind.id, top->lowest - top->highest, args.camera, args.pixelsPerMeter)) {
				// The thing's own mark stands in for the badge; the pointer over the thing (its silhouette's hit
				// region, as a click selects it) reads why it waits.
				if (waiting && pointerWorld.has_value()) {
					const glm::vec2					fromThing = worldview::ViewFrame(*top->stands, args.camera.ground()).meters(*pointerWorld);
					const assets::InstanceTransform drawn({0.0F, 0.0F}, top->rotation, top->scale);
					const glm::vec2					local = drawn.toLocal(fromThing);
					const geometry::Vec2i64			localMm = geometry::quantize(cedar::Vec2{local.x, local.y});
					const assets::AssetSilhouette*	silhouette = registry.getSilhouette(top->templateId);
					const bool						over =
						silhouette != nullptr && silhouette->valid &&
						std::ranges::any_of(silhouette->hitRegion, [&](const geometry::Ring& ring) {
							return geometry::pointInPolygon(localMm, ring) == geometry::PointInPolygon::Inside;
						});
					const float distance = glm::length(fromThing) * screenPixelsPerMeter;
					if (over && distance < hoveredDistance) {
						hovered = &mark;
						hoveredAt = args.camera.worldToScreen(badgePlace, args.viewportW, args.viewportH, args.pixelsPerMeter);
						hoveredAt.y -= style.lift;
						hoveredDistance = distance;
					}
				}
				continue;
			}
			badges.push_back(
				{.place = badgePlace, .mark = &mark, .id = top->badgeId.c_str(), .kindIndex = mark.kind.index, .look = look, .colour = colour}
			);
		}

		// Binned on the ground, off the screen too, then culled: a pan or a mark elsewhere never changes a cluster.
		clusters.begin(style.cellMeters, style.spacingMeters, style.diameterMeters);
		for (uint32_t index = 0; index < badges.size(); ++index) {
			clusters.add(badges[index].place, badges[index].kindIndex * kLooks + static_cast<uint32_t>(badges[index].look), index);
		}
		clusters.build();
		const std::span<const BadgeClusters::Cluster> all = clusters.clusters();
		if (clusterIds.size() < all.size()) {
			clusterIds.resize(all.size());
		}
		const BadgeClusters::Cluster* hoveredCluster = nullptr;
		for (std::size_t index = 0; index < all.size(); ++index) {
			const BadgeClusters::Cluster& cluster = all[index];
			if (!inView(args, style, cluster)) {
				continue;
			}
			const Badge& badge = badges[clusters.members(cluster).front()];
			cedar::Vec2	 centre = args.camera.worldToScreen(cluster.centre, args.viewportW, args.viewportH, args.pixelsPerMeter);
			centre.y -= style.lift;
			const char* id = cluster.count == 1 ? badge.id : clusterId(clusterIds, index, "mark-badge-cluster", cluster);
			drawBadge(args, style, badge.look, badge.colour, badge.kindIndex, centre, cluster.count, id);
			if (badge.look == Look::Waiting && args.pointer.has_value()) {
				const float distance = glm::length(*args.pointer - glm::vec2(centre.x, centre.y));
				if (distance <= style.radius && distance < hoveredDistance) {
					hoveredCluster = &cluster;
					hoveredAt = centre;
					hoveredDistance = distance;
				}
			}
		}
		std::string reason;
		if (hoveredCluster != nullptr) {
			reason = clusterReason(*hoveredCluster);
		} else if (hovered != nullptr) {
			reason = markWaitReason(hovered->wait, ecs::toolToCut(registry.getDefinition(registry.getDefName(hovered->defNameId))));
		}

		// The hovered badge's reason, beside it on the plate the placement refusal has.
		if (reason.empty()) {
			return;
		}
		const float		  scale = kReasonTextScale * args.uiScale;
		const float		  pad = kReasonPaddingUiPx * args.uiScale;
		const cedar::Vec2 at{hoveredAt.x + style.radius + 2.0F * pad, hoveredAt.y - scale * kFontBaseSize * 0.5F};
		if (const cedar::FontRenderer* fonts = cedar::Primitives::getFontRenderer()) {
			const glm::vec2 size = fonts->MeasureText(reason, scale);
			cedar::Primitives::drawRect({
				.bounds = {at.x - pad, at.y - pad, size.x + 2.0F * pad, std::max(size.y, scale * kFontBaseSize) + 2.0F * pad},
				.style = {.fill = style.waitingPlate, .border = cedar::BorderStyle{.color = style.dark, .width = 1.0F * args.uiScale}},
				.id = "mark-badge-reason",
				.key = kReasonKey,
			});
		}
		cedar::Primitives::drawText({
			.text = reason,
			.position = at,
			.scale = scale,
			.color = args.theme.get(tokens::color::textBright),
			.id = "mark-badge-reason",
			.key = kReasonKey + 1,
		});
	}

	bool MarkMarkers::inView(const RenderArgs& args, const BadgeStyle& style, const BadgeClusters::Cluster& cluster) {
		const auto onScreen = [&](glm::vec2 fromCentre) {
			return args.camera.worldToScreen(cluster.centre + fromCentre, args.viewportW, args.viewportH, args.pixelsPerMeter);
		};
		cedar::Vec2 low = onScreen({0.0F, 0.0F});
		cedar::Vec2 high = low;
		// All four, as the view may stand turned against the ground.
		for (const glm::vec2 corner :
			 {cluster.low, glm::vec2(cluster.high.x, cluster.low.y), cluster.high, glm::vec2(cluster.low.x, cluster.high.y)}) {
			const cedar::Vec2 at = onScreen(corner);
			low = {std::min(low.x, at.x), std::min(low.y, at.y)};
			high = {std::max(high.x, at.x), std::max(high.y, at.y)};
		}
		const float left = low.x - style.radius;
		const float right = high.x + style.radius;
		const float top = low.y - style.lift - style.radius;
		const float bottom = high.y - style.lift + style.radius;
		return right >= 0.0F && bottom >= 0.0F && left <= static_cast<float>(args.viewportW) && top <= static_cast<float>(args.viewportH);
	}

	const char*
	MarkMarkers::clusterId(std::vector<std::string>& ids, std::size_t slot, std::string_view prefix, const BadgeClusters::Cluster& cluster) {
		std::string& id = ids[slot];
		id.assign(prefix);
		id += '-';
		id += std::to_string(cluster.cell.row) + "," + std::to_string(cluster.cell.number);
		id += '-';
		id += std::to_string(cluster.group);
		return id.c_str();
	}

	void MarkMarkers::drawBadge(
		const RenderArgs& args, const BadgeStyle& style, Look look, cedar::Color colour, uint32_t kindIndex, cedar::Vec2 centre, uint32_t count,
		const char* id
	) const {
		const bool	 merged = count > 1;
		cedar::Color content = style.dark;
		switch (look) {
			// Worked: the kind's colour fills the plate under a dark icon. Waiting: a dark plate, the kind's colour in the
			// rim and the icon, so the kind still reads and the two never look alike.
			case Look::Worked:
			case Look::Waiting: {
				const bool waiting = look == Look::Waiting;
				cedar::Primitives::drawCircle(cedar::Primitives::CircleArgs{
					.center = centre,
					.radius = style.radius,
					.style =
						cedar::CircleStyle{
							.fill = waiting ? style.waitingPlate : colour,
							.border = cedar::BorderStyle{.color = waiting ? colour : style.dark, .width = style.rimWidth}
						},
					.id = id,
					.key = kBadgeKey,
				});
				content = waiting ? colour : style.dark;
				break;
			}
			// To be taken off: hollow, the dark plate faint under a dashed rim in the kind's colour.
			case Look::Losing:
				drawPendingBadge(centre, style.radius, withAlpha(style.waitingPlate, kPreviewPlateAlpha), colour, style.rimWidth, args.uiScale, id);
				content = merged ? colour : withAlpha(colour, kPreviewPlateAlpha);
				break;
			// To be placed: the kind's plate at preview strength under a dashed rim, the icon dark as on a placed badge.
			case Look::Placing:
				drawPendingBadge(centre, style.radius, withAlpha(colour, kPreviewPlateAlpha), colour, style.rimWidth, args.uiScale, id);
				break;
		}
		if (!merged) {
			const std::optional<cedar::FontRenderer::GlyphQuad> icon = args.icons.quad(
				args.entries.marks[kindIndex].icon, {centre.x - style.iconSize * 0.5F, centre.y - style.iconSize * 0.5F}, style.iconSize,
				vec4Of(content)
			);
			if (icon.has_value()) {
				cedar::Primitives::drawGlyphs(&*icon, 1, kIconKey);
			}
			return;
		}
		// The count in the icon's place and colour (full strength on a hollow plate, where a faint number would not read),
		// shrunk to fit inside the rim.
		const std::string text = count > kClusterCountMost ? std::to_string(kClusterCountMost) + "+" : std::to_string(count);
		float			  scale = kClusterCountTextScale * args.uiScale;
		if (const cedar::FontRenderer* fonts = cedar::Primitives::getFontRenderer()) {
			const float room = 2.0F * (style.radius - style.rimWidth - kClusterCountPaddingUiPx * args.uiScale);
			const float textWidth = fonts->MeasureText(text, scale).x;
			if (textWidth > room) {
				scale *= room / textWidth;
			}
		}
		cedar::Primitives::drawText({
			.text = text,
			.position = {centre.x - style.radius, centre.y - style.radius},
			.scale = scale,
			.color = content,
			.hAlign = cedar::HorizontalAlign::Center,
			.vAlign = cedar::VerticalAlign::Middle,
			.boxWidth = 2.0F * style.radius,
			.boxHeight = 2.0F * style.radius,
			.id = id,
			.key = kIconKey,
		});
	}

	std::string MarkMarkers::clusterReason(const BadgeClusters::Cluster& cluster) const {
		assets::AssetRegistry& registry = assets::AssetRegistry::Get();
		std::string			   shared;
		bool				   mixed = false;
		for (const uint32_t member : clusters.members(cluster)) {
			const ecs::Mark&  mark = *badges[member].mark;
			const std::string reason = markWaitReason(mark.wait, ecs::toolToCut(registry.getDefinition(registry.getDefName(mark.defNameId))));
			if (shared.empty()) {
				shared = reason;
			} else if (reason != shared) {
				mixed = true;
				break;
			}
		}
		// A shared reason reads as it does on a single badge; mixed ones, how many wait.
		return mixed ? std::to_string(cluster.count) + " waiting" : shared;
	}

	void MarkMarkers::renderDrag(const RenderArgs& args, const BadgeStyle& style) {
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

		// To be placed. The things are binned by where they stand, needing no tops, once each time the plan or the cell
		// size changes; a frame then reads only the clusters, and a top only for each badge drawn alone.
		if (preview.plan->change == OrderChange::Mark) {
			const std::pair<uint64_t, double> binning{preview.planRevision, style.cellMeters};
			if (previewBinned != binning) {
				previewBinned = binning;
				previewClusters.begin(style.cellMeters, style.spacingMeters, style.diameterMeters);
				for (uint32_t index = 0; index < preview.plan->things.size(); ++index) {
					const OrderThing& thing = preview.plan->things[index];
					if (thing.kind.index < args.entries.marks.size()) {
						previewClusters.add(thing.point, thing.kind.index, index);
					}
				}
				previewClusters.build();
			}
			const std::span<const BadgeClusters::Cluster> all = previewClusters.clusters();
			if (previewClusterIds.size() < all.size()) {
				previewClusterIds.resize(all.size());
			}
			std::size_t drawn = 0;
			for (std::size_t index = 0; index < all.size() && drawn < kPreviewBadgeCap; ++index) {
				const BadgeClusters::Cluster& cluster = all[index];
				if (!inView(args, style, cluster)) {
					continue;
				}
				const OrderThing& thing = preview.plan->things[previewClusters.members(cluster).front()];
				cedar::Vec2		  centre;
				const char*		  id = "order-preview-badge";
				if (const auto* creature = std::get_if<ecs::AnimalKey>(&thing.target); creature != nullptr && cluster.count == 1) {
					// Over the creature where it is drawn now while it is in sight: it may have walked on since the plan was worked
					// out. A merged badge stands where the plan found its creatures, re-binned at each new plan only, since
					// binning every frame would undo what keeps a drag frame free of work per thing.
					centre = args.camera.worldToScreen(
						followSighting(
							thing.point, args.world, args.movers, args.world.liveAnimals().find(*creature), args.sight, args.boxes,
							args.camera.ground()
						)
							.value_or(thing.point),
						args.viewportW, args.viewportH, args.pixelsPerMeter
					);
				} else if (cluster.count == 1) {
					// A preview is not a placed mark: its badge shows even up close, where the thing's own mark would stand in.
					const Top* top = thingTop(std::get<ecs::PlaceKey>(thing.target), thing.point, thing.defNameId, args);
					if (top == nullptr) {
						continue;
					}
					centre = args.camera.worldToScreen(top->place(args.camera.ground()), args.viewportW, args.viewportH, args.pixelsPerMeter);
				} else {
					centre = args.camera.worldToScreen(cluster.centre, args.viewportW, args.viewportH, args.pixelsPerMeter);
					id = clusterId(previewClusterIds, index, "order-preview-cluster", cluster);
				}
				centre.y -= style.lift;
				++drawn;
				drawBadge(args, style, Look::Placing, args.theme.get(kindColours[thing.kind.index]), thing.kind.index, centre, cluster.count, id);
			}
		} else {
			previewBinned.reset();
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
