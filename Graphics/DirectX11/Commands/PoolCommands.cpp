// Include before util.h (or any header that includes util.h),
// to get pretty version of LockResourceCreationMode:
// Include before util.h or any header that includes it,
// to get the pretty version of LockResourceCreationMode:
#include "Platform/Windows/Os/lock.h"
#include "Graphics/DirectX11/Commands/CommandList.h"
#include "Script/Commands/CommandParsers.h"
#include "Graphics/DirectX11/Commands/D3D11Operands.h"
#include "Graphics/DirectX11/Commands/D3D11ParseEnvironment.h"
#include <DDSTextureLoader.h>
#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <memory>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>
#include <utility>
#include <vector>
#include "Graphics/DirectX11/D3D11Device.h"
#include "Graphics/DirectX11/D3D11Context.h"
#include "Graphics/DirectX11/Commands/Override.h"
#include "Graphics/DirectX11/Diagnostics/profiling.h"
#include "Graphics/DirectX11/Diagnostics/Hunting.h"
#include "Platform/Windows/Os/cursor.h"
#include <D3DCompiler.h>
#include "Graphics/DirectX11/Commands/CommandListInternal.h"
#include "Core/Expressions/Expressions.h"
#include "Core/Variables/Variables.h"
#include <mutex>
#include <wrl/client.h>

// A pool element still loading its file is null, which an assignment from it must not copy over the destination.
// Only meaningful after the source was resolved, since that is what starts the read.
bool pool_source_pending(const CustomResource *element)
{
	return element && element->IsFileLoadPending();
}

// Null for a resource that is not in a pool, too.
xxmi::BackendObject *sound_of_element(const CustomResource *element)
{
	return element && element->pool ? element->pool->SoundAt(element->pool_index) : nullptr;
}

ResourcePool::~ResourcePool()
{
	ResourcePoolCache::iterator i;

	for (i = cache.begin(); i != cache.end(); i++) {
		if (i->second.first)
			i->second.first->Release();
	}
	cache.clear();
}

void ResourcePool::emplace(uint32_t hash, ID3D11Resource *resource, ID3D11Device *device)
{
	if (resource)
		resource->AddRef();
	cache.emplace(hash, pair<ID3D11Resource*, ID3D11Device*>{resource, device});
}

// (src, dst) pairs of custom resources linked by a reference copy during the current config load.
// src must eventually carry every bind flag dst carries.
static std::vector<std::pair<CustomResource*, CustomResource*>> deferred_bind_flags;

void DeferBindFlagsPropagation(CustomResource* src, CustomResource* dst)
{
	if (src && dst && src != dst)
		deferred_bind_flags.emplace_back(src, dst);
}

void ClearDeferredBindFlags()
{
	deferred_bind_flags.clear();
}

void PropagateDeferredBindFlags()
{
	// A chain like "ResourceA = ref ResourceB" + "ps-t0 = ref ResourceA" can be parsed in either order,
	// and the one-hop propagation done while parsing only sees the flags dst has at that moment.
	// Walk the edges until nothing changes so flags flow through the whole chain regardless of parse order.
	bool changed;
	do {
		changed = false;
		for (const auto& edge : deferred_bind_flags) {
			CustomResource* src = edge.first;
			const CustomResource* dst = edge.second;

			if (!(dst->bind_flags & ~src->bind_flags) && !(dst->misc_flags & ~src->misc_flags))
				continue;

			const D3D11_BIND_FLAG old_bind_flags = src->bind_flags;
			const D3D11_RESOURCE_MISC_FLAG old_misc_flags = src->misc_flags;

			// Incompatible flags (e.g. constant_buffer) are warned about by AddFlags and leave src unchanged,
			// so they cannot loop forever.
			src->AddFlags(dst->bind_flags, dst->misc_flags, true);

			if (src->bind_flags != old_bind_flags || src->misc_flags != old_misc_flags)
				changed = true;
		}
	} while (changed);

	deferred_bind_flags.clear();
}

// What the portable pool copy acts on, shared by the actions injected into it:
struct PoolCopyTargets {
	ResourceCopyTarget src;
	ResourceCopyTarget dst;
	ResourceCopyOptions options;
	CustomResourcePool* failed_root = nullptr;
};

static void copy_pool_to_pool(PoolCopyTargets& targets, const CommandListState* state)
{
	// Operation enters "failed" state when recursively resolved SRC root is DST.
	// It allows to bail on cyclic reference to avoid runtime overhead from warnings spam.
	if (targets.failed_root) {
		if (targets.src.custom_resource_pool && targets.failed_root != targets.src.custom_resource_pool->ResolvePool())
			targets.failed_root = nullptr;  // Recover from "failed" state if SRC root changed.
		else
			return;
	}

	if (targets.options & ResourceCopyOptions::COPY_MASK)
	{
		if (targets.options & ResourceCopyOptions::COPY_DESC) {
			COMMAND_LIST_LOG(state, "  copying pool metadata\n");
			targets.dst.custom_resource_pool->CopyMetadataFrom(*targets.src.custom_resource_pool->ResolvePool());
		}
	}
	else {
		COMMAND_LIST_LOG(state, "  copying pool by reference\n");
		if (!targets.dst.custom_resource_pool->SetSourcePool(targets.src.custom_resource_pool)) {
			// Cyclic reference encountered. Enter "failed" state.
			targets.failed_root = targets.src.custom_resource_pool->ResolvePool();
		}
	}
}

// The dispatch shape is portable (Core ResourceCommands.h):
// it flushes the pending binds, logs the ini_line, invalidates the resolved resources,
// then dispatches on the source kind. The bodies are the original ones:
static void wire_pool_copy_operation(xxmi::PoolCopyOperation& portable, const std::shared_ptr<PoolCopyTargets>& targets)
{
	portable.enter_command = flush_pending_binds_action;
	portable.invalidate_resolved = [](xxmi::ExecutionContext &context) {
		invalidate_resolved_resources(&as_d3d11_state(context));
	};
	portable.copy_pool_to_pool = [targets](xxmi::ExecutionContext &context) {
		copy_pool_to_pool(*targets, &as_d3d11_state(context));
	};

	if (targets->src.spec.type == ResourceCopyTargetType::POOL) {
		portable.src_kind = xxmi::PoolCopyOperation::SourceKind::POOL;
		return;
	}

	portable.src_kind = xxmi::PoolCopyOperation::SourceKind::EMPTY;
	switch (targets->dst.spec.evaluation_mode)
	{
	case ResourceCopyTargetEvaluationMode::POOL_FULL_RANGE_RESOURCE:
		// Set all pool resourcers to null.
		portable.empty_dst_mode = xxmi::PoolCopyOperation::EmptyDstMode::POOL_FULL_RANGE_RESOURCE;
		portable.reset_elements_resource = [targets]() {
			targets->dst.custom_resource_pool->ResetElements(PoolElement::ResetType::Resource);
		};
		break;

	case ResourceCopyTargetEvaluationMode::POOL_FULL_RANGE_VARIABLE:
		// Set all pool variables to `pool_variable_default_value`.
		portable.empty_dst_mode = xxmi::PoolCopyOperation::EmptyDstMode::POOL_FULL_RANGE_VARIABLE;
		portable.reset_elements_variable = [targets]() {
			targets->dst.custom_resource_pool->ResetElements(PoolElement::ResetType::Variable);
		};
		break;

	default:
		// Reset pool index metadata and proxy state.
		portable.empty_dst_mode = xxmi::PoolCopyOperation::EmptyDstMode::RESET_POOL;
		portable.reset_pool = [targets]() {
			targets->dst.custom_resource_pool->ResetPool(false);
		};
		break;
	}
}

// Defined here, next to the actions it wires, which are local to this file.
std::unique_ptr<xxmi::ScriptCommand> xxmi::d3d11::D3D11CommandFactory::CreatePoolCopy(xxmi::PoolCopySpec &&spec)
{
	const auto targets = std::make_shared<PoolCopyTargets>();
	targets->src.Adopt(std::move(spec.src));
	targets->dst.Adopt(std::move(spec.dst));
	targets->options = spec.options;

	auto operation = std::make_unique<xxmi::PoolCopyOperation>();
	wire_pool_copy_operation(*operation, targets);

	return operation;
}

static xxmi::PoolVariableRange pool_variable_range(const std::shared_ptr<PoolVariableTarget>& target,
		ResourceCopyTarget PoolVariableTarget::*side, const bool is_assignment)
{
	xxmi::PoolVariableRange range;

	range.resolve = [target, side](xxmi::ExecutionContext &context, int *first, unsigned *count) {
		return (target.get()->*side).ResolveRange(&dynamic_cast<CommandListState &>(context), first, count);
	};
	// GetVariable(id, template_lookup, use_ring_index, is_assignment):
	range.element = [target, side, is_assignment](const int first, const unsigned index) {
		return (target.get()->*side).custom_resource_pool->GetVariable(static_cast<float>(first + static_cast<int>(index)), false, true, is_assignment);
	};

	return range;
}

static void warn_pool_range(const std::wstring &text)
{
	LogOverlayW(LOG_WARNING, L"%ls", text.c_str());
}

static void wire_pool_variable_range(xxmi::PoolVariableOperation& portable, const std::shared_ptr<PoolVariableTarget>& target,
		const bool copy)
{
	portable.dst_range = pool_variable_range(target, &PoolVariableTarget::dst, true);
	if (!copy) {
		portable.target_kind = xxmi::PoolVariableOperation::TargetKind::RANGE;
		return;
	}

	portable.target_kind = xxmi::PoolVariableOperation::TargetKind::RANGE_COPY;
	portable.src_range = pool_variable_range(target, &PoolVariableTarget::src, false);
	portable.locate_ring = [target](const int src_first, const int dst_first, xxmi::core::PoolRingPositions *ring) {
		return locate_pool_ring(target->dst, target->src, src_first, dst_first, ring);
	};
	portable.warn = warn_pool_range;
}

// Resolved links, not views: storing an entry loads no file.
// The pool, filter and resource are owned by the global maps, so the raw pointers outlive the command.
// A null resource removes the entry.
namespace {

class FilterPoolStoreCommand : public xxmi::ScriptCommand {
public:
	FilterPoolStoreCommand(CustomResourcePool* pool, ResourceFilter* filter, CustomResource* resource) :
		entries(pool->filter_entries), entry(entries.EntryOf(filter)), resource(resource)
	{}

	void run(xxmi::ExecutionContext& context) override
	{
		context.ScriptLog((ini_line + L"\n").c_str());

		if (resource)
			entries.StoreResource(entry, resource);
		else
			entries.Remove(entry);

		invalidate_resolved_resources(&dynamic_cast<CommandListState&>(context));
	}

private:
	xxmi::core::FilterPoolEntries& entries;
	xxmi::core::FilterPoolEntry& entry;
	CustomResource* resource;
};

}

std::unique_ptr<xxmi::ScriptCommand> xxmi::d3d11::D3D11CommandFactory::CreateFilterPoolStore(xxmi::FilterPoolStoreSpec &&spec)
{
	return std::make_unique<FilterPoolStoreCommand>(static_cast<CustomResourcePool*>(spec.dst.pool),
		static_cast<ResourceFilter*>(spec.dst.pool_filter), static_cast<CustomResource*>(spec.resource));
}

// Links a sound to a pool element, which loads nothing.
// The sound engine owns the sound and keeps it until the config reload, which also drops this command.
namespace {

class PoolSoundStoreCommand : public xxmi::ScriptCommand {
public:
	explicit PoolSoundStoreCommand(xxmi::PoolSoundSpec&& spec) : sound(spec.sound) { dst.Adopt(std::move(spec.dst)); }

	void run(xxmi::ExecutionContext& context) override
	{
		CommandListState* state = &as_d3d11_state(context);

		context.ScriptLog((ini_line + L"\n").c_str());

		dst.SetPoolSound(state, sound);
		invalidate_resolved_resources(state);
	}

private:
	ResourceCopyTarget dst;
	xxmi::BackendObject* sound;
};

}

std::unique_ptr<xxmi::ScriptCommand> xxmi::d3d11::D3D11CommandFactory::CreatePoolSoundStore(xxmi::PoolSoundSpec &&spec)
{
	return std::make_unique<PoolSoundStoreCommand>(std::move(spec));
}

// The variable-write shape is portable (Core ResourceCommands.h):
// it flushes the pending binds and evaluates the expression,
// then resolves the target variable, range or pool size on each run.
// The target kind is fixed by the parsed dst:
static void wire_pool_variable_operation(xxmi::PoolVariableOperation& portable, const std::shared_ptr<PoolVariableTarget>& target)
{
	portable.enter_command = flush_pending_binds_action;
	portable.analyse_frame = []() { return G->analysis.analyse_frame; };
	portable.user_config_dirty = &G->config.user_config_dirty;
	portable.format_value = xxmi::FormatLogFloat;
	portable.default_value = [target]() {
		return target->dst.custom_resource_pool->ResolvePool()->variable_template->fval;
	};

	if (target->dst.spec.evaluation_mode == ResourceCopyTargetEvaluationMode::POOL_RANGE_VARIABLE) {
		wire_pool_variable_range(portable, target, target->src.spec.evaluation_mode == ResourceCopyTargetEvaluationMode::POOL_RANGE_VARIABLE);
		return;
	}

	if (target->dst.spec.type == ResourceCopyTargetType::POOL) {
		portable.target_kind = xxmi::PoolVariableOperation::TargetKind::POOL;
		portable.get_pool_size = [target]() {
			return static_cast<unsigned>(target->dst.custom_resource_pool->GetPoolSize());
		};
		portable.get_variable = [target](const unsigned slot_index) {
			return target->dst.custom_resource_pool->GetVariable(static_cast<float>(slot_index), false, true, true);
		};
		return;
	}

	if (target->dst.spec.type != ResourceCopyTargetType::VARIABLE) {
		portable.target_kind = xxmi::PoolVariableOperation::TargetKind::NONE;
		return;
	}

	if (target->dst.filter_entry) {
		portable.target_kind = xxmi::PoolVariableOperation::TargetKind::FILTER_ENTRY;
		portable.store_entry = [target](const float value) {
			target->dst.custom_resource_pool->filter_entries.StoreVariable(*target->dst.filter_entry, value);
		};
		return;
	}

	portable.target_kind = xxmi::PoolVariableOperation::TargetKind::VARIABLE;
	portable.resolve_variable = [target](xxmi::ExecutionContext &context) {
		return target->dst.GetPoolVariable(&as_d3d11_state(context), true);
	};
	portable.evaluate_index = [target](xxmi::ExecutionContext &context) {
		return target->dst.pool_dynamic_index_expression->evaluate(&as_d3d11_state(context));
	};
	portable.variable_at = [target](const float index, const bool is_assignment) {
		// GetVariable(id, template_lookup, use_ring_index, is_assignment):
		return target->dst.custom_resource_pool->GetVariable(index, false, false, is_assignment);
	};
}

std::unique_ptr<xxmi::ScriptCommand> xxmi::d3d11::D3D11CommandFactory::CreatePoolVariableOperation(xxmi::PoolVariableSpec &&spec)
{
	const auto target = std::make_shared<PoolVariableTarget>();
	target->dst.Adopt(std::move(spec.dst));
	target->src.Adopt(std::move(spec.src));

	auto operation = std::make_unique<::PoolVariableOperation>();
	operation->expression = std::move(spec.expression);
	operation->compound_operator = std::move(spec.compound_operator);
	operation->target = target;
	wire_pool_variable_operation(*operation, target);

	return operation;
}

std::unique_ptr<xxmi::ScriptCommand> xxmi::d3d11::D3D11CommandFactory::CreateIniParamRangeCopy(xxmi::IniParamRangeCopySpec &&spec)
{
	const auto pools = std::make_shared<PoolVariableTarget>();
	pools->src.Adopt(std::move(spec.src));

	auto operation = std::make_unique<::IniParamRangeCopy>();
	operation->target = std::move(spec.target);
	operation->source = pool_variable_range(pools, &PoolVariableTarget::src, false);
	operation->pools = pools;
	operation->enter_command = flush_pending_binds_action;
	operation->warn = warn_pool_range;
	operation->analyse_frame = []() { return G->analysis.analyse_frame; };
	operation->format_value = xxmi::FormatLogFloat;

	return operation;
}

// The pool element paired with the slot at `index` in the range.
// Range bounds are element indices on every pool type,
// so this bypasses the fifo / spatial key lookup (use_ring_index):
CustomResource* pool_element(CustomResourcePool *pool, const int pool_first, const unsigned index, const bool is_assignment)
{
	// GetResource(id, template_lookup, use_ring_index, is_assignment):
	return pool->GetResource(static_cast<float>(pool_first + static_cast<int>(index)), false, true, is_assignment);
}

// "ps-t3" for the frame analysis log:
std::string slot_log_name(const ResourceCopyTarget &target, const unsigned slot)
{
	const char *kind = target.spec.type == ResourceCopyTargetType::CONSTANT_BUFFER ? "cb"
		: target.spec.type == ResourceCopyTargetType::UNORDERED_ACCESS_VIEW ? "u" : "t";
	const char *source = target.spec.game_binding ? "src-" : "";
	char buf[16];
	_snprintf_s(buf, sizeof(buf), _TRUNCATE, "%s%cs-%s%u", source, static_cast<char>(target.spec.shader_type), kind, slot);
	return buf;
}

bool optimise_range_bounds(const ResourceCopyTarget &target)
{
	bool ret = false;

	if (target.range_start)
		ret = optimise_command_list_expression(*target.range_start) || ret;
	if (target.range_end)
		ret = optimise_command_list_expression(*target.range_end) || ret;

	return ret;
}

bool PoolRangeCopyOperation::optimise(xxmi::d3d11::D3D11Device *device)
{
	bool ret = false;
	for (const ResourceCopyTarget *target : { &src, &dst })
		ret = optimise_range_bounds(*target) || ret;
	return ret;
}

// "PoolFoo[3]" for the frame analysis log:
static std::wstring pool_element_log_name(const ResourceCopyTarget &target, int pool_first, unsigned index)
{
	return target.custom_resource_pool->name + L"[" + std::to_wstring(pool_first + static_cast<int>(index)) + L"]";
}

void PoolRangeCopyOperation::CopyElement(CommandListState *state, ResourceCopyOperation &element_op, int src_first, int dst_first, unsigned index) const
{
	ResourceCopyInfo src_info;
	std::wstring dst_name, src_name;

	if (G->analysis.analyse_frame) {
		dst_name = pool_element_log_name(dst, dst_first, index);
		src_name = pool_element_log_name(src, src_first, index);
	}

	CustomResource *source = pool_element(src.custom_resource_pool, src_first, index, false);

	if (xxmi::BackendObject *sound = sound_of_element(source)) {
		SLOT_RANGE_LOG(state, "  %S = %S: linking its sound\n", dst_name.c_str(), src_name.c_str());
		dst.custom_resource_pool->SetSound(static_cast<float>(dst_first + static_cast<int>(index)), true, sound);
		return;
	}

	element_op.src.SetCustomResource(source);
	// Only read for its bind flags, which come from the pool's template:
	// the real destination waits until the source is known to be copied.
	element_op.dst.SetCustomResource(dst.custom_resource_pool->ResolvePool()->resource_template);
	src_info.resource = element_op.src.GetResource(state, &src_info, (options & ResourceCopyOptions::REFERENCE) ? &element_op.dst : nullptr);

	// unless_null must leave the element exactly as it was,
	// so bail before resolving it as an assignment, which postpones its expiration.
	// A source still loading its file is left out the same way:
	const bool pending = pool_source_pending(source);
	if (pending || (!src_info.resource && (options & ResourceCopyOptions::UNLESS_NULL))) {
		SLOT_RANGE_LOG(state, "  %S = %s %S: source is %s, keeping current resource\n",
			dst_name.c_str(), copy_type_name(options), src_name.c_str(), pending ? "still loading" : "NULL");
		release_source_info(src_info);
		return;
	}

	SLOT_RANGE_LOG(state, "  %S = %s %S\n", dst_name.c_str(), copy_type_name(options), src_name.c_str());

	element_op.dst.SetCustomResource(pool_element(dst.custom_resource_pool, dst_first, index, true));
	state->extra_indent += 2;
	element_op.CopyResolvedSource(state, src_info);
	state->extra_indent -= 2;
}

void PoolRangeCopyOperation::WarnWraps(void *context)
{
	const auto *self = static_cast<PoolRangeCopyOperation*>(context);

	LogOverlayW(LOG_WARNING, L"%ls", xxmi::core::PoolRangeWrapsText(self->ini_line).c_str());
}

bool locate_pool_ring(const ResourceCopyTarget &dst, const ResourceCopyTarget &src, const int src_first, const int dst_first, xxmi::core::PoolRingPositions *ring)
{
	CustomResourcePool *pool = dst.custom_resource_pool->ResolvePool();

	if (pool != src.custom_resource_pool->ResolvePool())
		return false;

	ring->pool_size = pool->GetPoolSize();
	ring->dst_first_wrapped = pool->RingIndex(static_cast<float>(dst_first));
	ring->src_first_wrapped = pool->RingIndex(static_cast<float>(src_first));
	return true;
}

// Within one pool a later element may be the source of an earlier write, or the reverse,
// and indices wrap around the ring, so the distance is taken modulo the pool size.
// ResolveRange() has rejected an empty pool and a range larger than its pool.
PoolRangeCopyOperation::Order PoolRangeCopyOperation::CopyOrder(int src_first, int dst_first, unsigned count)
{
	// The ring math and the wrap warning route live in Core (ResourceCommands.h):
	xxmi::core::PoolRingPositions ring;
	const bool same_pool = locate_pool_ring(dst, src, src_first, dst_first, &ring);
	const xxmi::core::PoolRangeCopyOrder order = xxmi::core::PoolRangeCopyOrderIn(same_pool ? &ring : nullptr, count, WarnWraps, this);

	switch (order) {
	case xxmi::core::PoolRangeCopyOrder::FORWARD:
		return Order::FORWARD;
	case xxmi::core::PoolRangeCopyOrder::BACKWARD:
		return Order::BACKWARD;
	case xxmi::core::PoolRangeCopyOrder::NONE:
		return Order::NONE;
	default:
		return Order::INVALID;
	}
}

void PoolRangeCopyOperation::run(xxmi::ExecutionContext &context)
{
	CommandListState *state = EnterD3D11Command(context, keeps_binds);

	COMMAND_LIST_LOG(state, "%S\n", ini_line.c_str());

	int src_first = 0, dst_first = 0;
	unsigned count = 0;

	const bool resolved = xxmi::core::ResolveEqualRanges(
		[&](int *first, unsigned *size) { return src.ResolveRange(state, first, size); },
		[&](int *first, unsigned *size) { return dst.ResolveRange(state, first, size); },
		[&](const unsigned dst_count, const unsigned src_count) {
			LogOverlayW(LOG_WARNING, L"%ls", xxmi::core::PoolRangeSizesDifferText(dst_count, src_count, ini_line).c_str());
		},
		&src_first, &dst_first, &count);

	if (!resolved)
		return;

	// Walk away from the overlap so that no element is read after it was overwritten:
	const Order order = CopyOrder(src_first, dst_first, count);

	switch (order) {
	case Order::FORWARD:
	case Order::BACKWARD:
		break;
	case Order::NONE:
		COMMAND_LIST_LOG(state, "  range copied onto itself, nothing to do\n");

		return;
	case Order::INVALID:
	default:
		return;
	}

	// The command is shared by contexts, so the op is per thread; reused to avoid a per-draw allocation:
	static thread_local ResourceCopyOperation element_op;
	element_op.options = options;
	element_op.log_line = &ini_line;
	element_op.src.spec.type = ResourceCopyTargetType::CUSTOM_RESOURCE;
	element_op.dst.spec.type = ResourceCopyTargetType::CUSTOM_RESOURCE;

	for (unsigned n = 0; n < count; n++)
		CopyElement(state, element_op, src_first, dst_first, order == Order::BACKWARD ? count - 1 - n : n);

	element_op.log_line = nullptr;
}

class BindPoolVariablesCommand : public D3D11ScriptCommand {
public:
	BindPoolVariablesCommand(ResourceCopyTarget&& dst, CustomResourcePool* pool) :
		dst(std::move(dst)), pool(pool)
	{}

	void run(xxmi::ExecutionContext& context) override;

private:
	HRESULT EnsureBuffer(ID3D11Device1* device, UINT count);

	ResourceCopyTarget dst;
	CustomResourcePool* pool;
	std::mutex buffer_mutex;
	Microsoft::WRL::ComPtr<ID3D11Buffer> buffer;
	Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> view;
	UINT buffer_count = 0;
};

static bool IsOwnedByDevice(ID3D11Buffer* buffer, ID3D11Device1* device)
{
	Microsoft::WRL::ComPtr<ID3D11Device> owner;
	buffer->GetDevice(owner.GetAddressOf());

	// Only IUnknown pointers are comparable for COM identity.
	Microsoft::WRL::ComPtr<IUnknown> owner_identity;
	Microsoft::WRL::ComPtr<IUnknown> device_identity;
	if (FAILED(owner.As(&owner_identity)) || FAILED(device->QueryInterface(IID_PPV_ARGS(device_identity.GetAddressOf()))))
		return false;

	return owner_identity.Get() == device_identity.Get();
}

HRESULT BindPoolVariablesCommand::EnsureBuffer(ID3D11Device1* device, const UINT count)
{
	if (buffer && buffer_count == count && IsOwnedByDevice(buffer.Get(), device))
		return S_OK;

	D3D11_BUFFER_DESC desc = {};
	desc.ByteWidth = count * static_cast<UINT>(sizeof(float));
	desc.Usage = D3D11_USAGE_DYNAMIC;
	desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
	desc.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;

	Microsoft::WRL::ComPtr<ID3D11Buffer> new_buffer;
	LockResourceCreationMode();
	HRESULT hr = device->CreateBuffer(&desc, nullptr, new_buffer.GetAddressOf());
	UnlockResourceCreationMode();
	if (FAILED(hr))
		return hr;

	D3D11_SHADER_RESOURCE_VIEW_DESC view_desc = {};
	view_desc.Format = DXGI_FORMAT_R32_FLOAT;
	view_desc.ViewDimension = D3D11_SRV_DIMENSION_BUFFER;
	view_desc.Buffer.NumElements = count;

	Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> new_view;
	hr = device->CreateShaderResourceView(new_buffer.Get(), &view_desc, new_view.GetAddressOf());
	if (FAILED(hr))
		return hr;

	buffer_count = count;
	buffer = std::move(new_buffer);
	view = std::move(new_view);
	return S_OK;
}

void BindPoolVariablesCommand::run(xxmi::ExecutionContext& context)
{
	CommandListState* state = &dynamic_cast<CommandListState&>(context);

	COMMAND_LIST_LOG(state, "%S\n", ini_line.c_str());

	std::vector<float> values;
	if (!pool->SnapshotVariableValues(values)) {
		LogOverlayW(LOG_WARNING, L"Invalid variable pool buffer size\n - [%ls]\n", ini_line.c_str());
		return;
	}

	const std::lock_guard<std::mutex> lock(buffer_mutex);

	HRESULT hr = EnsureBuffer(state->mOrigDevice1, static_cast<UINT>(values.size()));
	if (FAILED(hr)) {
		LogOverlayW(LOG_WARNING, L"Failed to create variable pool buffer (hr=0x%08X)\n - [%ls]\n", hr, ini_line.c_str());
		return;
	}

	D3D11_MAPPED_SUBRESOURCE mapped = {};
	hr = state->mOrigContext1->Map(buffer.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped);
	if (FAILED(hr)) {
		LogOverlayW(LOG_WARNING, L"Failed to map variable pool buffer (hr=0x%08X)\n - [%ls]\n", hr, ini_line.c_str());
		return;
	}

	memcpy(mapped.pData, values.data(), values.size() * sizeof(float));
	state->mOrigContext1->Unmap(buffer.Get(), 0);

	dst.SetResource(state, ResourceCopyInfo(buffer.Get(), view.Get()));
}

std::unique_ptr<xxmi::ScriptCommand> xxmi::d3d11::D3D11CommandFactory::CreateBindPoolVariables(xxmi::PoolBindingSpec &&spec)
{
	ResourceCopyTarget dst;
	dst.Adopt(std::move(spec.dst));

	return std::make_unique<BindPoolVariablesCommand>(std::move(dst), static_cast<CustomResourcePool*>(spec.pool));
}
