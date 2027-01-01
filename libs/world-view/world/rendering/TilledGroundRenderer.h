#pragma once

// Worked ground as it is drawn (docs/technical/ground-state-and-strips.md, The look): under the floors and everything else
// that stands on the ground or is drawn over it. Each patch has one mesh, in metres along its own rows and made again only
// when the patch's revision moves. It is built off this thread and uploaded a part a frame, and the one before it draws
// until all of it is there. Panning and zooming build nothing: a patch is placed each frame by its frame's footing
// (world::GroundTurn), as flat ground is. The soil's colour and the furrows' strength are <TilledGround> in
// construction/rendering.xml, and need no mesh made again. Main thread only.
//
// A stretch being worked draws the same way, as far as work has come. Its mesh is made once, here, and cut again when work
// has moved by half a pixel. Once joined it draws on until its patch's mesh has it too.

#include "world/rendering/LevelBuilder.h"
#include "world/rendering/TilledGroundMesh.h"

#include <assets/placement/RenderFrame.h>
#include <cedar/primitives/InstanceData.h>
#include <cedar/primitives/WorldCamera.h>
#include <fields/WorkedGround.h>
#include <polygon/Region.h>

#include <cstddef>
#include <cstdint>
#include <deque>
#include <memory>
#include <optional>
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
		void draw(const fields::WorkedGround& worked, const assets::RenderFrame& frame);

		/// How many meshes have taken their place on the ground, for tests.
		[[nodiscard]] std::uint64_t meshesLaid() const { return laid; }

	  private:
		struct Uploaded {
			geometry::Vec2i64						origin;
			float									reachMeters = 0.0F;
			std::vector<cedar::InstancedMeshHandle> soil;
			std::vector<cedar::InstancedMeshHandle> furrows;
		};

		struct Patch {
			std::uint64_t					revision = 0; // of the last build finished
			std::optional<TilledGroundKey>	building;
			std::optional<TilledGroundMesh> built; // until all of it is in `rising`
			Uploaded						rising;
			Uploaded						drawn;
			std::uint64_t					drawnRevision = 0;
		};

		struct Joined {
			std::size_t	  patch = 0; // among `patches`
			std::uint64_t revision = 0;
		};

		struct ShownStretch {
			fields::Stretch				stretch; // as it was last seen
			TilledGroundMesh			whole;
			std::optional<std::int64_t> cutAt; // where along the row `drawn` goes to
			Uploaded					drawn;
			std::optional<Joined>		joined; // the first revision of its patch that has it
		};

		void collectFinished();
		/// At most kTilledChunkVertices a frame, or one larger mesh.
		void uploadBuilt();
		void followStretches(const fields::WorkedGround& worked);
		/// False once it need not be drawn.
		[[nodiscard]] bool follow(ShownStretch& shown, const fields::WorkedGround& worked) const;
		static void		   drawStretch(ShownStretch& shown, const assets::RenderFrame& frame);
		/// The camera for a mesh that lies in `rows`, or nullopt when none of it is in view.
		[[nodiscard]] static std::optional<cedar::Primitives::WorldCamera>
					cameraOver(const Uploaded& mesh, const fields::RowAxes& rows, const assets::RenderFrame& frame);
		static void drawGround(const Uploaded& mesh, const cedar::Primitives::WorldCamera& camera, const assets::RenderFrame& frame);

		std::vector<Patch>		  patches; // as WorkedGround has them
		std::vector<ShownStretch> stretches;
		std::deque<std::size_t>	  uploadQueue; // the patches whose mesh is built, the first built first
		std::uint64_t			  laid = 0;
		Builder::BuildFn		  build;
		std::optional<Builder>	  builder; // made with the first patch, as its threads are
	};

} // namespace worldview
