#pragma once

// SelectionOutline - a selected entity's silhouette, injected into the entity depth-sort stream so a nearer entity
// correctly occludes a farther selection's outline. Built by SelectionSystem (world-space lines and the depth each
// piece draws at), consumed by InstancedEntityRenderer::emitSorted. Most entities are one piece of closed rings at
// the depth key they draw by (a dynamic entity's is worldview::dynamicDrawKey, a static one's its ground-contact
// anchorY); a parts item is a piece of open lines a depth strip, each at its strip's anchor, so a colonist in front
// of one end of a turned item draws over that end's outline and under the other's (rotatable-placed-items 15).

#include <assets/ItemView.h>
#include <cedar/math/Types.h>
#include <world/chunk/ChunkCoordinate.h>

#include <glm/vec2.hpp>
#include <glm/vec4.hpp>

#include <cstddef>
#include <optional>
#include <span>
#include <vector>

namespace worldview {

	struct SelectionOutline {
		struct Piece {
			std::vector<std::vector<cedar::Vec2>> lines; // world metres
			bool									   closed = true;
			float									   anchorY = 0.0F; // drawn just behind entities with a larger anchorY
		};
		std::vector<Piece> pieces; // ascending anchorY
		/// The lines, the anchors, and itemPosition are metres from this chunk's corner: for an ECS entity the chunk
		/// DynamicEntityRenderSystem measures from, so the keys equal its own bit for bit; for a placed entity the play
		/// frame's zero, where the placed entities are, until they hand out points (world-coordinates.md 13, step 16).
		world::ChunkCoordinate origin;
		/// The outline draws behind its owner: each piece's anchorY is the owner's own depth key, exactly as the
		/// renderer sorts the owner, and the piece draws before every upright at that key, the owner among them, so
		/// the owner covers the inner half of the line. Set whenever the owner's def has a motion with clips, not
		/// only on the frames it moves: an animated thing's ring sits behind it standing or walking, so the ring
		/// never changes width as it starts or stops. Otherwise the outline draws over an owner at its own key.
		bool behindOwner = false;
		/// A parts item's layout and position, so its own strips, which the outline lies over, don't split its pieces.
		const assets::ItemLayout* itemLayout = nullptr;
		glm::vec2				  itemPosition{0.0F, 0.0F};
		glm::vec4				  rgba{1.0F, 0.85F, 0.0F, 0.9F};
		float					  widthPx = 4.0F;
		bool					  valid = false;
	};

	/// A box on the screen, in pixels.
	struct ScreenBox {
		cedar::Vec2 min{0.0F, 0.0F};
		cedar::Vec2 max{0.0F, 0.0F};

		[[nodiscard]] bool meets(const ScreenBox& other) const {
			return min.x <= other.max.x && other.min.x <= max.x && min.y <= other.max.y && other.min.y <= max.y;
		}
	};

	/// Where in the stream an outline's pieces draw (rotatable-placed-items 15). A piece draws before the first upright
	/// strictly nearer than its anchor, or, behind its owner, before the first at its anchor or nearer. Consecutive
	/// pieces join into one draw at the largest anchor among them unless an upright other than the item's own strips
	/// sorts between them and its box meets theirs. Each draw closes every open run, so the fewer the better; a lone
	/// piece draws exactly where a single outline always has.
	class OutlineCursor {
	  public:
		/// Starts a frame over pieces, ascending by anchor, each with its screen box (padded by the line's half width),
		/// drawn behind their owner or not (SelectionOutline::behindOwner).
		void begin(std::span<const float> anchors, std::span<const ScreenBox> boxes, bool behindOwner);

		/// How many pieces, from drawnSoFar(), to draw before an upright at `anchorY`: its box (nullopt when not known,
		/// taken to meet), and whether it is one of the outlined item's own strips.
		[[nodiscard]] size_t before(float anchorY, const std::optional<ScreenBox>& box, bool ownStrip);

		/// The pieces still to draw once the stream has ended, from drawnSoFar().
		[[nodiscard]] size_t remaining();

		[[nodiscard]] size_t drawnSoFar() const { return drawn; }

	  private:
		std::span<const float>	   pieceAnchors;
		std::span<const ScreenBox> pieceBoxes;
		bool					   piecesBehindOwner = false;
		size_t					   drawn = 0;
		size_t					   passed = 0;
	};

} // namespace worldview
