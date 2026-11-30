#include <espos/OtaManager.h>
// Invoke from an authenticated application action after initializing networking.
espos::ota::Result requestApplicationUpdate() {
    return espos::ota::request({"https://updates.example.test/device/firmware.bin", "2.0.0"});
}
// This hook belongs after actual application health checks, not on a timer.
espos::ota::Result afterApplicationHealthChecks(bool storageHealthy, bool uiHealthy,
                                                bool requiredServicesHealthy) {
    if (!storageHealthy || !uiHealthy || !requiredServicesHealthy)
        return espos::ota::Result::ImageRejected;
    return espos::ota::markApplicationHealthy();
}
