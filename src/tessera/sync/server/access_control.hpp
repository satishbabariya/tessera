#ifndef TESSERA_SYNC_ACCESS_CONTROL_HPP
#define TESSERA_SYNC_ACCESS_CONTROL_HPP

#include <tessera/string_data.hpp>
#include <tessera/sync/server/access_token.hpp>
#include <tessera/sync/server/crypto_server.hpp>
#include <tessera/sync/server/permissions.hpp>

#include <memory>

namespace tessera {
namespace sync {

struct AccessControl {
    /// Opens the database at path \a db_path and initializes this
    /// AccessControl object to verify access tokens using \a public_key.
    ///
    /// If \a public_key is not present, access tokens without a signature
    /// will pass verification.
    AccessControl(util::Optional<PKey> public_key);
    ~AccessControl();

    /// Also accept access tokens that \a public_key verifies. A token is
    /// accepted if any one of the keys verifies it.
    ///
    /// NOTE: This method is not thread-safe.
    ///
    /// \throw CryptoError If \a public_key cannot be used to verify.
    void add_public_key(PKey public_key);

    /// Verify a string representing an access token.
    ///
    /// If \a error is non-null, it will be set to indicate the type of failure.
    ///
    /// NOTE: This method is thread-safe.
    util::Optional<AccessToken> verify_access_token(StringData access_token,
                                                    AccessToken::ParseError* error = nullptr) const;

    //@{
    /// Check whether user has the requested permission for the given
    /// database file using the particular access token.
    ///
    /// In the version accepting \a mask, it is a bitfield representing
    /// AND'ed values of the `Permission` enum, and it will return true if all
    /// the permissions are granted.
    ///
    /// NOTE: This method is thread-safe.
    bool can(const AccessToken&, Privilege, const DatabaseFileIdent&) const noexcept;
    bool can(const AccessToken&, unsigned int mask, const DatabaseFileIdent&) const noexcept;
    //@}

    /// Whether this server was given any public key. Without one it can verify
    /// nothing, so it authenticates nobody -- see the keyless branch in
    /// SyncConnection::handle_request_for_sync and Sync_RunServerWithoutPublicKey.
    ///
    /// verify_access_token signals the same condition by reporting
    /// invalid_signature on a token it parsed, but that signal only exists for
    /// tokens that parse. A caller deciding whether to demand a token at all
    /// has to ask before parsing.
    bool has_public_key() const noexcept;

    AccessToken::Verifier& verifier() const noexcept;

private:
    struct Impl;
    std::unique_ptr<Impl> m_impl;
};

} // namespace sync
} // namespace tessera

#endif // TESSERA_SYNC_ACCESS_CONTROL_HPP
