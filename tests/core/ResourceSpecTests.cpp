#include "Script/Commands/TargetSpecs.h"
#include "Script/Ini/ResourceDesc.h"

#include <cassert>

using namespace xxmi;

static void TestTypeFlags()
{
	const unsigned raw_views = static_cast<unsigned>(ResourceMiscFlags::BUFFER_ALLOW_RAW_VIEWS);
	const unsigned structured = static_cast<unsigned>(ResourceMiscFlags::BUFFER_STRUCTURED);
	const unsigned indirect = static_cast<unsigned>(ResourceMiscFlags::DRAWINDIRECT_ARGS);
	const unsigned shared = static_cast<unsigned>(ResourceMiscFlags::SHARED);
	const unsigned srv = static_cast<unsigned>(CustomResourceBindFlags::SHADER_RESOURCE);
	const unsigned vertex_buffer = static_cast<unsigned>(CustomResourceBindFlags::VERTEX_BUFFER);

	assert(CanBeStructuredBuffer(shared, srv, 64, 16));
	assert(!CanBeStructuredBuffer(raw_views, srv, 64, 16));
	assert(!CanBeStructuredBuffer(indirect, srv, 64, 16));
	assert(!CanBeStructuredBuffer(shared, srv | vertex_buffer, 64, 16));
	assert(!CanBeStructuredBuffer(shared, srv, 64, 0));
	assert(!CanBeStructuredBuffer(shared, srv, 64, 6));
	assert(!CanBeStructuredBuffer(shared, srv, 72, 16));
	assert(!CanBeStructuredBuffer(shared, srv, 4096, 4096));

	assert(CanAllowRawViews(indirect, srv | vertex_buffer));
	assert(!CanAllowRawViews(structured, srv));
	assert(!CanAllowRawViews(shared, vertex_buffer));

	assert(CanBeCube(256, 256, 6, 1));
	assert(CanBeCube(256, 256, 12, 1));
	assert(!CanBeCube(256, 256, 1, 1));
	assert(!CanBeCube(256, 256, 0, 1));
	assert(!CanBeCube(256, 128, 6, 1));
	assert(!CanBeCube(256, 256, 6, 4));
}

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
	assert(desc.initial_data == nullptr);
	desc.filename = L"a.dds";
	desc.override_bind_flags = CustomResourceBindFlags::SHADER_RESOURCE;
	assert(desc.override_bind_flags == CustomResourceBindFlags::SHADER_RESOURCE);

	TestTypeFlags();
	return 0;
}
