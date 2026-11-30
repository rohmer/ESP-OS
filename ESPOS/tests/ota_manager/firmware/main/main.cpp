#include <espos/Diagnostics.h>
#include <espos/OtaManager.h>
#include <espos/RuntimeSettings.h>
#include <espos/LvglBindings.h>

[[gnu::noinline]] static void verifyLvglBindingsLink() {
    // This function remains unreachable in the running fixture but retains
    // all real LVGL 9.6 binding APIs in the ESP-IDF link graph.
    static espos::state::Bus bus;
    (void)bus.begin(8);
    lv_init();
    auto* display=lv_display_create(320,240);
    auto* label=lv_label_create(lv_screen_active());
    auto* bar=lv_bar_create(lv_screen_active());
    auto* slider=lv_slider_create(lv_screen_active());
    auto* toggle=lv_switch_create(lv_screen_active());
    {
        espos::state::LvglBindings binding(bus);
        (void)binding.bind(label,espos::state::WidgetKind::Label,"temperature");
        (void)binding.bind(bar,espos::state::WidgetKind::Bar,"progress");
        (void)binding.bind(slider,espos::state::WidgetKind::Slider,"level","level/set");
        (void)binding.bind(toggle,espos::state::WidgetKind::Switch,"relay","relay/set");
        (void)bus.publish("level","42");
        (void)binding.poll();
        binding.unbind(slider);
    }
    lv_display_delete(display);
    bus.stop();
}
extern "C" void app_main() {
    // Link-only smoke: building does not initialize NVS, request OTA or alter a device.
    espos::settings::RecordInfo info{};
    char buffer[64]{};
    (void)espos::settings::read("mqtt", buffer, sizeof buffer, info);
    (void)espos::diagnostics::snapshot();
    (void)espos::ota::status();
    // Volatile keeps every native lifecycle/backend reachable to the linker;
    // this flag remains false and this fixture is never flashed by verification.
    static volatile bool exerciseServices = false;
    if (exerciseServices) {
        verifyLvglBindingsLink();
        (void)espos::settings::begin();
        (void)espos::settings::write("smoke", "{}", 2, 1);
        espos::settings::poll();
        espos::settings::stop();
        (void)espos::diagnostics::begin();
        espos::diagnostics::poll();
        espos::diagnostics::stop();
        (void)espos::ota::begin();
        espos::ota::poll();
        (void)espos::ota::stop();
    }
}
