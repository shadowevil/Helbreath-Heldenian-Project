#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <vector>
#include <unordered_map>
#include <unordered_set>

namespace hb::shared
{

// ============================================================================
// AST types for expression-based formulas
// ============================================================================

enum class ast_type { literal, variable, binary_op, unary_neg, func_call };

struct ast_node;
using ast_ptr = std::unique_ptr<ast_node>;

struct ast_node
{
	ast_type type = ast_type::literal;
	double value = 0.0;             // literal
	std::string name;               // variable or function name
	char op = 0;                    // +, -, *, /
	std::vector<ast_ptr> children;  // operands or function args
};

/// <summary>A parsed formula with its expression string and AST.</summary>
struct parsed_formula
{
	std::string formula_id;
	std::string expression;
	std::string description;
	ast_ptr root;
	std::unordered_set<std::string> required_vars; // variables found in AST
};

/// <summary>Validation result from validate().</summary>
struct validation_result
{
	bool success = true;
	std::vector<std::string> errors;
	std::vector<std::string> warnings;
};

/// <summary>Scaling bracket for a named profile.</summary>
/// <tags>stat scaling, profile</tags>
struct scaling_bracket
{
	int bracket_min = 0;
	int bracket_max = 0;
	double multiplier = 1.0;
};

struct scaling_profile
{
	std::string profile_id;
	std::vector<scaling_bracket> brackets;
};

// Stat-value map passed to evaluate()
using stat_map = std::unordered_map<std::string, double>;

class formula_engine
{
public:
	formula_engine() = default;

	void clear();

	/// <summary>Adds a formula from an expression string and parses it immediately.</summary>
	/// <tags>expression parser, stat calculation</tags>
	/// <returns>False when the parse fails (error logged).</returns>
	bool add_formula(const std::string& id, const std::string& expression,
		const std::string& description);

	void add_scaling_profile(const scaling_profile& profile);

	bool has_formula(const std::string& formula_id) const;

	size_t formula_count() const;

	/// <summary>Evaluates a formula with the given stat values; 0 when the formula is not found.</summary>
	/// <tags>stat calculation, derived stats</tags>
	/// <remarks>A variable missing from stat_map is looked up as another formula (cross-reference).</remarks>
	int evaluate(const std::string& formula_id, const stat_map& stats) const;

	/// <summary>Validates every loaded formula: parse check, required formulas, circular references, argument counts,
	/// unknown variables and scaling profiles, then a dry-run evaluation with sample data.</summary>
	/// <tags>startup check, config validation, circular reference</tags>
	validation_result validate() const;

	const std::unordered_map<std::string, scaling_profile>& get_scaling_profiles() const;

	/// <summary>Serializes the formulas and scaling profiles for client cache delivery (v2 binary format).</summary>
	/// <tags>client cache, binary format, config sync</tags>
	std::vector<uint8_t> serialize() const;
	bool deserialize(const uint8_t* data, size_t size);

private:
	static constexpr int max_depth = 32;

	double evaluate_node(const ast_node* node, const stat_map& stats, int depth) const;
	double apply_scaling(const std::string& profile_id, double value) const;
	void collect_variables(const ast_node* node, std::unordered_set<std::string>& vars) const;

	std::unordered_map<std::string, parsed_formula> m_formulas;
	std::unordered_map<std::string, scaling_profile> m_scaling_profiles;
};

} // namespace hb::shared
