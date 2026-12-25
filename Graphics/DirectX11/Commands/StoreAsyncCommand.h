#pragma once

#include "Graphics/DirectX11/Commands/CommandList.h"
#include "Graphics/DirectX11/Resources/D3D11ReadbackRing.h"

#include <atomic>

// store_async = $var or $Pool[$a:$b], source, offset:
// each run writes the newest finished copy to the target and records the next copy, without waiting for the GPU.
class StoreAsyncCommand : public D3D11ScriptCommand {
public:
	ResourceCopyTarget src;
	CommandListVariable *var = nullptr;
	ResourceCopyTarget pool_var;
	std::unique_ptr<CommandListExpression> offset_expression;

	void run(xxmi::ExecutionContext &execution_context) override;
	bool optimise(xxmi::d3d11::D3D11Device *device) override;

private:
	enum class Problem : unsigned {
		DEFERRED_CONTEXT = 1 << 0,
		NO_SOURCE        = 1 << 1,
		NOT_A_BUFFER     = 1 << 2,
		PAST_THE_END     = 1 << 3,
		D3D11_ERROR      = 1 << 4,
	};

	[[nodiscard]] bool WritesRange() const;
	bool ResolveTarget(CommandListState *state, float *index, unsigned *count);
	CommandListVariable *TargetVariable(CommandListState *state, float index, unsigned element);

	void WriteFinishedCopy(CommandListState *state);
	void RecordCopy(CommandListState *state);
	Microsoft::WRL::ComPtr<ID3D11Buffer> GetSourceBuffer(CommandListState *state);

	void DropRing(HRESULT hr);
	void WarnOnce(Problem problem, const wchar_t *text);

	D3D11ReadbackRing ring;
	Readback finished; // Kept between runs, so that a run does not allocate

	// Deferred contexts run the same command on other threads:
	std::atomic<unsigned> warned_problems = 0;
};
