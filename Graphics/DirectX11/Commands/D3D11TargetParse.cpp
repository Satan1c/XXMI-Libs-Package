#include "CommandList.h"

#include <utility>

#include "../../../Script/Commands/FilterTargetParse.h"
#include "../../../Script/Commands/ShaderTargetParse.h"

namespace {

std::unique_ptr<CommandListExpression> AsCommandListExpression(std::unique_ptr<xxmi::Expression> expression)
{
	// Every expression the D3D11 environment hands out is a CommandListExpression.
	return std::unique_ptr<CommandListExpression>(static_cast<CommandListExpression *>(expression.release()));
}

// Replaces the target's expression only when the parser produced one,
// as the old in-place parse left it alone otherwise.
void TakeExpression(std::unique_ptr<CommandListExpression> &to, std::unique_ptr<xxmi::Expression> &&from)
{
	if (from)
		to = AsCommandListExpression(std::move(from));
}

}

void SyntaxTarget::AdoptMemberArgs(xxmi::ParsedMemberArgs &&parsed)
{
	for (size_t i = 0; i < parsed.size(); i++) {
		xxmi::ParsedMemberArg &from = parsed[i];
		MemberArg &to = member_args[i];

		if (from.type == MemberArg::Type::None)
			continue;

		to.type = from.type;
		to.constant_string = std::move(from.constant_string);
		to.constant_hash = from.constant_hash;
		to.expression = AsCommandListExpression(std::move(from.expression));

		if (from.resource) {
			to.resource = std::make_unique<ResourceCopyTarget>();
			to.resource->Adopt(std::move(*from.resource));
		}
		if (from.filter) {
			to.filter = std::make_unique<ResourceFilterTarget>();
			to.filter->Adopt(std::move(*from.filter));
		}
	}
}

xxmi::ParsedResourceTarget ResourceCopyTarget::PartialParse() const
{
	xxmi::ParsedResourceTarget parsed;
	parsed.spec = spec;
	return parsed;
}

void ResourceCopyTarget::Adopt(xxmi::ParsedResourceTarget &&parsed)
{
	spec = parsed.spec;

	if (parsed.pool)
		custom_resource_pool = static_cast<CustomResourcePool *>(parsed.pool);
	if (parsed.custom_resource)
		static_custom_resource = static_cast<CustomResource *>(parsed.custom_resource);
	if (parsed.pool_variable)
		static_pool_variable = parsed.pool_variable;
	if (parsed.slot_filter)
		slot_filter = static_cast<ResourceFilter *>(parsed.slot_filter);

	TakeExpression(pool_dynamic_index_expression, std::move(parsed.pool_dynamic_index));
	TakeExpression(slot_expression, std::move(parsed.slot_expression));
	TakeExpression(range_start, std::move(parsed.range_start));
	TakeExpression(range_end, std::move(parsed.range_end));

	AdoptMemberArgs(std::move(parsed.member_args));
}

xxmi::ParsedMemberArgs SyntaxTarget::ReleaseMemberArgs()
{
	xxmi::ParsedMemberArgs parsed;

	for (size_t i = 0; i < parsed.size(); i++) {
		MemberArg &from = member_args[i];
		xxmi::ParsedMemberArg &to = parsed[i];

		to.type = from.type;
		to.constant_string = from.constant_string;
		to.constant_hash = from.constant_hash;
		to.expression = std::move(from.expression);

		if (from.resource)
			to.resource = std::make_unique<xxmi::ParsedResourceTarget>(from.resource->Release());
		if (from.filter)
			to.filter = std::make_unique<xxmi::ParsedFilterTarget>(from.filter->Parsed());
	}

	return parsed;
}

xxmi::ParsedResourceTarget ResourceCopyTarget::Release()
{
	xxmi::ParsedResourceTarget parsed;
	parsed.spec = spec;
	parsed.pool = custom_resource_pool;
	parsed.custom_resource = static_custom_resource;
	parsed.pool_variable = static_pool_variable;
	parsed.slot_filter = slot_filter;
	parsed.pool_dynamic_index = std::move(pool_dynamic_index_expression);
	parsed.slot_expression = std::move(slot_expression);
	parsed.range_start = std::move(range_start);
	parsed.range_end = std::move(range_end);
	parsed.member_args = ReleaseMemberArgs();

	return parsed;
}

bool ResourceCopyTarget::ParseTarget(const wchar_t *target, bool is_source, const wstring *ini_namespace, CommandListScope* scope, bool allow_custom, bool allow_range)
{
	xxmi::ParsedResourceTarget parsed = PartialParse();

	bool parsed_ok = xxmi::ParseResourceTarget(target, is_source, ini_namespace, scope, allow_custom, allow_range,
		xxmi::d3d11::GetD3D11ParseEnvironment(), &parsed);

	// A failed parse is adopted too: callers still read what it recognised before giving up,
	// such as the evaluation mode that tells a pool variable from a plain target.
	Adopt(std::move(parsed));

	return parsed_ok;
}

xxmi::ParsedFilterTarget ResourceFilterTarget::Parsed() const
{
	xxmi::ParsedFilterTarget parsed;
	parsed.type = type;
	parsed.evaluation_mode = evaluation_mode;
	parsed.filter = filter;

	return parsed;
}

void ResourceFilterTarget::Adopt(xxmi::ParsedFilterTarget &&parsed)
{
	type = parsed.type;
	evaluation_mode = parsed.evaluation_mode;
	filter = static_cast<ResourceFilter *>(parsed.filter);
}

bool ResourceFilterTarget::ParseTarget(const wchar_t *target, bool is_source, const wstring *ini_namespace, CommandListScope* scope)
{
	xxmi::ParsedFilterTarget parsed = Parsed();

	bool parsed_ok = xxmi::ParseFilterTarget(target, is_source, ini_namespace, scope,
		xxmi::d3d11::GetD3D11ParseEnvironment(), &parsed);

	// Adopted on failure too, as the in-place parse always left what it recognised.
	Adopt(std::move(parsed));

	return parsed_ok;
}

bool ShaderTarget::ParseTarget(const wchar_t *target, bool is_source, const wstring *ini_namespace, CommandListScope* scope)
{
	xxmi::ParsedShaderTarget parsed;

	bool parsed_ok = xxmi::ParseShaderTarget(target, is_source, ini_namespace, scope,
		xxmi::d3d11::GetD3D11ParseEnvironment(), &parsed);

	// Adopted on failure too, as the in-place parse always left what it recognised.
	evaluation_mode = parsed.evaluation_mode;
	shader_type = parsed.shader_type;
	AdoptMemberArgs(std::move(parsed.member_args));

	return parsed_ok;
}
