// ESPOS_MQTT_STARTUP v1
#include "MqttStartup.h"
#include <algorithm>
#include <limits>

namespace espos::mqtt_startup {
namespace {
std::uint64_t after(std::uint64_t now,std::uint64_t delay)noexcept {
    return delay>std::numeric_limits<std::uint64_t>::max()-now?std::numeric_limits<std::uint64_t>::max():now+delay;
}
bool text(std::string_view value,std::size_t limit,bool required=false)noexcept {
    return (!required||!value.empty()) && value.size()<=limit && value.find('\0')==value.npos &&
        value.find_first_of("\r\n")==value.npos;
}
bool link_equal(const Network& a,const Network& b)noexcept{return a.usable==b.usable && a.ipv4==b.ipv4 && a.generation==b.generation;}
}
void hardware_client_id(std::span<const std::uint8_t,6> mac,std::span<char,20> output)noexcept {
    constexpr char prefix[]="esp-os-",digits[]="0123456789abcdef";
    std::copy_n(prefix,7,output.begin());
    for(std::size_t i=0;i<6;++i){output[7+i*2]=digits[mac[i]>>4];output[8+i*2]=digits[mac[i]&15];}
    output[19]='\0';
}
namespace detail {
esp_err_t Controller::begin(Settings settings)noexcept {
    if(!stopped())return ESP_ERR_INVALID_STATE;
    if(!text(settings.host,253,true) || !settings.port || !text(settings.client_id,128) ||
       !text(settings.username,128) || !text(settings.password,1024) ||
       (!settings.password.empty() && settings.username.empty()) ||
       !settings.connect_timeout_ms || settings.connect_timeout_ms>120000 ||
       !settings.keepalive_seconds || !settings.retry_seconds || settings.retry_seconds>3600 || !settings.poll_interval_ms || settings.poll_interval_ms>1000 ||
       (settings.tls && (!text(settings.server_name,253,true) || settings.ca_pem.empty() || settings.ca_pem.size()>16384 || settings.ca_pem.find('\0')!=settings.ca_pem.npos)) ||
       (!settings.tls && (!settings.username.empty()||!settings.password.empty()) && !settings.allow_plaintext_credentials))return ESP_ERR_INVALID_ARG;
    settings_=settings;status_={};network_={};enabled_=true;owned_=retiring_=joined_=seen_connection_=false;
    backoff_ms_=settings.retry_seconds*1000;status_.worker_ready=true;status_.state=State::WaitingForIp;return ESP_OK;
}
void Controller::request_stop()noexcept{enabled_=false;if(!stopped())status_.state=State::Stopping;}
void Controller::retry(std::uint64_t now,esp_err_t error)noexcept {
    status_.last_error=error;status_.next_attempt_ms=after(now,backoff_ms_);
    backoff_ms_=std::min<std::uint32_t>(std::max<std::uint32_t>(60000,settings_.retry_seconds*1000),backoff_ms_*2);
}
void Controller::retire(std::uint64_t now)noexcept {
    if(!owned_)return;
    retiring_=true;
    if(!joined_) {
        const auto result=backend_.join_agent();
        if(result!=ESP_OK){if(result!=ESP_ERR_TIMEOUT && result!=ESP_ERR_NOT_FINISHED)status_.last_error=result;return;}
        joined_=true;
    }
    const auto closed=backend_.close_client_transport();
    if(closed!=ESP_OK){status_.last_error=closed;return;}
    owned_=retiring_=joined_=false;status_.agent_owned=false;
    if(!enabled_){status_.worker_ready=false;status_.state=State::Stopped;}
    else if(status_.next_attempt_ms<now)status_.next_attempt_ms=now;
}
void Controller::step(std::uint64_t now,Network network)noexcept {
    if(stopped())return;
    network.usable=network.usable && network.ipv4[0]!=0 && network.ipv4[0]<224;
    if(!network.usable)network.ipv4={};
    const bool changed=!link_equal(network,network_);network_=network;
    if(changed){status_.next_attempt_ms=now;backoff_ms_=settings_.retry_seconds*1000;if(owned_)retiring_=true;}
    if(owned_ && !retiring_ && !backend_.agent_connected()){retiring_=true;retry(now,ESP_FAIL);}
    if(owned_ && (!enabled_ || !network_.usable || retiring_))retire(now);
    if(!enabled_) {
        if(!owned_){status_.state=State::Stopped;status_.worker_ready=false;}
        return;
    }
    if(owned_){status_.state=retiring_?State::Stopping:State::Connected;return;}
    if(!network_.usable){status_.state=State::WaitingForIp;return;}
    if(settings_.tls && !network_.clock_ready){status_.state=State::WaitingForTime;return;}
    if(now<status_.next_attempt_ms){status_.state=State::Retrying;return;}
    status_.state=State::Connecting;++status_.attempts;owned_=true;status_.agent_owned=true;
    const auto result=backend_.connect(settings_,network_);
    const auto completed=std::max(now,backend_.completion_time_ms());
    if(result==ESP_OK) {
        ++status_.connections;if(seen_connection_)++status_.reconnects;seen_connection_=true;
        backoff_ms_=settings_.retry_seconds*1000;status_.last_error=ESP_OK;status_.state=State::Connected;
    } else {retry(completed,result);retire(completed);status_.state=owned_?State::Stopping:State::Retrying;}
}
}
}

#if defined(ESP_PLATFORM) && defined(ESPOS_CONFIGURED_MQTT)
#include "espos_mqtt_config.h"
#include "WifiStartup.h"
#ifdef ESPOS_CONFIGURED_OPTIONAL_SERVICES
#include "OptionalServices.h"
#endif
#include <mqtt/NativeTransport.h>
#include <mqtt/Resolver.h>
#include <atomic>
#include <cstring>
#include <ctime>
#include <esp_event.h>
#include <esp_log.h>
#include <esp_mac.h>
#include <esp_netif.h>
#include <esp_timer.h>
#include <esp_wifi.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

namespace espos::mqtt_startup {
__attribute__((weak)) void on_message(const mqtt::Message&)noexcept{}
__attribute__((weak)) void on_completion(const mqtt_agent::Completion&)noexcept{}
namespace {
constexpr char tag[]="mqtt_startup";
std::atomic<bool> requested{},retired{true};
std::atomic<bool> reloadRequested{};
std::atomic<esp_err_t> readiness{ESP_ERR_INVALID_STATE};
std::atomic<std::uint32_t> generation{};
std::atomic<esp_netif_t*> station{};
thread_local bool in_callback{};
portMUX_TYPE status_lock=portMUX_INITIALIZER_UNLOCKED;
Snapshot published{};
constexpr std::size_t manager_stack_bytes=12288;
alignas(portBYTE_ALIGNMENT) StackType_t manager_stack[manager_stack_bytes/sizeof(StackType_t)];
StaticTask_t manager_control;std::atomic<TaskHandle_t> manager_task{};
std::uint64_t now_ms()noexcept{return static_cast<std::uint64_t>(esp_timer_get_time()/1000);}
void publish()noexcept;
esp_err_t map(mqtt::Result result)noexcept{return result?ESP_OK:result.error==mqtt::Error::Timeout?ESP_ERR_TIMEOUT:ESP_FAIL;}
class EspBackend final:public detail::Backend {
    esp_event_handler_instance_t ip_handler_{},disconnect_handler_{};
    // Reverse destruction order would retire Agent before Client/Transport;
    // normal firmware lifetime uses explicit retained cleanup instead.
    mqtt::NativeTransport transport_;
    mqtt::Client client_;
    mqtt_agent::Agent agent_;
    std::array<char,20> client_id_{};
    static void event(void*,esp_event_base_t base,std::int32_t id,void* payload)noexcept {
        auto kind=detail::LinkEvent::Other;
        if(base==WIFI_EVENT && id==WIFI_EVENT_STA_DISCONNECTED)kind=detail::LinkEvent::Disconnected;
        // Do not require a payload for the station lost-IP event. SDK6.1.1
        // currently posts a netif-bearing struct, but the event ID is sufficient
        // and keeps cancellation correct for a NULL/platform-specific payload.
        else if(base==IP_EVENT && id==IP_EVENT_STA_LOST_IP)kind=detail::LinkEvent::LostIp;
        else if(base==IP_EVENT && id==IP_EVENT_STA_GOT_IP)kind=detail::LinkEvent::GotIp;
        (void)detail::observe_station_event<ip_event_got_ip_t>(generation,kind,payload,station.load());
    }
    static void message(void*,const mqtt::Message& incoming)noexcept{in_callback=true;
#ifdef ESPOS_CONFIGURED_OPTIONAL_SERVICES
        services::mqttMessage(incoming);
#endif
        on_message(incoming);in_callback=false;}
    static void completion(void*,const mqtt_agent::Completion& done)noexcept{in_callback=true;
#ifdef ESPOS_CONFIGURED_OPTIONAL_SERVICES
        services::mqttCompletion(done);
#endif
        on_completion(done);in_callback=false;}
public:
    mqtt_agent::Agent& agent()noexcept{return agent_;}
    esp_err_t initialize()noexcept {
        station=esp_netif_get_handle_from_ifkey("WIFI_STA_DEF");
        if(!ip_handler_){const auto result=esp_event_handler_instance_register(IP_EVENT,ESP_EVENT_ANY_ID,event,nullptr,&ip_handler_);if(result!=ESP_OK)return result;}
        if(!disconnect_handler_){const auto result=esp_event_handler_instance_register(WIFI_EVENT,WIFI_EVENT_STA_DISCONNECTED,event,nullptr,&disconnect_handler_);if(result!=ESP_OK)return result;}
        std::array<std::uint8_t,6> mac{};const auto result=esp_read_mac(mac.data(),ESP_MAC_WIFI_STA);
        if(result!=ESP_OK)return result;
        hardware_client_id(mac,client_id_);return ESP_OK;
    }
    Network network()noexcept {
        Network result;result.generation=generation.load();result.clock_ready=std::time(nullptr)>=1577836800;
        if(!startup::wifi_station_has_ip())return result;
        auto* netif=station.load();esp_netif_ip_info_t info{};
        if(!netif || !esp_netif_is_netif_up(netif) || esp_netif_get_ip_info(netif,&info)!=ESP_OK)return result;
        std::memcpy(result.ipv4.data(),&info.ip.addr,4);result.usable=info.ip.addr!=0;return result;
    }
    esp_err_t shutdown()noexcept {
        esp_err_t first=ESP_OK;
        if(disconnect_handler_){const auto result=esp_event_handler_instance_unregister(WIFI_EVENT,WIFI_EVENT_STA_DISCONNECTED,disconnect_handler_);
            if(result==ESP_OK)disconnect_handler_=nullptr;else first=result;}
        if(ip_handler_){const auto result=esp_event_handler_instance_unregister(IP_EVENT,ESP_EVENT_ANY_ID,ip_handler_);
            if(result==ESP_OK)ip_handler_=nullptr;else if(first==ESP_OK)first=result;}
        if(first==ESP_OK)station=nullptr;
        return first;
    }
    esp_err_t connect(const Settings& settings,const Network& link)noexcept override {
        publish(); // Make Connecting visible before bounded resolver/TLS work.
        mqtt::ResolvedAddress resolved;
        auto result=mqtt::resolveBrokerAddress(settings.host,resolved,settings.connect_timeout_ms);
        if(!result){ESP_LOGW(tag,"MQTT resolution failed (%u); retry scheduled",static_cast<unsigned>(result.error));return map(result);}
        if(!requested.load() || generation.load()!=link.generation || !startup::wifi_station_has_ip())return ESP_ERR_INVALID_STATE;
        mqtt::NativeTransportOptions transport;
        transport.address=resolved.text.data();transport.port=settings.port;
        transport.security=settings.tls?mqtt::Security::Tls:mqtt::Security::Plaintext;
        transport.serverName=settings.server_name;transport.caCertificatePem=settings.ca_pem;transport.connectTimeoutMs=settings.connect_timeout_ms;
        result=transport_.open(transport);
        if(!result){ESP_LOGW(tag,"MQTT transport failed (%u); retry scheduled",static_cast<unsigned>(result.error));return map(result);}
        if(!requested.load() || generation.load()!=link.generation || !startup::wifi_station_has_ip())return ESP_ERR_INVALID_STATE;
        mqtt::ConnectOptions session;
        session.clientId=settings.client_id.empty()?std::string_view(client_id_.data()):settings.client_id;
        session.username=settings.username;session.password=settings.password;session.keepAliveSeconds=settings.keepalive_seconds;
        session.timeoutMs=settings.connect_timeout_ms;session.allowPlaintextCredentials=settings.allow_plaintext_credentials;
        result=client_.connect(transport_,session,message);
        if(!result){ESP_LOGW(tag,"MQTT CONNECT failed (%u); retry scheduled",static_cast<unsigned>(result.error));return map(result);}
        if(!requested.load() || generation.load()!=link.generation || !startup::wifi_station_has_ip())return ESP_ERR_INVALID_STATE;
        mqtt_agent::Config config;config.pollIntervalMs=settings.poll_interval_ms;config.completion=completion;
        const auto started=agent_.start(client_,config);
        if(!started){ESP_LOGW(tag,"MQTT Agent start failed (%u); retry scheduled",static_cast<unsigned>(started.error));return ESP_FAIL;}
        ESP_LOGI(tag,"ESP_OS_MQTT_CONNECTED: configured Agent owns session");return ESP_OK;
    }
    bool agent_connected()noexcept override{const auto status=agent_.status();return status.state==mqtt_agent::State::Running && status.connected;}
    std::uint64_t completion_time_ms()noexcept override{return now_ms();}
    esp_err_t join_agent()noexcept override {
        const auto result=agent_.stop(0);
        return result?ESP_OK:result.error==mqtt_agent::Error::Timeout?ESP_ERR_TIMEOUT:ESP_FAIL;
    }
    esp_err_t close_client_transport()noexcept override {
        // Agent stop/join/release MUST succeed before accessing its borrowed Client.
#ifdef ESPOS_CONFIGURED_OPTIONAL_SERVICES
        services::mqttRetired();
#endif
        if(client_.connected())(void)client_.disconnect(1000);
        if(client_.connected())return ESP_ERR_INVALID_STATE;
        transport_.close();return ESP_OK;
    }
} backend;
detail::Controller controller{backend};
Settings settings()noexcept {
    Settings config;
    config.host=ESPOS_MQTT_HOST;config.client_id=ESPOS_MQTT_CLIENT_ID;config.username=ESPOS_MQTT_USERNAME;config.password=ESPOS_MQTT_PASSWORD;
    config.server_name=ESPOS_MQTT_SERVER_NAME;config.ca_pem=ESPOS_MQTT_CA_PEM;config.port=ESPOS_MQTT_PORT;
    config.keepalive_seconds=ESPOS_MQTT_KEEPALIVE_SECONDS;config.connect_timeout_ms=ESPOS_MQTT_CONNECT_TIMEOUT_MS;
    config.retry_seconds=ESPOS_MQTT_RETRY_SECONDS;config.poll_interval_ms=ESPOS_MQTT_POLL_INTERVAL_MS;
    config.tls=ESPOS_MQTT_TLS;config.allow_plaintext_credentials=ESPOS_MQTT_ALLOW_PLAINTEXT_CREDENTIALS;
#ifdef ESPOS_CONFIGURED_OPTIONAL_SERVICES
    services::mqttConfiguration(config);
#endif
    return config;
}
void publish()noexcept{const auto current=controller.snapshot();portENTER_CRITICAL(&status_lock);published=current;portEXIT_CRITICAL(&status_lock);}
void manager(void*)noexcept {
    bool initialized=false,started=false;
    for(;;) {
        if(requested.load()) {
            if(reloadRequested.load()&&started){controller.request_stop();controller.step(now_ms(),backend.network());publish();
                if(controller.stopped()){started=false;reloadRequested=false;}ulTaskNotifyTake(pdTRUE,pdMS_TO_TICKS(20)?pdMS_TO_TICKS(20):1);continue;}
            if(!initialized){const auto result=backend.initialize();if(result!=ESP_OK){readiness=result;requested=false;continue;}initialized=true;}
            if(!started){const auto result=controller.begin(settings());if(result!=ESP_OK){readiness=result;requested=false;continue;}
                started=true;publish();readiness=ESP_OK;ESP_LOGI(tag,"ESP_OS_MQTT_WORKER_READY: background manager running");}
            controller.step(now_ms(),backend.network());publish();
        } else {
            if(started){controller.request_stop();controller.step(now_ms(),backend.network());publish();}
            if(!started || controller.stopped()) {
                const auto result=backend.shutdown();
                if(result==ESP_OK){initialized=started=false;retired=true;ulTaskNotifyTake(pdTRUE,portMAX_DELAY);continue;}
                ESP_LOGW(tag,"MQTT event cleanup retained: %s",esp_err_to_name(result));
                vTaskDelay(pdMS_TO_TICKS(1000)?pdMS_TO_TICKS(1000):1);
            }
        }
        ulTaskNotifyTake(pdTRUE,pdMS_TO_TICKS(20)?pdMS_TO_TICKS(20):1);
    }
}
}
esp_err_t begin()noexcept {
    if(requested.load())return ESP_OK;
    if(!retired.load())return ESP_ERR_INVALID_STATE;
    retired=false;readiness=ESP_ERR_NOT_FINISHED;requested=true;
    auto task=manager_task.load();
    if(!task){task=xTaskCreateStaticPinnedToCore(manager,"espos_mqtt",sizeof(manager_stack),nullptr,
        tskIDLE_PRIORITY+1,manager_stack,&manager_control,0);
        if(!task){requested=false;retired=true;readiness=ESP_ERR_NO_MEM;return ESP_ERR_NO_MEM;}
        manager_task.store(task);}
    xTaskNotifyGive(task);return ESP_OK;
}
esp_err_t poll()noexcept{return readiness.load();}
void request_stop()noexcept{requested=false;const auto task=manager_task.load();if(task)xTaskNotifyGive(task);}
void request_reload()noexcept{reloadRequested=true;const auto task=manager_task.load();if(task)xTaskNotifyGive(task);}
esp_err_t stop(std::uint32_t timeout_ms)noexcept {
    if(in_callback || xTaskGetCurrentTaskHandle()==manager_task.load())return ESP_ERR_INVALID_STATE;
    request_stop();const auto deadline=after(now_ms(),timeout_ms);
    while(!retired.load()){if(now_ms()>=deadline)return ESP_ERR_TIMEOUT;vTaskDelay(1);}
    readiness=ESP_ERR_INVALID_STATE;return ESP_OK;
}
Snapshot snapshot()noexcept{portENTER_CRITICAL(&status_lock);const auto status=published;portEXIT_CRITICAL(&status_lock);return status;}
mqtt_agent::Agent& configured_mqtt_agent()noexcept{return backend.agent();}
}
#endif
