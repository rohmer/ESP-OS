// ESPOS_ASPECT_STARTUP v1
// ESPOS_LVGL_BOOT_SCREEN v1
// ESPOS_SNTP_STARTUP v1
// ESPOS_LVGL_WIFI_SETUP v1
// ESPOS_NETWORK_SERVICES_STARTUP v1
// ESPOS_MQTT_STARTUP v1
#include "Startup.h"
#include <atomic>
#include <cstring>
#include <string_view>
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "espos/CronScheduler.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "sdkconfig.h"
#ifdef ESPOS_STARTUP_FULL
#include "ConfiguredDrivers.h"
#include "ngram_trie/esp_runtime.h"
#ifdef ESPOS_STARTUP_BENCHMARK
#include "ngram_trie/benchmark_startup.h"
#endif
#endif
#ifdef ESPOS_START_KEYBOARD
#include "espos_keyboard/Startup.h"
#ifdef ESPOS_USE_WIFI
#include "espos_keyboard/WifiSetup.h"
#endif
#include "StartupProgress.h"
#endif
#ifdef ESPOS_USE_WIFI
#include "WifiStartup.h"
#endif
#ifdef ESPOS_CONFIGURED_SNTP
#include "espos/Sntp.h"
#include "espos_sntp_config.h"
#endif
#ifdef ESPOS_CONFIGURED_NETWORK_SERVICES
#include "NetworkServices.h"
#endif
#ifdef ESPOS_CONFIGURED_MQTT
#include "MqttStartup.h"
#endif
#ifdef ESPOS_CONFIGURED_OPTIONAL_SERVICES
#include "OptionalServices.h"
#endif
#ifdef ESPOS_STARTUP_TRACE
#include "espos/Trace.h"
#endif
#ifdef ESPOS_STARTUP_FAT_STORAGE
extern "C" esp_err_t espos_fat_storage_start() noexcept;
extern "C" bool espos_fat_storage_ready() noexcept;
extern "C" esp_err_t espos_fat_storage_stop() noexcept;
#endif

namespace espos::startup {
namespace {
constexpr char tag[] = "startup";
StartupPlan boot_plan;
Profile selected_profile = Profile::Minimal;
bool requested = false;
std::atomic<bool> cleanup_failed{false};
#ifdef ESPOS_START_KEYBOARD
StartupProgress boot_progress;
bool boot_failed = false;
std::uint32_t published_progress = 0;

void publish_boot_progress() {
    const auto progress = boot_progress.snapshot();
    if (progress.revision == published_progress) return;
    published_progress = progress.revision;
    keyboard::update_boot_progress(progress.percent, progress.text.data(), progress.failed);
    ESP_LOGI(tag, "ESP_OS_BOOT_PROGRESS: %u %s", progress.percent, progress.text.data());
}
void fail_boot_screen(const char* message) {
    boot_failed = true;
    boot_progress.fail(message);
    publish_boot_progress();
}
#endif
#ifdef ESPOS_STARTUP_FULL
std::atomic<esp_err_t> trie_status{ESP_ERR_NOT_FINISHED};
#endif
#ifndef ESPOS_STARTUP_FULL
std::atomic<bool> application_enabled{false}, application_entered{false};
constexpr unsigned application_stack_bytes = 2048;
alignas(portBYTE_ALIGNMENT) StackType_t application_stack[application_stack_bytes / sizeof(StackType_t)];
StaticTask_t application_control;
TaskHandle_t application_task = nullptr;

// Fixed process-owned storage: rollback parks the task; restart reuses it.
// Do not recycle a deleted static TCB before the SDK idle task reclaims it.
void minimal_application(void*) {
    for (;;) {
        application_entered.store(application_enabled.load());
        ulTaskNotifyTake(pdTRUE, application_enabled.load() ? pdMS_TO_TICKS(1000) : portMAX_DELAY);
    }
}
#endif

esp_err_t start_service(void*, Service service) {
    switch (service) {
#ifdef ESPOS_CONFIGURED_OPTIONAL_SERVICES
    case Service::Settings:case Service::Diagnostics:case Service::AppState:
    case Service::Http:case Service::Mdns:case Service::Ota:case Service::Outbox:
        return services::start(service);
#endif
    case Service::Sdk:
#ifdef ESPOS_START_KEYBOARD
        boot_failed = false;
        boot_progress.reset(lifecycle().getDiagnostics().nodeCount);
        publish_boot_progress();
#endif
        return xTaskGetSchedulerState() == taskSCHEDULER_RUNNING &&
            heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT) ? ESP_OK : ESP_ERR_INVALID_STATE;
#ifdef ESPOS_START_KEYBOARD
    case Service::Display: return keyboard::begin_boot_screen();
#endif
    case Service::Cron: return cron::Scheduler::instance().start();
#ifdef ESPOS_STARTUP_TRACE
    case Service::TraceCapture: return espos_trace_start();
    case Service::TraceStream: return espos_trace_start_streaming();
#endif
#ifdef ESPOS_STARTUP_FAT_STORAGE
    case Service::Storage: return espos_fat_storage_start();
#endif
#ifdef ESPOS_STARTUP_FULL
    case Service::Drivers: return initialize_configured_drivers_checked();
    case Service::Trie: {
        constexpr bool prefer_psram =
#ifdef CONFIG_ESPOS_NGRAM_SCRATCH_PSRAM
            true;
#else
            false;
#endif
        const auto result = ngram_trie::DefaultPredictor().Open(prefer_psram);
        trie_status = result;
        if (result == ESP_ERR_NOT_FOUND) {
#ifdef ESPOS_START_KEYBOARD
            ESP_LOGI(tag, "Optional external trie absent; compiled UI models remain available");
#else
            ESP_LOGI(tag, "Optional external trie absent; headless predictor has no installed model");
#endif
            return ESP_OK;
        }
        return result;
    }
#endif
#ifdef ESPOS_START_KEYBOARD
    case Service::Ui: return keyboard::begin_startup();
#endif
#ifdef ESPOS_USE_WIFI
    case Service::Wifi:
#ifdef ESPOS_START_KEYBOARD
        set_wifi_graphical_provisioning(true);
#else
        set_wifi_graphical_provisioning(false);
#endif
        return start_wifi_service();
#endif
#ifdef ESPOS_CONFIGURED_SNTP
    case Service::Sntp: {
        sntp::Config config;
        config.server = ESPOS_SNTP_SERVER;
        config.sync_on_startup = ESPOS_SNTP_SYNC_ON_STARTUP;
        config.daily_sync = ESPOS_SNTP_DAILY_SYNC;
        config.timeout_ms = ESPOS_SNTP_TIMEOUT_MS;
        config.network_ready = [](void*) {
#ifdef ESPOS_USE_WIFI
            return wifi_station_has_ip();
#else
            return false;
#endif
        };
        return sntp::Client::instance().start(config);
    }
#endif
#ifdef ESPOS_CONFIGURED_NETWORK_SERVICES
    case Service::NetworkServices: return network_services::begin();
#endif
#ifdef ESPOS_CONFIGURED_MQTT
    case Service::Mqtt: return mqtt_startup::begin();
#endif
    case Service::Application:
#ifdef ESPOS_STARTUP_FULL
#ifdef ESPOS_STARTUP_BENCHMARK
        return ngram_trie::start_benchmark(ngram_trie::DefaultPredictor().UsesPsram());
#else
        return ESP_OK;
#endif
#else
        application_enabled = true;
        if (!application_task) {
            application_task = xTaskCreateStatic(minimal_application, "espos_main", sizeof(application_stack), nullptr,
                tskIDLE_PRIORITY + 1, application_stack, &application_control);
            if (!application_task) { application_enabled = false; return ESP_ERR_NO_MEM; }
        }
        xTaskNotifyGive(application_task);
        return ESP_OK;
#endif
    default: return ESP_ERR_NOT_SUPPORTED;
    }
}

esp_err_t poll_service(void*, Service service) {
    switch (service) {
#ifdef ESPOS_CONFIGURED_OPTIONAL_SERVICES
    case Service::Settings:case Service::Diagnostics:case Service::AppState:
    case Service::Http:case Service::Mdns:case Service::Ota:case Service::Outbox:
        return services::poll(service);
#endif
    case Service::Sdk: return xTaskGetSchedulerState() == taskSCHEDULER_RUNNING ? ESP_OK : ESP_ERR_NOT_FINISHED;
#ifdef ESPOS_START_KEYBOARD
    case Service::Display: {
        const auto status = keyboard::boot_screen_status();
        if (status.state == keyboard::StartupState::Ready) return ESP_OK;
        if (status.state == keyboard::StartupState::Failed) return status.error;
        return status.state == keyboard::StartupState::Starting ? ESP_ERR_NOT_FINISHED : ESP_ERR_INVALID_STATE;
    }
#endif
    case Service::Cron: {
        const auto info = cron::Scheduler::instance().service_info();
        return info.started && info.observed_core == 0 && info.observed_priority == info.configured_priority
            ? ESP_OK : ESP_ERR_NOT_FINISHED;
    }
#ifdef ESPOS_STARTUP_TRACE
    case Service::TraceCapture: return espos_trace_is_running() ? ESP_OK : ESP_ERR_INVALID_STATE;
    case Service::TraceStream: return espos_trace_streaming_ready() ? ESP_OK : ESP_ERR_NOT_FINISHED;
#endif
#ifdef ESPOS_STARTUP_FAT_STORAGE
    case Service::Storage: return espos_fat_storage_ready() ? ESP_OK : ESP_ERR_INVALID_STATE;
#endif
#ifdef ESPOS_STARTUP_FULL
    case Service::Drivers: return configured_drivers_status();
    case Service::Trie: {
        const auto status = trie_status.load();
        if (status == ESP_ERR_NOT_FOUND) return ESP_OK; // Deliberate optional-empty policy.
        if (status != ESP_OK) return status;
        return ngram_trie::DefaultPredictor().Trie().IsOpen() ? ESP_OK : ESP_ERR_INVALID_STATE;
    }
#endif
#ifdef ESPOS_START_KEYBOARD
    case Service::Ui: {
        const auto status = keyboard::startup_status();
        if (status.state == keyboard::StartupState::Ready) return ESP_OK;
        if (status.state == keyboard::StartupState::Failed) return status.error;
        return status.state == keyboard::StartupState::Starting ? ESP_ERR_NOT_FINISHED : ESP_ERR_INVALID_STATE;
    }
#endif
#ifdef ESPOS_USE_WIFI
    case Service::Wifi:
#ifdef ESPOS_START_KEYBOARD
        // A credential wait is intentionally unbounded, but failure to create
        // its screen/keyboard is terminal and must remain visible on boot.
        if (const auto error = keyboard::wifi_setup_status(); error != ESP_OK) return error;
#endif
        return poll_wifi_service();
#endif
#ifdef ESPOS_CONFIGURED_SNTP
    case Service::Sntp: return sntp::Client::instance().startup_status();
#endif
#ifdef ESPOS_CONFIGURED_NETWORK_SERVICES
    case Service::NetworkServices: return network_services::poll();
#endif
#ifdef ESPOS_CONFIGURED_MQTT
    case Service::Mqtt: return mqtt_startup::poll();
#endif
    case Service::Application:
#ifdef ESPOS_STARTUP_FULL
#ifdef ESPOS_STARTUP_BENCHMARK
        return ngram_trie::benchmark_status();
#else
        return ESP_OK;
#endif
#else
        return application_entered.load() ? ESP_OK : ESP_ERR_NOT_FINISHED;
#endif
    default: return ESP_ERR_NOT_SUPPORTED;
    }
}

esp_err_t stop_service(void*, Service service) {
    // A custom application's failed stop may retain borrowed model/filesystem
    // handles unknown to the built-in plan. Preserve them until a reset.
    if (cleanup_failed.load() && (service == Service::Trie || service == Service::Storage))
        return ESP_ERR_INVALID_STATE;
    switch (service) {
#ifdef ESPOS_CONFIGURED_OPTIONAL_SERVICES
    case Service::Settings:case Service::Diagnostics:case Service::AppState:
    case Service::Http:case Service::Mdns:case Service::Ota:case Service::Outbox:
        return services::stop(service);
#endif
#ifdef ESPOS_CONFIGURED_MQTT
    case Service::Mqtt: return mqtt_startup::stop(5000);
#endif
#ifdef ESPOS_CONFIGURED_NETWORK_SERVICES
    case Service::NetworkServices: return network_services::stop(5000);
#endif
#ifdef ESPOS_CONFIGURED_SNTP
    case Service::Sntp: return sntp::Client::instance().stop(5000);
#endif
#ifdef ESPOS_START_KEYBOARD
    case Service::Ui: return keyboard::stop_application_startup(5000);
    case Service::Display:
        // Preserve a functioning, process-owned error display after rollback.
        // It no longer borrows application model/filesystem resources once Ui
        // has retired; the SDK/display foundations themselves remain alive.
        if (boot_failed && keyboard::boot_screen_status().state == keyboard::StartupState::Ready)
            return ESP_OK;
        return keyboard::stop_startup(5000);
#endif
#ifdef ESPOS_USE_WIFI
    case Service::Wifi: return stop_wifi_service();
#endif
#ifdef ESPOS_STARTUP_TRACE
    case Service::TraceStream: return espos_trace_stop_streaming(5000);
#endif
#ifdef ESPOS_STARTUP_FAT_STORAGE
    case Service::Storage: return espos_fat_storage_stop();
#endif
#ifdef ESPOS_STARTUP_FULL
    case Service::Trie:
        ngram_trie::DefaultPredictor().Close();
        trie_status = ESP_ERR_NOT_FINISHED;
        return ESP_OK;
#endif
    case Service::Application:
#ifdef ESPOS_CONFIGURED_OPTIONAL_SERVICES
        services::applicationStopping();
#endif
#ifdef ESPOS_STARTUP_FULL
#ifdef ESPOS_STARTUP_BENCHMARK
        return ngram_trie::stop_benchmark(5000);
#else
        return ESP_OK;
#endif
#else
        application_enabled = false;
        if (application_task) {
            xTaskNotifyGive(application_task);
            for (unsigned attempt = 0; application_entered.load() && attempt < 500; ++attempt)
                vTaskDelay(pdMS_TO_TICKS(10) ? pdMS_TO_TICKS(10) : 1);
        }
        return application_entered.load() ? ESP_ERR_TIMEOUT : ESP_OK;
#endif
    // SDK bootstrap services and the legacy sensor registry remain process-owned.
    default: return ESP_OK;
    }
}
}

aspect::Aspect& lifecycle() { static aspect::Aspect controller; return controller; }
const StartupPlan& plan() { return boot_plan; }
bool ready() { return lifecycle().state() == aspect::AspectState::Ready; }
esp_err_t retry_cleanup() { return boot_plan.retry_cleanup(); }
__attribute__((weak)) aspect::AspectResult configure_application_startup(aspect::Aspect&) {
    return aspect::AspectResult::success();
}

aspect::AspectResult start_boot(Profile profile) {
#ifdef ESPOS_STARTUP_FULL
    if (profile != Profile::Full)
#else
    if (profile != Profile::Minimal)
#endif
        return aspect::AspectResult::failure(aspect::AspectStatus::InvalidArgument, "profile differs from the compiled firmware");
    if (requested) return aspect::AspectResult::failure(aspect::AspectStatus::AlreadyInitialized, "boot already requested");
    requested = true;
    selected_profile = profile;
#ifdef ESPOS_START_KEYBOARD
    // Request the panel before allocating/registering the lifecycle graph. Its
    // task paints compiled boot assets while Aspect prepares the remaining work.
    boot_progress.reset(0);
    publish_boot_progress();
    const auto early_display = keyboard::begin_boot_screen();
    if (early_display != ESP_OK) ESP_LOGE(tag, "Early display request: %s", esp_err_to_name(early_display));
#endif
    Features features;
    features.profile = profile;
#ifdef ESPOS_STARTUP_BENCHMARK
    features.application_timeout_ms = 600000;
#endif
#ifdef ESPOS_STARTUP_TRACE
    features.trace_capture = true;
#endif
#ifdef ESPOS_STARTUP_TRACE_STREAM
    features.trace_stream = true;
#endif
#ifdef ESPOS_STARTUP_FAT_STORAGE
    features.storage = true;
#endif
#ifdef ESPOS_START_KEYBOARD
    features.display = true;
    features.ui = true;
#endif
#ifdef ESPOS_USE_WIFI
    features.wifi = true;
#endif
#ifdef ESPOS_CONFIGURED_SNTP
    features.sntp = true;
    features.sntp_readiness_timeout_ms = ESPOS_SNTP_TIMEOUT_MS + 5000;
#endif
#ifdef ESPOS_CONFIGURED_NETWORK_SERVICES
    features.network_services = true;
#endif
#ifdef ESPOS_CONFIGURED_MQTT
    features.mqtt = true;
#endif
#ifdef ESPOS_CONFIGURED_OPTIONAL_SERVICES
    services::configure(features);
#endif
    const auto services = 3 + int(features.display) + int(features.trace_capture) + int(features.storage) + int(features.trace_stream) +
        (profile == Profile::Full ? 2 : 0) + int(features.ui) + int(features.wifi) + int(features.sntp) + int(features.network_services) + int(features.mqtt) +
        int(features.settings)+int(features.diagnostics)+int(features.app_state)+int(features.http)+int(features.mdns)+int(features.ota)+int(features.outbox);
    aspect::AspectConfig config;
    config.memory.allocation = grasp::Placement::PreferExternal;
    config.memory.taskStack = grasp::Placement::Internal;
    config.stackSizeBytes = profile == Profile::Full || features.storage || features.wifi ? 16384 : 8192;
    config.maxNodes = static_cast<std::size_t>(services * 3 + 12);
    config.maxDependenciesPerNode = service_count+4;
    config.coreId = 0;
    config.priority = tskIDLE_PRIORITY + 1;
    config.taskName = "espos_startup";
    auto& controller = lifecycle();
    auto result = controller.init(config);
    if (!result) {
#ifdef ESPOS_START_KEYBOARD
        fail_boot_screen(result.message);
#endif
        return result;
    }
    controller.onChange([](aspect::AspectChange change) {
#ifdef ESPOS_START_KEYBOARD
        if (change.hasError && (change.isStarting || change.isBooting)) boot_failed = true;
        auto visual = change;
        if (visual.hasError && visual.nodeName) {
            const std::string_view node(visual.nodeName);
            for (std::size_t i = 0; i < service_count; ++i) {
                const auto service = static_cast<Service>(i);
                const std::string_view name(StartupPlan::name(service));
                if (node != name && node != StartupPlan::ready_name(service)) continue;
                const auto error = boot_plan.last_error(service);
                if (error != ESP_OK && error != ESP_ERR_NOT_FINISHED) visual.result.message = esp_err_to_name(error);
                break;
            }
        }
        boot_progress.observe(visual, lifecycle().getDiagnostics().readyCount);
        publish_boot_progress();
#endif
        if (change.hasError && change.isStopping) {
            bool builtin = false;
            for (std::size_t i = 0; change.nodeName && i < service_count; ++i)
                if (std::strcmp(change.nodeName, StartupPlan::name(static_cast<Service>(i))) == 0) builtin = true;
            if (!builtin) cleanup_failed = true;
        }
        if (change.hasError) ESP_LOGE(tag, "%s: %s", change.nodeName ? change.nodeName : "boot", change.result.message);
        else if (change.nodeName && change.message && std::strcmp(change.message, "service ready") == 0)
            ESP_LOGI(tag, "ESP_OS_SERVICE_READY: %s", change.nodeName);
    });
    controller.onReady([] {
#ifdef ESPOS_CONFIGURED_OPTIONAL_SERVICES
        services::applicationReady();
#endif
#ifdef ESPOS_START_KEYBOARD
        boot_failed = false; // Aspect may have accepted optional node failures.
        boot_progress.complete();
        publish_boot_progress();
        keyboard::finish_boot_screen();
#endif
        ESP_LOGI(tag, "ESP_OS_READY: Aspect %s startup complete", selected_profile == Profile::Full ? "full" : "minimal");
    });
    controller.onFailed([](aspect::AspectResult failure) {
#ifdef ESPOS_CONFIGURED_OPTIONAL_SERVICES
        services::applicationStopping();
#endif
#ifdef ESPOS_START_KEYBOARD
        fail_boot_screen(failure.message);
#endif
        ESP_LOGE(tag, "ESP_OS_STARTUP_FAILED: %s", failure.message);
        for (std::size_t i = 0; i < service_count; ++i) {
            const auto service = static_cast<Service>(i);
            const auto error = boot_plan.last_error(service), cleanup = boot_plan.cleanup_error(service);
            if (boot_plan.enabled(service) && error != ESP_OK && error != ESP_ERR_NOT_FINISHED)
                ESP_LOGE(tag, "%s startup: %s (0x%x)", StartupPlan::name(service), esp_err_to_name(error), unsigned(error));
            if (cleanup != ESP_OK)
                ESP_LOGE(tag, "%s cleanup: %s (0x%x)", StartupPlan::name(service), esp_err_to_name(cleanup), unsigned(cleanup));
        }
    });
    result = boot_plan.register_graph(controller, features, {nullptr, start_service, poll_service, stop_service});
    if (result) result = configure_application_startup(controller);
#ifdef ESPOS_START_KEYBOARD
    if (result) boot_progress.reset(controller.getDiagnostics().nodeCount);
#endif
    if (result) result = controller.start();
    if (!result) {
#ifdef ESPOS_START_KEYBOARD
        fail_boot_screen(result.message);
#endif
        (void)controller.end();
    }
    return result;
}
}
