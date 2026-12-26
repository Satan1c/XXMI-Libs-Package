#pragma once

#include "Graphics/DirectX11/Commands/CommandList.h"
#include "Graphics/DirectX11/Resources/D3D11ReadbackRing.h"

#include <atomic>
#include <memory>
#include <mutex>
#include <optional>
#include <vector>

// store_async = $var or $Pool[$a:$b], source, offset:
// each run writes the newest finished copy to the target and records the next copy, without waiting for the GPU.
// Every device has its own copies: when two of them deliver, the target keeps the value of the last run that did.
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
	void WriteTarget(CommandListState *state, float index, unsigned element, float value);

	std::shared_ptr<D3D11ReadbackRing> GetRing(CommandListState *state);

	std::optional<Warning> WriteFinishedCopy(CommandListState *state, D3D11ReadbackRing &ring);
	std::optional<Warning> RecordCopy(CommandListState *state, D3D11ReadbackRing &ring);
	std::optional<Warning> GetSourceBuffer(CommandListState *state, Microsoft::WRL::ComPtr<ID3D11Buffer> *buffer);
	static Warning DropRing(D3D11ReadbackRing &ring, HRESULT hr);

	void WarnOnce(const Warning &warning);

	// One ring per immediate context that has run this line.
	// The rings need no lock, because a game has to serialise its calls on one immediate context,
	// but two devices can add theirs on two threads at once.
	std::mutex rings_mutex;
	std::vector<std::shared_ptr<D3D11ReadbackRing>> rings;

	// Deferred contexts run the same command on other threads:
	std::atomic<unsigned> warned_problems = 0;
};
