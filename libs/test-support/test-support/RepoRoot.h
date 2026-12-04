#pragma once

// Where a test or benchmark finds the files it reads from the repo (assets/, fonts/, a library's own
// shaders), found when it runs. Nothing about the checkout is compiled in, so an object file is the
// same in every worktree and a compiler cache can hand it to any of them.

#include <filesystem>

namespace test_support {

	/// The file that marks the top of a checkout. A bench snapshot, which keeps its executables
	/// outside any checkout, has one beside its copy of assets/ (scripts/perf.mjs).
	inline constexpr const char* kRepoRootMarker = ".worldsim-root";

	/// The nearest folder above the running executable that holds kRepoRootMarker: the checkout the
	/// executable was built in, whatever the working directory. When no folder above the executable
	/// holds one (an executable copied out of its checkout), the run ends there with the reason on
	/// stderr and a failing exit code.
	[[nodiscard]] const std::filesystem::path& repoRoot();

} // namespace test_support
