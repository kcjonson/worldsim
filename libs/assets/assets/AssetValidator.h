#pragma once

// Load-time validation of asset definitions. Surfaces the problems the loader
// otherwise swallows (silent coercions, documented-but-ignored fields, missing
// references, duplicate names, orphaned files), so the game (at launch) and the
// Asset Manager share one rule set and one report.

#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace assets {

	enum class Severity {
		Warning,
		Error,
	};

	struct ValidationIssue {
		Severity	severity;
		std::string defName; // empty for file/folder-level issues
		std::string field;	 // empty if not field-specific
		std::string message;
		std::string context; // e.g. the offending raw value or resolved path
		std::vector<std::string> parts; // a parts def's parts the issue is about, where the loader knows them
	};

	struct ValidationReport {
		std::vector<ValidationIssue> issues;

		void add(
			Severity severity, std::string defName, std::string field, std::string message, std::string context = "",
			std::vector<std::string> parts = {}
		);
		[[nodiscard]] int	errorCount() const;
		[[nodiscard]] int	warningCount() const;
		[[nodiscard]] bool	hasErrors() const;
	};

	// Whether `message` already says `context`, as a whole word or path: "5" is not said by "512".
	[[nodiscard]] bool messageNames(std::string_view message, std::string_view context);

	// The folders a load reads, which its issues' file names are shown from; an empty one shortens nothing.
	struct IssueRoots {
		std::filesystem::path definitions;
		std::filesystem::path sharedScripts; // shown as @shared/, as a def writes it
	};

	// An issue as one line of a load failure. Its context is where the file is named (a path, or two), or the
	// value at fault; an issue of no one asset, such as a file that doesn't parse, leads with it.
	[[nodiscard]] std::string describeIssue(const ValidationIssue& issue, const IssueRoots& roots);

	class AssetValidator {
	  public:
		// Walk the asset folder trees and validate every primary definition, all of them together as one library.
		// No GL and no AssetRegistry state; safe to run on a load worker thread.
		// @param assetsRoots Absolute paths to the asset folders that were loaded, in the order they were
		// @param sharedScriptsPath Path used to resolve @shared/ script references
		static ValidationReport validate(const std::vector<std::filesystem::path>& assetsRoots, const std::filesystem::path& sharedScriptsPath);
		static ValidationReport validate(const std::filesystem::path& assetsRoot, const std::filesystem::path& sharedScriptsPath) {
			return validate(std::vector{assetsRoot}, sharedScriptsPath);
		}
	};

} // namespace assets
