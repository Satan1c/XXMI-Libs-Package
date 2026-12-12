#pragma once

#include "../D3D11Objects.h"

#include <d3d11_1.h>
#include <stdint.h>
#include <tuple>
#include <map>
#include <set>
#include <vector>
#include <memory>
#include <atomic>

#include "../../../Core/DrawRegionMath.h"
#include "../../../Core/FilterIndexLookup.h"
#include "../../../Core/FlatHashMap.h"
#include "../../../Core/FuzzyMatch.h"
#include "../../../Core/Hash.h"
#include "../../../Core/PageVersionedCache.h"
#include "../../../Core/ResourceRegionCache.h"
#include "../../../Core/SpareBuffer.h"
#include "../../../Core/SubresourceTracking.h"
#include "../util.h"
#include "../DrawCallInfo.h"

// The cache-friendly hash table moved verbatim to Core/FlatHashMap.h; this
// alias keeps every call site unchanged:
template<typename K, typename V, typename Hasher = std::hash<K>>
using FlatHashMap = xxmi::core::FlatHashMap<K, V, Hasher>;

struct RegionHashKeyL2
{
	uint32_t offset;
	uint32_t size;

	bool operator==(const RegionHashKeyL2& other) const
	{
		return offset == other.offset && size == other.size;
	}
};

struct RegionHashKeyHasherL2
{
	size_t operator()(const RegionHashKeyL2& k) const
	{
		// FlatHashMap probes with the low bits of the hash, so the entropy
		// must land there: mixing both fields through a 64-bit multiply-high
		// spreads same-offset/same-size-range keys across buckets instead of
		// clustering them (a plain shift-or leaves the offset in the upper
		// half and gives every key with equal size the same probe start).
		const uint64_t v = (static_cast<uint64_t>(k.offset) << 32) | k.size;
		return static_cast<size_t>((v * 0x9E3779B97F4A7C15ull) >> 32);
	}
};

struct RegionHashKeyL3
{
	uint64_t ptr;
	uint32_t offset;
	uint32_t size;

	bool operator==(const RegionHashKeyL3& other) const
	{
		return ptr == other.ptr && offset == other.offset && size == other.size;
	}
};

struct RegionHashKeyHasherL3
{
	size_t operator()(const RegionHashKeyL3& k) const
	{
		uint64_t h = k.ptr;            // Use 64-bit pointer as base
		h ^= (uint64_t)k.offset << 32; // XOR offset with upper bits
		h ^= (uint64_t)k.size;         // XOR size with lower bits
		h ^= h >> 32;                  // XOR ptr+size entropy with lower bits
		return h;
	}
};

// Page-versioned region cache moved verbatim to Core/PageVersionedCache.h;
// this alias keeps every call site (Initialize/Add/Get/GetSize/Invalidate/Clear)
// unchanged. Key and hasher stay on the backend side.
using RegionHashesCache = xxmi::PageVersionedCache<RegionHashKeyL2, RegionHashKeyHasherL2>;

struct TextureOverride;

// TextureOverride lookup memoised per resource. The resource description
// never changes, so only the per-draw context filter such as
// match_index_count still runs on each lookup. Lists keep the order of the
// uncached lookup: hash_matches points into G->shaders_d3d11.mTextureOverrideMap;
// fuzzy_matches is the matching subset of G->shaders_d3d11.mFuzzyTextureOverrides.
struct TextureOverrideCandidates
{
	std::vector<TextureOverride>* hash_matches = nullptr;
	std::vector<TextureOverride*> fuzzy_matches;
};

// Tracks info about specific resource instances:
struct ResourceHandleInfo
{
	D3D11_RESOURCE_DIMENSION type = D3D11_RESOURCE_DIMENSION_UNKNOWN;
	uint32_t hash = 0;
	uint32_t orig_hash = 0;	// Original hash at the time of creation
	uint32_t data_hash = 0;	// Just the data hash for track_texture_updates
	uint64_t dhash = 0;
	uint64_t dhash_generation = 0;
	uint64_t dhash_mip_level = (uint64_t)-1;

	// Cleared on config reload, rebuilt on next lookup. The hash list is
	// also rebuilt when track_texture_updates changes the hash:
	bool texture_override_candidates_valid = false;
	uint32_t texture_override_hash = 0;
	TextureOverrideCandidates texture_override_candidates;

	// CPU-side copy of the resource data captured via hooks or staging buffer.
	// Used to compute hashes for arbitrary regions without re-mapping
	// the GPU resource multiple times.
	std::shared_ptr<uint8_t[]> cached_data;
	size_t cached_data_offset = 0;
	size_t cached_data_size = 0;
	//uint32_t cached_data_hash = 0;

	// Spare buffer reused as the shadow of the next diverted Map.
	// Never visible to snapshot readers; guarded like cached_data.
	xxmi::SpareBuffer spare_map_shadow;

	std::unique_ptr<RegionHashesCache> region_hashes_cache;

	// TODO: If we are sure we understand all possible differences between
	// the original desc and that obtained by querying the resource we
	// probably don't need to store these. One possible difference is the
	// MipMaps field, which can be set to 0 at creation time to tell DX to
	// create the mip-maps, and I presume it will be filled in by the time
	// we query the desc. Most of the other fields shouldn't change, but
	// I'm not positive about all the misc flags. For now, storing this
	// copy is safer but wasteful.
	union {
		D3D11_TEXTURE2D_DESC desc2D;
		D3D11_TEXTURE3D_DESC desc3D;
	};

	// Texture subresource tracking. Moved to Core/SubresourceTracking.h;
	// methods forward to the embedded state. Indexed using
	// D3D11CalcSubresource(mip, arraySlice, mip_levels). The counters are
	// the actual dimensions of the created resource, not necessarily the
	// values from the original creation descriptor.
	xxmi::SubresourceTracking subresource_tracking;

	void InitializeDataCache(size_t size, size_t offset = 0);
	void SetDataCache(void* src, size_t size);
	void SetDataCacheRegion(const void* src, size_t size, UINT offset);
	// Clears cached region hashes and invalidates cached buffer data.
	// Should be called when the underlying resource contents change.
	void ClearDataCache();
	uint8_t* GetCachedData();

	void CacheRegionHash(const RegionHashKeyL2& key, uint32_t hash);
	uint32_t GetCachedRegionHash(const RegionHashKeyL2& key);

	void InitializeSubresourceTracking(UINT mipLevels, UINT arraySize, bool dataUploaded = false)
	{
		subresource_tracking.InitializeSubresourceTracking(mipLevels, arraySize, dataUploaded);
	}

	void ProcessSubresourceUpdate(UINT subresource, bool fullSubresource, bool discard)
	{
		subresource_tracking.ProcessSubresourceUpdate(subresource, fullSubresource, discard);
	}

	void ProcessResourceCopy(const ResourceHandleInfo* srcInfo);

	void ProcessSubresourceCopy(UINT dstSubresource, bool sourceInitialized, bool fullDestinationSubresource, bool discard = false)
	{
		subresource_tracking.ProcessSubresourceCopy(dstSubresource, sourceInitialized, fullDestinationSubresource, discard);
	}

	void ProcessGenerateMips(UINT mostDetailedMip, UINT viewMipLevels, UINT firstArraySlice, UINT viewArraySize)
	{
		subresource_tracking.ProcessGenerateMips(mostDetailedMip, viewMipLevels, firstArraySlice, viewArraySize);
	}

	bool IsSubresourceUploaded(UINT subresource) const
	{
		return subresource_tracking.IsSubresourceUploaded(subresource);
	}

	uint64_t GetSubresourceGeneration(UINT subresource) const
	{
		return subresource_tracking.GetSubresourceGeneration(subresource);
	}

	UINT GetSubresourceIndex(UINT mip, UINT arraySlice = 0) const
	{
		return subresource_tracking.GetSubresourceIndex(mip, arraySlice);
	}

	UINT FindOptimalMip(const D3D11_TEXTURE2D_DESC& desc, UINT min_mip_size, uint64_t min_generation);
};

struct CopySubresourceRegionContamination
{
	bool partial;
	UINT DstX;
	UINT DstY;
	UINT DstZ;
	D3D11_BOX SrcBox;

	CopySubresourceRegionContamination() :
		partial(false),
		DstX(0),
		DstY(0),
		DstZ(0),
		SrcBox({0, 0, 0, UINT_MAX, UINT_MAX, UINT_MAX})
	{}

	void Update(bool partial, UINT DstX, UINT DstY, UINT DstZ, const D3D11_BOX *SrcBox)
	{
		this->partial = this->partial || partial;
		this->DstX = std::max(this->DstX, DstX);
		this->DstY = std::max(this->DstY, DstY);
		this->DstZ = std::max(this->DstZ, DstZ);
		if (SrcBox) {
			this->SrcBox.left = std::max(this->SrcBox.left, SrcBox->left);
			this->SrcBox.top = std::max(this->SrcBox.top, SrcBox->top);
			this->SrcBox.front = std::max(this->SrcBox.front, SrcBox->front);

			this->SrcBox.right = std::min(this->SrcBox.right, SrcBox->right);
			this->SrcBox.bottom = std::min(this->SrcBox.bottom, SrcBox->bottom);
			this->SrcBox.back = std::min(this->SrcBox.back, SrcBox->back);
		}
	}
};

// Create a map that uses a hashable tuple of five integers as they key (Hey C++,
// this is something Python can do with what? ... 0 lines of boilerplate?)
typedef std::tuple<uint32_t, UINT, UINT, UINT, UINT> CopySubresourceRegionContaminationMapKey;
template<> struct std::hash<CopySubresourceRegionContaminationMapKey>
{
	size_t operator()(CopySubresourceRegionContaminationMapKey const &key)
	{
		// http://stackoverflow.com/questions/4948780/magic-number-in-boosthash-combine
		size_t seed = 0;
		seed ^= std::hash<uint32_t>()(std::get<0>(key)) + 0x9e3779b9 + (seed << 6) + (seed >> 2);
		seed ^= std::hash<UINT>()(std::get<1>(key)) + 0x9e3779b9 + (seed << 6) + (seed >> 2);
		seed ^= std::hash<UINT>()(std::get<2>(key)) + 0x9e3779b9 + (seed << 6) + (seed >> 2);
		seed ^= std::hash<UINT>()(std::get<3>(key)) + 0x9e3779b9 + (seed << 6) + (seed >> 2);
		seed ^= std::hash<UINT>()(std::get<4>(key)) + 0x9e3779b9 + (seed << 6) + (seed >> 2);
		return seed;
	}
};
typedef std::map<CopySubresourceRegionContaminationMapKey, CopySubresourceRegionContamination>
	CopySubresourceRegionContaminationMap;

// Tracks info about resources by their *original* hash. Primarily for stat collection:
struct ResourceHashInfo
{
	D3D11_RESOURCE_DIMENSION type;
	union {
		D3D11_BUFFER_DESC buf_desc;
		D3D11_TEXTURE1D_DESC tex1d_desc;
		D3D11_TEXTURE2D_DESC tex2d_desc;
		D3D11_TEXTURE3D_DESC tex3d_desc;
	};

	bool initial_data_used_in_hash;
	bool hash_contaminated;
	std::set<UINT> update_contamination;
	std::set<UINT> map_contamination;
	std::set<uint32_t> copy_contamination;
	CopySubresourceRegionContaminationMap region_contamination;

	ResourceHashInfo() :
		type(D3D11_RESOURCE_DIMENSION_UNKNOWN),
		initial_data_used_in_hash(false),
		hash_contaminated(false)
	{}

	struct ResourceHashInfo & operator= (D3D11_BUFFER_DESC desc)
	{
		type = D3D11_RESOURCE_DIMENSION_BUFFER;
		buf_desc = desc;
		return *this;
	}

	struct ResourceHashInfo & operator= (D3D11_TEXTURE1D_DESC desc)
	{
		type = D3D11_RESOURCE_DIMENSION_TEXTURE1D;
		tex1d_desc = desc;
		return *this;
	}

	struct ResourceHashInfo & operator= (D3D11_TEXTURE2D_DESC desc)
	{
		type = D3D11_RESOURCE_DIMENSION_TEXTURE2D;
		tex2d_desc = desc;
		return *this;
	}

	struct ResourceHashInfo & operator= (D3D11_TEXTURE3D_DESC desc)
	{
		type = D3D11_RESOURCE_DIMENSION_TEXTURE3D;
		tex3d_desc = desc;
		return *this;
	}
};

typedef std::unordered_map<uint32_t, struct ResourceHashInfo> ResourceInfoMap;

class CustomResource;

// This is a COM object that can be attached to a resource via
// ID3D11DeviceChild::SetPrivateDataInterface(), so that when the resource is
// released this class will be as well, giving us a way to reliably know when a
// resource is released and purge it from G->resources_d3d11.mResources,
// to make sure that if the address is later reused we won't use stale data.
//
// This approach is a bit of an experiment - we know the performance of
// Set/GetPrivateData sucks and must be avoided in fast paths, but we never
// look this up so hopefully the overhead will be limited to resource creation
// time where it should be acceptable. An alternative approach would be what we
// do for shaders - purging stale entries after every shader creation anywhere
// in 3DMigoto, but I'm hoping that this will work well enough that we can
// adapt the shaders to use it as well, since the shader approach has a high
// risk of regressions.
//
// Should fix a bug occasionally seen where a custom resource bound to the
// pipeline would act as though it was a game resource when used with
// checktextureoverride, etc.
class ResourceReleaseTracker : public IUnknown
{
	std::atomic_ulong ref;
	ID3D11Resource *resource;

public:
	ResourceReleaseTracker(ID3D11Resource *resource);

	HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, _COM_Outptr_ void **ppvObject);
	ULONG STDMETHODCALLTYPE AddRef(void);
	ULONG STDMETHODCALLTYPE Release(void);
};

uint32_t CalcTexture2DDescHash(uint32_t initial_hash, const D3D11_TEXTURE2D_DESC *const_desc);
uint32_t CalcTexture3DDescHash(uint32_t initial_hash, const D3D11_TEXTURE3D_DESC *const_desc);

uint32_t CalcTexture1DDataHash(const D3D11_TEXTURE1D_DESC *pDesc, const D3D11_SUBRESOURCE_DATA *pInitialData);
uint32_t CalcTexture2DDataHash(const D3D11_TEXTURE2D_DESC *pDesc, const D3D11_SUBRESOURCE_DATA *pInitialData, bool zero_padding = false);
uint32_t CalcTexture2DDataHashAccurate(const D3D11_TEXTURE2D_DESC *pDesc, const D3D11_SUBRESOURCE_DATA *pInitialData);
uint32_t CalcTexture3DDataHash(const D3D11_TEXTURE3D_DESC *pDesc, const D3D11_SUBRESOURCE_DATA *pInitialData);

ResourceHandleInfo* GetResourceHandleInfo(ID3D11Resource *resource);
uint32_t GetOrigResourceHash(ID3D11Resource *resource);
uint32_t GetResourceHash(ID3D11Resource *resource);
static bool CacheBufferData(xxmi::d3d11::D3D11Context* context, ID3D11Buffer* buffer, ResourceHandleInfo* info);
void ClearResourceRegionHashCache(ID3D11Resource* resource);
// The region math moved to Core/DrawRegionMath.h; these thin forwards keep
// the D3D11-facing signatures (DrawCallInfo*, DXGI_FORMAT) at the call sites.
namespace resource_hash_detail {

inline xxmi::DrawRegionInfo ToDrawRegionInfo(const DrawCallInfo* call_info)
{
	xxmi::DrawRegionInfo region;
	region.VertexCount = call_info->VertexCount;
	region.IndexCount = call_info->IndexCount;
	region.FirstVertex = call_info->FirstVertex;
	region.FirstIndex = call_info->FirstIndex;
	return region;
}

inline bool IsR32UintFormat(DXGI_FORMAT format)
{
	return format == DXGI_FORMAT_R32_UINT;
}

}

inline UINT GetVertexBufferRegionOffset(UINT stride, DrawCallInfo* call_info, UINT byte_offset)
{
	return xxmi::GetVertexBufferRegionOffset(stride, resource_hash_detail::ToDrawRegionInfo(call_info), byte_offset);
}

inline UINT GetIndexBufferRegionOffset(DXGI_FORMAT format, DrawCallInfo* call_info, UINT byte_offset)
{
	return xxmi::GetIndexBufferRegionOffset(resource_hash_detail::IsR32UintFormat(format),
		resource_hash_detail::ToDrawRegionInfo(call_info), byte_offset);
}

inline UINT GetVertexBufferRegionSize(UINT stride, DrawCallInfo* call_info)
{
	return xxmi::GetVertexBufferRegionSize(stride, resource_hash_detail::ToDrawRegionInfo(call_info));
}

inline UINT GetIndexBufferRegionSize(DXGI_FORMAT format, DrawCallInfo* call_info)
{
	return xxmi::GetIndexBufferRegionSize(resource_hash_detail::IsR32UintFormat(format),
		resource_hash_detail::ToDrawRegionInfo(call_info));
}

void UpdateTextureSubresourceState(ID3D11Resource* resource, UINT subresource, bool fullSubresource, bool discard);
void UpdateTextureResourceStateFromCopy(ID3D11Resource* dstResource, ID3D11Resource* srcResource);
void UpdateTextureGenerateMipsState(ID3D11ShaderResourceView* pShaderResourceView);
void UpdateTextureSubresourceStateFromResolve(ID3D11Resource* pDstResource, UINT DstSubresource, ID3D11Resource* pSrcResource, UINT SrcSubresource);
void UpdateTextureSubresourceStateFromCopy(
	ID3D11Resource* pDstResource,
	UINT DstSubresource,
	UINT DstX,
	UINT DstY,
	UINT DstZ,
	ID3D11Resource* pSrcResource,
	UINT SrcSubresource,
	const D3D11_BOX* pSrcBox,
	UINT CopyFlags = 0);

// Grid packing and the spatial-distance math moved to Core/Hash.h:
using GridPos = xxmi::core::GridPos;

uint32_t GetRegionHash(xxmi::d3d11::D3D11Context* context, ID3D11Buffer* buffer, UINT offset, UINT size, CustomResource* custom_resource = nullptr);
uint32_t GetSpatialHash(xxmi::d3d11::D3D11Context* context, ID3D11Buffer* buffer, UINT offset_x, UINT offset_y, UINT offset_z, float cell_size = 0.125f, CustomResource* custom_resource = nullptr);
bool GetDhash(xxmi::d3d11::D3D11Context* context, ID3D11Resource* resource, UINT prefer_mip_size, bool rehash_updated_mip, uint64_t& out_hash, ID3D11View* view = nullptr);

void MarkResourceHashContaminated(ID3D11Resource *dest, UINT DstSubresource,
		ID3D11Resource *src, UINT srcSubresource, char type,
		UINT DstX, UINT DstY, UINT DstZ, const D3D11_BOX *SrcBox);

void UpdateResourceHashFromCPU(ID3D11Resource *resource,
	const void *data, UINT rowPitch, UINT depthPitch);

void PropagateResourceHash(ID3D11Resource *dst, ID3D11Resource *src);

bool MapTrackResourceHashUpdate(ID3D11Resource *pResource, UINT Subresource);

int StrResourceDesc(char *buf, size_t size, const D3D11_BUFFER_DESC *desc);
int StrResourceDesc(char *buf, size_t size, const D3D11_TEXTURE1D_DESC *desc);
int StrResourceDesc(char *buf, size_t size, const D3D11_TEXTURE2D_DESC *desc);
int StrResourceDesc(char *buf, size_t size, const D3D11_TEXTURE3D_DESC *desc);
int StrResourceDesc(char *buf, size_t size, struct ResourceHashInfo &info);

void LogResourceDesc(const D3D11_BUFFER_DESC *desc);
void LogResourceDesc(const D3D11_TEXTURE1D_DESC *desc);
void LogResourceDesc(const D3D11_TEXTURE2D_DESC *desc);
void LogResourceDesc(const D3D11_TEXTURE3D_DESC *desc);
void LogResourceDesc(ID3D11Resource *resource);
template <typename DescType>
static void LogDebugResourceDesc(DescType *desc)
{
	if (gLogDebug)
		LogResourceDesc(desc);
}
void LogViewDesc(const D3D11_SHADER_RESOURCE_VIEW_DESC *desc);
void LogViewDesc(const D3D11_RENDER_TARGET_VIEW_DESC *desc);
void LogViewDesc(const D3D11_DEPTH_STENCIL_VIEW_DESC *desc);
void LogViewDesc(const D3D11_UNORDERED_ACCESS_VIEW_DESC *desc);
template <typename DescType>
static void LogDebugViewDesc(DescType *desc)
{
	if (gLogDebug)
		LogViewDesc(desc);
}


// -----------------------------------------------------------------------------------------------
//                       Fuzzy Texture Override Matching Support
// -----------------------------------------------------------------------------------------------

// https://msdn.microsoft.com/en-us/library/windows/desktop/ff476202(v=vs.85).aspx
static const wchar_t *ResourceDimensions[] = {
	L"UNKNOWN",
	L"BUFFER",
	L"TEXTURE1D",
	L"TEXTURE2D",
	L"TEXTURE3D",
};

// https://msdn.microsoft.com/en-us/library/windows/desktop/ff476259(v=vs.85).aspx
static const wchar_t *ResourceUsage[] = {
	L"DEFAULT",
	L"IMMUTABLE",
	L"DYNAMIC",
	L"STAGING"
};
static const wchar_t *TexResourceUsage(UINT usage)
{
	if (usage < sizeof(ResourceUsage) / sizeof(ResourceUsage[0]))
		return ResourceUsage[usage];
	return L"UNKNOWN";
}

// https://msdn.microsoft.com/en-us/library/windows/desktop/ff476106(v=vs.85).aspx
enum class ResourceCPUAccessFlags {
	INVALID = 0,
	WRITE   = 0x00010000,
	READ    = 0x00020000,
};
SENSIBLE_ENUM(ResourceCPUAccessFlags);
static constexpr EnumName_t<const wchar_t *, ResourceCPUAccessFlags> ResourceCPUAccessFlagNames[] = {
	{L"write", ResourceCPUAccessFlags::WRITE},
	{L"read", ResourceCPUAccessFlags::READ},
	{nullptr, ResourceCPUAccessFlags::INVALID} // End of list marker
};

enum class ResourceMiscFlags {
	INVALID                          = 0,
	GENERATE_MIPS                    = 0x00000001,
	SHARED                           = 0x00000002,
	TEXTURECUBE                      = 0x00000004,
	DRAWINDIRECT_ARGS                = 0x00000010,
	BUFFER_ALLOW_RAW_VIEWS           = 0x00000020,
	BUFFER_STRUCTURED                = 0x00000040,
	RESOURCE_CLAMP                   = 0x00000080,
	SHARED_KEYEDMUTEX                = 0x00000100,
	GDI_COMPATIBLE                   = 0x00000200,
	SHARED_NTHANDLE                  = 0x00000800,
	RESTRICTED_CONTENT               = 0x00001000,
	RESTRICT_SHARED_RESOURCE         = 0x00002000,
	RESTRICT_SHARED_RESOURCE_DRIVER  = 0x00004000,
	GUARDED                          = 0x00008000,
	TILE_POOL                        = 0x00020000,
	TILED                            = 0x00040000,
	HW_PROTECTED                     = 0x00080000,
};
SENSIBLE_ENUM(ResourceMiscFlags);
static constexpr EnumName_t<const wchar_t *, ResourceMiscFlags> ResourceMiscFlagNames[] = {
	{L"generate_mips", ResourceMiscFlags::GENERATE_MIPS},
	{L"shared", ResourceMiscFlags::SHARED},
	{L"texturecube", ResourceMiscFlags::TEXTURECUBE},
	{L"drawindirect_args", ResourceMiscFlags::DRAWINDIRECT_ARGS},
	{L"buffer_allow_raw_views", ResourceMiscFlags::BUFFER_ALLOW_RAW_VIEWS},
	{L"buffer_structured", ResourceMiscFlags::BUFFER_STRUCTURED},
	{L"resource_clamp", ResourceMiscFlags::RESOURCE_CLAMP},
	{L"shared_keyedmutex", ResourceMiscFlags::SHARED_KEYEDMUTEX},
	{L"gdi_compatible", ResourceMiscFlags::GDI_COMPATIBLE},
	{L"shared_nthandle", ResourceMiscFlags::SHARED_NTHANDLE},
	{L"restricted_content", ResourceMiscFlags::RESTRICTED_CONTENT},
	{L"restrict_shared_resource", ResourceMiscFlags::RESTRICT_SHARED_RESOURCE},
	{L"restrict_shared_resource_driver", ResourceMiscFlags::RESTRICT_SHARED_RESOURCE_DRIVER},
	{L"guarded", ResourceMiscFlags::GUARDED},
	{L"tile_pool", ResourceMiscFlags::TILE_POOL},
	{L"tiled", ResourceMiscFlags::TILED},
	{L"hw_protected", ResourceMiscFlags::HW_PROTECTED},
	{nullptr, ResourceMiscFlags::INVALID} // End of list marker
};

// The matcher lives in Core/FuzzyMatch.h;
// these using-declarations keep existing includes working:
using xxmi::core::FuzzyMatch;
using xxmi::core::FuzzyMatchOp;
using xxmi::core::FuzzyMatchOperandType;

// Forward declaration to resolve circular dependency. One of these days we
// really need to start splitting everything out of globals and making an
// effort to reduce our cyclic dependencies. Downside of this is it
// necessitates using a pointer for the textureoverride contained in the below
// struct since the definition needs to be known to statically contain one, but
// we'll hold off until post 1.3 since the FrameAnalysisOptions needs to go in
// FrameAnalysis.h to make that work, and that is an area that diverged from 1.2:
struct TextureOverride;

class FuzzyMatchResourceDesc {
private:
	template <typename DescType>
	bool check_common_resource_fields(const DescType *desc) const;
	template <typename DescType>
	bool check_common_texture_fields(const DescType *desc) const;
public:
	struct TextureOverride *texture_override;

	bool matches_buffer;
	bool matches_tex1d;
	bool matches_tex2d;
	bool matches_tex3d;

	// TODO: Consider making this a vector we iterate over so we only
	// process tests specified in this texture override
	FuzzyMatch Usage;               // Common
	FuzzyMatch BindFlags;           // Common
	FuzzyMatch CPUAccessFlags;      // Common
	FuzzyMatch MiscFlags;           // Common
	FuzzyMatch ByteWidth;           // Buffer+StructuredBuffer
	FuzzyMatch StructureByteStride; //        StructuredBuffer open question: I think I may have seen this later set to 0 if it was initially set on a regular buffer?
	FuzzyMatch MipLevels;           // 1D+2D+3D open question: need to check what happens for resources created with mips=0 and mips generated later
	FuzzyMatch Format;              // 1D+2D+3D
	FuzzyMatch Width;               // 1D+2D+3D
	FuzzyMatch Height;              //    2D+3D
	FuzzyMatch Depth;               //       3D
	FuzzyMatch ArraySize;           // 1D+2D
	FuzzyMatch SampleDesc_Count;    //    2D
	FuzzyMatch SampleDesc_Quality;  //    2D    open question: can anything change here if count=1?

	FuzzyMatchResourceDesc(std::wstring section);
	~FuzzyMatchResourceDesc();
	bool matches(const D3D11_BUFFER_DESC *desc) const;
	bool matches(const D3D11_TEXTURE1D_DESC *desc) const;
	bool matches(const D3D11_TEXTURE2D_DESC *desc) const;
	bool matches(const D3D11_TEXTURE3D_DESC *desc) const;

	void set_resource_type(D3D11_RESOURCE_DIMENSION type);
	bool update_types_matched();
};
bool TextureOverrideLess(const struct TextureOverride &lhs, const struct TextureOverride &rhs);
struct FuzzyMatchResourceDescLess {
	bool operator() (const std::shared_ptr<FuzzyMatchResourceDesc> &lhs, const std::shared_ptr<FuzzyMatchResourceDesc> &rhs) const;
};
// This set is sorted because multiple fuzzy texture overrides may match a
// given resource, but we want to make sure we always process them in the same
// order for consistent results.
typedef std::set<std::shared_ptr<FuzzyMatchResourceDesc>, FuzzyMatchResourceDescLess> FuzzyTextureOverrides;

typedef std::vector<TextureOverride*> TextureOverrideMatches;

struct TextureOverrideFuzzyMatch {
	uint32_t hash;
	TextureOverride* texture_override;
};
typedef std::vector<TextureOverrideFuzzyMatch> TextureOverrideFuzzyMatches;

TextureOverrideFuzzyMatches* get_fuzzy_matches_by_draw_info(DrawCallInfo* call_info);

template <typename DescType>
void find_texture_overrides(uint32_t hash, const DescType *desc, TextureOverrideMatches *matches, DrawCallInfo *call_info);
void find_texture_overrides_for_resource(ID3D11Resource *resource, TextureOverrideMatches *matches, DrawCallInfo *call_info);
void find_texture_override_for_hash(uint32_t hash, TextureOverrideMatches* matches, DrawCallInfo* call_info);

void find_texture_overrides_by_hash_from_fuzzy_matches(uint32_t hash, TextureOverrideFuzzyMatches* fuzzy_matches, TextureOverrideMatches* matches, DrawCallInfo* call_info);
void find_texture_overrides_for_resource_by_hash_from_fuzzy_matches(ID3D11Resource* resource, TextureOverrideFuzzyMatches* fuzzy_matches, TextureOverrideMatches* matches, DrawCallInfo* call_info);

// Memoised lookup, see TextureOverrideCandidates. Returns NULL for resources
// without handle info, i.e. created by 3DMigoto or the swap chain, which
// never match a TextureOverride.
TextureOverrideCandidates* get_texture_override_candidates(ID3D11Resource* resource);
void find_fuzzy_texture_overrides_for_resource(ID3D11Resource* resource, TextureOverrideMatches* matches, DrawCallInfo* call_info);
void InvalidateTextureOverrideCandidates();

// The filter_index lookups behind `o0 == 1234`,
// which stop at the winning match instead of building the match list (see Core/FilterIndexLookup.h).
// The whole lookup, for a resource that is not hashed by region:
xxmi::core::FilterIndexLookup find_texture_override_filter_index_for_resource(ID3D11Resource* resource, DrawCallInfo* call_info);
// The two halves of the region hash path,
// so the region hash is only computed when no fuzzy match sets a filter_index.
// Both return true on a hit:
bool find_fuzzy_filter_index_for_resource(ID3D11Resource* resource, DrawCallInfo* call_info, xxmi::core::FilterIndexLookup* lookup);
bool find_filter_index_by_hash_from_fuzzy_matches(ID3D11Resource* resource, uint32_t region_hash, TextureOverrideFuzzyMatches* fuzzy_matches, DrawCallInfo* call_info, xxmi::core::FilterIndexLookup* lookup);

void ClearRegionHashesGlobalCache();
void ClearAllResourceDataCaches();

// Drops L3 region-hash cache entries for `buffer` that overlap
// [offset, offset + region_size); region_size == UINT_MAX drops all of them.
// Must be called with G->locks.mCriticalSection held whenever cached buffer
// contents change.
void InvalidateRegionHashesForDataChange(ID3D11Resource* buffer, UINT offset, UINT region_size);
