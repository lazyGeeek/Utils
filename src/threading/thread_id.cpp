#include "utils/threading/thread_id.hpp"

#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#elif defined(__APPLE__)
#include <pthread.h>
#else
#include <unistd.h>
#endif

namespace Utils::Threading
{
    uint64_t GetCurrentThreadId() noexcept
    {
#if defined(_WIN32)
        return ::GetCurrentThreadId();
#elif defined(__APPLE__)
        uint64_t id = 0;
        pthread_threadid_np(nullptr, &id);
        return id;
#else
        return static_cast<uint64_t>(::gettid());
#endif
    }
} // namespace Utils::Threading
