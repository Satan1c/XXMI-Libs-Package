#pragma once

#include <memory>
#include <string>
#include "Core/Commands/ScriptCommand.h"
#include "Core/Expressions/Expressions.h"
#include "Core/Variables/Variables.h"
#include "Script/Expressions/ExpressionLexer.h"
#include "Script/Commands/TargetSpecs.h"
#include "Core/Runtime/ScriptRuntime.h"
#include "Script/Ini/IniDocument.h"
#include <initializer_list>
#include <string_view>
#include <optional>
#include <vector>
#include "Common/EnumName.h"

namespace xxmi {

class ConditionalBranches;
class PresetOverride;
struct ExplicitCommandListSection;

// Per-stage slot counts of the graphics backend, which parsers use to range-check slot numbers.
struct BackendLimits {
	unsigned render_targets;
	unsigned vertex_buffers;
	unsigned stream_outputs;
	unsigned shader_resources;
	unsigned unordered_access_views;
	unsigned constant_buffers;
};

// What command parsers need to know about the backend while parsing, so they never name a graphics API.
class ParseEnvironment {
public:
	virtual ~ParseEnvironment() = default;

	// The ini line being parsed, so a warning raised deep inside a target parser can still name it.
	// The host sets it around each command line, and both are null outside one.
	void SetLine(const wchar_t *section, const std::wstring *text)
	{
		m_line_section = section;
		m_line_text = text;
	}
	const wchar_t *LineSection() const { return m_line_section ? m_line_section : L""; }
	std::wstring LineText() const { return m_line_text ? *m_line_text : std::wstring(); }

	// The end of a warning: the section and namespace, then the line when one is being parsed.
	std::wstring LineSuffix(const std::wstring *ini_namespace) const
	{
		if (!m_line_section)
			return L"\n";

		std::wstring suffix = L"\n - [" + std::wstring(m_line_section) + L"]";
		if (ini_namespace)
			suffix += L" @ [" + *ini_namespace + L"]";

		return suffix + L"\n" + (m_line_text ? L"   " + *m_line_text + L"\n" : std::wstring());
	}

	virtual const BackendLimits &Limits() const = 0;

	// Reaches the overlay as a warning: monospace keeps the alignment of messages that quote the parsed line.
	virtual void Warn(const std::wstring &message, bool monospace) = 0;

	// Levels the portable parsers need beyond a warning:
	// a notice shows only while hunting, and a bug report asks the user to send the ini.
	virtual void Notice(const std::wstring &message) = 0;
	virtual void Dire(const std::wstring &message) = 0;

	// Parse tracing: the backend decides whether the verbosity setting lets it through.
	virtual void Debug(const std::wstring &message) = 0;

	// The section kind a name starts with ("resource", "shaderoverride", ...), or null when it is none of them.
	virtual const wchar_t *SectionPrefix(const std::wstring &section) const = 0;

	// Lookups by the exact key the section table stores; null for an unknown name.
	virtual BackendResource *FindCustomResource(const std::wstring &key) = 0;
	virtual BackendObject *FindPool(const std::wstring &key) = 0;
	virtual BackendObject *FindFilter(const std::wstring &key) = 0;
	virtual BackendObject *FindCustomShader(const std::wstring &key) = 0;
	virtual const std::wstring &FilterName(const BackendObject &filter) const = 0;
	// True when the filter has a match_hash or match_dhash, which a filter pool key needs.
	virtual bool FilterHasMatchKey(const BackendObject &filter) const = 0;
	virtual ExplicitCommandListSection *FindExplicitCommandList(const std::wstring &key) = 0;
	virtual PresetOverride *FindPreset(const std::wstring &key) = 0;
	virtual BackendObject *FindSound(const std::wstring &key) = 0;
	virtual bool SoundOverlaps(const BackendObject &sound) const = 0;

	// The namespace an ini section was declared in; false for an unknown section or one outside any namespace.
	virtual bool SectionNamespace(const wchar_t *section, std::wstring *ini_namespace) const = 0;

	// The counters that "reset_per_frame_limits" clears:
	virtual int *CopiesThisFrame(BackendResource &resource) = 0;
	virtual int *ExecutionsThisFrame(BackendObject &shader) = 0;

	// The branch programs of an if command stay alive and take part in the optimisation pass the backend runs after loading.
	virtual void RegisterConditionalBranches(ConditionalBranches &branches) = 0;

	// A pool of the static index type is indexed with a literal that resolves while parsing.
	virtual bool PoolHasStaticIndex(const BackendObject &pool) const = 0;
	// A pool of the filter index type is keyed by filters, and picked from with PoolFoo->Match(x).
	virtual bool PoolIsFilterIndexed(const BackendObject &pool) const = 0;
	virtual BackendResource *StaticPoolResource(BackendObject &pool, float index, bool is_assignment) = 0;
	// The resource every element of the pool takes its flags from:
	virtual BackendResource *PoolTemplateResource(BackendObject &pool) = 0;
	virtual ScriptVariable *StaticPoolVariable(BackendObject &pool, float index, bool is_assignment) = 0;

	virtual const std::wstring &PoolName(const BackendObject &pool) const = 0;
	virtual bool PoolPersistsVariables(const BackendObject &pool) const = 0;
	virtual size_t PoolSize(BackendObject &pool) const = 0;
	// The source pool takes on the flags the template resource of the destination pool has:
	virtual void PropagatePoolFlags(BackendObject &src, BackendObject &dst) = 0;
	// The pool and the resources of its elements take on the flags; false when any of them refuses.
	virtual bool PropagatePoolUsage(BackendObject &pool, const ResourceUsageFlags &needed) = 0;

	// A reference copy makes the source resource carry every flag its destination gains from sections parsed later,
	// which the backend settles once the whole configuration is loaded.
	virtual void DeferBindFlagsPropagation(BackendResource &src, BackendResource &dst) = 0;

	// Lets the backend settle what depends on the parsed fields of a command,
	// such as whether it can leave the pending binds alone,
	// once its ini line is set and before it is added to a list.
	virtual void FinaliseCommand(ScriptCommand &command) = 0;

	// A parsed target that reads buffer contents tells the backend which bind types it must keep a cache of.
	virtual void NoteCacheReadTarget(const ResourceTargetSpec &spec) = 0;

	// The operand names an expression may use, or null when the backend has not registered them yet.
	// The caller names the parse for the backend's diagnostic.
	virtual const OperandRegistry *Operands(const char *caller) = 0;

private:
	const wchar_t *m_line_section = nullptr;
	const std::wstring *m_line_text = nullptr;
};

}

namespace xxmi {

// The lists a parsed command may be added to, in the order the choice is made.
struct CommandListTargets {
	// Set when the user wrote "pre" or "post": the command goes there alone.
	ScriptProgram *explicit_list = nullptr;
	// The command's own default when the user did not choose.
	ScriptProgram *sensible_list = nullptr;
	// Without either of the above the command goes to the pre list and, when there is one, to the post list.
	ScriptProgram *pre_list = nullptr;
	ScriptProgram *post_list = nullptr;
};

// For a command that only makes sense before the draw call:
// the pre list is its default, whichever lists the line named.
inline CommandListTargets PreListDefault(CommandListTargets lists)
{
	lists.sensible_list = lists.pre_list;

	return lists;
}

// Records the ini line of the command when section and key are given,
// lets the backend finalise it, then adds it.
bool AddCommandToList(ParseEnvironment &environment, std::unique_ptr<ScriptCommand> command,
		const CommandListTargets &targets, const wchar_t *section, const wchar_t *key, const std::wstring *value);

}

namespace xxmi {

// A compound line never falls through to the plain parsers,
// which would stay silent about a target they cannot resolve.
inline bool ReportCompoundError(ParseEnvironment &environment, const wchar_t *reason, const std::wstring &line,
		const wchar_t *section, const std::wstring *ini_namespace)
{
	environment.Warn(std::wstring(reason) + L": \"" + line + L"\"\n - [" + section + L"] @ [" + *ini_namespace + L"]\n", false);
	return false;
}

}

namespace xxmi {

// Calls lookup with the name spelled inside the ini namespace, then with the name as written,
// and returns the first result that is not null; matched_key, when given, receives the name that found it.
template <typename Lookup>
auto FindBySectionName(ParseEnvironment &environment, const std::wstring &name, const std::wstring *ini_namespace,
		std::wstring *matched_key, const Lookup lookup) -> decltype(lookup(name))
{
	const wchar_t *prefix = ini_namespace ? environment.SectionPrefix(name) : nullptr;

	if (prefix) {
		const std::wstring namespaced = NamespacedSectionNameLower(prefix, *ini_namespace, name);
		if (auto found = lookup(namespaced)) {
			if (matched_key)
				*matched_key = namespaced;
			return found;
		}
	}

	auto found = lookup(name);
	if (found && matched_key)
		*matched_key = name;
	return found;
}

}

namespace xxmi {

// Warns with the usual "- [section] @ [namespace]" trailer.
inline void WarnAtSection(ParseEnvironment &environment, const std::wstring &message, const wchar_t *section,
		const std::wstring *ini_namespace)
{
	environment.Warn(message + L"\n - [" + section + L"] @ [" + *ini_namespace + L"]\n", false);
}

// The parts are joined in one place: a message built with operator+ at each call site inlines a chain of string copies.
std::wstring JoinText(std::initializer_list<std::wstring_view> parts);

// Warns with the line suffix of the parser (section, namespace and the line being parsed).
void WarnLine(ParseEnvironment &environment, const std::wstring *ini_namespace,
		std::initializer_list<std::wstring_view> parts);

// Names each word of a copy line that is neither an option nor the source.
// False when it warned about none:
// without a source, a single word is the mistyped source, which the caller reports.
bool WarnUnknownCopyWords(ParseEnvironment &environment, const std::vector<std::wstring> &words, bool src_found);

}

namespace xxmi {

struct OptionWord {
	std::wstring text;
	size_t start;
};

// The next space separated word at or after pos,
// which then moves past the word and the one space that ends it.
// A list that ends in several spaces yields empty words, which the lookup below matches to the first option.
OptionWord NextOptionWord(const std::wstring &text, size_t &pos);

// Every word must be an option: the first one that is not goes to unrecognised when the caller can take one,
// any other is warned about and marks the result INVALID.
template <typename T>
T ParseOptionString(ParseEnvironment &environment, const EnumName_t<const wchar_t *, T> *names, const std::wstring &text,
		std::optional<std::wstring> *unrecognised = nullptr)
{
	T result = static_cast<T>(0);
	size_t pos = 0;

	if (unrecognised)
		unrecognised->reset();

	while (pos < text.size()) {
		OptionWord word = NextOptionWord(text, pos);
		T option = core::lookup_enum_val(names, word.text.c_str(), T::INVALID);

		if (option != T::INVALID) {
			result |= option;
			continue;
		}

		if (unrecognised && !*unrecognised) {
			*unrecognised = std::move(word.text);
			continue;
		}

		environment.Warn(L"WARNING: Unknown option: " + word.text + L"\n", false);
		result |= T::INVALID;
	}

	return result;
}

template <typename T>
struct OptionPrefix {
	T options = static_cast<T>(0);
	// The text from the first word that is no option on; empty when every word was one.
	std::optional<std::wstring> rest;
};

// Stops quietly at the first word that is not an option.
template <typename T>
OptionPrefix<T> ParseOptionPrefix(const EnumName_t<const wchar_t *, T> *names, const std::wstring &text)
{
	OptionPrefix<T> prefix;
	size_t pos = 0;

	while (pos < text.size()) {
		const OptionWord word = NextOptionWord(text, pos);
		T option = core::lookup_enum_val(names, word.text.c_str(), T::INVALID);

		if (option == T::INVALID) {
			prefix.rest = text.substr(word.start);
			break;
		}

		prefix.options |= option;
	}

	return prefix;
}

}
