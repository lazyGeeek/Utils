#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <future>
#include <latch>
#include <memory>
#include <stdexcept>
#include <thread>
#include <tuple>
#include <vector>

#include "utils/services/service_locator.hpp"

namespace Utils::Services
{
    namespace
    {
        class TestServiceA : public IService
        {
        public:
            explicit TestServiceA(int value = 0) : m_value(value)
            { }

            [[nodiscard]] int Value() const
            {
                return m_value;
            }

        private:
            int m_value;
        };

        class TestServiceB : public IService
        {
        };

        // Each service needs the next one, and the last one needs the first.
        // The latch makes sure that all of them are being constructed before
        // any of them asks for the next one.
        template <int Index>
        class LoopService : public IService
        {
        public:
            explicit LoopService(std::latch* allStarted)
            {
                if (allStarted != nullptr)
                    allStarted->arrive_and_wait();
                ServiceLocator::Provide<LoopService<(Index + 1) % 3>>(nullptr);
            }
        };

        // Services that need the same service, which is not a loop.
        template <int Index>
        class SharingService : public IService
        {
        public:
            explicit SharingService(std::latch& allStarted)
            {
                allStarted.arrive_and_wait();
                ServiceLocator::Provide<TestServiceA>(6);
            }
        };
    } // namespace

    class ServiceLocatorTest : public ::testing::Test
    {
    protected:
        void TearDown() override
        {
            ServiceLocator::UnregisterService<TestServiceA>();
            ServiceLocator::UnregisterService<TestServiceB>();
        }
    };

    TEST_F(ServiceLocatorTest, ProvideCreatesServiceAndGetReturnsSameInstance)
    {
        auto provided = ServiceLocator::Provide<TestServiceA>(123);
        auto fetched = ServiceLocator::Get<TestServiceA>();

        EXPECT_EQ(provided->Value(), 123);
        EXPECT_EQ(fetched->Value(), 123);
        EXPECT_EQ(provided, fetched);
    }

    TEST_F(ServiceLocatorTest, ProvideReturnsExistingInstanceForSameType)
    {
        auto first = ServiceLocator::Provide<TestServiceA>(1);
        auto second = ServiceLocator::Provide<TestServiceA>(999);

        EXPECT_EQ(first, second);
        EXPECT_EQ(second->Value(), 1);
    }

    TEST_F(ServiceLocatorTest, GetThrowsWhenServiceWasNotProvided)
    {
        EXPECT_THROW(std::ignore = ServiceLocator::Get<TestServiceA>(),
                     std::runtime_error);
    }

    TEST_F(ServiceLocatorTest, UnregisterServiceRemovesService)
    {
        ServiceLocator::Provide<TestServiceA>(10);
        ServiceLocator::UnregisterService<TestServiceA>();

        EXPECT_THROW(std::ignore = ServiceLocator::Get<TestServiceA>(),
                     std::runtime_error);
    }

    TEST_F(ServiceLocatorTest, ServicesAreStoredSeparatelyByType)
    {
        ServiceLocator::Provide<TestServiceA>(5);
        ServiceLocator::Provide<TestServiceB>();

        EXPECT_EQ(ServiceLocator::Get<TestServiceA>()->Value(), 5);
        EXPECT_NO_THROW(std::ignore = ServiceLocator::Get<TestServiceB>());
    }

    TEST_F(ServiceLocatorTest, UnregisterServiceIsSafeWhenServiceDoesNotExist)
    {
        EXPECT_NO_THROW(ServiceLocator::UnregisterService<TestServiceA>());
    }

    TEST_F(ServiceLocatorTest, ProvideDoesNotConstructWhenServiceExists)
    {
        static int constructed;
        constructed = 0;
        class CountingService : public IService
        {
        public:
            CountingService()
            {
                ++constructed;
            }
        };

        ServiceLocator::Provide<CountingService>();
        ServiceLocator::Provide<CountingService>();
        ServiceLocator::UnregisterService<CountingService>();

        EXPECT_EQ(constructed, 1);
    }

    TEST_F(ServiceLocatorTest, ConcurrentProvideConstructsOneInstance)
    {
        static std::atomic<int> constructed;
        constructed = 0;
        class SlowService : public IService
        {
        public:
            SlowService()
            {
                // Gives the other threads time to call Provide as well.
                std::this_thread::sleep_for(std::chrono::milliseconds(10));
                ++constructed;
            }
        };

        constexpr std::size_t threadCount = 8;
        std::vector<std::shared_ptr<SlowService>> instances(threadCount);
        std::vector<std::thread> threads;
        threads.reserve(threadCount);
        for (auto& instance : instances) {
            threads.emplace_back([&instance] {
                instance = ServiceLocator::Provide<SlowService>();
            });
        }
        for (auto& thread : threads)
            thread.join();

        auto expected = ServiceLocator::Get<SlowService>();
        for (const auto& instance : instances)
            EXPECT_EQ(instance, expected);
        EXPECT_EQ(constructed, 1);

        ServiceLocator::UnregisterService<SlowService>();
    }

    TEST_F(ServiceLocatorTest, GetIsSafeWhileOtherServicesChange)
    {
        ServiceLocator::Provide<TestServiceA>(7);

        std::thread writer([] {
            for (int i = 0; i < 1000; ++i) {
                ServiceLocator::Provide<TestServiceB>();
                ServiceLocator::UnregisterService<TestServiceB>();
            }
        });

        int wrongValues = 0;
        for (int i = 0; i < 1000; ++i) {
            if (ServiceLocator::Get<TestServiceA>()->Value() != 7)
                ++wrongValues;
        }
        writer.join();

        EXPECT_EQ(wrongValues, 0);
    }

    TEST_F(ServiceLocatorTest, ConstructorCanProvideAnotherService)
    {
        class DependentService : public IService
        {
        public:
            DependentService()
            {
                ServiceLocator::Provide<TestServiceA>(3);
            }
        };

        ServiceLocator::Provide<DependentService>();
        EXPECT_EQ(ServiceLocator::Get<TestServiceA>()->Value(), 3);

        ServiceLocator::UnregisterService<DependentService>();
    }

    TEST_F(ServiceLocatorTest, DestructorCanWaitForThreadThatUsesLocator)
    {
        static bool finished;
        finished = false;
        class WorkerService : public IService
        {
        public:
            ~WorkerService() override
            {
                // An exception that leaves a destructor ends the program, so
                // catch it here and let the test fail instead.
                try {
                    auto done = std::make_shared<std::promise<void>>();
                    auto future = done->get_future();
                    std::thread worker([done] {
                        ServiceLocator::Provide<TestServiceA>();
                        done->set_value();
                    });
                    // A timeout, so that a deadlock fails the test.
                    finished = future.wait_for(std::chrono::seconds(5)) ==
                               std::future_status::ready;
                    if (finished)
                        worker.join();
                    else
                        worker.detach();
                } catch (...) {
                    finished = false;
                }
            }
        };

        ServiceLocator::Provide<WorkerService>();
        ServiceLocator::UnregisterService<WorkerService>();

        EXPECT_TRUE(finished);
    }

    TEST_F(ServiceLocatorTest, ServiceOutlivesUnregisterWhileInUse)
    {
        auto service = ServiceLocator::Provide<TestServiceA>(11);
        const std::weak_ptr<TestServiceA> observer = service;

        ServiceLocator::UnregisterService<TestServiceA>();
        EXPECT_EQ(service->Value(), 11);

        service.reset();
        EXPECT_TRUE(observer.expired());
    }

    TEST_F(ServiceLocatorTest, GetIsSafeWhileSameServiceIsUnregistered)
    {
        std::thread writer([] {
            for (int i = 0; i < 1000; ++i) {
                ServiceLocator::Provide<TestServiceA>(7);
                ServiceLocator::UnregisterService<TestServiceA>();
            }
        });

        int wrongValues = 0;
        for (int i = 0; i < 1000; ++i) {
            if (ServiceLocator::Provide<TestServiceA>(7)->Value() != 7)
                ++wrongValues;
        }
        writer.join();

        EXPECT_EQ(wrongValues, 0);
    }

    TEST_F(ServiceLocatorTest, ConstructorCanWaitForThreadThatUsesLocator)
    {
        static bool finished;
        finished = false;
        class WaitingService : public IService
        {
        public:
            WaitingService()
            {
                auto done = std::make_shared<std::promise<void>>();
                auto future = done->get_future();
                std::thread worker([done] {
                    ServiceLocator::Provide<TestServiceA>(4);
                    done->set_value();
                });
                finished = future.wait_for(std::chrono::seconds(5)) ==
                           std::future_status::ready;
                if (finished)
                    worker.join();
                else
                    worker.detach();
            }
        };

        ServiceLocator::Provide<WaitingService>();
        ServiceLocator::UnregisterService<WaitingService>();

        EXPECT_TRUE(finished);
    }

    TEST_F(ServiceLocatorTest, ProvideCanBeRetriedAfterConstructorThrows)
    {
        class ThrowingService : public IService
        {
        public:
            explicit ThrowingService(bool fail)
            {
                if (fail)
                    throw std::invalid_argument("fail");
            }
        };

        EXPECT_THROW(ServiceLocator::Provide<ThrowingService>(true),
                     std::invalid_argument);
        EXPECT_THROW(std::ignore = ServiceLocator::Get<ThrowingService>(),
                     std::runtime_error);
        EXPECT_NO_THROW(ServiceLocator::Provide<ThrowingService>(false));

        ServiceLocator::UnregisterService<ThrowingService>();
    }

    TEST_F(ServiceLocatorTest, ProvideThrowsWhenServiceDependsOnItself)
    {
        class CircularService : public IService
        {
        public:
            CircularService()
            {
                ServiceLocator::Provide<CircularService>();
            }
        };

        EXPECT_THROW(ServiceLocator::Provide<CircularService>(),
                     std::logic_error);
    }

    TEST_F(ServiceLocatorTest, ProvideThrowsWhenThreadsDependOnEachOther)
    {
        std::latch allStarted(3);
        std::atomic<int> errors = 0;
        const auto provide = [&]<int Index>() {
            try {
                ServiceLocator::Provide<LoopService<Index>>(&allStarted);
            } catch (const std::logic_error&) {
                ++errors;
            }
        };

        std::thread first([&] { provide.operator()<0>(); });
        std::thread second([&] { provide.operator()<1>(); });
        std::thread third([&] { provide.operator()<2>(); });
        first.join();
        second.join();
        third.join();

        EXPECT_EQ(errors, 3);
    }

    TEST_F(ServiceLocatorTest, ThreadsCanWaitForTheSameDependency)
    {
        std::latch allStarted(2);
        std::thread first([&] {
            EXPECT_NO_THROW(
                ServiceLocator::Provide<SharingService<0>>(allStarted));
        });
        std::thread second([&] {
            EXPECT_NO_THROW(
                ServiceLocator::Provide<SharingService<1>>(allStarted));
        });
        first.join();
        second.join();

        EXPECT_EQ(ServiceLocator::Get<TestServiceA>()->Value(), 6);

        ServiceLocator::UnregisterService<SharingService<0>>();
        ServiceLocator::UnregisterService<SharingService<1>>();
    }
} // namespace Utils::Services

