#include "../../../Platform/Windows/Os/lock.h"

#include "../../../Core/Variables/PoolVariableSnapshot.h"
#include "../Commands/CommandList.h"
#include "../IniHandler.h"
#include "../globals.h"

#pragma region CustomResourcePoolAPI

static xxmi::core::PoolIndexEnv CurrentIndexEnv()
{
	xxmi::core::PoolIndexEnv env;
	env.frame_no = G->timing.frame_no;
	env.frame_scale = G->timing.gFrameTime * 120.0f;
	return env;
}

void CustomResourcePool::Initialize(size_t pool_size)
{
	if (source_pool)
		return source_pool->Initialize(pool_size);

	this->pool_size = pool_size;

	// Extend elements cache for larger pool size.
	// Never shrink the cache to avoid reallocations at runtime.
	if (elements.size() < pool_size)
		elements.resize(pool_size);

	// The parse code sets the backend fields; mirror them into Core's copy.
	index.index_type = (xxmi::core::PoolIndexType)index_type;
	index.lazy_initialization = lazy_initialization;
	index.element_type_switch_reset = element_type_switch_reset;
	index.allocate_slot_on_missing = allocate_slot_on_missing;
	index.expiration_timeout_frames = expiration_timeout_frames;
	index.reset_expired_elements = reset_expired_elements;
	index.read_refreshes_expiration = read_refreshes_expiration;
	index.spatial_radius = spatial_radius;
	index.reset_element = [this](size_t slot) { ResetElement(slot); };
	index.Initialize(pool_size);

	if (!lazy_initialization)
	{
		for (size_t i = 0; i < pool_size; ++i) {
			InitializeVariable(i);
			InitializeResource(i);
		}
	}
}

bool CustomResourcePool::PropagateFlags(D3D11_BIND_FLAG bind_flags, D3D11_RESOURCE_MISC_FLAG misc_flags)
{
	if (source_pool)
		return source_pool->PropagateFlags(bind_flags, misc_flags);

	bool ret = resource_template->AddFlags(bind_flags, misc_flags, false);

	for (const PoolElement& element : elements) {
		if (element.resource) {
			if (!element.resource->AddFlags(bind_flags, misc_flags, false))
				ret = false;
		}
	}

	return ret;
}

size_t CustomResourcePool::RingIndex(float id) const
{
	return index.RingIndex(id);
}

size_t CustomResourcePool::GetElementIndex(float id, bool use_ring_index, bool is_assignment)
{
	return index.GetElementIndex(id, use_ring_index, is_assignment, CurrentIndexEnv());
}

CustomResource* CustomResourcePool::GetResource(float id, bool template_lookup, bool use_ring_index, bool is_assignment)
{
	if (source_pool)
		return source_pool->GetResource(id, template_lookup, use_ring_index, is_assignment);

	// During static evaluation (parsing time) we cannot evaluate dynamic indexes
	// So parsing-time config has to be applied to the entire pool
	if (template_lookup)
		return resource_template;

	size_t pool_index = GetElementIndex(id, use_ring_index, is_assignment);

	if (pool_index == SIZE_MAX)
		return resource_template;

	PoolElement& element = elements[pool_index];

	if (is_assignment)
		SwitchElementType(element, element_type_switch_reset ? PoolElement::Type::Resource : PoolElement::Type::Mixed);

	if (!element.resource && lazy_initialization)
		InitializeResource(pool_index);

	return element.resource;
}

CommandListVariable* CustomResourcePool::GetVariable(float id, bool template_lookup, bool use_ring_index, bool is_assignment)
{
	if (source_pool)
		return source_pool->GetVariable(id, template_lookup, use_ring_index, is_assignment);

	// During static evaluation (parsing time) we cannot evaluate dynamic indexes
	// So parsing-time config has to be applied to the entire pool
	if (template_lookup)
		return variable_template.get();

	size_t pool_index = GetElementIndex(id, use_ring_index, is_assignment);

	if (pool_index == SIZE_MAX)
		return variable_template.get();

	PoolElement& element = elements[pool_index];

	if (is_assignment)
		SwitchElementType(element, element_type_switch_reset ? PoolElement::Type::Variable : PoolElement::Type::Mixed);

	if (!element.variable && lazy_initialization)
		InitializeVariable(pool_index);

	return element.variable;
}

unsigned CustomResourcePool::GetLastUpdateFrame(float id, bool use_ring_index)
{
	if (source_pool)
		return source_pool->GetLastUpdateFrame(id, use_ring_index);

	return index.GetLastUpdateFrame(id, use_ring_index, CurrentIndexEnv());
}

bool CustomResourcePool::SnapshotVariableValues(std::vector<float>& values)
{
	// Pool lookups can expire elements, so they share the mutation lock with this snapshot.
	CriticalSectionGuard(&G->locks.mCriticalSection);

	CustomResourcePool* pool = ResolvePool();

	if (!xxmi::core::IsValidPoolBufferSize(pool->pool_size))
		return false;

	pool->index.ExpireElements(CurrentIndexEnv());

	return xxmi::core::SnapshotPoolValues(pool->pool_size, [pool](size_t i) {
		const CommandListVariable* variable = pool->elements[i].variable;
		return variable ? variable->fval : pool->variable_template->fval;
	}, values);
}

size_t CustomResourcePool::GetPoolSize()
{
	return ResolvePool()->pool_size;
}

// An element that does not exist yet starts from the template, so it is pending too.
// An element the bind path's ExpireElements would reset this frame counts too.
// Creates no element, starts no read and expires nothing.
bool CustomResourcePool::MayHavePendingFile(int first, unsigned count)
{
	CustomResourcePool* pool = ResolvePool();

	if (pool->resource_template->ini_desc.filename.empty())
		return false;

	const xxmi::core::PoolIndexEnv env = CurrentIndexEnv();

	for (unsigned i = 0; i < count; i++) {
		const size_t pool_index = pool->RingIndex((float)(first + (int)i));
		const CustomResource* resource = pool->elements[pool_index].resource;

		if (!resource || !resource->substantiated || pool->index.WouldExpire(pool_index, env))
			return true;
	}

	return false;
}

bool CustomResourcePool::SetSourcePool(CustomResourcePool* src)
{
	if (src == source_pool)
		return true;

	if (!src)
	{
		source_pool = nullptr;
		return true;
	}

	CustomResourcePool* root = src->ResolvePool();

	// Prevent self-reference.
	if (root == this) {
		LogOverlayW(LOG_NOTICE, L"Ignoring cyclic pool reference `%ls` <=> `%ls`\n",
			name.c_str(), src->name.c_str());
		return false;
	}

	source_pool = root;
	return true;
}

CustomResourcePool* CustomResourcePool::ResolvePool()
{
	return source_pool ? source_pool->ResolvePool() : this;
}

void CustomResourcePool::CopyMetadataFrom(const CustomResourcePool& src)
{
	// Disable pool proxy mode.
	SetSourcePool(nullptr);

	// Reset index metadata, keep resources in slots untouched.
	ResetPool(false);

	pool_size = src.pool_size;
	index_type = src.index_type;
	lazy_initialization = src.lazy_initialization;

	// Import pool resource template settings.
	if (resource_template && src.resource_template)
		resource_template->CopyMetadataFrom(*src.resource_template);

	// Copy variable template.
	if (variable_template && src.variable_template)
		variable_template->CopyStateFrom(*src.variable_template);

	spatial_radius = src.spatial_radius;

	expiration_timeout_frames = src.expiration_timeout_frames;
	reset_expired_elements = src.reset_expired_elements;

	// Initialize index state and resize resources vector.
	Initialize(src.pool_size);
}

void CustomResourcePool::ResetElements(PoolElement::ResetType reset_type)
{
	if (source_pool)
		return source_pool->ResetElements(reset_type);

	for (size_t i = 0; i < pool_size; ++i)
		ResetElement(i, reset_type);
}

void CustomResourcePool::ResetPool(bool reset_elements)
{
	// Disable pool proxy mode.
	if (source_pool) {
		source_pool = nullptr;
		return;
	}

	index.ResetSlotMetadata();

	// Reset elements to default state.
	if (reset_elements)
		ResetElements();
}

CustomResourcePool* FindCustomResourcePool(const wstring& name, const wstring* ini_namespace)
{
	wstring namespaced_section;
	if (get_namespaced_section_name_lower(&name, ini_namespace, &namespaced_section)) {
		auto pool = customResourcePools.find(namespaced_section);
		if (pool != customResourcePools.end())
			return &pool->second;
	}

	auto pool = customResourcePools.find(name);
	return pool != customResourcePools.end() ? &pool->second : nullptr;
}

#pragma endregion CustomResourcePoolAPI

#pragma region CustomResourcePoolImpl

void CustomResourcePool::InitializeResource(size_t pool_index)
{
	PoolElement& element = elements[pool_index];

	if (!element.resource) {
		wstring resource_id = wstring(name) + L"_" + std::to_wstring(pool_index);

		element.resource = &customResources[resource_id];

		element.resource->name = resource_id;
		element.resource->pool = this;
		element.resource->pool_index = (int)pool_index;
	}

	element.resource->CopyMetadataFrom(*resource_template);
}

void CustomResourcePool::InitializeVariable(size_t pool_index)
{
	PoolElement& element = elements[pool_index];

	if (!element.variable) {
		wstring variable_id = L"$" + name + L"[" + std::to_wstring(pool_index) + L"]";
		element.variable = RegisterGlobalVariable(variable_id, &variable_template->fval, variable_template->flags);
	}
	else {
		element.variable->fval = variable_template->fval;
		element.variable->flags = variable_template->flags;
	}
}

void CustomResourcePool::SwitchElementType(PoolElement& element, PoolElement::Type new_type)
{
	if (element.type == new_type)
		return;

	switch (element.type)
	{
	case PoolElement::Type::Resource:
		ResetResource(element.resource);
		break;

	case PoolElement::Type::Variable:
		ResetVariable(element.variable);
		break;
	}

	element.type = new_type;
}

void CustomResourcePool::ResetResource(CustomResource* custom_resource)
{
	if (!custom_resource)
		return;

	custom_resource->stride = 0;
	custom_resource->offset = 0;
	custom_resource->format = DXGI_FORMAT_UNKNOWN;
	custom_resource->buf_size = 0;
	custom_resource->is_null = true;
}

void CustomResourcePool::ResetVariable(CommandListVariable* variable)
{
	if (!variable)
		return;

	variable->fval = variable_template->fval;
}

void CustomResourcePool::ResetElement(size_t pool_index, PoolElement::ResetType reset_type)
{
	PoolElement& element = elements[pool_index];
	switch (element.type)
	{
	case PoolElement::Type::Resource:
		if (reset_type == PoolElement::ResetType::All || reset_type == PoolElement::ResetType::Resource)
		{
			ResetResource(element.resource);
			element.type = PoolElement::Type::None;
		}
		return;

	case PoolElement::Type::Variable:
		if (reset_type == PoolElement::ResetType::All || reset_type == PoolElement::ResetType::Variable)
		{
			ResetVariable(element.variable);
			element.type = PoolElement::Type::None;
		}
		return;

	case PoolElement::Type::Mixed:
		// For Mixed type we do not reset element type.
		// As of now, it's only used for SwitchElementType, which is effectively disabled for Mixed type pools.
		switch (reset_type) {
		case PoolElement::ResetType::All:
			ResetResource(element.resource);
			ResetVariable(element.variable);
			return;

		case PoolElement::ResetType::Resource:
			ResetResource(element.resource);
			return;

		case PoolElement::ResetType::Variable:
			ResetVariable(element.variable);
			return;
		}
		return;

	case PoolElement::Type::None:
		return;
	}
}

#pragma endregion CustomResourcePoolImpl
