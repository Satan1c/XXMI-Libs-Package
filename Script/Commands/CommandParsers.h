#pragma once

#include <memory>
#include <string>
#include "Core/Expressions/Expressions.h"
#include "Script/Expressions/ExpressionLexer.h"
#include "Script/Commands/ParseEnvironment.h"
#include "Core/Runtime/ScriptRuntime.h"
#include "Script/Commands/CommandSpecs.h"
#include "Core/Commands/ScriptCommand.h"
#include "Script/Commands/TargetSpecs.h"
#include "Script/Commands/TargetParse.h"

namespace xxmi {

// Both return null when the text does not parse, after warning with the syntax error.
std::unique_ptr<CommandListExpression> ParseCommandExpression(ParseEnvironment &environment, const std::wstring &text,
		const std::wstring *ini_namespace, VariableScope *scope);

// The condition of an override keeps the expression tree only;
// the previous one is left alone when the text does not parse.
bool ParseOverrideCondition(ParseEnvironment &environment, const std::wstring &text, const std::wstring *ini_namespace,
		ExpressionNodePtr *condition);

// Parses the expression "target op (rhs)" of a compound assignment.
std::unique_ptr<CommandListExpression> ParseCompoundCommandExpression(ParseEnvironment &environment,
		const CompoundAssignment &compound, const std::wstring &rhs, const std::wstring *ini_namespace,
		VariableScope *scope);

// Parses only the right hand side of a compound assignment and sets `compound_operator`,
// so that a command evaluates the index of its target once and applies the operator to what it reads there.
std::unique_ptr<CommandListExpression> ParseCompoundRightHandSide(ParseEnvironment &environment,
		const CompoundAssignment &compound, const std::wstring &rhs, const std::wstring *ini_namespace,
		VariableScope *scope, std::shared_ptr<OperatorNode> &compound_operator);

}

namespace xxmi {

// INVALID lines are already reported and must not reach the plain parsers.
enum class CompoundAssignmentResult { NOT_COMPOUND, PARSED, INVALID };

// The value as the analyse_frame log prints it.
std::wstring FormatLogFloat(float value);

// Parse IniParams overrides, in forms such as
//
// x = 0.3 (set parameter to specific value, e.g. for shader partner filtering)
// y2 = ps-t0 (use parameter for texture filtering based on texture slot of shader type)
// z3 = rt_width / rt_height (set parameter to render target width/height)
// w4 = res_width / res_height (set parameter to resolution width/height)
// param[0:3] = $PoolFoo[4:7] (set each parameter to the pool variable at the same position in its range)
bool ParseIniParamOverride(const wchar_t *section, const wchar_t *key, const std::wstring *val, ScriptProgram *command_list,
		const std::wstring *ini_namespace, ParseEnvironment &environment, CommandFactory &factory,
		const CompoundAssignment *compound = nullptr);

// "$x = ..." and "local $x = ...", or a bare "local $x" declaration when raw_line holds it.
bool ParseVariableAssignment(const wchar_t *section, const wchar_t *key, const std::wstring *val, const std::wstring *raw_line,
		ScriptProgram *command_list, ScriptProgram *pre_command_list, const std::wstring *ini_namespace,
		ParseEnvironment &environment, const CompoundAssignment *compound = nullptr);

// SoundFoo->volume = <expression>, with the names an expression reads the properties by.
// Also PoolFoo[$i]->volume, and PoolFoo[$a:$b]->volume or PoolFoo[*]->volume for every sound in the range.
// A property that can only be read gets a warning and adds nothing, and the line still counts as parsed.
bool ParseSoundPropertyAssignment(const wchar_t *section, const wchar_t *key, const std::wstring *val, ScriptProgram *command_list,
		const std::wstring *ini_namespace, ParseEnvironment &environment, CommandFactory &factory,
		const CompoundAssignment *compound = nullptr);

// $x += 1, x0 *= 2, $PoolFoo[$i] |= 4 and every other binary operator.
CompoundAssignmentResult ParseCompoundAssignment(const wchar_t *section, const wchar_t *key, const std::wstring *val,
		const std::wstring *raw_line, ScriptProgram *command_list, ScriptProgram *pre_command_list,
		const std::wstring *ini_namespace, ParseEnvironment &environment, CommandFactory &factory);

}

namespace xxmi {

// "checktextureoverride = target"; false when the target does not parse or names a whole pool.
bool ParseCheckTextureOverrideCommand(const wchar_t *section, const wchar_t *key, const std::wstring &value,
		const std::wstring *ini_namespace, const CommandListTargets &lists, ParseEnvironment &environment,
		CommandFactory &factory);

}

namespace xxmi {

// "clear = target [values] [int] [depth] [stencil]";
// false when a word is neither the target nor a value or option,
// or when no target is named.
bool ParseClearViewCommand(const wchar_t *section, const wchar_t *key, const std::wstring &value, const std::wstring *ini_namespace,
		const CommandListTargets &lists, ParseEnvironment &environment, CommandFactory &factory);

}

namespace xxmi {

// The draw and dispatch keys ("draw", "drawindexed", "dispatchindirect", ...);
// false when the key is none of them or the arguments do not parse,
// which is the last thing the general command parser tries.
bool ParseDrawCommand(const wchar_t *section, const wchar_t *key, const std::wstring &value, const std::wstring *ini_namespace,
		const CommandListTargets &lists, ParseEnvironment &environment, CommandFactory &factory);

}

namespace xxmi {

// Reads the right-hand side of a filter copy: the source filter and the options around it.
// Unknown options are warned about; false when there is no source or the text is malformed.
bool ParseFilterCopySource(const wchar_t *section, const wchar_t *key, const std::wstring &value,
		const std::wstring *ini_namespace, VariableScope *scope, ParseEnvironment &environment,
		ParsedFilterTarget *src, ResourceCopyOptions *options);

// Null when the destination is not a plain filter, the source is not a plain filter or null,
// or a deep copy is asked for, which filters do not support.
std::unique_ptr<ScriptCommand> ParseFilterCopyOperation(const wchar_t *section, const std::wstring *ini_namespace,
		const ParsedFilterTarget &dst, const ParsedFilterTarget &src, ResourceCopyOptions options,
		ParseEnvironment &environment, CommandFactory &factory);

// "FilterFoo = ref FilterBar": null when the line is not a filter assignment or is rejected.
std::unique_ptr<ScriptCommand> ParseFilterTargetDirective(const wchar_t *section, const wchar_t *key,
		const std::wstring &value, const std::wstring *ini_namespace, VariableScope *scope,
		ParseEnvironment &environment, CommandFactory &factory);

}

namespace xxmi {

// Pool[Filter.Name] = ref Resource.Name, or null to remove the entry.
// Null when the source is anything else, or has a copy option: the pool keeps a link, never a copy.
std::unique_ptr<ScriptCommand> ParseFilterPoolStore(const wchar_t *section, const std::wstring *ini_namespace,
		ParsedResourceTarget &&dst, ParsedResourceTarget &&src, ResourceCopyOptions options,
		ParseEnvironment &environment, CommandFactory &factory);

}

namespace xxmi {

// The lines whose whole meaning is a fixed word:
// "handling = skip" or "= abort", "special = draw_3dmigoto_overlay",
// and "<any key> = snapshotinitialtextures" or "= restoreinitialtextures".
// False when the line is none of them, so the other parsers can have it.
bool ParseFixedKeywordCommand(const wchar_t *section, const wchar_t *key, const std::wstring &value,
		const CommandListTargets &lists, ParseEnvironment &environment, CommandFactory &factory);

}

namespace xxmi {

// "if <expr>", "elif <expr>", "else if <expr>", "else" and "endif", the line as written;
// false when the line is none of them or does not parse.
bool ParseFlowControlCommand(const wchar_t *section, const std::wstring &line, const std::wstring *ini_namespace,
		const CommandListTargets &lists, ParseEnvironment &environment, CommandFactory &factory);

}

namespace xxmi {

// "analyse_options = dump_rt jps": every unknown word is warned about, and the command is still accepted.
bool ParseFrameAnalysisOptionsCommand(const wchar_t *section, const wchar_t *key, const std::wstring &value,
		const CommandListTargets &lists, ParseEnvironment &environment, CommandFactory &factory);

// "dump = [options] target";
// false when no word is left for the target, or it does not parse or names a whole pool.
bool ParseFrameAnalysisDumpCommand(const wchar_t *section, const wchar_t *key, const std::wstring &value,
		const std::wstring *ini_namespace, const CommandListTargets &lists, ParseEnvironment &environment,
		CommandFactory &factory);

}

namespace xxmi {

// "vb0->ElementFormat(SEMANTIC, 0) = FORMAT" or "vb0->ElementOffset(SEMANTIC, 0) = 8":
// null when the target is not a plain vertex buffer member,
// or the format, the offset or the semantic name is not valid.
std::unique_ptr<ScriptCommand> ParseLayoutElementOperation(const wchar_t *section, const std::wstring *ini_namespace,
		ParsedResourceTarget &&dst, const std::wstring &value, ParseEnvironment &environment, CommandFactory &factory);

}

namespace xxmi {

// Null when the source is neither a pool nor null, a pool cannot be deep copied, or a target names no pool.
std::unique_ptr<ScriptCommand> ParsePoolCopyOperation(const wchar_t *section, const std::wstring *ini_namespace,
		ParsedResourceTarget &&dst, ParsedResourceTarget &&src, ResourceCopyOptions options,
		ParseEnvironment &environment, CommandFactory &factory);

// Null when the pool is unknown (or lost its persistence while loading the user config) or the expression is bad.
// compound is the "$Pool[0] += 1" the value belongs to, if any.
std::unique_ptr<ScriptCommand> ParsePoolVariableOperation(const wchar_t *section, const wchar_t *key,
		const std::wstring &value, const std::wstring *ini_namespace, VariableScope *scope,
		const CompoundAssignment *compound, ParsedResourceTarget &&dst, ParseEnvironment &environment,
		CommandFactory &factory);

// The `$PoolFoo[$c:$d]` a range is copied from. False, after a warning, when value is not a pool variable range.
bool ParseRangeCopySource(const wchar_t *section, const wchar_t *key, const std::wstring &value,
		const std::wstring *ini_namespace, VariableScope *scope, ParseEnvironment &environment, ParsedResourceTarget *src);

// "$Pool[0] += 1": parses the target the compound names, which must be a single pool variable.
std::unique_ptr<ScriptCommand> ParseCompoundPoolVariable(const wchar_t *section, const CompoundAssignment &compound,
		const std::wstring &rhs, const std::wstring *ini_namespace, VariableScope *scope,
		ParseEnvironment &environment, CommandFactory &factory);

// Null, with dst untouched, when the line is not a pool binding, so the generic copy parser can have it.
std::unique_ptr<ScriptCommand> ParsePoolVariableBinding(ParsedResourceTarget &dst, const std::wstring &value,
		const std::wstring *ini_namespace, ParseEnvironment &environment, CommandFactory &factory);

}

namespace xxmi {

// "preset = PresetFoo" or "exclude_preset = PresetFoo", with or without the "preset" prefix on the name;
// false when no such preset exists.
bool ParsePresetCommand(const wchar_t *section, const wchar_t *key, const std::wstring &value, const std::wstring *ini_namespace,
		const CommandListTargets &lists, bool exclude, ParseEnvironment &environment, CommandFactory &factory);

}

namespace xxmi {

// "reset_per_frame_limits = ResourceFoo" or "= CustomShaderFoo";
// any other value resets nothing but is still accepted.
// False when the named resource or shader does not exist.
bool ParseResetPerFrameLimitsCommand(const wchar_t *section, const wchar_t *key, const std::wstring &value,
		const std::wstring *ini_namespace, const CommandListTargets &lists, ParseEnvironment &environment);

}

namespace xxmi {

// Reads the right-hand side of a resource copy: the source target and the options around it.
// Unknown options are warned about; false when there is no source or the text is malformed.
bool ParseResourceCopySource(const wchar_t *section, const wchar_t *key, const std::wstring &value,
		const std::wstring *ini_namespace, VariableScope *scope, ParseEnvironment &environment,
		ParsedResourceTarget *src, ResourceCopyOptions *options);

// Makes the custom resource the source stands for carry the flags the destination needs.
// False, with a warning, when the flags are incompatible.
bool LinkReferenceFlags(const wchar_t *section, const std::wstring *ini_namespace, const ParsedResourceTarget &src,
		const ParsedResourceTarget &dst, ParseEnvironment &environment);

// Settles the options the ini left out and makes a referenced source carry the flags its destination needs;
// null when the flags are incompatible or a target names no resource.
std::unique_ptr<ScriptCommand> ParseResourceCopyOperation(const wchar_t *section, const std::wstring *ini_namespace,
		ParsedResourceTarget &&dst, ParsedResourceTarget &&src, ResourceCopyOptions options,
		ParseEnvironment &environment, CommandFactory &factory);

}

namespace xxmi {

// A line whose key is a resource target:
// "vb0->ElementFormat(...) = ...", "$PoolFoo[0] = ...", "ps-t0 = ref ResourceFoo".
// The key decides which parser builds the command;
// false when the key is not a target or that parser rejects the line.
bool ParseResourceCopyTargetDirective(const wchar_t *section, const wchar_t *key, const std::wstring &value,
		const std::wstring *ini_namespace, ScriptProgram &list, ParseEnvironment &environment, CommandFactory &factory);

// "FilterFoo = ref FilterBar"; false when the key is not a filter or the line is rejected.
bool ParseResourceFilterTargetDirective(const wchar_t *section, const wchar_t *key, const std::wstring &value,
		const std::wstring *ini_namespace, ScriptProgram &list, ParseEnvironment &environment, CommandFactory &factory);

}

namespace xxmi {

struct ExplicitCommandListSection;

// The explicit command list a name refers to, spelled in the ini namespace or outside it;
// null when there is none; matched_key, when given, receives the section name that found it.
// The name is lowered here because key and preset lines reach the parser as written.
ExplicitCommandListSection *FindExplicitCommandList(ParseEnvironment &environment, const std::wstring &name,
		const std::wstring *ini_namespace, std::wstring *matched_key = nullptr);

// "run = CommandListFoo" or "run = BuiltInCommandListFoo"; false when no such command list exists.
bool ParseRunCommandListCommand(const wchar_t *section, const wchar_t *key, const std::wstring &value,
		const std::wstring *ini_namespace, const CommandListTargets &lists, ParseEnvironment &environment);

// "CommandListFoo = [options] CommandListBar" or "= null";
// false when a list is unknown or the destination holds commands of another namespace.
bool ParseCopyCommandListCommand(const wchar_t *section, const wchar_t *key, const std::wstring &value,
		const std::wstring *ini_namespace, const CommandListTargets &lists, ParseEnvironment &environment,
		CommandFactory &factory);

}

namespace xxmi {

// "run = CustomShaderFoo" or "run = BuiltInCustomShaderFoo", the value in lower case;
// false when no such shader exists.
bool ParseRunShaderCommand(const wchar_t *section, const wchar_t *key, const std::wstring &value, const std::wstring *ini_namespace,
		const CommandListTargets &lists, ParseEnvironment &environment, CommandFactory &factory);

}

namespace xxmi {

// "ps-t[FilterFoo] = ref ResourceBar":
// null when the slot is not a ps-t one or a referenced resource cannot be bound there.
std::unique_ptr<ScriptCommand> ParseSlotFilterOperation(const wchar_t *section, const std::wstring *ini_namespace,
		ParsedResourceTarget &&dst, ParsedResourceTarget &&src, ResourceCopyOptions options,
		ParseEnvironment &environment, CommandFactory &factory);

// Binding "ps-t[$a:$b] = ref PoolFoo[$c:$d]" or fetching "PoolFoo[$c:$d] = ref ps-t[$a:$b]";
// null, with a warning, when the other side does not fit or the flags are incompatible.
std::unique_ptr<ScriptCommand> ParseSlotRangeOperation(const wchar_t *section, const std::wstring *ini_namespace,
		ParsedResourceTarget &&dst, ParsedResourceTarget &&src, ResourceCopyOptions options,
		ParseEnvironment &environment, CommandFactory &factory);

// "PoolFoo[$a:$b] = ref PoolBar[$c:$d]":
// null, with a warning, when only one side is a pool range or the flags are incompatible.
std::unique_ptr<ScriptCommand> ParsePoolRangeOperation(const wchar_t *section, const std::wstring *ini_namespace,
		ParsedResourceTarget &&dst, ParsedResourceTarget &&src, ResourceCopyOptions options,
		ParseEnvironment &environment, CommandFactory &factory);

}

namespace xxmi {

// "play = SoundFoo[, <start ms>]"; false when the sound is unknown or the line does not parse.
bool ParsePlaySoundCommand(const wchar_t *section, const wchar_t *key, const std::wstring &value,
		const std::wstring *ini_namespace, const CommandListTargets &lists, ParseEnvironment &environment,
		CommandFactory &factory);

// "stop = SoundFoo"; false when the sound is unknown.
bool ParseStopSoundCommand(const wchar_t *section, const wchar_t *key, const std::wstring &value,
		const std::wstring *ini_namespace, const CommandListTargets &lists, ParseEnvironment &environment,
		CommandFactory &factory);

}

namespace xxmi {

// "store = $var, source, offset";
// false when the arguments do not parse, with the syntax error already reported.
bool ParseStoreCommand(const wchar_t *section, const wchar_t *key, const std::wstring &value, const std::wstring *ini_namespace,
		const CommandListTargets &lists, ParseEnvironment &environment, CommandFactory &factory);

// "store_async = $var, source, offset", or "store_async = $PoolFoo[$a:$b], source, offset" for consecutive values;
// false when the arguments do not parse or name a whole pool, with the error already reported.
bool ParseStoreAsyncCommand(const wchar_t *section, const wchar_t *key, const std::wstring &value, const std::wstring *ini_namespace,
		const CommandListTargets &lists, ParseEnvironment &environment, CommandFactory &factory);

}
