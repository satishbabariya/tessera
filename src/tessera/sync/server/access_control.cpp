#include <tessera/sync/server/access_control.hpp>
#include <tessera/sync/server/server_dir.hpp>

#include <vector>

using namespace tessera;
using namespace tessera::sync;

namespace {

// A path can be written in more than one way. See canonical_virtual_path().
bool covers_path(const AccessToken& token, const DatabaseFileIdent& database_file)
{
    return !token.path || _impl::canonical_virtual_path(*token.path) == _impl::canonical_virtual_path(database_file);
}

} // unnamed namespace

struct AccessControl::Impl final : public AccessToken::Verifier {
    std::vector<PKey> m_public_keys;

    // Overriding members of AccessToken::Verifier
    bool verify(BinaryData access_token, BinaryData signature) const override final
    {
        for (const PKey& key : m_public_keys) {
            try {
                if (key.verify(access_token, signature)) // Throws
                    return true;
            }
            catch (const CryptoError&) {
                // Apple's Security framework reports a signature of the wrong
                // form as an error rather than a mismatch. The signature came
                // from the client, so that is a refusal by this key, and says
                // nothing about the next one.
            }
        }
        return false;
    }
};

AccessControl::AccessControl(util::Optional<PKey> public_key)
    : m_impl(new Impl)
{
    if (public_key)
        add_public_key(std::move(*public_key)); // Throws
}

AccessControl::~AccessControl() {}

void AccessControl::add_public_key(PKey public_key)
{
    if (!public_key.can_verify())
        throw CryptoError{"Cannot verify access tokens with this key (no public key)."};
    m_impl->m_public_keys.push_back(std::move(public_key)); // Throws
}

util::Optional<AccessToken> AccessControl::verify_access_token(StringData signed_token,
                                                               AccessToken::ParseError* out_error) const
{
    AccessToken::ParseError error;
    AccessToken token;
    // For the purpose of testing, public key is allowed to be absent. When it
    // is absent, we set `out_error` to
    // `AccessToken::ParseError::invalid_signature` but still pass the parsed
    // token back to the caller.
    AccessToken::Verifier* verifier = nullptr;
    if (TESSERA_LIKELY(has_public_key()))
        verifier = &*m_impl;
    if (TESSERA_LIKELY(AccessToken::parse(signed_token, token, error, verifier))) {
        if (TESSERA_LIKELY(out_error)) {
            if (TESSERA_LIKELY(has_public_key())) {
                *out_error = AccessToken::ParseError::none;
            }
            else {
                *out_error = AccessToken::ParseError::invalid_signature;
            }
        }
        return token;
    }
    if (out_error)
        *out_error = error;
    return util::none;
}

bool AccessControl::can(const AccessToken& token, Privilege permission,
                        const DatabaseFileIdent& database_file) const noexcept
{
    if (!covers_path(token, database_file)) {
        return false;
    }
    unsigned int p = static_cast<unsigned int>(permission);
    return (token.access & p) == p;
}

bool AccessControl::can(const AccessToken& token, unsigned int mask,
                        const DatabaseFileIdent& database_file) const noexcept
{
    if (!covers_path(token, database_file)) {
        return false;
    }
    return (token.access & mask) == mask;
}

bool AccessControl::has_public_key() const noexcept
{
    return !m_impl->m_public_keys.empty();
}

AccessToken::Verifier& AccessControl::verifier() const noexcept
{
    return *m_impl;
}
