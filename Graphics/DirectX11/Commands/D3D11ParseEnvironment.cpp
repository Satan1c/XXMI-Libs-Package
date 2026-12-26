#include "Platform/Windows/Os/lock.h"
#include "Graphics/DirectX11/Commands/D3D11ParseEnvironment.h"
#include <d3d11_1.h>
#include "Graphics/DirectX11/IniHandler.h"
#include "Graphics/DirectX11/Commands/CommandList.h"
#include "Graphics/DirectX11/Commands/D3D11Operands.h"
#include "Graphics/DirectX11/Commands/StoreAsyncCommand.h"
#include "Core/Overrides/Overrides.h"
#include "Graphics/DirectX11/Commands/SoundCommands.h"
#include "Core/Logging/log.h"
#include <utility>
#include "Script/Commands/TargetParse.h"
#include <algorithm>
#include "Graphics/DirectX11/D3D11Device.h"
#include "Platform/Windows/Os/System.h"
#include <D3Dcompiler.h>

namespace xxmi::d3d11 {

const BackendLimits &D3D11ParseEnvironment::Limits() const
{
	static constexpr BackendLimits limits = {
		D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT,
		D3D11_IA_VERTEX_INPUT_RESOURCE_SLOT_COUNT,
		D3D11_SO_STREAM_COUNT,
		D3D11_COMMONSHADER_INPUT_RESOURCE_SLOT_COUNT,
		D3D11_1_UAV_SLOT_COUNT,
		D3D11_COMMONSHADER_CONSTANT_BUFFER_API_SLOT_COUNT,
	};
	return limits;
}

void D3D11ParseEnvironment::Warn(const std::wstring &message, const bool monospace)
{
	LogOverlayW(monospace ? LOG_WARNING_MONOSPACE : LOG_WARNING, L"%ls", message.c_str());
}

void D3D11ParseEnvironment::Notice(const std::wstring &message)
{
	LogOverlayW(LOG_NOTICE, L"%ls", message.c_str());
}

void D3D11ParseEnvironment::Dire(const std::wstring &message)
{
	LogOverlayW(LOG_DIRE, L"%ls", message.c_str());
}

void D3D11ParseEnvironment::Debug(const std::wstring &message)
{
	LogDebugW(L"%ls", message.c_str());
}

const wchar_t *D3D11ParseEnvironment::SectionPrefix(const std::wstring &section) const
{
	return ::SectionPrefix(section.c_str());
}

BackendResource *D3D11ParseEnvironment::FindCustomResource(const std::wstring &key)
{
	const auto resource = customResources.find(key);
	return resource != customResources.end() ? &resource->second : nullptr;
}

BackendObject *D3D11ParseEnvironment::FindPool(const std::wstring &key)
{
	const auto pool = customResourcePools.find(key);
	return pool != customResourcePools.end() ? &pool->second : nullptr;
}

BackendObject *D3D11ParseEnvironment::FindFilter(const std::wstring &key)
{
	const auto filter = resourceFilters.find(key);
	return filter != resourceFilters.end() ? &filter->second : nullptr;
}

BackendObject *D3D11ParseEnvironment::FindCustomShader(const std::wstring &key)
{
	const auto shader = customShaders.find(key);
	return shader != customShaders.end() ? &shader->second : nullptr;
}

const std::wstring &D3D11ParseEnvironment::FilterName(const BackendObject &filter) const
{
	return static_cast<const ResourceFilter &>(filter).name;
}

bool D3D11ParseEnvironment::FilterHasMatchKey(const BackendObject &filter) const
{
	const xxmi::core::FilterRules &rules = static_cast<const ResourceFilter &>(filter).rules;
	return !rules.hashes.empty() || !rules.dhashes.empty();
}

ExplicitCommandListSection *D3D11ParseEnvironment::FindExplicitCommandList(const std::wstring &key)
{
	const auto section = explicitCommandListSections.find(key);
	return section != explicitCommandListSections.end() ? &section->second : nullptr;
}

PresetOverride *D3D11ParseEnvironment::FindPreset(const std::wstring &key)
{
	const auto preset = presetOverrides.find(key);
	return preset != presetOverrides.end() ? &preset->second : nullptr;
}

BackendObject *D3D11ParseEnvironment::FindSound(const std::wstring &key)
{
	return FindSoundByKey(key);
}

bool D3D11ParseEnvironment::SoundOverlaps(const BackendObject &sound) const
{
	return ::SoundOverlaps(sound);
}

void D3D11ParseEnvironment::RegisterConditionalBranches(ConditionalBranches &branches)
{
	::RegisterConditionalBranches(branches);
}

bool D3D11ParseEnvironment::SectionNamespace(const wchar_t *section, std::wstring *ini_namespace) const
{
	return get_section_namespace(section, ini_namespace);
}

int *D3D11ParseEnvironment::CopiesThisFrame(BackendResource &resource)
{
	return &static_cast<CustomResource &>(resource).copies_this_frame;
}

int *D3D11ParseEnvironment::ExecutionsThisFrame(BackendObject &shader)
{
	return &static_cast<CustomShader &>(shader).executions_this_frame;
}

bool D3D11ParseEnvironment::PoolHasStaticIndex(const BackendObject &pool) const
{
	return static_cast<const CustomResourcePool &>(pool).index_type == PoolIndexType::STATIC;
}

bool D3D11ParseEnvironment::PoolIsFilterIndexed(const BackendObject &pool) const
{
	return static_cast<const CustomResourcePool &>(pool).index_type == PoolIndexType::FILTER;
}

BackendResource *D3D11ParseEnvironment::StaticPoolResource(BackendObject &pool, const float index, const bool is_assignment)
{
	return static_cast<CustomResourcePool &>(pool).GetStaticResource(index, is_assignment);
}

BackendResource *D3D11ParseEnvironment::PoolTemplateResource(BackendObject &pool)
{
	return static_cast<CustomResourcePool &>(pool).GetResource(FLT_MAX, true, false, false);
}

ScriptVariable *D3D11ParseEnvironment::StaticPoolVariable(BackendObject &pool, const float index, const bool is_assignment)
{
	return static_cast<CustomResourcePool &>(pool).GetStaticVariable(index, is_assignment);
}

const std::wstring &D3D11ParseEnvironment::PoolName(const BackendObject &pool) const
{
	return static_cast<const CustomResourcePool &>(pool).name;
}

bool D3D11ParseEnvironment::PoolPersistsVariables(const BackendObject &pool) const
{
	return static_cast<const CustomResourcePool &>(pool).variable_template->flags & VariableFlags::PERSIST;
}

size_t D3D11ParseEnvironment::PoolSize(BackendObject &pool) const
{
	return static_cast<CustomResourcePool &>(pool).GetPoolSize();
}

void D3D11ParseEnvironment::PropagatePoolFlags(BackendObject &src, BackendObject &dst)
{
	const CustomResource *destination = static_cast<CustomResourcePool &>(dst).resource_template;

	static_cast<CustomResourcePool &>(src).PropagateFlags(destination->bind_flags, destination->misc_flags);
}

bool D3D11ParseEnvironment::PropagatePoolUsage(BackendObject &pool, const ResourceUsageFlags &needed)
{
	return static_cast<CustomResourcePool &>(pool).PropagateFlags(static_cast<D3D11_BIND_FLAG>(needed.bind), static_cast<D3D11_RESOURCE_MISC_FLAG>(needed.misc));
}

void D3D11ParseEnvironment::DeferBindFlagsPropagation(BackendResource &src, BackendResource &dst)
{
	::DeferBindFlagsPropagation(static_cast<CustomResource *>(&src), static_cast<CustomResource *>(&dst));
}

void D3D11ParseEnvironment::FinaliseCommand(ScriptCommand &command)
{
	if (auto *d3d11_command = dynamic_cast<D3D11ScriptCommand *>(&command))
		d3d11_command->finalise();
}

void D3D11ParseEnvironment::NoteCacheReadTarget(const ResourceTargetSpec &spec)
{
	::NoteCacheReadTarget(spec);
}

const OperandRegistry *D3D11ParseEnvironment::Operands(const char *caller)
{
	return GetExpressionOperands(caller);
}

D3D11ParseEnvironment &GetD3D11ParseEnvironment()
{
	static D3D11ParseEnvironment environment;
	return environment;
}

}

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
		to.match = std::move(from.match);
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
	if (parsed.static_pool_index)
		static_pool_slot = custom_resource_pool->RingIndex(*parsed.static_pool_index);
	if (parsed.slot_filter)
		slot_filter = static_cast<ResourceFilter *>(parsed.slot_filter);
	if (parsed.pool_filter)
		filter_entry = &custom_resource_pool->filter_entries.EntryOf(static_cast<ResourceFilter *>(parsed.pool_filter));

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
		to.match = std::move(from.match);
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
	if (static_pool_slot != SIZE_MAX)
		parsed.static_pool_index = static_cast<float>(static_pool_slot);
	parsed.slot_filter = slot_filter;
	parsed.pool_filter = filter_entry ? static_cast<ResourceFilter *>(filter_entry->filter) : nullptr;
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

	const bool parsed_ok = xxmi::ParseResourceTarget(target, is_source, ini_namespace, scope, allow_custom, allow_range,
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

	const bool parsed_ok = xxmi::ParseFilterTarget(target, is_source, ini_namespace, scope,
		xxmi::d3d11::GetD3D11ParseEnvironment(), &parsed);

	// Adopted on failure too, as the in-place parse always left what it recognised.
	Adopt(std::move(parsed));

	return parsed_ok;
}

bool ShaderTarget::ParseTarget(const wchar_t *target, bool is_source, const wstring *ini_namespace, CommandListScope* scope)
{
	xxmi::ParsedShaderTarget parsed;

	const bool parsed_ok = xxmi::ParseShaderTarget(target, is_source, ini_namespace, scope,
		xxmi::d3d11::GetD3D11ParseEnvironment(), &parsed);

	// Adopted on failure too, as the in-place parse always left what it recognised.
	evaluation_mode = parsed.evaluation_mode;
	shader_type = parsed.shader_type;
	AdoptMemberArgs(std::move(parsed.member_args));

	return parsed_ok;
}

namespace xxmi::d3d11 {

std::unique_ptr<ScriptCommand> D3D11CommandFactory::CreateResourceCopy(ResourceCopySpec &&spec)
{
	auto operation = std::make_unique<ResourceCopyOperation>();

	operation->src.Adopt(std::move(spec.src));
	operation->dst.Adopt(std::move(spec.dst));
	operation->options = spec.options;

	return operation;
}

std::unique_ptr<ScriptCommand> D3D11CommandFactory::CreateSlotFilter(SlotFilterSpec &&spec)
{
	auto operation = std::make_unique<SlotFilterOperation>();

	operation->src.Adopt(std::move(spec.src));
	operation->dst.Adopt(std::move(spec.dst));
	operation->options = spec.options;

	return operation;
}

std::unique_ptr<ScriptCommand> D3D11CommandFactory::CreateSlotRangeCopy(SlotRangeSpec &&spec)
{
	auto operation = std::make_unique<SlotRangeCopyOperation>();

	operation->src.Adopt(std::move(spec.src));
	operation->dst.Adopt(std::move(spec.dst));
	operation->options = spec.options;

	return operation;
}

std::unique_ptr<ScriptCommand> D3D11CommandFactory::CreatePoolRangeCopy(PoolRangeSpec &&spec)
{
	auto operation = std::make_unique<PoolRangeCopyOperation>();

	operation->src.Adopt(std::move(spec.src));
	operation->dst.Adopt(std::move(spec.dst));
	operation->options = spec.options;

	return operation;
}

std::unique_ptr<ScriptCommand> D3D11CommandFactory::CreateLayoutElement(LayoutElementSpec &&spec)
{
	auto operation = std::make_unique<LayoutElementOperation>();

	operation->override.replace.format = static_cast<DXGI_FORMAT>(spec.format);
	operation->override.replace.aligned_byte_offset = spec.aligned_byte_offset;
	operation->override.match.semantic_name = std::move(spec.semantic_name);
	operation->override.match.input_slot = spec.input_slot;
	operation->dst.Adopt(std::move(spec.dst));

	return operation;
}

std::unique_ptr<ScriptCommand> D3D11CommandFactory::CreateDraw(DrawSpec &&spec)
{
	auto operation = std::make_unique<DrawCommand>();

	operation->type = spec.type;
	operation->ini_section = std::move(spec.section);

	for (size_t i = 0; i < spec.args.size(); i++) {
		if (!spec.args[i])
			continue;

		// Only CommandListExpressions come out of the D3D11 environment.
		operation->args[i].evaluatable = std::move(static_cast<CommandListExpression &>(*spec.args[i]).evaluatable);
	}

	if (spec.indirect_buffer)
		operation->indirect_buffer.Adopt(std::move(*spec.indirect_buffer));

	return operation;
}

static void AdoptStoreArguments(StoreSpec &&spec, StoreCommandBase *operation)
{
	operation->var = spec.variable;
	operation->src.Adopt(std::move(spec.source));

	if (spec.pool_variable)
		operation->pool_var.Adopt(std::move(*spec.pool_variable));

	// Only CommandListExpressions come out of the D3D11 environment.
	operation->offset_expression.reset(static_cast<CommandListExpression *>(spec.offset.release()));
}

std::unique_ptr<ScriptCommand> D3D11CommandFactory::CreateStore(StoreSpec &&spec)
{
	auto operation = std::make_unique<StoreCommand>();

	operation->ini_section = std::move(spec.section);
	AdoptStoreArguments(std::move(spec), operation.get());

	return operation;
}

std::unique_ptr<ScriptCommand> D3D11CommandFactory::CreateStoreAsync(StoreSpec &&spec)
{
	auto operation = std::make_unique<StoreAsyncCommand>();

	AdoptStoreArguments(std::move(spec), operation.get());

	return operation;
}

std::unique_ptr<ScriptCommand> D3D11CommandFactory::CreateClearView(ClearViewSpec &&spec)
{
	auto operation = std::make_unique<ClearViewCommand>();

	operation->target.Adopt(std::move(spec.target));
	operation->dsv_depth = spec.depth_value;
	operation->dsv_stencil = spec.stencil_value;
	operation->clear_depth = spec.clear_depth;
	operation->clear_stencil = spec.clear_stencil;
	operation->clear_uav_uint = spec.clear_uav_uint;

	std::copy(spec.float_values.begin(), spec.float_values.end(), operation->fval);
	std::copy(spec.uint_values.begin(), spec.uint_values.end(), operation->uval);

	return operation;
}

std::unique_ptr<ScriptCommand> D3D11CommandFactory::CreateRunCustomShader(RunCustomShaderSpec &&spec)
{
	auto operation = std::make_unique<RunCustomShaderCommand>();

	operation->custom_shader = static_cast<CustomShader *>(spec.shader);

	return operation;
}

std::unique_ptr<ScriptCommand> D3D11CommandFactory::CreateCheckTextureOverride(CheckTextureOverrideSpec &&spec)
{
	auto operation = std::make_unique<CheckTextureOverrideCommand>();

	operation->target.Adopt(std::move(spec.target));
	operation->run_pre_and_post_together = spec.run_pre_and_post_together;

	return operation;
}

std::unique_ptr<ScriptCommand> D3D11CommandFactory::CreatePreset(PresetSpec &&spec)
{
	auto operation = std::make_unique<PresetCommand>();

	operation->preset = spec.preset;
	operation->exclude = spec.exclude;

	return operation;
}

std::unique_ptr<ScriptCommand> D3D11CommandFactory::CreateFrameAnalysisDump(FrameAnalysisDumpSpec &&spec)
{
	auto operation = std::make_unique<FrameAnalysisDumpCommand>();

	operation->target.Adopt(std::move(spec.target));
	operation->target_name = std::move(spec.target_name);
	operation->analyse_options = spec.options;

	return operation;
}

std::unique_ptr<ScriptCommand> D3D11CommandFactory::CreateFrameAnalysisOptions(FrameAnalysisOptionsSpec &&spec)
{
	return std::make_unique<FrameAnalysisChangeOptionsCommand>(spec.options);
}

std::unique_ptr<ScriptCommand> D3D11CommandFactory::CreateCopyCommandList(CopyCommandListSpec &&spec)
{
	auto operation = std::make_unique<CopyCommandListCommand>();

	operation->src = spec.src;
	operation->dst = spec.dst;

	// The Core command does the cycle detection; the warning goes to the overlay:
	operation->warn = [](const wchar_t *message) {
		LogOverlayW(LOG_NOTICE, L"%ls", message);
	};

	return operation;
}

std::unique_ptr<ScriptCommand> D3D11CommandFactory::CreatePlaySound(PlaySoundSpec &&spec)
{
	return MakePlaySoundCommand(std::move(spec));
}

std::unique_ptr<ScriptCommand> D3D11CommandFactory::CreateStopSound(StopSoundSpec &&spec)
{
	return MakeStopSoundCommand(std::move(spec));
}

std::unique_ptr<ScriptCommand> D3D11CommandFactory::CreateSetSoundProperty(SetSoundPropertySpec &&spec)
{
	return MakeSetSoundPropertyCommand(std::move(spec));
}

std::unique_ptr<ScriptCommand> D3D11CommandFactory::CreateOverlayDraw(const wchar_t *section)
{
	return std::make_unique<Draw3DMigotoOverlayCommand>(section);
}

std::unique_ptr<ScriptCommand> D3D11CommandFactory::CreateSnapshotInitialTextures()
{
	return std::make_unique<SnapshotInitialTexturesOperation>();
}

std::unique_ptr<ScriptCommand> D3D11CommandFactory::CreateRestoreInitialTextures()
{
	return std::make_unique<RestoreInitialTexturesOperation>();
}

std::unique_ptr<ScriptCommand> D3D11CommandFactory::CreateElsePlaceholder()
{
	return std::make_unique<ElsePlaceholder>();
}

D3D11CommandFactory &GetD3D11CommandFactory()
{
	static D3D11CommandFactory factory;
	return factory;
}

}

bool CommandArgumentReader::GetTarget(ResourceCopyTarget* out, bool is_source, PeekMode mode, bool validate, bool allow_range)
{
	xxmi::ParsedResourceTarget parsed = out->PartialParse();

	const bool ok = GetParsedTarget(&parsed, is_source, mode, validate, allow_range);

	out->Adopt(std::move(parsed));

	return ok;
}

bool CommandArgumentReader::GetExpression(unique_ptr<CommandListExpression>* out)
{
	std::unique_ptr<xxmi::Expression> expression;

	if (!GetParsedExpression(&expression))
		return false;

	// Only CommandListExpressions come out of the D3D11 environment.
	out->reset(static_cast<CommandListExpression*>(expression.release()));

	return true;
}

HRESULT xxmi::d3d11::D3D11Device::CreateIniParamResources()
{
	// No longer making this conditional.
	// We are pretty well dependent on the ini params these days,
	// and not creating this view might cause issues with config reload.

	HRESULT ret;
	D3D11_SUBRESOURCE_DATA initialData;
	D3D11_TEXTURE1D_DESC desc;

	memset(&desc, 0, sizeof(D3D11_TEXTURE1D_DESC));

	// If we are resizing IniParams we must release the old versions:
	if (mIniResourceView) {
		const long refcount = mIniResourceView->Release();

		mIniResourceView = nullptr;
		LogInfo("  releasing ini parameters resource view, refcount = %d\n", refcount);
	}

	if (mIniTexture) {
		const long refcount = mIniTexture->Release();

		mIniTexture = nullptr;
		LogInfo("  releasing iniparams texture, refcount = %d\n", refcount);
	}

	if (G->config.iniParamsReserved > INI_PARAMS_SIZE_WARNING) {
		LogOverlay(LOG_NOTICE, "NOTICE: %d requested IniParams exceeds the recommended %d\n",
				G->config.iniParamsReserved, INI_PARAMS_SIZE_WARNING);
	}

	G->config_d3d11.iniParams.resize(G->config.iniParamsReserved);

	if (G->config_d3d11.iniParams.empty()) {
		LogInfo("  No IniParams used, skipping texture creation.\n");

		return S_OK;
	}

	LogInfo("  creating .ini constant parameter texture.\n");

	// Stuff the constants read from the .ini file into the subresource data structure,
	// so we can init the texture with them.
	initialData.pSysMem = G->config_d3d11.iniParams.data();
	initialData.SysMemPitch = sizeof(xxmi::core::Float4) * static_cast<UINT>(G->config_d3d11.iniParams.size()); // Ignored for Texture1D, but still recommended for debugging

	desc.Width = static_cast<UINT>(G->config_d3d11.iniParams.size());					// n texels, .rgba as a float4
	desc.MipLevels = 1;
	desc.ArraySize = 1;
	desc.Format = DXGI_FORMAT_R32G32B32A32_FLOAT;				// float4
	desc.Usage = D3D11_USAGE_DYNAMIC;							// Read/Write access from GPU and CPU
	desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;				// As resource view, access via t120
	desc.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;				// allow CPU access for hotkeys
	desc.MiscFlags = 0;
	ret = _orig->CreateTexture1D(&desc, &initialData, &mIniTexture);

	if (FAILED(ret))
	{
		LogInfo("    CreateTexture1D call failed with result = %S.\n", DescribeHresult(ret).c_str());

		return ret;
	}

	LogInfo("    IniParam texture created, handle = %p\n", mIniTexture);

	// Since we need to bind the texture to a shader input, we also need a resource view.
	// The pDesc is set to nullptr so that it will simply use the desc format above.
	LogInfo("  creating IniParam resource view.\n");

	D3D11_SHADER_RESOURCE_VIEW_DESC descRV;

	memset(&descRV, 0, sizeof(D3D11_SHADER_RESOURCE_VIEW_DESC));

	ret = _orig->CreateShaderResourceView(mIniTexture, nullptr, &mIniResourceView);

	if (FAILED(ret))
	{
		LogInfo("   CreateShaderResourceView call failed with result = %S.\n", DescribeHresult(ret).c_str());

		return ret;
	}

	LogInfo("    Iniparams resource view created, handle = %p.\n", mIniResourceView);

	return S_OK;
}

void xxmi::d3d11::D3D11Device::CreatePinkHuntingResources()
{
	// Only create special pink mode PixelShader when requested.
	if (G->hunting.hunting && (G->hunting.marking_mode == MarkingMode::PINK || G->config.config_reloadable))
	{
		const char* hlsl =
			"float4 pshader() : SV_Target0"
			"{"
			"	return float4(1,0,1,1);"
			"}";

		ID3D10Blob* blob = nullptr;
		HRESULT hr = D3DCompile(hlsl, strlen(hlsl), "JustPink", nullptr, nullptr, "pshader", "ps_4_0", 0, 0, &blob, nullptr);

		LogInfo("  Created pink mode pixel shader: %d\n", hr);

		if (SUCCEEDED(hr))
		{
			hr = _orig->CreatePixelShader(static_cast<DWORD*>(blob->GetBufferPointer()), blob->GetBufferSize(), nullptr, &G->hunting_d3d11.mPinkingShader);
			CleanupShaderMaps(G->hunting_d3d11.mPinkingShader);

			if (FAILED(hr))
				LogInfo("  Failed to create pinking pixel shader: %S\n", DescribeHresult(hr).c_str());
			blob->Release();
		}
	}
}

// With the addition of full DXGI support, this init sequence is too dangerous to do at object creation time.
// The NV CreateHandleFromIUnknown calls back into this device, so we need to have it set up and ready.

void xxmi::d3d11::D3D11Device::Create3DMigotoResources()
{
	LogInfo("D3D11Device::Create3DMigotoResources(%s@%p) called.\n", type_name(this), this);

	LockResourceCreationMode();

	const HRESULT hr_ini = CreateIniParamResources();
	if (FAILED(hr_ini))
		LogOverlay(LOG_WARNING, "WARNING: CreateIniParamResources failed: 0x%x\n", hr_ini);
	CreatePinkHuntingResources();

	UnlockResourceCreationMode();

	optimise_command_lists(this);
}
