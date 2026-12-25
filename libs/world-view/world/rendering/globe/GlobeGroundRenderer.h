#pragma once

#include "ChunkPicture.h"
#include "GroundCamera.h"

#include "world/rendering/GroundLook.h"
#include "world/rendering/GroundTileBank.h"

#include <cedar/backend/gl/GLBuffer.h>
#include <cedar/backend/gl/GLTexture.h>
#include <cedar/backend/gl/GLVertexArray.h>
#include <cedar/backend/gl/Shader.h>

#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <span>
#include <string>
#include <unordered_map>
#include <vector>

namespace worldview::globe {

	// A picture's triangles, but with those that all meet in the chunk's middle, its last corner, laid as a ring that loses every
	// other corner until none are left. The card shades pixels in blocks of four, and a block again for each triangle in it, so
	// from far off a fan's hundreds of long sides cost up to a fifth of the ground's time.
	std::vector<std::uint16_t> withoutFan(std::span<const ChunkPicture::Corner> corners, std::span<const std::uint16_t> triangles);

	// Draws the ground of a round planet's chunks. What it puts on the graphics card for a chunk goes when the chunk is no
	// longer among those it is given to draw.
	class GlobeGroundRenderer {
	  public:
		// The bank must outlive this.
		explicit GlobeGroundRenderer(const GroundTileBank& tiles);

		// About what goes to the graphics card in a frame at most, unless one picture is more. A row of chunks fits.
		static constexpr std::size_t kUploadBytes = std::size_t{8} << 20;

		struct RenderArgs {
			const GroundCamera&									 camera;
			std::span<const std::shared_ptr<const ChunkPicture>> chunks;				  // in view, the one to show first at the front
			std::span<const std::shared_ptr<const ChunkPicture>> soon = {};				  // not in view, and may be at any moment
			std::uint32_t										 seed = 0;				  // of the planet
			double												 seconds = 0.0;			  // the water's clock
			float												 framebufferScale = 1.0F; // its pixels for each of the camera's
			bool												 skips = true; // false works out edges and whorls everywhere, for tests
			std::size_t											 uploadBytes = kUploadBytes;
		};
		// Over whatever is in the frame. Pictures go to the graphics card up to `uploadBytes` in each call, what is in view before
		// what is only soon to be. A chunk's first shows from then on.
		// New pictures of chunks that show already wait there until all of them are on it, and then change in one frame, as
		// neighbours' old and new ones don't fit. So for a few frames the card has both. False when the shader doesn't build or the
		// ground's textures aren't baked.
		bool render(const RenderArgs& args);

		// Whether this is the picture that a chunk is drawn from.
		bool has(const ChunkPicture& picture) const;

		struct Chunk {
			world::globe::ChunkName name;
			std::size_t				bytes = 0;
			std::size_t				waterBytes = 0;
		};
		// What is on the graphics card now, a chunk twice while a new picture of it waits.
		std::vector<Chunk> uploaded() const;

	  private:
		struct Textures {
			std::shared_ptr<const ChunkPicture> picture;
			cedar::GLVertexArray				shape;
			cedar::GLBuffer						corners;
			cedar::GLBuffer						triangles;
			GLsizei								indexCount = 0;
			cedar::GLTexture					squares;
			cedar::GLTexture					tints;
			cedar::GLTexture					points;
			cedar::GLTexture					rows;
			cedar::GLTexture					shoreTiles;
			cedar::GLTexture					shoreDistances;
			cedar::GLTexture					shoreLooks;
			cedar::GLTexture					shoreChannels;
		};

		bool			start();
		int				uniform(const char* name);
		static Textures upload(std::shared_ptr<const ChunkPicture> picture);
		void			uploadSome(const RenderArgs& args);
		void			setLook(const RenderArgs& args);
		void			setChunk(const Textures& textures, const RenderArgs& args);

		const GroundTileBank&						tiles;
		cedar::Shader								shader;
		bool										tried = false;
		std::unordered_map<std::string, int>		uniforms;
		GroundLook									look;
		std::vector<GroundLookUniform>				lookUniforms;
		std::map<world::globe::ChunkName, Textures> onCard;
		std::map<world::globe::ChunkName, Textures> next; // on the card too, and not shown yet
	};

} // namespace worldview::globe
