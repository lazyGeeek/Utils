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

    class ServiceLocator
    {
    public:
        template <Service S, class... Args>
        static std::shared_ptr<S> Provide(Args&&... args)
        {
            return std::static_pointer_cast<S>(provide(typeid(S), [&] {
                return std::make_shared<S>(std::forward<Args>(args)...);
            }));
        }

        template <Service S>
        [[nodiscard]] static std::shared_ptr<S> Get()
        {
            return std::static_pointer_cast<S>(get(typeid(S)));
        }

        template <Service S>
        static void UnregisterService()
        {
            unregister(typeid(S));
        }

    private:
        using ServicePtr = std::shared_ptr<IService>;

        static ServicePtr provide(std::type_index key,
                                  const std::function<ServicePtr()>& create);
        static ServicePtr get(std::type_index key);
        static void unregister(std::type_index key);
    };
} // namespace Utils::Services
