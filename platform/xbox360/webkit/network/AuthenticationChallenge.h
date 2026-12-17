#pragma once

#include <WebCore/AuthenticationChallengeBase.h>

namespace WebCore {

class AuthenticationClient;

class AuthenticationChallenge : public AuthenticationChallengeBase {
public:
    AuthenticationChallenge() = default;
    AuthenticationChallenge(const ProtectionSpace& protectionSpace, const Credential& proposedCredential, unsigned previousFailureCount, const ResourceResponse& response, const ResourceError& error)
        : AuthenticationChallengeBase(protectionSpace, proposedCredential, previousFailureCount, response, error)
    {
    }
    bool isNull() const { return AuthenticationChallengeBase::isNull(); }
    AuthenticationClient* authenticationClient() const { return nullptr; }
};

} // namespace WebCore
