#include "RegisterTypes.h"

#include <cstring>

namespace {

typedef std::optional<RegisterType> Type;

const int COMPONENTS = 4;
const uint32_t ALL_COMPONENTS = 0xf;

bool IsAtomic(OPCODE_TYPE opcode)
{
	return (opcode >= OPCODE_ATOMIC_AND && opcode <= OPCODE_ATOMIC_UMIN)
		|| (opcode >= OPCODE_IMM_ATOMIC_IADD && opcode <= OPCODE_IMM_ATOMIC_UMIN);
}

bool IsUnsignedAtomic(OPCODE_TYPE opcode)
{
	return opcode == OPCODE_ATOMIC_UMAX || opcode == OPCODE_ATOMIC_UMIN
		|| opcode == OPCODE_IMM_ATOMIC_UMAX || opcode == OPCODE_IMM_ATOMIC_UMIN;
}

int DestinationCount(const Instruction &instr)
{
	switch (instr.eOpcode)
	{
		case OPCODE_IF: case OPCODE_ELSE: case OPCODE_ENDIF:
		case OPCODE_LOOP: case OPCODE_ENDLOOP:
		case OPCODE_SWITCH: case OPCODE_CASE: case OPCODE_DEFAULT: case OPCODE_ENDSWITCH:
		case OPCODE_BREAK: case OPCODE_BREAKC: case OPCODE_CONTINUE: case OPCODE_CONTINUEC:
		case OPCODE_RET: case OPCODE_RETC: case OPCODE_DISCARD:
		case OPCODE_CALL: case OPCODE_CALLC: case OPCODE_LABEL:
		case OPCODE_STORE_RAW: case OPCODE_STORE_STRUCTURED: case OPCODE_STORE_UAV_TYPED:
		case OPCODE_SYNC: case OPCODE_NOP:
			return 0;

		case OPCODE_SINCOS: case OPCODE_UDIV: case OPCODE_IMUL: case OPCODE_UMUL:
		case OPCODE_SWAPC: case OPCODE_UADDC: case OPCODE_USUBB:
			return 2;

		default:
			if (instr.eOpcode >= OPCODE_ATOMIC_AND && instr.eOpcode <= OPCODE_ATOMIC_UMIN)
				return 0;
			return instr.ui32NumOperands ? 1 : 0;
	}
}

bool OpensBlock(OPCODE_TYPE opcode)
{
	return opcode == OPCODE_IF || opcode == OPCODE_LOOP || opcode == OPCODE_SWITCH;
}

bool ClosesBlock(OPCODE_TYPE opcode)
{
	return opcode == OPCODE_ENDIF || opcode == OPCODE_ENDLOOP || opcode == OPCODE_ENDSWITCH;
}

bool StartsOtherBranch(OPCODE_TYPE opcode)
{
	return opcode == OPCODE_ELSE || opcode == OPCODE_CASE || opcode == OPCODE_DEFAULT;
}

bool IsMemory(const Operand &operand)
{
	return operand.eType == OPERAND_TYPE_RESOURCE
		|| operand.eType == OPERAND_TYPE_UNORDERED_ACCESS_VIEW
		|| operand.eType == OPERAND_TYPE_THREAD_GROUP_SHARED_MEMORY;
}

bool IsRegister(const Operand &operand, OPERAND_TYPE type, uint32_t number)
{
	return operand.eType == type && operand.ui32RegisterNumber == number;
}

// The operand that names a resource, a UAV or shared memory, or -1.
int MemoryOperand(const Instruction &instr)
{
	for (int i = 0; i < static_cast<int>(instr.ui32NumOperands); ++i)
		if (IsMemory(instr.asOperands[i]))
			return i;

	return -1;
}

bool IsStructuredAccess(const Instruction &instr)
{
	return instr.eOpcode == OPCODE_LD_STRUCTURED || instr.eOpcode == OPCODE_STORE_STRUCTURED;
}

int SourceComponent(const Operand &operand, int component)
{
	if (operand.iNumComponents == 1)
		return 0;

	switch (operand.eSelMode)
	{
		case OPERAND_4_COMPONENT_SWIZZLE_MODE: return operand.aui32Swizzle[component];
		case OPERAND_4_COMPONENT_SELECT_1_MODE: return operand.aui32Swizzle[0];
		default: return component;
	}
}

// The components an instruction works on. All of them when it does not go component by component.
uint32_t OperationMask(const Instruction &instr)
{
	if (instr.eOpcode == OPCODE_STORE_RAW || instr.eOpcode == OPCODE_STORE_STRUCTURED)
		return instr.asOperands[0].ui32CompMask;

	if (MemoryOperand(instr) >= 0)
		return ALL_COMPONENTS;

	uint32_t mask = 0;
	for (int i = 0; i < DestinationCount(instr); ++i)
		if (instr.asOperands[i].eType != OPERAND_TYPE_NULL)
			mask |= instr.asOperands[i].ui32CompMask;

	return mask ? mask : ALL_COMPONENTS;
}

uint32_t ImmediateBits(const Operand &operand, int component)
{
	uint32_t bits;
	memcpy(&bits, &operand.afImmediates[operand.iNumComponents == 1 ? 0 : component], sizeof(bits));
	return bits;
}

// Small integers look like denormals and negative ones like NaNs, neither of which shaders use as float constants.
Type ImmediateType(uint32_t bits)
{
	const uint32_t FLOAT_EXPONENT = 0x7f800000;
	const uint32_t FLOAT_INFINITY = 0x7f800000;
	const uint32_t magnitude = bits & 0x7fffffff;

	if (!magnitude)
		return bits ? Type(RegisterType::Float) : std::nullopt;

	const uint32_t exponent = magnitude & FLOAT_EXPONENT;
	if (!exponent || (exponent == FLOAT_EXPONENT && magnitude != FLOAT_INFINITY))
		return RegisterType::Int;

	return RegisterType::Float;
}

Type VariableType(SHADER_VARIABLE_TYPE type)
{
	switch (type)
	{
		case SVT_BOOL: case SVT_INT: return RegisterType::Int;
		case SVT_UINT: return RegisterType::Uint;
		default: return RegisterType::Float;
	}
}

RegisterType ReturnType(RESOURCE_RETURN_TYPE type)
{
	switch (type)
	{
		case RETURN_TYPE_SINT: return RegisterType::Int;
		case RETURN_TYPE_UINT: return RegisterType::Uint;
		default: return RegisterType::Float;
	}
}

Type SignatureType(const InOutSignature *signatures, uint32_t count, uint32_t reg, int component)
{
	for (uint32_t i = 0; i < count; ++i)
	{
		const InOutSignature &signature = signatures[i];
		if (signature.ui32Register != reg || !(signature.ui32Mask & (1 << component)))
			continue;

		switch (signature.eComponentType)
		{
			case INOUT_COMPONENT_UINT32: return RegisterType::Uint;
			case INOUT_COMPONENT_SINT32: return RegisterType::Int;
			default: return RegisterType::Float;
		}
	}

	return std::nullopt;
}

// The type the decompiled form of an instruction casts its operands to.
RegisterType ArithmeticOperandType(OPCODE_TYPE opcode)
{
	switch (opcode)
	{
		case OPCODE_IADD: case OPCODE_INEG: case OPCODE_IMUL: case OPCODE_IMAD:
		case OPCODE_IMAX: case OPCODE_IMIN: case OPCODE_IBFE: case OPCODE_ITOF:
		case OPCODE_IEQ: case OPCODE_INE: case OPCODE_ILT: case OPCODE_IGE:
		case OPCODE_AND: case OPCODE_OR: case OPCODE_XOR: case OPCODE_NOT:
		case OPCODE_IF: case OPCODE_BREAKC: case OPCODE_CONTINUEC: case OPCODE_RETC:
		case OPCODE_CALLC: case OPCODE_DISCARD: case OPCODE_SWITCH:
		case OPCODE_MOVC: case OPCODE_SWAPC:
		case OPCODE_FIRSTBIT_SHI:
			return RegisterType::Int;

		case OPCODE_ISHL: case OPCODE_ISHR: case OPCODE_USHR:
		case OPCODE_UDIV: case OPCODE_UMUL: case OPCODE_UMAD: case OPCODE_UMAX: case OPCODE_UMIN:
		case OPCODE_ULT: case OPCODE_UGE: case OPCODE_UTOF:
		case OPCODE_UADDC: case OPCODE_USUBB:
		case OPCODE_UBFE: case OPCODE_BFI: case OPCODE_BFREV: case OPCODE_COUNTBITS:
		case OPCODE_FIRSTBIT_HI: case OPCODE_FIRSTBIT_LO: case OPCODE_F16TOF32:
			return RegisterType::Uint;

		default:
			return RegisterType::Float;
	}
}

RegisterType ArithmeticResultType(const Instruction &instr)
{
	switch (instr.eOpcode)
	{
		case OPCODE_EQ: case OPCODE_NE: case OPCODE_LT: case OPCODE_GE:
		case OPCODE_IEQ: case OPCODE_INE: case OPCODE_ILT: case OPCODE_IGE:
		case OPCODE_ULT: case OPCODE_UGE:
			return RegisterType::Bool;

		case OPCODE_ITOF: case OPCODE_UTOF: case OPCODE_F16TOF32:
			return RegisterType::Float;

		case OPCODE_FTOI:
			return RegisterType::Int;

		case OPCODE_FTOU: case OPCODE_F32TOF16:
			return RegisterType::Uint;

		case OPCODE_RESINFO:
			return instr.eResInfoReturnType == RESINFO_INSTRUCTION_RETURN_UINT ? RegisterType::Uint : RegisterType::Float;

		default:
			return ArithmeticOperandType(instr.eOpcode);
	}
}

}

RegisterTypes::RegisterTypes(const Shader &shader) :
	mShader(shader),
	mInstructions(shader.asPhase[MAIN_PHASE].ppsInst[0])
{
}

Type RegisterTypes::OperandType(const Instruction &instr, int operand, int component) const
{
	const Operand &source = instr.asOperands[operand];
	const int source_component = SourceComponent(source, component);
	const ShaderInfo &info = *mShader.sInfo;

	switch (source.eType)
	{
		case OPERAND_TYPE_TEMP:
			return RegisterValueType(IndexOf(instr), source.ui32RegisterNumber, source_component);

		case OPERAND_TYPE_IMMEDIATE32:
			return ImmediateType(ImmediateBits(source, component));

		case OPERAND_TYPE_CONSTANT_BUFFER:
			return ConstantBufferType(source, source_component);

		case OPERAND_TYPE_INPUT:
		{
			const Type type = SignatureType(info.psInputSignatures, info.ui32NumInputSignatures, source.ui32RegisterNumber, source_component);
			return type.value_or(RegisterType::Float);
		}

		case OPERAND_TYPE_INPUT_PRIMITIVEID:
		case OPERAND_TYPE_INPUT_COVERAGE_MASK:
		case OPERAND_TYPE_INPUT_THREAD_ID:
		case OPERAND_TYPE_INPUT_THREAD_GROUP_ID:
		case OPERAND_TYPE_INPUT_THREAD_ID_IN_GROUP:
		case OPERAND_TYPE_INPUT_THREAD_ID_IN_GROUP_FLATTENED:
		case OPERAND_TYPE_INPUT_GS_INSTANCE_ID:
			return RegisterType::Uint;

		default:
			return RegisterType::Float;
	}
}

RegisterType RegisterTypes::ResultType(const Instruction &instr, int component) const
{
	return WrittenType(IndexOf(instr), 0, component).value_or(RegisterType::Float);
}

RegisterType RegisterTypes::ElementType(const Instruction &instr, int component) const
{
	const Operand &memory = instr.asOperands[MemoryOperand(instr)];

	if (memory.eType == OPERAND_TYPE_THREAD_GROUP_SHARED_MEMORY)
	{
		if (const Type type = AtomicType(memory.eType, memory.ui32RegisterNumber))
			return *type;
		return SharedMemoryType(instr, component, true).value_or(RegisterType::Float);
	}

	if (instr.eOpcode == OPCODE_LD || instr.eOpcode == OPCODE_LD_MS)
		return ReturnType(instr.xType);

	if (memory.eType == OPERAND_TYPE_UNORDERED_ACCESS_VIEW)
	{
		if (const Declaration *uav = FindDeclaration(OPCODE_DCL_UNORDERED_ACCESS_VIEW_TYPED, memory.ui32RegisterNumber))
			return ReturnType(uav->sUAV.Type);
		if (FindDeclaration(OPCODE_DCL_UNORDERED_ACCESS_VIEW_RAW, memory.ui32RegisterNumber))
			return RegisterType::Uint;
	}

	if (instr.eOpcode == OPCODE_LD_RAW)
		return RegisterType::Uint;

	if (const Type type = StructuredFieldType(memory, MemoryOffset(instr, component).value_or(0)))
		return *type;

	return AtomicType(memory.eType, memory.ui32RegisterNumber).value_or(RegisterType::Float);
}

bool RegisterTypes::OverwritesAddress(const Instruction &load) const
{
	const Operand &destination = load.asOperands[0];
	for (int i = 1; i < MemoryOperand(load); ++i)
	{
		const Operand &address = load.asOperands[i];
		const uint32_t written = destination.ui32CompMask >> SourceComponent(address, 0);
		const bool is_last = written == 1;

		if (IsRegister(address, destination.eType, destination.ui32RegisterNumber) && (written & 1) && !is_last)
			return true;
	}

	return false;
}

Type RegisterTypes::AtomicType(OPERAND_TYPE memory, uint32_t slot) const
{
	Type type;
	for (const Instruction &instr : mInstructions)
	{
		if (!IsAtomic(instr.eOpcode) || !IsRegister(instr.asOperands[MemoryOperand(instr)], memory, slot))
			continue;

		if (IsUnsignedAtomic(instr.eOpcode))
			return RegisterType::Uint;

		// Atomic instructions that do not care about the sign get int, which keeps small negative values readable
		type = RegisterType::Int;
	}

	return type;
}

std::optional<uint32_t> RegisterTypes::Constant(const Instruction &instr, int operand, int component) const
{
	const Operand &source = instr.asOperands[operand];
	if (source.eType == OPERAND_TYPE_IMMEDIATE32)
		return ImmediateBits(source, component);

	if (source.eType != OPERAND_TYPE_TEMP || source.eModifier != OPERAND_MODIFIER_NONE)
		return std::nullopt;

	const int source_component = SourceComponent(source, component);
	const std::optional<Writer> writer = LastWriter(IndexOf(instr), source.ui32RegisterNumber, source_component);
	if (!writer || !writer->certain)
		return std::nullopt;

	const Instruction &write = mInstructions[writer->instruction];
	if (write.eOpcode != OPCODE_MOV || write.asOperands[1].eType != OPERAND_TYPE_IMMEDIATE32)
		return std::nullopt;

	return ImmediateBits(write.asOperands[1], source_component);
}

const Declaration *RegisterTypes::FindDeclaration(OPCODE_TYPE opcode, uint32_t slot) const
{
	for (const Declaration &declaration : mShader.asPhase[MAIN_PHASE].ppsDecl[0])
		if (declaration.eOpcode == opcode && declaration.asOperands[0].ui32RegisterNumber == slot)
			return &declaration;

	return nullptr;
}

bool RegisterTypes::IsTypedUavRead(uint32_t slot) const
{
	for (const Instruction &instr : mInstructions)
	{
		if (instr.eOpcode != OPCODE_LD_UAV_TYPED && !IsAtomic(instr.eOpcode))
			continue;
		if (IsRegister(instr.asOperands[MemoryOperand(instr)], OPERAND_TYPE_UNORDERED_ACCESS_VIEW, slot))
			return true;
	}

	return false;
}

size_t RegisterTypes::IndexOf(const Instruction &instr) const
{
	return &instr - mInstructions.data();
}

// The instruction that opened the block around a position.
size_t RegisterTypes::BlockStart(size_t index) const
{
	int depth = 0;
	while (index > 0)
	{
		const OPCODE_TYPE opcode = mInstructions[--index].eOpcode;
		if (ClosesBlock(opcode))
			++depth;
		else if (OpensBlock(opcode) && depth-- == 0)
			return index;
	}

	return 0;
}

// The instruction that closes the block around a position.
size_t RegisterTypes::BlockEnd(size_t index) const
{
	int depth = 0;
	while (++index < mInstructions.size())
	{
		const OPCODE_TYPE opcode = mInstructions[index].eOpcode;
		if (OpensBlock(opcode))
			++depth;
		else if (ClosesBlock(opcode) && depth-- == 0)
			return index;
	}

	return mInstructions.size();
}

std::optional<size_t> RegisterTypes::EnclosingLoop(size_t index) const
{
	while (index > 0)
	{
		index = BlockStart(index);
		if (mInstructions[index].eOpcode == OPCODE_LOOP)
			return index;
	}

	return std::nullopt;
}

std::optional<int> RegisterTypes::WrittenOperand(size_t index, uint32_t reg, int component) const
{
	const Instruction &instr = mInstructions[index];
	for (int i = 0; i < DestinationCount(instr); ++i)
	{
		const Operand &destination = instr.asOperands[i];
		if (destination.eType == OPERAND_TYPE_TEMP && destination.ui32RegisterNumber == reg && (destination.ui32CompMask & (1 << component)))
			return i;
	}

	return std::nullopt;
}

bool RegisterTypes::IsWrittenInLoop(size_t loop, uint32_t reg, int component) const
{
	const size_t end = BlockEnd(loop);
	for (size_t i = loop + 1; i < end; ++i)
		if (WrittenOperand(i, reg, component))
			return true;

	return false;
}

std::optional<RegisterTypes::Writer> RegisterTypes::LastWriter(size_t index, uint32_t reg, int component) const
{
	int depth = 0;
	bool certain = true;

	while (index > 0)
	{
		const OPCODE_TYPE opcode = mInstructions[--index].eOpcode;

		if (const std::optional<int> operand = WrittenOperand(index, reg, component))
			return Writer { index, *operand, certain && depth == 0 };

		if (ClosesBlock(opcode))
			++depth;
		else if (depth > 0)
			depth -= OpensBlock(opcode);
		else if (StartsOtherBranch(opcode))
			index = BlockStart(index);
		else if (opcode == OPCODE_LOOP && IsWrittenInLoop(index, reg, component))
			certain = false;
	}

	return std::nullopt;
}

Type RegisterTypes::WrittenType(size_t index, int operand, int component) const
{
	const size_t key = (index * 2 + operand) * COMPONENTS + component;
	const auto [entry, added] = mWrittenTypes.try_emplace(key);
	if (added)
		entry->second = ComputeWrittenType(mInstructions[index], component);

	return entry->second;
}

Type RegisterTypes::ComputeWrittenType(const Instruction &instr, int component) const
{
	switch (instr.eOpcode)
	{
		case OPCODE_MOV:
			return OperandType(instr, 1, component);

		case OPCODE_MOVC:
		case OPCODE_SWAPC:
		{
			const int first_value = instr.eOpcode == OPCODE_MOVC ? 2 : 3;
			const Type type = OperandType(instr, first_value, component);
			return type ? type : OperandType(instr, first_value + 1, component);
		}

		case OPCODE_AND:
		case OPCODE_OR:
			return BitwiseType(instr, component);

		case OPCODE_LD_RAW:
		case OPCODE_LD_STRUCTURED:
		case OPCODE_LD_UAV_TYPED:
			break;

		case OPCODE_LD:
		case OPCODE_LD_MS:
			return ElementType(instr, component);

		default:
			if (!IsAtomic(instr.eOpcode))
				return ArithmeticResultType(instr);
	}

	if (!ConvertsOnLoad(instr))
		return ElementType(instr, component);

	if (const Type use = UseOfResult(IndexOf(instr), 0, component))
		return use;

	return instr.eOpcode == OPCODE_LD_RAW ? RegisterType::Float : ElementType(instr, component);
}

// Masking with a comparison result selects a value, and keeps that value's type.
Type RegisterTypes::BitwiseType(const Instruction &instr, int component) const
{
	const Type left = OperandType(instr, 1, component);
	const Type right = OperandType(instr, 2, component);

	if (left == RegisterType::Bool)
		return right;
	if (right == RegisterType::Bool)
		return left;

	return RegisterType::Int;
}

Type RegisterTypes::RegisterValueType(size_t index, uint32_t reg, int component) const
{
	size_t position = index;
	while (const std::optional<Writer> writer = LastWriter(position, reg, component))
	{
		if (const Type type = WrittenType(writer->instruction, writer->operand, component))
			return type;
		position = writer->instruction;
	}

	// Only zeros so far, so the type comes from a later write that a loop brings back here.
	// Outside a loop the choice does not matter: zero is the same in every type.
	for (size_t i = index; i < mInstructions.size(); ++i)
	{
		const std::optional<int> operand = WrittenOperand(i, reg, component);
		if (!operand)
			continue;
		if (const Type type = WrittenType(i, *operand, component))
			return type;
	}

	return std::nullopt;
}

// Whether the decompiler converts the loaded value to the type it is used as.
bool RegisterTypes::ConvertsOnLoad(const Instruction &instr) const
{
	const Operand &memory = instr.asOperands[MemoryOperand(instr)];
	if (memory.eType == OPERAND_TYPE_THREAD_GROUP_SHARED_MEMORY)
		return AtomicType(memory.eType, memory.ui32RegisterNumber).has_value();

	if (instr.eOpcode == OPCODE_LD_STRUCTURED)
		return AtomicType(memory.eType, memory.ui32RegisterNumber) && !StructuredFieldType(memory, 0);

	return true;
}

// How the program uses the value that an instruction leaves in a register.
Type RegisterTypes::UseOfResult(size_t index, int operand, int component) const
{
	const size_t key = (index * 2 + operand) * COMPONENTS + component;
	const auto [entry, added] = mUses.try_emplace(key);
	if (!added)
		return entry->second;

	const Operand &destination = mInstructions[index].asOperands[operand];
	const ShaderInfo &info = *mShader.sInfo;

	if (destination.eType == OPERAND_TYPE_OUTPUT)
		return entry->second = SignatureType(info.psOutputSignatures, info.ui32NumOutputSignatures, destination.ui32RegisterNumber, component);
	if (destination.eType != OPERAND_TYPE_TEMP)
		return std::nullopt;

	bool overwritten = false;
	Type use = FirstUse(index + 1, mInstructions.size(), destination.ui32RegisterNumber, component, overwritten);

	const std::optional<size_t> loop = EnclosingLoop(index);
	if (!use && !overwritten && loop)
		use = FirstUse(*loop, index, destination.ui32RegisterNumber, component, overwritten);

	return entry->second = use;
}

Type RegisterTypes::FirstUse(size_t begin, size_t end, uint32_t reg, int component, bool &overwritten) const
{
	int depth = 0;
	for (size_t i = begin; i < end; ++i)
	{
		if (const Type use = UseInInstruction(i, reg, component))
			return use;

		if (depth == 0 && WrittenOperand(i, reg, component))
		{
			overwritten = true;
			return std::nullopt;
		}

		const OPCODE_TYPE opcode = mInstructions[i].eOpcode;
		if (OpensBlock(opcode))
			++depth;
		else if (depth > 0)
			depth -= ClosesBlock(opcode);
		else if (StartsOtherBranch(opcode))
			i = BlockEnd(i);
	}

	return std::nullopt;
}

Type RegisterTypes::UseInInstruction(size_t index, uint32_t reg, int component) const
{
	const Instruction &instr = mInstructions[index];
	const uint32_t mask = OperationMask(instr);

	for (int i = 0; i < static_cast<int>(instr.ui32NumOperands); ++i)
	{
		const Operand &operand = instr.asOperands[i];

		for (const Operand *array_index : operand.psSubOperand)
			if (array_index && array_index->eType == OPERAND_TYPE_TEMP && array_index->ui32RegisterNumber == reg && SourceComponent(*array_index, 0) == component)
				return RegisterType::Int;

		if (i < DestinationCount(instr) || operand.eType != OPERAND_TYPE_TEMP || operand.ui32RegisterNumber != reg)
			continue;

		for (int c = 0; c < COMPONENTS; ++c)
		{
			if (!(mask & (1 << c)) || SourceComponent(operand, c) != component)
				continue;
			if (const Type use = UseOfOperand(index, i, c))
				return use;
		}
	}

	return std::nullopt;
}

Type RegisterTypes::UseOfOperand(size_t index, int operand, int component) const
{
	const Instruction &instr = mInstructions[index];
	const int memory = MemoryOperand(instr);

	switch (instr.eOpcode)
	{
		case OPCODE_MOV:
			return UseOfResult(index, 0, component);

		case OPCODE_MOVC:
			return operand == 1 ? RegisterType::Int : UseOfResult(index, 0, component);

		case OPCODE_SWAPC:
		{
			if (operand == 2)
				return RegisterType::Int;
			const Type use = UseOfResult(index, 0, component);
			return use ? use : UseOfResult(index, 1, component);
		}

		case OPCODE_LD:
		case OPCODE_LD_MS:
			return RegisterType::Int;

		case OPCODE_LD_RAW:
		case OPCODE_LD_STRUCTURED:
		case OPCODE_LD_UAV_TYPED:
			return RegisterType::Uint;

		case OPCODE_STORE_RAW:
		case OPCODE_STORE_STRUCTURED:
		case OPCODE_STORE_UAV_TYPED:
			if (operand + 1 < static_cast<int>(instr.ui32NumOperands))
				return RegisterType::Uint;
			return UseOfStoredValue(instr, component);

		default:
			if (!IsAtomic(instr.eOpcode))
				return ArithmeticOperandType(instr.eOpcode);
			if (operand == memory + 1 || IsUnsignedAtomic(instr.eOpcode))
				return RegisterType::Uint;
			return RegisterType::Int;
	}
}

// Storing to raw memory says nothing about the type.
Type RegisterTypes::UseOfStoredValue(const Instruction &instr, int component) const
{
	const Operand &memory = instr.asOperands[0];
	if (memory.eType == OPERAND_TYPE_THREAD_GROUP_SHARED_MEMORY)
		return SharedMemoryType(instr, component, false);

	if (instr.eOpcode == OPCODE_STORE_RAW)
		return std::nullopt;

	return ElementType(instr, component);
}

std::optional<uint32_t> RegisterTypes::MemoryOffset(const Instruction &instr, int component) const
{
	const int memory = MemoryOperand(instr);
	const bool is_load = memory > 0 && !IsAtomic(instr.eOpcode);

	// Loads name the memory last. An atomic instruction on structured memory has the offset in its address.
	int address = is_load ? memory - 1 : memory + 1;
	int address_component = 0;
	if (instr.eOpcode == OPCODE_STORE_STRUCTURED)
		++address;
	else if (IsAtomic(instr.eOpcode))
		address_component = 1;

	const std::optional<uint32_t> offset = Constant(instr, address, address_component);
	if (!offset || IsAtomic(instr.eOpcode))
		return offset;

	const int element = is_load ? SourceComponent(instr.asOperands[memory], component) : component;
	return *offset + element * static_cast<uint32_t>(sizeof(uint32_t));
}

// Nothing without reflection data.
Type RegisterTypes::StructuredFieldType(const Operand &memory, uint32_t offset) const
{
	const ResourceGroup group = memory.eType == OPERAND_TYPE_RESOURCE ? RGROUP_TEXTURE : RGROUP_UAV;
	const std::map<int, uint32_t> &buffers = mShader.sInfo->aui32ResourceMap[group];
	ResourceBinding *binding = nullptr;

	if (memory.eType == OPERAND_TYPE_THREAD_GROUP_SHARED_MEMORY)
		return std::nullopt;
	if (!GetResourceFromBindingPoint(group, memory.ui32RegisterNumber, mShader.sInfo, &binding))
		return std::nullopt;

	const auto buffer = buffers.find(binding->ui32BindPoint);
	if (buffer == buffers.end())
		return std::nullopt;

	const uint32_t component = offset % 16 / 4;
	ShaderVarType *variable = nullptr;
	int32_t array_index = 0, rebase = 0;
	GetShaderVarFromOffset(offset / 16, &component, mShader.sInfo->psConstantBuffers + buffer->second, &variable, &array_index, &rebase);
	if (!variable)
		return std::nullopt;

	return VariableType(variable->Type);
}

Type RegisterTypes::ConstantBufferType(const Operand &operand, int component) const
{
	const std::map<int, uint32_t> &buffers = mShader.sInfo->aui32ResourceMap[RGROUP_CBUFFER];
	const auto buffer = buffers.find(operand.aui32ArraySizes[0]);
	if (buffer == buffers.end())
		return RegisterType::Float;

	const uint32_t source_component = component;
	ShaderVarType *variable = nullptr;
	int32_t array_index = 0, rebase = 0;
	GetShaderVarFromOffset(operand.aui32ArraySizes[1], &source_component, mShader.sInfo->psConstantBuffers + buffer->second, &variable, &array_index, &rebase);

	return variable ? VariableType(variable->Type) : RegisterType::Float;
}

// The type of the values other instructions store to the same place in shared memory, or how they use what they load from it.
Type RegisterTypes::SharedMemoryType(const Instruction &instr, int component, bool from_stores) const
{
	const Operand &memory = instr.asOperands[MemoryOperand(instr)];
	const std::optional<uint32_t> offset = MemoryOffset(instr, component);

	for (const Instruction &other : mInstructions)
	{
		const bool is_load = other.eOpcode == OPCODE_LD_RAW || other.eOpcode == OPCODE_LD_STRUCTURED;
		const bool is_store = other.eOpcode == OPCODE_STORE_RAW || other.eOpcode == OPCODE_STORE_STRUCTURED;
		if (from_stores ? !is_store : !is_load)
			continue;
		if (!IsRegister(other.asOperands[MemoryOperand(other)], memory.eType, memory.ui32RegisterNumber))
			continue;

		for (int c = 0; c < COMPONENTS; ++c)
		{
			if (!(other.asOperands[0].ui32CompMask & (1 << c)))
				continue;

			const std::optional<uint32_t> other_offset = MemoryOffset(other, c);
			if (offset && other_offset && *offset != *other_offset)
				continue;

			const Type type = from_stores ? OperandType(other, other.ui32NumOperands - 1, c) : UseOfResult(IndexOf(other), 0, c);
			if (type)
				return type;
		}
	}

	return std::nullopt;
}
