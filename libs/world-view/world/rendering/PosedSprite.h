#pragma once

// How a cutout creature's facing sprite is drawn for its pose (ecs::creaturePose), for what must agree with
// DynamicEntityRenderSystem about a creature that is not walking: the click hit-test, the selection outline, and a
// marker over its head. A skeleton figure has no facing sprite (FigureDrawing draws it).

#include <assets/AssetRegistry.h>
#include <assets/MotionDef.h>
#include <assets/MotionEval.h>
#include <assets/placement/InstanceTransform.h>
#include <ecs/CreaturePose.h>
#include <ecs/World.h>
#include <ecs/components/Appearance.h>
#include <ecs/components/FacingDirection.h>
#include <world/coordinates/WorldPoint.h>
#include <world/rendering/TemplateBounds.h>
#include <world/rendering/ViewFrame.h>

#include <glm/mat2x2.hpp>
#include <glm/matrix.hpp>
#include <glm/vec2.hpp>

#include <algorithm>
#include <limits>
#include <string>
#include <string_view>

namespace worldview {

	struct PosedSprite {
		/// The def it draws: the base name plus its facing's suffix.
		std::string defName;
		ecs::CreaturePose pose;
		/// The def's motion, null for none.
		const assets::MotionDef* motion = nullptr;
		/// What its pose's clip does to the whole body (laid down to sleep); identity with no such clip.
		assets::PartTransform body;

		/// A point of the template drawn with the sprite at `position`.
		[[nodiscard]] glm::vec2 toWorld(glm::vec2 position, float scale, glm::vec2 local) const {
			return assets::InstanceTransform(position, 0.0F, scale).toWorld(body.apply(local));
		}
		/// The point of the template drawn at `drawn`, with the sprite at `position`.
		[[nodiscard]] glm::vec2 toLocal(glm::vec2 position, float scale, glm::vec2 drawn) const {
			return glm::inverse(body.linear) * (assets::InstanceTransform(position, 0.0F, scale).toLocal(drawn) - body.translate);
		}
	};

	/// `seen` is how its place is (ViewFrame::at): the turn there picks the side drawn.
	[[nodiscard]] inline PosedSprite posedSprite(const ecs::World& world, ecs::EntityID entity, const std::string& baseDefName, const StandingView& seen) {
		PosedSprite		 sprite{.defName = baseDefName, .pose = ecs::creaturePose(world, entity)};
		std::string_view side;
		if (const auto* facing = world.getComponent<ecs::FacingDirection>(entity)) {
			side = ecs::directionSuffix(seen.facing(facing->direction));
			sprite.defName += side;
		}
		sprite.motion = assets::AssetRegistry::Get().getMotion(sprite.defName);
		if (sprite.motion != nullptr && !sprite.pose.motion.empty()) {
			if (const assets::MotionClip* clip = sprite.motion->findClip(sprite.pose.motion, side)) {
				sprite.body = assets::evaluateBody(*clip, 0.0F);
			}
		}
		return sprite;
	}

	/// Where the top of a creature's sprite is drawn, standing at `standing` or where its pose puts it: the highest corner of
	/// its template's box as drawn, over the box's middle, the box read through `boxes`. A marker over a colonist's head and
	/// a hunt mark's badge stand on it. `ground` is the camera's.
	[[nodiscard]] inline world::WorldPoint spriteTop(
		const ecs::World& world, ecs::EntityID entity, const ecs::Appearance& appearance, world::WorldPoint standing, TemplateBoundsCache& boxes,
		const world::GroundTurn& ground = {}
	) {
		const StandingView	   seen = ViewFrame(standing, ground).at(standing);
		assets::AssetRegistry& registry = assets::AssetRegistry::Get();
		const PosedSprite	   posed = posedSprite(world, entity, appearance.defName, seen);
		const cedar::Rect	   bounds = boxes.bounds(registry, registry.templateId(posed.defName, appearance.traits));
		const glm::vec2	  origin{0.0F, 0.0F};
		glm::vec2		  top = posed.toWorld(origin, appearance.scale, {bounds.x + bounds.width * 0.5F, bounds.y + bounds.height * 0.5F});
		top.y = std::numeric_limits<float>::max();
		for (const glm::vec2 corner :
			 {glm::vec2{bounds.x, bounds.y}, glm::vec2{bounds.x + bounds.width, bounds.y}, glm::vec2{bounds.x, bounds.y + bounds.height},
			  glm::vec2{bounds.x + bounds.width, bounds.y + bounds.height}}) {
			top.y = std::min(top.y, posed.toWorld(origin, appearance.scale, corner).y);
		}
		return posed.pose.point.value_or(standing) + seen.axes().toGround(top);
	}

} // namespace worldview
