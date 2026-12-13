#pragma once

#include <functional>
#include <memory>
#include <type_traits>
#include <typeindex>
#include <utility>

#include "service_interface.hpp"

namespace Utils::Services
{
    template <class T>
    concept Service = std::is_base_of_v<IService, T>;

    // All functions can be called from several threads at once. This protects
    // the locator only: a service used by several threads needs its own locking.
    class ServiceLocator
    {
    public:
        // Returns the registered service, or constructs and registers it. If
        // another thread is already constructing it, waits for that thread.
        // Throws std::logic_error if services need each other to be constructed,
        // also when different threads construct them.
        template <Service S, class... Args>
        static std::shared_ptr<S> Provide(Args&&... args)
        {
            return std::static_pointer_cast<S>(provide(typeid(S), [&] {
                return std::make_shared<S>(std::forward<Args>(args)...);
            }));
        }

        // Throws std::runtime_error if the service is not registered, or is
        // still being constructed.
        template <Service S>
        [[nodiscard]] static std::shared_ptr<S> Get()
        {
            return std::static_pointer_cast<S>(get(typeid(S)));
        }

        // The service is destroyed when the last pointer to it is gone.
        template <Service S>
        static void UnregisterService()
        {
            unregister(typeid(S));
        }

    private:
        using ServicePtr = std::shared_ptr<IService>;

        // Defined in the library, so that all modules share the same services.
        static ServicePtr provide(std::type_index key,
                                  const std::function<ServicePtr()>& create);
        static ServicePtr get(std::type_index key);
        static void unregister(std::type_index key);
    };
} // namespace Utils::Services
