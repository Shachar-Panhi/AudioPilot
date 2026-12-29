#pragma once

#include "call/Bridge.hpp"
#include "commands/CommandRouter.hpp"
#include "storage/CallLog.hpp"

#include <vector>

namespace CAM::API {

    // what a command changed, for the call log. before is the speaker's effects before it.
    // repeating a value counts as an update. empty if the command was refused or turned off what was already off
    std::vector<Storage::EffectEvent> effect_events(const Commands::EffectCommand& command,
                                                    const Call::EffectState& before,
                                                    const Call::CommandResult& result);

}
