#pragma once

// AssetThumbnail - a ui component that draws an asset through the game's render pipeline
// (assets::prepareAsset), fit to its own box. The one piece of custom rendering in the asset
// manager; everything else is salal's ui. With the collider shown, the asset's collision shape is drawn
// over the art, or "no collider" in the corner when it has none. A ground tile is framed on its square
// and clipped to it, built at the detail its square shows on screen, and with `tiles` above 1 it is drawn
// tiles x tiles, edge to edge, to show its seams. Meshes are cached across thumbnails, the least recently
// fetched dropped past a byte budget.
//
// Art that doesn't move is drawn once into a render target, in the layout pass that places the thumbnail
// or the update after it changes, and each frame draws that picture: a ground tile is hundreds of
// thousands of triangles, and a ground def's detail shows it fifteen times. Only an animated preview of
// an asset whose motion clip drives a part draws its meshes every frame.
//
// A skeleton figure's still picture is the figure standing, facing the viewer, in its first outfit, and a
// garment's is the garment on the figure it fits (AssetRegistry::buildMeshes). A figure's animated preview
// plays the picked clip from the figure's own meshes, a step of the cycle each, built as the sweep reaches them.

#include <cedar/graphics/Rect.h>
#include <cedar/resources/RenderTarget.h>
#include <sitka/Component.h>
#include <cedar/vector/Types.h>

#include <glm/vec2.hpp>

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

namespace cedar {
	class CoordinateSystem;
}

namespace assets {
	struct MotionClip;
	struct PartTransform;
}

namespace asset_manager {

	struct ThumbnailMesh; // one asset's meshes at one size and seed, as the cache keeps them (AssetThumbnail.cpp)
	struct FigureCycle;	  // a figure def's picked clip, a mesh a step of its cycle (AssetThumbnail.cpp)

	class AssetThumbnail : public sitka::Component {
	  public:
		struct Args {
			UI_COMMON_ARGS
			std::string defName;
			uint32_t	seed = 42U;
			bool		animated = false; // sweep the asset's motion clip (the detail preview; the tree's stay still)
			bool		collider = false;
			int			tiles = 1; // a ground tile repeated tiles x tiles; other assets ignore it
			/// The app's, required: its pixel ratio says how many device pixels the picture needs, and it is
			/// put back after the picture is drawn offscreen (there's no picture without it, logged).
			cedar::CoordinateSystem* coordinateSystem = nullptr;
		};

		explicit AssetThumbnail(const Args& args);

		void setAsset(std::string defName, uint32_t seed = 42U);
		// The clip an animated preview plays, by name. A cutout asset that lacks it plays its first, a figure stands.
		void setClip(std::string name);
		// The kind of mark the asset is drawn with (AssetMarks.h); empty draws it unmarked.
		void setMark(std::string kind);

		// Drop all cached meshes (call after an asset reload so thumbnails rebuild).
		static void clearCache();

		[[nodiscard]] const char* typeName() const override { return "AssetThumbnail"; }

	  protected:
		void update(float dt) override;
		void render() override;

	  private:
		// Device pixels a ui unit: the ui's scale times the window's pixel ratio.
		[[nodiscard]] float pixelScale() const;
		// Fetches the mesh when what it was built for changed; true when it did.
		bool ensureMesh();
		// The clip this preview poses each frame (the picked one, else walk, else the first), so it can't be drawn once; null for
		// still art, a tree row, or a clip that drives nothing.
		[[nodiscard]] const assets::MotionClip* motionClip() const;
		// A figure def's animated preview: the picked clip's cycle, made when the clip or the assets change. Null for
		// anything else.
		[[nodiscard]] FigureCycle* figureCycle();
		void					   drawFigure(FigureCycle& cycle);
		// Draws the picture again when the mesh changed and the art is still.
		void			   refreshPicture();
		void			   drawMeshes(const std::unordered_map<std::string, assets::PartTransform>& xforms, float fade, int32_t key);
		void			   drawPicture();
		void			   drawCollider();
		// A point in the asset's pivot frame (its mesh's) in this box, by the fitToRect math the
		// preview applied to the mesh.
		[[nodiscard]] cedar::Vec2 meshToLocal(const glm::vec2& point) const;

		std::string							 defName;
		std::string							 clipName = "walk";
		std::string							 markKind;
		uint32_t							 seed;
		bool								 animated;
		bool								 collider;
		int									 tiles;
		cedar::CoordinateSystem*			 coordinateSystem;
		cedar::RenderTarget				 picture; // the still art at fetchedSize, in device pixels
		bool								 pictureStale = true;
		int									 repeat = 1;						   // tiles, once the asset turns out to be a ground tile
		std::shared_ptr<const ThumbnailMesh> mesh;								   // shared with the cache, which may drop it first
		std::shared_ptr<FigureCycle>		 cycle;
		cedar::Rect					 sourceBounds{0.0F, 0.0F, 0.0F, 0.0F}; // framed region of the current asset
		cedar::Rect					 targetRect{0.0F, 0.0F, 0.0F, 0.0F};   // the fit's target: this box, or one tile of it
		std::optional<cedar::Rect>		 clip;								   // a ground tile's square in targetRect
		bool								 dirty = true;
		uint64_t							 cacheGen = 0; // the cache's generation when mesh was fetched; a reload since => refetch
		cedar::Vec2					 fetchedSize{0.0F, 0.0F};
		float								 fetchedScale = 0.0F;
	};

} // namespace asset_manager
