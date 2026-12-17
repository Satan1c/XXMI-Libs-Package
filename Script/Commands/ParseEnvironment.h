#pragma once

#include <memory>
#include <string>

#include "../../Core/Commands/ScriptCommand.h"
#include "../../Core/Expressions/Expression.h"
#include "../../Core/Expressions/OperandRegistry.h"
#include "../../Core/Variables/ScriptVariable.h"
#include "../../Core/Variables/VariableStorage.h"
#include "../Expressions/CompoundAssignment.h"
#include "BackendObject.h"
#include "BackendResource.h"
#include "ResourceTargetSpec.h"

namespace xxmi {

class ConditionalBranches;
class PresetOverride;
struct ExplicitCommandListSection;

// Per-stage slot counts of the graphics backend, which parsers use to range-check slot numbers.
struct BackendLimits {
	unsigned render_targets;
	unsigned vertex_buffers;
	unsigned stream_outputs;
	unsigned shader_resources;
	unsigned unordered_access_views;
	unsigned constant_buffers;
};

// What command parsers need to know about the backend while parsing, so they never name a graphics API.
class ParseEnvironment {
public:
	virtual ~ParseEnvironment() = default;

	virtual const BackendLimits &Limits() const = 0;

	// Reaches the overlay as a warning: monospace keeps the alignment of messages that quote the parsed line.
	virtual void Warn(const std::wstring &message, bool monospace) = 0;

	// Levels the portable parsers need beyond a warning:
	// a notice shows only while hunting, and a bug report asks the user to send the ini.
	virtual void Notice(const std::wstring &message) = 0;
	virtual void Dire(const std::wstring &message) = 0;

	// Parse tracing: the backend decides whether the verbosity setting lets it through.
	virtual void Debug(const std::wstring &message) = 0;

	// The section kind a name starts with ("resource", "shaderoverride", ...), or null when it is none of them.
	virtual const wchar_t *SectionPrefix(const std::wstring &section) const = 0;

	// Lookups by the exact key the section table stores; null for an unknown name.
	virtual BackendResource *FindCustomResource(const std::wstring &key) = 0;
	virtual BackendObject *FindPool(const std::wstring &key) = 0;
	virtual BackendObject *FindFilter(const std::wstring &key) = 0;
	virtual BackendObject *FindCustomShader(const std::wstring &key) = 0;
	virtual const std::wstring &FilterName(const BackendObject &filter) const = 0;
	virtual ExplicitCommandListSection *FindExplicitCommandList(const std::wstring &key) = 0;
	virtual PresetOverride *FindPreset(const std::wstring &key) = 0;
	virtual BackendObject *FindSound(const std::wstring &key) = 0;
	virtual bool SoundOverlaps(const BackendObject &sound) const = 0;

	// The namespace an ini section was declared in; false for an unknown section or one outside any namespace.
	virtual bool SectionNamespace(const wchar_t *section, std::wstring *ini_namespace) const = 0;

	// The counters that "reset_per_frame_limits" clears:
	virtual int *CopiesThisFrame(BackendResource &resource) = 0;
	virtual int *ExecutionsThisFrame(BackendObject &shader) = 0;

	// The branch programs of an if command stay alive and take part in the optimisation pass the backend runs after loading.
	virtual void RegisterConditionalBranches(ConditionalBranches &branches) = 0;

	// A pool of the static index type is indexed with a literal that resolves while parsing.
	virtual bool PoolHasStaticIndex(const BackendObject &pool) const = 0;
	virtual BackendResource *StaticPoolResource(BackendObject &pool, float index, bool is_assignment) = 0;
	// The resource every element of the pool takes its flags from:
	virtual BackendResource *PoolTemplateResource(BackendObject &pool) = 0;
	virtual ScriptVariable *StaticPoolVariable(BackendObject &pool, float index, bool is_assignment) = 0;

	virtual const std::wstring &PoolName(const BackendObject &pool) const = 0;
	virtual bool PoolPersistsVariables(const BackendObject &pool) const = 0;
	// The source pool takes on the flags the template resource of the destination pool has:
	virtual void PropagatePoolFlags(BackendObject &src, BackendObject &dst) = 0;
	// The pool and the resources of its elements take on the flags; false when any of them refuses.
	virtual bool PropagatePoolUsage(BackendObject &pool, const ResourceUsageFlags &needed) = 0;

	// A reference copy makes the source resource carry every flag its destination gains from sections parsed later,
	// which the backend settles once the whole configuration is loaded.
	virtual void DeferBindFlagsPropagation(BackendResource &src, BackendResource &dst) = 0;

	// Lets the backend settle what depends on the parsed fields of a command,
	// such as whether it can leave the pending binds alone, once its ini line is set and before it is added to a list.
	virtual void FinaliseCommand(ScriptCommand &command) = 0;

	// A parsed target that reads buffer contents tells the backend which bind types it must keep a cache of.
	virtual void NoteCacheReadTarget(const ResourceTargetSpec &spec) = 0;

	// The operand names an expression may use, or null when the backend has not registered them yet.
	// The caller names the parse for the backend's diagnostic.
	virtual const OperandRegistry *Operands(const char *caller) = 0;
};

}
