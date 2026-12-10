#include "../../../Platform/Windows/lock.h"

#include "../Commands/CommandList.h"
#include "../IniHandler.h"
#include "../globals.h"

#include <cmath>

#pragma region CustomResourcePoolAPI

void CustomResourcePool::Initialize(size_t pool_size)
{
	if (source_pool)
		return source_pool->Initialize(pool_size);

	this->pool_size = pool_size;

	// Extend elements cache for larger pool size.
	// Never shrink the cache to avoid reallocations at runtime.
	if (elements.size() < pool_size)
		elements.resize(pool_size);

	if (index_type & PoolIndexType::INDEX_TABLE_MASK || expiration_timeout_frames != UINT32_MAX)
		index_table.resize(pool_size);

	if (index_type & PoolIndexType::INDEX_TABLE_MASK)
	{
		if (!index_map)
			index_map = std::make_unique<FlatHashMap<uint32_t, size_t>>(pool_size * 2);
		last_replacement_index = pool_size - 1;
	}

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
	// Signed arithmetic: an unsigned pool_size makes a negative id huge.
	int size = (int)pool_size;

	return (size_t)(((int)id % size + size) % size);
}

size_t CustomResourcePool::GetElementIndex(float id, bool use_ring_index, bool is_assignment)
{
	ExpireElements();

	size_t pool_index;

	// Treat pool index as RING to directly get underlying custom resource.
	PoolIndexType pool_index_type = use_ring_index ? PoolIndexType::RING : index_type;

	switch (pool_index_type) {
	case PoolIndexType::RING:
	case PoolIndexType::STATIC:
	{
		// Allows to continuously loop through a pool
		// For pool [ResourceA, ResourceB, ResourceC]
		//   ResourcePoolFoo[-1] returns ResourceC pool_index (2)
		//   ResourcePoolFoo[3] returns ResourceA pool_index (0)
		pool_index = RingIndex(id);

		if (expiration_timeout_frames != UINT32_MAX)
			PostponeExpiration(index_table[pool_index], is_assignment);

		return pool_index;
	}
	case PoolIndexType::FIFO:
	{
		// UID-based rolling FIFO indexing:
		//
		// - New UIDs are assigned the next pool slot.
		// - Existing UIDs keep their assigned slot.
		// - When the pool is full, the oldest slot assignment is overwritten.
		//
		// For pool_size of 2 [ResourcePoolFoo_0, ResourcePoolFoo_1]:
		//   ResourcePoolFoo[11] -> ResourcePoolFoo_0 (pool_index 0)
		//   ResourcePoolFoo[22] -> ResourcePoolFoo_1 (pool_index 1)
		//	 ResourcePoolFoo[33] -> ResourcePoolFoo_0 (pool_index 0, evicts UID 11)
		//   ResourcePoolFoo[22] -> ResourcePoolFoo_1 (pool_index 1, existing assignment)
		//   ResourcePoolFoo[44] -> ResourcePoolFoo_1 (pool_index 1, evicts UID 22)
		uint32_t key = BitCastToUint(id);

		if (index_map->find(key, pool_index))
		{
			// Return existing UID -> slot mapping

			if (expiration_timeout_frames != UINT32_MAX)
				PostponeExpiration(index_table[pool_index], is_assignment);

			return pool_index;
		}

		// Prevent new slot allocation on read access when `allocate_slot_on_missing` is disabled.
		if (!allocate_slot_on_missing && !is_assignment)
			return SIZE_MAX;

		// Allocate next FIFO slot
		pool_index = (last_replacement_index + 1) % pool_size;
		last_replacement_index = pool_index;

		AssignSlot(pool_index, key, is_assignment);

		return pool_index;
	}
	case PoolIndexType::SPATIAL:
	{
		// Spatial cache indexing:
		//
		// - Exact spatial cell lookup for stable objects.
		// - Nearby-cell reuse for objects that moved within spatial_radius.
		// - FIFO replacement when the cache has no suitable existing slot.
		//
		// The input ID is a spatial hash (uint32_t) bitcast to float.
		// The hash encodes quantized XYZ cell coordinates and preserves spatial locality.
		// Objects mapped to the same spatial cell share the same pool slot.
		uint32_t spatial_hash = BitCastToUint(id);

		if (index_map->find(spatial_hash, pool_index))
		{
			// Fast path: exact spatial cell match.
			// The object remains associated with its existing pool slot.

			if (expiration_timeout_frames != UINT32_MAX)
				PostponeExpiration(index_table[pool_index], is_assignment);

			return pool_index;
		}

		// Slow path: no exact cell match.
		//
		// Search existing slots for the nearest spatial cell within the allowed radius.
		// This preserves resources for objects that moved only slightly between frames.
		//
		// Chebyshev distance is used because spatial cells form a square/cubic grid.
		// It treats all cells inside a radius-N axis-aligned cube as equally close:
		//
		//   distance = max(abs(a.x - b.x), abs(a.y - b.y), ...)
		//
		// Unlike Euclidean distance, diagonal movement does not cost more than
		// axis-aligned movement, which matches grid-cell adjacency.
		uint32_t closest_distance = UINT32_MAX;

		size_t nearest_slot = SIZE_MAX;
		size_t empty_slot = SIZE_MAX;

		GridPos query_cell = UnpackCellCoords(spatial_hash);

		for (size_t i = 0; i < index_table.size(); ++i)
		{
			PoolSlot& pool_slot = index_table[i];

			if (pool_slot.key == UINT32_MAX)
			{
				// UINT32_MAX indicates an unused slot.
				// Remember the first available slot for later use.
				if (empty_slot == SIZE_MAX)
					empty_slot = i;
				continue;
			}

			GridPos slot_cell = UnpackCellCoords(pool_slot.key);

			uint32_t d = SpatialDistanceChebyshev(query_cell, slot_cell);

			if (d < closest_distance)
			{
				closest_distance = d;
				nearest_slot = i;

				// Defensive early-out. Exact matches are normally handled by index_map.
				if (d == 0)
					break;
			}
		}

		// Scale the spatial reuse radius with frame time so the allowed cell
		// displacement remains approximately consistent across different FPS.
		// `spatial_radius` is defined relative to a 120 FPS reference frame.
		// A longer frame therefore permits a proportionally larger cell distance.
		float frame_scale = G->gFrameTime * 120.0f;
		uint32_t effective_radius = static_cast<uint32_t>(std::ceil(spatial_radius * frame_scale));

		// Existing nearby spatial entry is a valid lookup hit.
		if (closest_distance <= effective_radius && nearest_slot != SIZE_MAX)
		{
			// Reuse the slot belonging to the closest nearby spatial cell.
			// This keeps resources stable when objects move within the radius.
			pool_index = nearest_slot;

			AssignSlot(pool_index, spatial_hash, is_assignment);

			return pool_index;
		}

		// No cached resource matches this lookup.
		// Prevent new slot allocation on read access when `allocate_slot_on_missing` is disabled.
		if (!allocate_slot_on_missing && !is_assignment)
			return SIZE_MAX;

		// Normal allocation path.
		if (empty_slot != SIZE_MAX)
		{
			// No nearby match found. Allocate an unused pool slot.
			pool_index = empty_slot;
		}
		else
		{
			// Pool is full and no nearby slot is suitable.
			// Evict the oldest slot using FIFO replacement order.
			pool_index = (last_replacement_index + 1) % pool_size;
			last_replacement_index = pool_index;
		}

		// Associate the selected slot with the new spatial cell.
		AssignSlot(pool_index, spatial_hash, is_assignment);

		return pool_index;
	}

	default:
		assert(false);
		return SIZE_MAX;
	}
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

	size_t pool_index = GetElementIndex(id, use_ring_index, false);

	if (pool_index == SIZE_MAX)
		return 0;

	PoolSlot& slot = index_table[pool_index];

	return slot.last_update_frame;
}

size_t CustomResourcePool::GetPoolSize()
{
	return ResolvePool()->pool_size;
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

	// Clear slot metadata.
	if (index_type != PoolIndexType::RING || expiration_timeout_frames != UINT32_MAX) {
		for (PoolSlot& slot : index_table)
		{
			slot.key = UINT32_MAX;
			slot.last_update_frame = 0;
		}
	}

	// Reset index state.
	if (index_type & PoolIndexType::INDEX_TABLE_MASK) {
		last_replacement_index = elements.empty() ? 0 : pool_size - 1;
		index_map->clear();
	}

	// Reset elements to default state.
	if (reset_elements)
		ResetElements();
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

void CustomResourcePool::AssignSlot(size_t slot, uint32_t key, bool is_assignment)
{
	PoolSlot& pool_slot = index_table[slot];

	if (index_type & PoolIndexType::INDEX_TABLE_MASK)
	{
		// Remove previous mapping if slot occupied
		if (pool_slot.key != UINT32_MAX)
			index_map->erase(pool_slot.key);

		// Update lookup table for keyed indexing modes
		index_map->insert(key, slot);

		// Install new mapping.
		pool_slot.key = key;
	}

	if (expiration_timeout_frames != UINT32_MAX)
		PostponeExpiration(pool_slot, is_assignment);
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

void CustomResourcePool::PostponeExpiration(PoolSlot& pool_slot, bool is_assignment)
{
	if (!is_assignment && !read_refreshes_expiration)
		return;

	pool_slot.last_update_frame = G->frame_no;
}

void CustomResourcePool::ExpireElements()
{
	if (expiration_timeout_frames == UINT32_MAX)
		return;

	if (last_expiration_run == G->frame_no)
		return;

	last_expiration_run = G->frame_no;

	for (size_t i = 0; i < index_table.size(); ++i)
	{
		PoolSlot& pool_slot = index_table[i];

		if (pool_slot.last_update_frame == UINT32_MAX)
			continue;

		if (G->frame_no - pool_slot.last_update_frame > expiration_timeout_frames)
		{
			pool_slot.last_update_frame = UINT32_MAX;

			if (index_type & PoolIndexType::INDEX_TABLE_MASK)
			{
				index_map->erase(pool_slot.key);
				pool_slot.key = UINT32_MAX;
			}

			if (reset_expired_elements)
				ResetElement(i);
		}
	}
}

#pragma endregion CustomResourcePoolImpl
