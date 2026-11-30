#include <espos/AppState.h>
// Worker-side publication. The UI consumes on its own task.
bool publish_temperature() {
    return static_cast<bool>(espos::state::instance().publish("room/temperature","23.5 °C"));
}
