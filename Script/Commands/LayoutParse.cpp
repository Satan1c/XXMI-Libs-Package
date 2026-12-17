#include "LayoutParse.h"

#include <algorithm>
#include <cwctype>

#include "../Expressions/ExpressionParser.h"
#include "../Ini/DxgiFormatNames.h"
#include "LayoutSpecs.h"
#include "SectionWarning.h"

using std::wstring;

namespace xxmi {

namespace {

constexpr size_t kMaxSemanticNameLength = 256;

bool ParseReplacement(const wchar_t *section, const wstring *ini_namespace, const wstring &value,
		ParseEnvironment &environment, LayoutElementSpec &spec, ResourceCopyTargetEvaluationMode mode)
{
	switch (mode)
	{
	case ResourceCopyTargetEvaluationMode::LAYOUT_ELEMENT_FORMAT:
		spec.format = ParseDxgiFormatCode(value.c_str(), true);
		if (spec.format != kDxgiFormatInvalid)
			return true;

		WarnAtSection(environment, L"Unknown format \"" + value + L"\"", section, ini_namespace);
		return false;

	case ResourceCopyTargetEvaluationMode::LAYOUT_ELEMENT_OFFSET:
	{
		float aligned_byte_offset;
		if (!TryParseFloatLiteral(value, aligned_byte_offset))
			return false;

		spec.aligned_byte_offset = (unsigned)aligned_byte_offset;
		return true;
	}

	default:
		return false;
	}
}

// SemanticName must be [A-Z_0-9] with max length of 256.
bool ParseSemanticName(wstring name, std::string *out)
{
	std::transform(name.begin(), name.end(), name.begin(), ::towupper);
	if (name.size() > kMaxSemanticNameLength
			|| name.find_first_not_of(L"ABCDEFGHIJKLMNOPQRSTUVWXYZ_0123456789") != wstring::npos)
		return false;

	*out = std::string(name.begin(), name.end());

	return true;
}

}

std::unique_ptr<ScriptCommand> ParseLayoutElementOperation(const wchar_t *section, const wstring *ini_namespace,
		ParsedResourceTarget &&dst, const wstring &value, ParseEnvironment &environment, CommandFactory &factory)
{
	if (dst.spec.type != ResourceCopyTargetType::VERTEX_BUFFER || dst.slot_expression)
		return nullptr;

	LayoutElementSpec spec;
	if (!ParseReplacement(section, ini_namespace, value, environment, spec, dst.spec.evaluation_mode))
		return nullptr;

	if (!ParseSemanticName(dst.member_args[0].constant_string, &spec.semantic_name))
		return nullptr;

	spec.input_slot = dst.spec.slot;
	spec.dst = std::move(dst);

	return factory.CreateLayoutElement(std::move(spec));
}

}
