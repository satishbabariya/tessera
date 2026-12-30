
#ifndef TESSERA_SYNC_PERMISSIONS_HPP
#define TESSERA_SYNC_PERMISSIONS_HPP

#include <stddef.h>

namespace tessera {
namespace sync {

/// What an access token may allow, as a bitfield.
///
/// The server checks Download and Upload, and nothing finer: see
/// docs/permissions.md. The separate bits are from when realm-core's server
/// applied permissions to classes and objects.
enum class Privilege : uint_least32_t {
    None = 0,

    Read = 1,
    Update = 2,
    Delete = 4,
    SetPermissions = 8,
    Share = SetPermissions,
    Query = 16,
    Create = 32,
    ModifySchema = 64,

    Download = Read | Query,
    Upload = Update | Delete | Create,
    DeleteDatabase = Upload,
};

inline constexpr uint_least32_t operator|(Privilege a, Privilege b)
{
    return static_cast<uint_least32_t>(a) | static_cast<uint_least32_t>(b);
}

inline constexpr uint_least32_t operator|(uint_least32_t a, Privilege b)
{
    return a | static_cast<uint_least32_t>(b);
}

inline constexpr uint_least32_t operator&(Privilege a, Privilege b)
{
    return static_cast<uint_least32_t>(a) & static_cast<uint_least32_t>(b);
}

inline constexpr uint_least32_t operator&(uint_least32_t a, Privilege b)
{
    return a & static_cast<uint_least32_t>(b);
}

inline uint_least32_t& operator|=(uint_least32_t& a, Privilege b)
{
    return a |= static_cast<uint_least32_t>(b);
}

inline constexpr uint_least32_t operator~(Privilege p)
{
    return ~static_cast<uint_least32_t>(p);
}

} // namespace sync
} // namespace tessera


#endif // TESSERA_SYNC_PERMISSIONS_HPP
