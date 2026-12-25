#pragma once
#ifndef VOLCANO_HEADLESS_CLIENT_H
#define VOLCANO_HEADLESS_CLIENT_H

#include <string>
#include "ApplicationDeps.hpp"
#ifdef VOLCANO_MODULES
import Volcano;
#else
#include "Application.hpp"
#endif

namespace Volcano {

// -Headless: the game with no window, GPU or sound, played through the control
// socket (see tools/volcano_ctl.cpp). `state` needs its settings, resource
// manager and account manager; `autoJoin` is "host[:port]" or empty. Returns
// the process exit code.
int RunHeadless(Application& state, const std::string& autoJoin);

} // namespace Volcano

#endif
