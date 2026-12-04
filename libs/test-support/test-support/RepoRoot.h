#pragma once

// Where a test or benchmark finds the files it reads from the repo (assets/, fonts/, a library's own
// shaders), found when it runs. Nothing about the checkout is compiled in, so an object file is the
// same in every worktree and a compiler cache can hand it to any of them.

#include <filesystem>

namespace test_support {

	/// The name of the file that marks the top of a checkout. A bench snapshot, which keeps its
	/// executables away from the checkout that built them, has one beside its copy of assets/
	/// (scripts/perf.mjs). An array with external linkage, defined in RepoRoot.cpp, and not a constant
	/// in this header: the compiler has to emit it whole whatever it does with the uses, and
	/// scripts/perf/bench.mjs tells an executable that finds its root this way by those bytes.
	extern const char kRepoRootMarker[];

	/// The nearest folder above the running executable that holds kRepoRootMarker: the checkout the
	/// executable was built in, whatever the working directory. When no folder above the executable
	/// holds one (an executable copied out of its checkout), the run ends there with the reason on
	/// stderr and a failing exit code.
	[[nodiscard]] const std::filesystem::path& repoRoot();

} // namespace test_support
