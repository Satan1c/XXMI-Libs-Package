#pragma once

#include "Graphics/DirectX11/Commands/CommandList.h"
#include "Graphics/DirectX11/Resources/D3D11ReadbackRing.h"

#include <atomic>
#include <mutex>
#include <optional>

// store_async = $var or $Pool[$a:$b], source, offset:
// each run writes the newest finished copy to the target and records the next copy, without waiting for the GPU.
class StoreAsyncCommand : public StoreCommandBase {
public:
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

	struct Warning {
		Problem problem;
		const wchar_t *text;
		HRESULT hr = S_OK;
	};

	bool ResolveTarget(CommandListState *state, float *index, unsigned *count);
	CommandListVariable *TargetVariable(CommandListState *state, float index, unsigned element);

	// These run under ring_mutex, so they return their warning instead of logging it.
	std::optional<Warning> WriteFinishedCopy(CommandListState *state);
	std::optional<Warning> RecordCopy(CommandListState *state);
	std::optional<Warning> GetSourceBuffer(CommandListState *state, Microsoft::WRL::ComPtr<ID3D11Buffer> *buffer);
	Warning DropRing(HRESULT hr);

	void WarnOnce(const Warning &warning);

	// Guards ring and finished: a game has to serialise its calls on one immediate context,
	// but two devices can run this line on two threads at once. run() only tries to lock, so it never waits.
	std::mutex ring_mutex;
	D3D11ReadbackRing ring;
	Readback finished; // Kept between runs, so that a run does not allocate

	// Deferred contexts run the same command on other threads:
	std::atomic<unsigned> warned_problems = 0;
};
