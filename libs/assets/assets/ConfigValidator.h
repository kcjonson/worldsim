#pragma once

// Config Validator
// Validates cross-registry references in work configuration files.
// Follows fail-fast philosophy - any invalid reference is fatal.
//
// See /docs/technical/task-generation-architecture.md#config-validation for details.

#include <string>
#include <vector>

namespace assets {

class MemoryConfig;
class MoodConfig;
struct RenderingConfig;

/// Validation error information
struct ValidationError {
    /// Source config file/type
    std::string source;

    /// Error message
    std::string message;

    /// Additional context (e.g., available options)
    std::string context;
};

/// Validates work configuration files for referential integrity.
/// Call after loading each registry in dependency order.
class ConfigValidator {
  public:
    // --- Per-Registry Validation ---

    /// Validate ConstructionRegistry - material palettes, constraint consistency,
    /// snapping radii. Must be called after ConstructionRegistry::load().
    /// @return true if valid
    static bool validateConstruction();

    /// Each value of a candidate rendering.xml out of its range, naming the key (walls-with-height 3.5). Pure: the
    /// registry runs the candidate only when this and its read find nothing, and validateConstruction reports what
    /// they found through renderingProblems().
    [[nodiscard]] static std::vector<ValidationError> validateRendering(const RenderingConfig& rendering);

    /// Validate PriorityConfig - its load problems and a positive distance bound
    /// @return true if valid
    static bool validatePriorityConfig();

    /// Validate a mood config: a positive easing rate, a well-ordered penalty curve, and named
    /// bands that cover every mood from 0.
    /// @return true if valid
    static bool validateMood(const MoodConfig& config);

    /// Validate a memory config: a positive recent-sighting window.
    /// @return true if valid
    static bool validateMemory(const MemoryConfig& config);

    // --- Full Validation ---

    /// Validate all registries (call after all configs loaded).
    /// Includes construction, mood, and memory config if they have been loaded.
    /// @return true if all valid
    static bool validateAll();

    // --- Error Reporting ---

    /// Get all validation errors from last validation run
    [[nodiscard]] static const std::vector<ValidationError>& getErrors();

    /// Get error count from last validation run
    [[nodiscard]] static size_t getErrorCount();

    /// Clear accumulated errors
    static void clearErrors();

  private:
    /// Add an error to the list
    static void addError(const std::string& source, const std::string& message,
                        const std::string& context = "");

    /// Error storage
    static std::vector<ValidationError> errors;
};

} // namespace assets
