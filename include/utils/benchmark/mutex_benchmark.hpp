#pragma once

#include "utils/benchmark/module_key.hpp"
#include "utils/benchmark/record.hpp"
#include "utils/benchmark/thread_recorder.hpp"
#include "utils/compiler.hpp"
#include "utils/non_copyable.hpp"
#include "utils/time/tick_clock.hpp"

#include <chrono>
#include <concepts>
#include <cstdint>
#include <mutex>
#include <source_location>
#include <string>
#include <system_error>
#include <utility>

namespace Utils::Benchmark
{
    template <class Mutex>
    concept Lockable = requires(Mutex& mutex) {
        mutex.lock();
        { mutex.try_lock() } -> std::convertible_to<bool>;
        mutex.unlock();
    };

    template <class Mutex>
    concept SharedLockable = requires(Mutex& mutex) {
        mutex.lock_shared();
        { mutex.try_lock_shared() } -> std::convertible_to<bool>;
        mutex.unlock_shared();
    };

    namespace Detail
    {
        template <class Mutex, bool Shared>
        class MeasuredLockBase
        {
        public:
            void Lock()
            {
                if (m_owns) [[unlikely]]
                    throwError(std::errc::resource_deadlock_would_occur);

                auto& recorder = ThreadRecorder::GetCurrent();

                if (recorder.IsEnabled())
                    lockMeasured(recorder);
                else
                    lockMutex();
                m_owns = true;
            }

            void Unlock()
            {
                if (!m_owns) [[unlikely]]
                    throwError(std::errc::operation_not_permitted);

                unlockOwned();
            }

            [[nodiscard]] bool OwnsLock() const noexcept
            {
                return m_owns;
            }

            ~MeasuredLockBase()
            {
                if (m_owns)
                    unlockOwned();
            }

            MeasuredLockBase(const MeasuredLockBase&) = delete;
            MeasuredLockBase(MeasuredLockBase&&) = delete;
            MeasuredLockBase& operator=(const MeasuredLockBase&) = delete;
            MeasuredLockBase& operator=(MeasuredLockBase&&) = delete;

        protected:
            static constexpr ERecordKind WaitKind =
                Shared ? ERecordKind::SharedLockWait : ERecordKind::LockWait;
            static constexpr ERecordKind HoldKind =
                Shared ? ERecordKind::SharedLockHold : ERecordKind::LockHold;

            MeasuredLockBase(Mutex& mutex, const ModuleInfo& module)
                : m_mutex { &mutex }, m_module { &module }
            {
                Lock();
            }

            template <class Wait>
            decltype(auto) waitForCondition(Wait&& wait)
            {
                if (!m_owns) [[unlikely]]
                    throwError(std::errc::operation_not_permitted);

                std::unique_lock<Mutex> lock(*m_mutex, std::adopt_lock);
                const struct Release
                {
                    std::unique_lock<Mutex>& Lock;
                    ~Release()
                    {
                        [[maybe_unused]] auto* mutex = Lock.release();
                    }
                } release { lock };

                ThreadRecorder* recorder = m_recorder;

                if (recorder == nullptr)
                    return std::forward<Wait>(wait)(lock);

                const uint64_t start = Time::TickClock::Now();
                recorder->Push({ .Start = m_acquired,
                                 .End = start,
                                 .Module = m_module,
                                 .Kind = HoldKind });

                const struct EndWait
                {
                    MeasuredLockBase& Lock;
                    ThreadRecorder& Recorder;
                    uint64_t Start;

                    ~EndWait()
                    {
                        Lock.m_acquired = Time::TickClock::Now();
                        Recorder.Push({ .Start = Start,
                                        .End = Lock.m_acquired,
                                        .Module = Lock.m_module,
                                        .Depth = Recorder.GetDepth(),
                                        .Kind = ERecordKind::ConditionWait });
                    }
                } endWait { *this, *recorder, start };

                return std::forward<Wait>(wait)(lock);
            }

        private:
            [[noreturn]] UTILS_NOINLINE static void throwError(std::errc error)
            {
                throw std::system_error(std::make_error_code(error));
            }

            void unlockOwned()
            {
                m_owns = false;
                if (m_recorder != nullptr)
                    unlockMeasured();
                else
                    unlockMutex();
            }

            void lockMutex()
            {
                if constexpr (Shared)
                    m_mutex->lock_shared();
                else
                    m_mutex->lock();
            }

            bool tryLockMutex()
            {
                if constexpr (Shared)
                    return m_mutex->try_lock_shared();
                else
                    return m_mutex->try_lock();
            }

            void unlockMutex()
            {
                if constexpr (Shared)
                    m_mutex->unlock_shared();
                else
                    m_mutex->unlock();
            }

            UTILS_NOINLINE void lockMeasured(ThreadRecorder& recorder)
            {
                if (!tryLockMutex()) {
                    const uint64_t start = Time::TickClock::Now();
                    lockMutex();
                    m_acquired = Time::TickClock::Now();
                    recorder.Push({ .Start = start,
                                    .End = m_acquired,
                                    .Module = m_module,
                                    .Depth = recorder.GetDepth(),
                                    .Kind = WaitKind });
                } else {
                    m_acquired = Time::TickClock::Now();
                }

                m_recorder = &recorder;
            }

            UTILS_NOINLINE void unlockMeasured()
            {
                auto* recorder = std::exchange(m_recorder, nullptr);
                const uint64_t acquired = m_acquired;
                const uint64_t end = Time::TickClock::Now();

                unlockMutex();

                recorder->Push({ .Start = acquired,
                                 .End = end,
                                 .Module = m_module,
                                 .Kind = HoldKind });
            }

            Mutex* m_mutex;
            const ModuleInfo* m_module;
            ThreadRecorder* m_recorder = nullptr;
            uint64_t m_acquired = 0;
            bool m_owns = false;
        };
    } // namespace Detail

    template <Lockable Mutex>
    class MeasuredLock : public Detail::MeasuredLockBase<Mutex, false>
    {
    public:
        MeasuredLock(Mutex& mutex, const ModuleInfo& module)
            : Detail::MeasuredLockBase<Mutex, false>(mutex, module)
        { }

        template <class Condition, std::predicate Predicate>
        void Wait(Condition& condition, Predicate predicate)
        {
            this->waitForCondition([&](std::unique_lock<Mutex>& lock) {
                condition.wait(lock, std::move(predicate));
                return 0;
            });
        }

        template <class Condition, class Rep, class Period,
                  std::predicate Predicate>
        bool WaitFor(Condition& condition,
                     const std::chrono::duration<Rep, Period>& timeout,
                     Predicate predicate)
        {
            return this->waitForCondition([&](std::unique_lock<Mutex>& lock) {
                return condition.wait_for(lock, timeout, std::move(predicate));
            });
        }
    };

    template <SharedLockable Mutex>
    class MeasuredSharedLock : public Detail::MeasuredLockBase<Mutex, true>
    {
    public:
        MeasuredSharedLock(Mutex& mutex, const ModuleInfo& module)
            : Detail::MeasuredLockBase<Mutex, true>(mutex, module)
        { }
    };

    class MutexBenchmark : public NonCopyable
    {
    public:
        MutexBenchmark(ModuleKey /*key*/, std::string name,
                       const std::source_location& location)
            : m_info { .Name = std::move(name),
                       .Location = location,
                       .Kind = EModuleKind::Mutex }
        { }

        template <Lockable Mutex>
        [[nodiscard]] MeasuredLock<Mutex> Lock(Mutex& mutex) const
        {
            return MeasuredLock<Mutex>(mutex, m_info);
        }

        template <SharedLockable Mutex>
        [[nodiscard]] MeasuredSharedLock<Mutex> LockShared(Mutex& mutex) const
        {
            return MeasuredSharedLock<Mutex>(mutex, m_info);
        }

        [[nodiscard]] const ModuleInfo& GetInfo() const noexcept
        {
            return m_info;
        }

    private:
        ModuleInfo m_info;
    };
} // namespace Utils::Benchmark
