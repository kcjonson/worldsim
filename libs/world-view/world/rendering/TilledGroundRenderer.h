#pragma once

// Worked ground as it is drawn (docs/technical/ground-state-and-strips.md, The look): under the floors and everything else
// that stands on the ground or is drawn over it. Each patch has one mesh, in metres along its own rows and made again only
// when the patch's revision moves. It is built off this thread and uploaded a part a frame, and the one before it draws
// until all of it is there. Panning and zooming build nothing: a patch is placed each frame by its frame's footing
// (world::GroundTurn), as flat ground is. Each use of the ground has its look from <TilledGround> in
// construction/rendering.xml, whose tones need no mesh made again. Main thread only.
//
// A stretch being tilled or reaped draws the same way, as far as work has come, as what it will be: a reaped one has its
// stubble right behind the reaper. Its mesh is made once, here, and cut again when work has moved by half a pixel.
//
// Ground that passes from one patch to another always has soil. Each patch's mesh is laid by itself, so one that is replaced
// is kept under the rest until every patch that changed by then is drawn with its change. A stretch lies over the patches,
// since what it works may have another look in one of them, and once joined it is kept there by the same rule.

#include "world/rendering/LevelBuilder.h"
#include "world/rendering/TilledGroundMesh.h"

#include <assets/placement/RenderFrame.h>
#include <cedar/graphics/Color.h>
#include <cedar/math/Types.h>
#include <cedar/primitives/InstanceData.h>
#include <fields/WorkedGround.h>
#include <polygon/Region.h>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <vector>

namespace worldview {

	/// How much of their strength the furrows keep at `pixelsPerMeter`, from 0 to 1: they go before they are too close
	/// together on the screen to tell apart.
	[[nodiscard]] float furrowShare(float pixelsPerMeter);

	struct TilledGroundKey {
		std::size_t	  patch = 0; // among WorkedGround::patches()
		std::uint64_t revision = 0;
		/// What the patch held at that revision, which is not compared.
		std::shared_ptr<const std::vector<geometry::RegionPolygon>> ground;
		/// Of Worked ground, nor is this.
		std::optional<Stubble> stubble;

		bool operator==(const TilledGroundKey& other) const { return patch == other.patch && revision == other.revision; }

		struct Hash {
			std::size_t operator()(const TilledGroundKey& key) const noexcept;
		};
	};

	class TilledGroundRenderer {
	  public:
		using Builder = LevelBuilder<TilledGroundKey, TilledGroundMesh>;

		TilledGroundRenderer();
		/// Builds each mesh with `build` instead, for tests.
		explicit TilledGroundRenderer(Builder::BuildFn build);

		/// Every patch and stretch in view, drawn at once: nothing may be queued with the primitives that belongs under it.
		/// `overSoil` has a colour for each patch that lies over its soil where it is Sown, its alpha how much of the soil it
		/// hides (CropRenderer::overSoil). A patch past its end has bare soil.
		void draw(const fields::WorkedGround& worked, const assets::RenderFrame& frame, std::span<const cedar::Color> overSoil = {});

		/// How many meshes have taken their place on the ground, for tests.
		[[nodiscard]] std::uint64_t meshesLaid() const { return laid; }

	  private:
		struct Uploaded {
			geometry::Vec2i64						origin;
			float									reachMeters = 0.0F;
			std::vector<cedar::InstancedMeshHandle> soil;
			std::vector<cedar::InstancedMeshHandle> furrows;
			std::vector<cedar::InstancedMeshHandle> straws;
			std::vector<cedar::Rect>				strawBoxes; // round each of them, in metres from `origin`
		};

		struct Patch {
			std::uint64_t					revision = 0; // of the last build finished
			std::optional<TilledGroundKey>	building;
			std::optional<TilledGroundMesh> built; // until all of it is in `rising`
			std::size_t						builtVertices = 0;
			Uploaded						rising;
			Uploaded						drawn;
			std::uint64_t					drawnRevision = 0;

			/// Whether it will not be drawn as it was at `wanted`, since that build or a later one failed.
			[[nodiscard]] bool hasFailed(std::uint64_t wanted) const { return revision >= wanted && drawnRevision < wanted && !built; }
		};

		struct ShownStretch {
			fields::Stretch				stretch; // as it was last seen
			TilledGroundMesh			whole;
			std::optional<std::int64_t> cutAt; // where along the row `drawn` goes to
			Uploaded					drawn;
		};

		struct Awaited {
			std::size_t	  patch = 0; // among `patches`
			std::uint64_t revision = 0;
		};

		/// What was drawn, on ground that another mesh will have.
		struct Kept {
			Uploaded				   mesh;
			fields::RowAxes			   rows;
			fields::GroundState		   state = fields::GroundState::Tilled;
			std::optional<std::size_t> joinedTo; // of a stretch: the patch that took it
			std::vector<Awaited>	   awaited;
		};

		void collectFinished();
		/// At most kTilledChunkVertices a frame, or one larger mesh. The smallest patch first: a hectare of stubble takes over ten
		/// frames, and nothing small is to wait for that.
		void uploadBuilt(const std::vector<fields::GroundPatch>& grounds);
		void followStretches(const fields::WorkedGround& worked);
		/// Keeps a stretch that is no longer worked, if it was joined, while any patch isn't drawn as it is now.
		void keepJoined(ShownStretch& shown, const std::vector<fields::GroundPatch>& grounds);
		void dropKept(const std::vector<fields::GroundPatch>& grounds);
		void keep(Kept old);
		/// The patches not drawn as they are now, but for those whose mesh as they are now could not be built.
		[[nodiscard]] std::vector<Awaited> notYetDrawn(const std::vector<fields::GroundPatch>& grounds) const;
		static void						   cutToReached(ShownStretch& shown);

		std::vector<Patch>		  patches; // as WorkedGround has them
		std::vector<ShownStretch> stretches;
		std::vector<Kept>		  kept;
		std::vector<std::size_t>  toUpload; // the patches whose mesh is built, the first built first
		std::uint64_t			  laid = 0;
		Builder::BuildFn		  build;
		std::optional<Builder>	  builder; // made with the first patch, as its threads are
	};

} // namespace worldview
