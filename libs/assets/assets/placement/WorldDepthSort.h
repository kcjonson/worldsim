#pragma once

// World-space 2.5D depth sorting (Visual Layering epic, Story A).
//
// The world camera is a pure scaled top-down ortho, so in the render frame, whose
// axes are the screen's (RenderFrame.h), a larger y draws lower on screen, toward
// the viewer: one y key is enough to order 2.5D occlusion at any turn of the view. Every
// renderable gets a canonical ground-contact anchorY; the tall upright occluders
// (trees, bushes, rocks), every built wall's depth strips, and every dynamic ECS
// entity (colonists, dropped / packaged items) are merged and stable-sorted
// ascending by anchorY, then submitted in that order so submission order ==
// depth order (larger anchorY submitted last = drawn in front). Terrain,
// groundcover, and baked SHORT flora stay an unsorted background below this
// stream. GL_DEPTH_TEST stays disabled; this is a pure CPU painter's sort.

#include "assets/placement/EntitySprite.h"
#include "assets/placement/InstanceTransform.h"
#include "assets/placement/SpatialIndex.h"
#include "world/camera/WorldCamera.h"
#include "world/chunk/ChunkCoordinate.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <span>
#include <unordered_map>
#include <vector>

namespace cedar {
struct TessellatedMesh;
}

namespace assets {

	// RenderContext is only referenced by-reference in WorldDepthGather::gather's
	// signature; forward-declaring it keeps RenderContext.h (which transitively pulls in
	// PlacementExecutor and other heavy deps) out of this widely-included header. The
	// include lives in WorldDepthSort.cpp, where gather() is defined.
	struct RenderContext;
	struct AssetDefinition;

	// Canonical anchorY rule: the world-Y of a renderable's ground-contact line: its
	// position's world-Y (the pivot every renderable is drawn about) plus the contact
	// line's local-Y (anchorLocalY, already turned by the rotation) scaled by the entity scale.
	// Larger draws later / in front.
	[[nodiscard]] inline float computeAnchorY(float originWorldY, float anchorLocalY, float scale) {
		return InstanceTransform({0.0F, originWorldY}, 0.0F, scale).toWorld({0.0F, anchorLocalY}).y;
	}

	// Local-space Y extent (min, max) of a template mesh; {0, 0} for null / empty.
	struct MeshYExtent {
		float minY = 0.0F;
		float maxY = 0.0F;
	};
	[[nodiscard]] MeshYExtent meshYExtent(const cedar::TessellatedMesh* mesh);

	// The pivot-frame Y of a renderable's ground-contact line, before its scale: the lower
	// edge of its def's footprint for that age class (a tree's trunk foot) turned by
	// `rotation` when it has one, else the mesh's bottom-most local-Y. A polygon's line is the lower of its two
	// side ends, where its front edge begins: nothing behind it stands lower, and what stands by a front corner,
	// above its lowest point, is still in front. A footprint wins so
	// what a tree draws below its foot (contact shadow, root flare, grass) does not pull it
	// forward in the sort. The footprint and the mesh are both in the def's pivot frame.
	[[nodiscard]] float anchorLocalY(const AssetDefinition* def, uint8_t ageClass, MeshYExtent mesh, float rotation);

	/// A skeleton figure's depth key (skeleton-figures 5.9): its origin on the ground, the point under its hips, which
	/// stays put through its walk; lying on the ground, the point of it nearest the viewer, `frontGroundY` from its
	/// origin (FigureMesh's).
	[[nodiscard]] inline float figureAnchorY(float originWorldY, bool lying, float frontGroundY) {
		return lying ? originWorldY + frontGroundY : originWorldY;
	}

	/// The ground a low solid stands on within one stretch of screen columns (an item's depth strip, a loose pile's
	/// sprite), in the metres its records are in: its northern edge, and the key it is drawn at, its southern one.
	struct GroundSpan {
		float minX = 0.0F;
		float maxX = 0.0F;
		float backY = 0.0F;
		float frontKey = 0.0F;
	};

	/// A standing figure's depth key among the low solids by it (skeleton-figures 5.9). Its origin's y orders it
	/// against what is behind or in front of it. A solid it stands beside, its origin between the solid's northern
	/// and southern edges, is neither: the figure cannot be inside it, so what of the figure is drawn in the solid's
	/// columns (minX to maxX, a hand or a shoulder past its end) is over it, and the figure is keyed just after it.
	[[nodiscard]] inline float figureKeyBeside(float originY, float minX, float maxX, std::span<const GroundSpan> spans) {
		float key = originY;
		for (const GroundSpan& span : spans) {
			if (span.backY < originY && originY <= span.frontKey && span.minX < maxX && minX < span.maxX) {
				key = std::max(key, std::nextafter(span.frontKey, std::numeric_limits<float>::infinity()));
			}
		}
		return key;
	}

	/// The wallGraph of an upright that is no wall's.
	inline constexpr uint32_t kNotAWall = std::numeric_limits<uint32_t>::max();

	// One upright of the stream, with what culling, sorting and drawing read copied out of its entity,
	// so a frame walks these instead of the entities scattered over the spatial index's cells.
	struct Upright {
		float				anchorY = 0.0F;
		glm::vec2			position{0.0F, 0.0F};
		float				rotation = 0.0F;
		float				scale = 1.0F;
		glm::vec4			colorTint{1.0F, 1.0F, 1.0F, 1.0F};
		uint32_t			templateId = 0;
		bool				isAnimated = false; // per-part deformed colonist -> CPU path, breaks instanced runs
		const ItemLayout*	itemLayout = nullptr; // a parts item's depth strip: drawn from its view, not its template
		uint32_t			strip = 0;
		uint64_t			layoutGeneration = 0;
		const std::vector<PartTransform>* partTransforms = nullptr; // an animated sprite's, for its CPU path
		const FigureMesh*				  figureMesh = nullptr;		// a skeleton figure's mesh at its pose
		uint32_t						  figureSlice = EntitySprite::kWholeFigure; // the slice of it drawn, for a seated figure
		/// A wall graph's depth strip (walls-with-height 8.3): the graph as the wall views number it this frame, with
		/// `strip` its strip in the graph's cut and `position` the graph's origin.
		uint32_t wallGraph = kNotAWall;
	};

	/// The upright a sprite draws as; animated when it carries part transforms.
	[[nodiscard]] Upright uprightOf(const EntitySprite& sprite);

	/// The upright a placed static draws as in the depth gather: measured from the middle of the chunk whose index holds
	/// it along the frame's axes (that chunk's turn, RenderFrame::turnOf), so its key is the same wherever the camera is.
	/// Anything that must match a static's key bit for bit (a selection outline) takes it from here.
	[[nodiscard]] Upright staticUprightOf(const PlacedEntity& entity, const world::ViewTurn& axes);

	// One sortable reference into the merged upright-occluder + actor stream, keyed and placed in the render frame: the
	// upright's own key and position are measured from a chunk's middle.
	struct DepthSortItem {
		float		   anchorY = 0.0F;
		const Upright* upright = nullptr;
		glm::vec2	   position{0.0F, 0.0F};
	};

	// One wall graph's strips in view, their uprights ascending by anchor and measured from `origin` in the render frame,
	// where the middle of the graph's chunk is along the axes the graph was laid for.
	struct WallStretch {
		std::span<const Upright> uprights;
		glm::vec2				 origin{0.0F, 0.0F};
		/// How much further down the screen the graph's middle has turned since it was laid. It goes on every strip's key
		/// alike, so the strips keep their order.
		float turnedDown = 0.0F;
	};

	// Gathers one frame's frustum-culled, Y-sorted upright stream: visible tall static
	// occluders from the placement index merged with the visible walls' strips and the
	// dynamic ECS entities, stable-sorted by anchorY, so equal keys keep insertion order
	// (a packaged crate stays behind its item, and a colonist on a wall strip's own anchor
	// draws over it). Short flora and groundcover draw on their own paths (baked
	// mesh, GroundcoverRenderer) and stay out of the stream. Both anchorY and the
	// tall/short classification are precomputed (statics at placement time in
	// PlacementExecutor, dynamics in DynamicEntityRenderSystem), so this does no
	// per-entity string/mesh lookups.
	//
	// Each chunk's statics are kept as Uprights sorted between frames, rebuilt when its tall
	// entities change and laid out again when the chunk has turned by a couple of degrees, so a frame culls
	// the stretch of each list the view's rows can reach, sorts what a turn since has put out of
	// order, and merges them, instead of querying every static in view. The result is the same sequence
	// a stable sort of the chunks' queries, in the view's order, then the wall stretches, then
	// the dynamic entities, would give. Its items point into the gather and the stretches, valid
	// until the next gather.
	class WorldDepthGather {
	  public:
		/// `wallStretches` holds one stretch a wall graph in view, its strips' uprights sorted by anchorY
		/// already (walls do not move): they are merged with each other, then as one with the rest.
		void gather(const RenderContext& ctx, std::span<const WallStretch> wallStretches, std::vector<DepthSortItem>& out);

		/// How many of the last gather's uprights are depth strips, parts items' and walls': a bound on the
		/// distinct strips the frame draws, whatever the registry and the wall views keep.
		[[nodiscard]] uint32_t stripUprightCount() const { return stripUprights; }

		/// The chunks the last gather walked: the view's.
		[[nodiscard]] uint32_t chunksWalked() const { return walked; }

		/// Bytes the chunk's kept statics hold (world/chunk/ChunkMemory.h's rules); 0 while none are kept.
		[[nodiscard]] size_t chunkBytes(world::ChunkCoordinate chunk) const;

		/// Drop the chunk's kept statics: it left the view's trail. A chunk in the trail keeps them between frames.
		void forgetChunk(world::ChunkCoordinate chunk) { chunks.erase(chunk); }

	  private:
		// A chunk's statics as of its index's tallVersion(), stable-sorted by anchorY from the index's
		// query order, the box their positions span, and the farthest any anchorY is from its
		// position's y.
		struct ChunkStatics {
			// Where a static stands along the ground's axes, how far its anchor is below its position on the screen, and
			// its place in the index's query order.
			struct Standing {
				glm::vec2 ground{0.0F, 0.0F};
				float	  anchorRise = 0.0F;
				uint32_t  order = 0;
			};
			const SpatialIndex* index = nullptr;
			uint64_t			tallVersion = 0;
			float				anchorReach = 0.0F;
			glm::vec2			min{0.0F, 0.0F};
			glm::vec2			max{0.0F, 0.0F};
			std::vector<Upright>  statics;
			std::vector<Standing> standing; // one a static, in their order
			double				  turn = 0.0; // what the statics are laid out and sorted at
		};
		std::unordered_map<world::ChunkCoordinate, ChunkStatics> chunks;
		std::vector<size_t>										 segmentEnds; // per chunk, where its items end in out
		std::vector<Upright>									 dynamics;	  // this frame's visible dynamic entities
		std::vector<uint32_t>									 sortOrder;	  // scratch for layOut
		uint32_t												 stripUprights = 0;
		uint32_t												 walked = 0;

		/// The chunk's sorted statics, rebuilt when its index is new or its tall entities changed, and laid out at `turn` or close to it.
		const ChunkStatics& staticsOf(world::ChunkCoordinate coord, const SpatialIndex& index, double turn);
		/// Places and sorts the chunk's statics at `turn` from where they stand on the ground.
		void layOut(ChunkStatics& chunk, double turn);
	};

} // namespace assets
