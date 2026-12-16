#ifndef USDBRAIN_TRANSLATORS_USD_XLATE_TOKENS_H
#define USDBRAIN_TRANSLATORS_USD_XLATE_TOKENS_H

/// Schema names the context reader needs that
/// libs/brainLoader/schemaTokens.h does not list (the scene walk skips the
/// input profile and the engine hints by design). Every other schema name
/// is taken from brainLoader::Tokens(). These belong in schemaTokens.h;
/// the translators README lists them as a requested upstream change, after
/// which this header goes away.

#include <pxr/base/tf/token.h>

namespace brainXlate {

#define BRAINXLATE_SCHEMA_TOKENS(X)                                          \
    X(BrainInputBindingAPI, "BrainInputBindingAPI")                          \
    X(bindingPrefix, "brain:binding:")                                       \
    X(device, "device")                                                      \
    X(trigger, "trigger")                                                    \
    X(deadzone, "deadzone")                                                  \
    X(holdTime, "holdTime")                                                  \
    X(tapTime, "tapTime")                                                    \
    X(modifiers, "modifiers")                                                \
    X(channel, "channel")                                                    \
    X(context, "context")                                                    \
    X(consumes, "brain:consumes")                                            \
    X(active, "brain:active")                                                \
    X(activeWhen, "brain:activeWhen")                                        \
    X(hintGodot, "brain:godot:")                                             \
    X(hintUnity, "brain:unity:")                                             \
    X(hintUnreal, "brain:unreal:")                                           \
    X(hintOmni, "brain:omni:")

struct XlateTokensType {
#define BRAINXLATE_TOKEN_MEMBER(identifier, text)                            \
    const pxr::TfToken identifier{text, pxr::TfToken::Immortal};
    BRAINXLATE_SCHEMA_TOKENS(BRAINXLATE_TOKEN_MEMBER)
#undef BRAINXLATE_TOKEN_MEMBER
};

const XlateTokensType &XlateTokens();

} // namespace brainXlate

#endif
