// Aspect is kept as one translation unit while the implementation is split into
// internal fragments to keep the lifecycle state machine reviewable.
#include "internal/AspectRuntimeBase.inc"
#include "internal/AspectRuntimeLifecycle.inc"
#include "internal/AspectBuilders.inc"
#include "internal/AspectInit.inc"
#include "internal/AspectControl.inc"
#include "internal/AspectRegistration.inc"

} // namespace aspect
