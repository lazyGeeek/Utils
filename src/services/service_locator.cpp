#include "utils/services/service_locator.hpp"

#include <condition_variable>
#include <mutex>
#include <stdexcept>
#include <thread>
#include <unordered_map>

namespace Utils::Services
{
    namespace
    {
        struct Storage
        {
            std::mutex Mutex;
            std::condition_variable ConstructionFinished;
            std::unordered_map<std::type_index, std::shared_ptr<IService>>
                Services;
            // Services being constructed, and the threads that construct them.
            std::unordered_map<std::type_index, std::thread::id> Constructing;
            // Threads waiting for a service that another thread constructs.
            std::unordered_map<std::thread::id, std::type_index> Waiting;
        };

        Storage& GetStorage()
        {
            static Storage storage;
            return storage;
        }

        // Checks if waiting for the service would never end, because the thread
        // constructing it waits, directly or through other threads, for a
        // service that this thread is constructing. Needs the storage lock.
        bool WouldDeadlock(const Storage& storage, std::type_index key)
        {
            while (true) {
                const auto constructing = storage.Constructing.find(key);
                if (constructing == storage.Constructing.end())
                    return false;
                if (constructing->second == std::this_thread::get_id())
                    return true;

                const auto waiting = storage.Waiting.find(constructing->second);
                if (waiting == storage.Waiting.end())
                    return false;
                key = waiting->second;
            }
        }
    } // namespace

    ServiceLocator::ServicePtr
    ServiceLocator::provide(std::type_index key,
                            const std::function<ServicePtr()>& create)
    {
        auto& storage = GetStorage();
        std::unique_lock<std::mutex> lock(storage.Mutex);

        while (true) {
            if (auto it = storage.Services.find(key);
                it != storage.Services.end())
                return it->second;

            if (!storage.Constructing.contains(key))
                break;
            if (WouldDeadlock(storage, key))
                throw std::logic_error("Circular service dependency");

            storage.Waiting.emplace(std::this_thread::get_id(), key);
            storage.ConstructionFinished.wait(lock);
            storage.Waiting.erase(std::this_thread::get_id());
        }

        storage.Constructing.emplace(key, std::this_thread::get_id());

        // Construct without the lock, because the constructor may use the
        // locator or wait for a thread that does.
        lock.unlock();
        ServicePtr service;
        try {
            service = create();
            lock.lock();
            storage.Services.emplace(key, service);
        } catch (...) {
            // Let a waiting thread try instead.
            if (!lock.owns_lock())
                lock.lock();
            storage.Constructing.erase(key);
            storage.ConstructionFinished.notify_all();
            throw;
        }

        storage.Constructing.erase(key);
        storage.ConstructionFinished.notify_all();
        return service;
    }

    ServiceLocator::ServicePtr ServiceLocator::get(std::type_index key)
    {
        auto& storage = GetStorage();
        const std::scoped_lock<std::mutex> lock(storage.Mutex);

        auto it = storage.Services.find(key);
        if (it == storage.Services.end())
            throw std::runtime_error("Service does not exist");

        return it->second;
    }

    void ServiceLocator::unregister(std::type_index key)
    {
        // Destroyed after the lock is released, because the destructor may use
        // the locator or wait for a thread that does.
        ServicePtr service;

        auto& storage = GetStorage();
        const std::scoped_lock<std::mutex> lock(storage.Mutex);

        auto it = storage.Services.find(key);
        if (it != storage.Services.end()) {
            service = std::move(it->second);
            storage.Services.erase(it);
        }
    }
} // namespace Utils::Services
