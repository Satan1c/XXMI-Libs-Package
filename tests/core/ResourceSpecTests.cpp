#include "../../Script/Commands/ResourceTargetSpec.h"
#include "../../Script/Ini/CustomResourceDesc.h"

#include <cassert>

using namespace xxmi;

int main()
{
	ResourceTargetSpec spec;
	assert(spec.type == ResourceCopyTargetType::INVALID);
	assert(spec.evaluation_mode == ResourceCopyTargetEvaluationMode::RESOURCE);
	assert(spec.custom_resource_name.empty());
	spec.type = ResourceCopyTargetType::CUSTOM_RESOURCE;
	spec.custom_resource_name = L"resourcefoo";
	spec.slot = 3;
	assert(spec.type == ResourceCopyTargetType::CUSTOM_RESOURCE && spec.slot == 3);

	CustomResourceDesc desc;
	assert(desc.override_format == kFormatCodeUnset);
	assert(desc.override_type == CustomResourceType::INVALID);
	assert(desc.override_width == -1 && desc.width_multiply == 1.0f);
	assert(desc.initial_data == nullptr && desc.initial_data_size == 0);
	desc.filename = L"a.dds";
	desc.override_bind_flags = CustomResourceBindFlags::SHADER_RESOURCE;
	assert(desc.override_bind_flags == CustomResourceBindFlags::SHADER_RESOURCE);
	return 0;
}
