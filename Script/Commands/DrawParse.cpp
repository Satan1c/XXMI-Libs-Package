#include "DrawParse.h"

#include <cwchar>

#include "DrawSpecs.h"
#include "ExpressionParse.h"
#include "SectionWarning.h"
#include "TargetUsage.h"

using std::wstring;

namespace xxmi {

namespace {

struct DrawForm {
	const wchar_t *key;
	DrawCommandType type;
	size_t argument_count;
	bool indirect;
};

constexpr DrawForm kDrawForms[] = {
	{L"draw", DrawCommandType::DRAW, 2, false},
	{L"drawauto", DrawCommandType::DRAW_AUTO, 0, false},
	{L"drawindexed", DrawCommandType::DRAW_INDEXED, 3, false},
	{L"drawindexedinstanced", DrawCommandType::DRAW_INDEXED_INSTANCED, 5, false},
	{L"drawinstanced", DrawCommandType::DRAW_INSTANCED, 4, false},
	{L"dispatch", DrawCommandType::DISPATCH, 3, false},
	{L"drawindexedinstancedindirect", DrawCommandType::DRAW_INDEXED_INSTANCED_INDIRECT, 1, true},
	{L"drawinstancedindirect", DrawCommandType::DRAW_INSTANCED_INDIRECT, 1, true},
	{L"dispatchindirect", DrawCommandType::DISPATCH_INDIRECT, 1, true},
};

// A value that stands in for the arguments: "draw = auto" takes the counts from the call being replaced.
struct DrawKeyword {
	const wchar_t *key;
	const wchar_t *value;
	DrawCommandType type;
};

constexpr DrawKeyword kDrawKeywords[] = {
	{L"draw", L"from_caller", DrawCommandType::FROM_CALLER},
	{L"draw", L"auto", DrawCommandType::AUTO_VERTEX_COUNT},
	{L"drawindexed", L"auto", DrawCommandType::AUTO_INDEX_COUNT},
	{L"drawindexedinstanced", L"auto", DrawCommandType::AUTO_INDEX_INSTANCE_COUNT},
};

const DrawForm *FindForm(const wchar_t *key)
{
	for (const DrawForm &form : kDrawForms)
		if (!wcscmp(key, form.key))
			return &form;

	return nullptr;
}

DrawCommandType FindKeyword(const wchar_t *key, const wstring &value)
{
	for (const DrawKeyword &keyword : kDrawKeywords)
		if (!wcscmp(key, keyword.key) && value == keyword.value)
			return keyword.type;

	return DrawCommandType::INVALID;
}

bool AddIndirectArgsFlag(const ParsedResourceTarget &buffer, const wchar_t *section, const wstring *ini_namespace,
		ParseEnvironment &environment)
{
	BackendResource *resource = CustomResourceOf(buffer, environment);
	if (!resource)
		return false;

	ResourceUsageFlags needed;
	needed.misc = ResourceMiscFlags::DRAWINDIRECT_ARGS;

	if (resource->AddUsageFlags(needed))
		return true;

	WarnAtSection(environment,
			L"To use resources with incompatible flags explicitly add 'copy' keyword, e.g. 'vs-cb0 = copy ResourceRWBufferCB'",
			section, ini_namespace);

	return false;
}

// The buffer comes first, up to the first comma; start receives the position of the arguments behind it.
bool ParseIndirectBuffer(const wchar_t *section, const wstring *ini_namespace, VariableScope *scope, const wstring &value,
		ParseEnvironment &environment, DrawSpec &spec, size_t *start)
{
	size_t end = value.find(L',');
	if (end == wstring::npos)
		return false;

	wstring text = value.substr(0, end);
	ParsedResourceTarget buffer;
	if (!ParseResourceTarget(text.c_str(), true, ini_namespace, scope, true, false, environment, &buffer))
		return false;

	if (buffer.spec.type == ResourceCopyTargetType::CUSTOM_RESOURCE
			&& !AddIndirectArgsFlag(buffer, section, ini_namespace, environment))
		return false;

	spec.indirect_buffer = std::move(buffer);
	*start = end + 1;

	return true;
}

// Exactly argument_count comma separated expressions.
bool ParseArguments(const wstring &value, size_t start, size_t argument_count, const wstring *ini_namespace,
		VariableScope *scope, ParseEnvironment &environment, DrawSpec &spec)
{
	for (size_t i = 0; i < argument_count; i++) {
		size_t end = value.find(L',', start);

		spec.args[i] = ParseCommandExpression(environment, value.substr(start, end - start), ini_namespace, scope);
		if (!spec.args[i])
			return false;

		if (end == wstring::npos)
			return i + 1 == argument_count;

		start = end + 1;
	}

	return false;
}

bool ParseDrawSpec(const wchar_t *section, const wchar_t *key, const wstring &value, const wstring *ini_namespace,
		VariableScope *scope, ParseEnvironment &environment, DrawSpec &spec)
{
	spec.type = FindKeyword(key, value);
	if (spec.type != DrawCommandType::INVALID)
		return true;

	const DrawForm *form = FindForm(key);
	if (!form)
		return false;

	spec.type = form->type;

	size_t start = 0;
	if (form->indirect && !ParseIndirectBuffer(section, ini_namespace, scope, value, environment, spec, &start))
		return false;

	if (!form->argument_count)
		return true;

	return ParseArguments(value, start, form->argument_count, ini_namespace, scope, environment, spec);
}

}

bool ParseDrawCommand(const wchar_t *section, const wchar_t *key, const wstring &value, const wstring *ini_namespace,
		const CommandListTargets &lists, ParseEnvironment &environment, CommandFactory &factory)
{
	DrawSpec spec;
	if (!ParseDrawSpec(section, key, value, ini_namespace, lists.pre_list->scope, environment, spec))
		return false;

	spec.section = section;

	return AddCommandToList(environment, factory.CreateDraw(std::move(spec)), PreListDefault(lists), section, key, &value);
}

}
