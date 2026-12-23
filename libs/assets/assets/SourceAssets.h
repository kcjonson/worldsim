#pragma once

#include <filesystem>

namespace assets {

	/// The assets/ folder of the source tree the executable (else the working directory) is in, so an asset tool reads the
	/// files being edited and not the build-time copy staged beside it. Empty outside a source tree (a shipped build).
	std::filesystem::path findSourceAssetsRoot();

} // namespace assets
