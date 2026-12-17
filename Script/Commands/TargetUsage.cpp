#include "TargetUsage.h"

namespace xxmi {

namespace {

CustomResourceBindFlags BindFlagsOfSlot(ResourceCopyTargetType type)
{
	switch (type) {
		case ResourceCopyTargetType::CONSTANT_BUFFER:
			return CustomResourceBindFlags::CONSTANT_BUFFER;
		case ResourceCopyTargetType::SHADER_RESOURCE:
			return CustomResourceBindFlags::SHADER_RESOURCE;
		case ResourceCopyTargetType::VERTEX_BUFFER:
			return CustomResourceBindFlags::VERTEX_BUFFER;
		case ResourceCopyTargetType::INDEX_BUFFER:
			return CustomResourceBindFlags::INDEX_BUFFER;
		case ResourceCopyTargetType::STREAM_OUTPUT:
			return CustomResourceBindFlags::STREAM_OUTPUT;
		case ResourceCopyTargetType::RENDER_TARGET:
			return CustomResourceBindFlags::RENDER_TARGET;
		case ResourceCopyTargetType::DEPTH_STENCIL_TARGET:
			return CustomResourceBindFlags::DEPTH_STENCIL;
		case ResourceCopyTargetType::UNORDERED_ACCESS_VIEW:
			return CustomResourceBindFlags::UNORDERED_ACCESS;
		default:
			return CustomResourceBindFlags::INVALID;
	}
}

}

BackendResource *CustomResourceOf(const ParsedResourceTarget &target, ParseEnvironment &environment)
{
	if (target.custom_resource)
		return target.custom_resource;

	if (!target.pool_dynamic_index && target.spec.type != ResourceCopyTargetType::POOL)
		return nullptr;

	if (!target.pool)
		return nullptr;

	return environment.PoolTemplateResource(*target.pool);
}

bool UsageNeededBy(const ParsedResourceTarget &dst, ParseEnvironment &environment, ResourceUsageFlags *out)
{
	switch (dst.spec.type) {
		case ResourceCopyTargetType::CUSTOM_RESOURCE:
		case ResourceCopyTargetType::POOL: {
			// Only the template is consulted: resolving an element would postpone its expiration and could create it.
			BackendResource *resource = CustomResourceOf(dst, environment);
			if (!resource)
				return false;

			*out = resource->UsageFlags();
			return true;
		}

		// Not known until run time, or nothing to support:
		case ResourceCopyTargetType::THIS_RESOURCE:
		case ResourceCopyTargetType::INI_PARAMS:
		case ResourceCopyTargetType::SWAP_CHAIN:
		case ResourceCopyTargetType::CPU:
			*out = ResourceUsageFlags();
			return true;

		case ResourceCopyTargetType::CONSTANT_BUFFER:
		case ResourceCopyTargetType::SHADER_RESOURCE:
		case ResourceCopyTargetType::VERTEX_BUFFER:
		case ResourceCopyTargetType::INDEX_BUFFER:
		case ResourceCopyTargetType::STREAM_OUTPUT:
		case ResourceCopyTargetType::RENDER_TARGET:
		case ResourceCopyTargetType::DEPTH_STENCIL_TARGET:
		case ResourceCopyTargetType::UNORDERED_ACCESS_VIEW:
			*out = ResourceUsageFlags();
			out->bind = BindFlagsOfSlot(dst.spec.type);
			return true;

		default:
			return false;
	}
}

}
