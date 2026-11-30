#pragma once
#include "StartupPlan.h"

namespace espos::startup {
// Call once from app_main. Success accepts asynchronous boot; ready() is the
// whole-graph readiness gate. Adapters/controller have process lifetime.
aspect::AspectResult start_boot(Profile profile);
bool ready();
aspect::Aspect& lifecycle();
const StartupPlan& plan();
// For retained built-in resources after Failed/Stopped; externally serialize
// with lifecycle control. Custom shutdown failures may require a reset.
esp_err_t retry_cleanup();
// Optional application override, called before registration closes. Twelve
// extra nodes are reserved. Put dependency-gated work in .start(), not init.
aspect::AspectResult configure_application_startup(aspect::Aspect&);
}
