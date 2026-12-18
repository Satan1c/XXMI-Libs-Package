#include "ShaderRegexJit.h"
#include "Core/Logging/log.h"

#include <atomic>

namespace {
	const size_t JIT_STACK_START_SIZE = 32 * 1024;
	const size_t JIT_STACK_MAX_SIZE = 1024 * 1024;

	// Owns the match context and JIT stack of one thread.
	// get() is null when either allocation failed, which selects PCRE2's default stack:
	class ThreadMatchContext {
	public:
		ThreadMatchContext()
		{
			stack = pcre2_jit_stack_create(JIT_STACK_START_SIZE, JIT_STACK_MAX_SIZE, nullptr);
			context = pcre2_match_context_create(nullptr);

			if (stack && context) {
				pcre2_jit_stack_assign(context, nullptr, stack);
				return;
			}

			warn_allocation_failed_once();
			release();
		}

		~ThreadMatchContext() { release(); }

		ThreadMatchContext(const ThreadMatchContext &) = delete;
		ThreadMatchContext &operator=(const ThreadMatchContext &) = delete;

		pcre2_match_context *get() const { return context; }

	private:
		pcre2_jit_stack *stack = nullptr;
		pcre2_match_context *context = nullptr;

		void release()
		{
			// The context refers to the stack, so it goes first:
			pcre2_match_context_free(context);
			pcre2_jit_stack_free(stack);
			context = nullptr;
			stack = nullptr;
		}

		static void warn_allocation_failed_once()
		{
			static std::atomic<bool> warned{ false };

			if (!warned.exchange(true))
				LogWarning("  WARNING: could not allocate a PCRE2 JIT stack, using the default 32K one\n");
		}
	};

	pcre2_match_context *thread_match_context()
	{
		thread_local ThreadMatchContext context;

		return context.get();
	}
}

int shader_regex_match(const pcre2_code *code, PCRE2_SPTR subject, PCRE2_SIZE length, pcre2_match_data *match_data)
{
	pcre2_match_context *context = thread_match_context();
	int rc = pcre2_match(code, subject, length, 0, 0, match_data, context);

	if (rc == PCRE2_ERROR_JIT_STACKLIMIT)
		rc = pcre2_match(code, subject, length, 0, PCRE2_NO_JIT, match_data, context);

	return rc;
}

int shader_regex_substitute(const pcre2_code *code, PCRE2_SPTR subject, PCRE2_SIZE length, uint32_t options,
		pcre2_match_data *match_data, PCRE2_SPTR replacement, PCRE2_SIZE replacement_length,
		PCRE2_UCHAR *output, PCRE2_SIZE *output_length)
{
	pcre2_match_context *context = thread_match_context();
	const PCRE2_SIZE capacity = *output_length;
	int rc = pcre2_substitute(code, subject, length, 0, options, match_data, context,
			replacement, replacement_length, output, output_length);

	if (rc == PCRE2_ERROR_JIT_STACKLIMIT) {
		// A failed call may have overwritten the length:
		*output_length = capacity;
		rc = pcre2_substitute(code, subject, length, 0, options | PCRE2_NO_JIT, match_data, context,
				replacement, replacement_length, output, output_length);
	}

	return rc;
}
