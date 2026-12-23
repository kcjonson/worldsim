#pragma once

// The file a def names (its drawings, scripts, and motion), resolved to one the game may open: a mod's name could
// otherwise be a Windows device, whose open or read never returns, or lead out of the mod's folder.

#include <filesystem>
#include <map>
#include <optional>
#include <string>

namespace assets {

	/// The start of a name that is read from a shared folder rather than the def's own.
	inline constexpr const char* kSharedFilePrefix = "@shared/";

	/// Whether a component of `name` is one Windows opens as a device whatever folder, extension, or trailing dots and
	/// spaces are written with it: CON, PRN, AUX, NUL, COM1 to COM9, LPT1 to LPT9, CONIN$, CONOUT$, in any case.
	/// The same on every platform, so a mod that loads on one loads on all.
	[[nodiscard]] bool namesWindowsDevice(const std::string& name);

	/// Whether the system's encoding holds every character of the path. `string()` throws for one it doesn't, which only
	/// Windows has: a Japanese name where the code page is 1252.
	[[nodiscard]] bool systemEncodes(const std::filesystem::path& path);

	/// What a load says of a file or folder systemEncodes is false for, worded to follow what it is.
	inline constexpr const char* kUnencodableName = "has a name the system's encoding can't hold, so the game can't open it; rename it";

	/// Resolves names for one load, each folder once.
	class NamedFiles {
	  public:
		struct Args {
			std::string			  written; ///< the name as the def writes it, '/' between folders
			std::filesystem::path folder;  ///< the def's own, which the file must be inside
			/// Where an @shared/ name is read from, and must be inside: empty when none is configured, unset when this kind of
			/// name can't be shared.
			std::optional<std::filesystem::path> shared;
		};
		struct Resolved {
			std::filesystem::path path;	   ///< the folder as given and the name as written, what a caller opens; it may not exist
			std::string			  problem; ///< why the game doesn't open it, worded to follow the name; empty when it may
		};

		/// Never opens the file, and never throws.
		[[nodiscard]] Resolved resolve(const Args& args);

	  private:
		/// Whether the file, every link in its path followed, is inside the folder with its own links followed.
		bool staysInside(const std::filesystem::path& file, const std::filesystem::path& folder);

		std::map<std::filesystem::path, std::filesystem::path> followedFolders;
	};

} // namespace assets
