#pragma once

#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <vector>

#include "BinaryDecompiler/internal_includes/structs.h"

enum class RegisterType {
	Float,
	Int,
	Uint,
	Bool, // -1 or 0
};

// Finds out what the untyped 32 bits in a register or in shared memory mean, from the instructions that write and read them.
// The decompiler keeps integers in float registers by value, so it needs the type wherever a shader copies raw bits.
class RegisterTypes
{
public:
	explicit RegisterTypes(const Shader &shader);

	// The type of one component of a source operand: nothing when the component is always zero or never written.
	std::optional<RegisterType> OperandType(const Instruction &instr, int operand, int component) const;

	// The type a load or an atomic instruction leaves in one component of its first operand.
	RegisterType ResultType(const Instruction &instr, int component) const;

	// The type the memory behind a load, a store or an atomic instruction is declared with.
	// For shared memory declared as float this is the type of the values stored there.
	RegisterType ElementType(const Instruction &instr, int component) const;

	// Whether a load that writes one component after the other changes its own address before the last one.
	bool OverwritesAddress(const Instruction &load) const;

	// The integer type that atomic instructions need for a structured buffer or shared memory.
	// Nothing when no atomic instruction uses it.
	std::optional<RegisterType> AtomicType(OPERAND_TYPE memory, uint32_t slot) const;

	// The bits of a source operand component, when every path sets the same known value.
	std::optional<uint32_t> Constant(const Instruction &instr, int operand, int component) const;

	// Nothing when the shader has no such declaration for the register.
	const Declaration *FindDeclaration(OPCODE_TYPE opcode, uint32_t slot) const;

	// Direct3D 11.0 can only read or modify typed UAVs that have one component.
	bool IsTypedUavRead(uint32_t slot) const;

private:
	typedef std::optional<RegisterType> Type;

	struct Writer {
		size_t instruction;
		int operand;
		bool certain; // No other write can reach the reader
	};

	size_t IndexOf(const Instruction &instr) const;
	size_t BlockStart(size_t index) const;
	size_t BlockEnd(size_t index) const;
	std::optional<size_t> EnclosingLoop(size_t index) const;

	std::optional<int> WrittenOperand(size_t index, uint32_t reg, int component) const;
	bool IsWrittenInLoop(size_t loop, uint32_t reg, int component) const;
	std::optional<Writer> LastWriter(size_t index, uint32_t reg, int component) const;

	Type WrittenType(size_t index, int operand, int component) const;
	Type ComputeWrittenType(const Instruction &instr, int component) const;
	Type BitwiseType(const Instruction &instr, int component) const;
	Type RegisterValueType(size_t index, uint32_t reg, int component) const;
	bool ConvertsOnLoad(const Instruction &instr) const;

	Type UseOfResult(size_t index, int operand, int component) const;
	Type FirstUse(size_t begin, size_t end, uint32_t reg, int component, bool &overwritten) const;
	Type UseInInstruction(size_t index, uint32_t reg, int component) const;
	Type UseOfOperand(size_t index, int operand, int component) const;
	Type UseOfStoredValue(const Instruction &instr, int component) const;

	std::optional<uint32_t> MemoryOffset(const Instruction &instr, int component) const;
	Type StructuredFieldType(const Operand &memory, uint32_t offset) const;
	Type ConstantBufferType(const Operand &operand, int component) const;
	Type SharedMemoryType(const Instruction &instr, int component, bool from_stores) const;

	const Shader &mShader;
	const std::vector<Instruction> &mInstructions;

	// Copies form cycles in loops: an entry is added before its value is known, which ends the recursion.
	mutable std::map<size_t, Type> mWrittenTypes;
	mutable std::map<size_t, Type> mUses;
};
