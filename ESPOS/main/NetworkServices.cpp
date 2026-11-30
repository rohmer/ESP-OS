// ESPOS_NETWORK_SERVICES_STARTUP v1
#include "NetworkServices.h"
#include <algorithm>
#include <cstring>
#include <limits>

namespace espos::network_services {
namespace {
std::uint64_t after(std::uint64_t now,std::uint64_t delay) noexcept {
    return delay>std::numeric_limits<std::uint64_t>::max()-now?std::numeric_limits<std::uint64_t>::max():now+delay;
}
std::uint32_t grow(std::uint32_t& delay) noexcept {const auto old=delay;delay=std::min<std::uint32_t>(60000,delay*2);return old;}
bool text(std::string_view value,std::size_t maximum) noexcept {
    return !value.empty() && value.size()<=maximum && value.find('\0')==value.npos &&
        std::none_of(value.begin(),value.end(),[](unsigned char c){return c<32 || c==127;});
}
bool usable(const Network& n) noexcept {
    return n.usable && n.ipv4[0]!=0 && n.ipv4[0]<224 && n.interface_name[0] && n.interface_name.back()=='\0';
}
}
void hardware_uuid(std::span<const std::uint8_t,6> mac,std::span<char,37> output) noexcept {
    constexpr char prefix[]="4553504f-5300-8000-8000-";
    std::copy_n(prefix,24,output.begin());
    constexpr char digits[]="0123456789abcdef";
    for(std::size_t i=0;i<6;++i){output[24+i*2]=digits[mac[i]>>4];output[25+i*2]=digits[mac[i]&15];}
    // The custom prefix reserves 80 bits, with the final 48 bits from the MAC.
    output[36]='\0';
}
namespace detail {
esp_err_t Controller::begin(Settings settings) noexcept {
    if(!stopped())return ESP_ERR_INVALID_STATE;
    const auto& d=settings.ddns;const auto& u=settings.upnp;
    if((d.enabled && (!text(d.server,63) || !text(d.zone,254) || !text(d.hostname,254) || !d.port ||
        d.ttl_seconds>0x7fffffffU || d.refresh_seconds<1 || d.refresh_seconds>86400 ||
        !d.timeout_ms || d.timeout_ms>120000 || !d.allow_unsigned_updates)) ||
       (u.enabled && (!text(u.device_name,128) || !u.http_port || u.max_age_seconds<1800 || u.max_age_seconds>86400)))
        return ESP_ERR_INVALID_ARG;
    settings_=settings;network_={};ddns_network_={};status_={};status_.worker_ready=true;
    enabled_=true;upnp_owned_=upnp_retiring_=false;ddns_backoff_=upnp_backoff_=1000;
    status_.state=State::WaitingForIp;return ESP_OK;
}
void Controller::request_stop() noexcept {
    if(enabled_)status_.next_upnp_ms=0; // Cleanup gets one immediate attempt, even during a retry delay.
    enabled_=false;if(!stopped())status_.state=State::Stopping;
}
void Controller::retire_upnp(std::uint64_t now) noexcept {
    if(!upnp_owned_)return;
    if(now<status_.next_upnp_ms && upnp_retiring_)return;
    const auto result=backend_.stop_upnp();status_.upnp_error=result;status_.upnp_active=false;
    if(result==ESP_OK){upnp_owned_=upnp_retiring_=false;status_.next_upnp_ms=now;}
    else {upnp_retiring_=true;status_.next_upnp_ms=after(now,grow(upnp_backoff_));}
}
void Controller::step(std::uint64_t now,Network network) noexcept {
    if(stopped())return;
    network.usable=usable(network);
    if(!network.usable){network.ipv4={};network.interface_name={};}
    const bool changed=network!=network_;
    if(changed) {
        if(network_.usable || network.usable)++status_.reconnects;
        network_=network;status_.next_ddns_ms=now;status_.next_upnp_ms=now;
        ddns_backoff_=upnp_backoff_=1000;
        if(upnp_owned_)upnp_retiring_=true;
    }
    if(upnp_retiring_ || !enabled_ || !network_.usable)retire_upnp(now);
    if(status_.ddns_in_flight) {
        const auto result=backend_.poll_ddns();
        if(result!=ESP_ERR_NOT_FINISHED) {
            status_.ddns_in_flight=false;
            if(enabled_ && network_.usable && ddns_network_==network_) {
                status_.ddns_error=result;
                if(result==ESP_OK){++status_.ddns_successes;ddns_backoff_=1000;status_.next_ddns_ms=after(now,static_cast<std::uint64_t>(settings_.ddns.refresh_seconds)*1000);}
                else status_.next_ddns_ms=after(now,grow(ddns_backoff_));
            } else status_.next_ddns_ms=now; // Old-IP completion never delays the next address.
        }
    }
    if(!enabled_) {
        if(!upnp_owned_ && !status_.ddns_in_flight){status_.state=State::Stopped;status_.worker_ready=false;}
        return;
    }
    if(!network_.usable){status_.state=State::WaitingForIp;return;}
    if(settings_.upnp.enabled && !upnp_owned_ && now>=status_.next_upnp_ms) {
        upnp_owned_=true;++status_.upnp_starts;
        const auto result=backend_.start_upnp(settings_.upnp,network_,now);status_.upnp_error=result;
        if(result==ESP_OK){status_.upnp_active=true;upnp_backoff_=1000;}
        else {upnp_retiring_=true;retire_upnp(now);status_.upnp_error=result;status_.next_upnp_ms=after(now,grow(upnp_backoff_));}
    }
    if(status_.upnp_active) {
        const auto result=backend_.poll_upnp(now);
        if(result!=ESP_OK){status_.upnp_error=result;upnp_retiring_=true;retire_upnp(now);status_.upnp_error=result;status_.next_upnp_ms=after(now,grow(upnp_backoff_));}
    }
    if(settings_.ddns.enabled && !status_.ddns_in_flight && now>=status_.next_ddns_ms) {
        ++status_.ddns_attempts;
        const auto result=backend_.submit_ddns(settings_.ddns,network_);status_.ddns_error=result;
        if(result==ESP_OK){status_.ddns_in_flight=true;ddns_network_=network_;}
        else status_.next_ddns_ms=after(now,grow(ddns_backoff_));
    }
    status_.state=(status_.ddns_error!=ESP_OK || status_.upnp_error!=ESP_OK || upnp_retiring_)?State::Retrying:State::Running;
}
} // namespace detail
} // namespace espos::network_services

#if defined(ESP_PLATFORM) && defined(ESPOS_CONFIGURED_NETWORK_SERVICES)
#include "espos_network_services_config.h"
#include "WifiStartup.h"
#include <atomic>
#include <esp_event.h>
#include <esp_log.h>
#include <esp_mac.h>
#include <esp_netif.h>
#include <esp_random.h>
#include <esp_timer.h>
#include <esp_wifi.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#if ESPOS_DDNS_ENABLED
#include <ddns/Ddns.h>
#endif
#if ESPOS_UPNP_ENABLED
#include <Upnp.h>
#endif

namespace espos::network_services {
namespace {
constexpr char tag[]="network_services";
std::uint64_t now_ms() noexcept{return static_cast<std::uint64_t>(esp_timer_get_time()/1000);}
std::atomic<bool> requested{},retired{true};
std::atomic<esp_err_t> startup_status{ESP_ERR_INVALID_STATE};
std::atomic<std::uint32_t> network_generation{};
std::atomic<esp_netif_t*> watched_netif{};
portMUX_TYPE snapshot_lock=portMUX_INITIALIZER_UNLOCKED;
Snapshot published{};
constexpr std::size_t network_stack_bytes=6144;
alignas(portBYTE_ALIGNMENT) StackType_t network_stack[network_stack_bytes/sizeof(StackType_t)];
StaticTask_t network_control;TaskHandle_t network_task{};

class EspBackend final:public detail::Backend {
    esp_event_handler_instance_t ip_handler_{},disconnect_handler_{};
#if ESPOS_DDNS_ENABLED
    struct Job {DdnsSettings settings{};Network network{};} job_{};
    enum class JobState:std::uint8_t{Idle,Queued,Running,Complete};
    std::atomic<JobState> job_state_{JobState::Idle};
    std::atomic<esp_err_t> job_result_{ESP_OK};
    std::atomic<bool> ddns_entered_{};
    static constexpr std::size_t ddns_stack_bytes=8192;
    alignas(portBYTE_ALIGNMENT) StackType_t ddns_stack_[ddns_stack_bytes/sizeof(StackType_t)];
    StaticTask_t ddns_control_{};TaskHandle_t ddns_task_{};
    ddns::SocketTransport ddns_transport_;
    ddns::Client ddns_client_{ddns_transport_};
    static void dns_task(void* context) noexcept {
        auto& owner=*static_cast<EspBackend*>(context);owner.ddns_entered_.store(true);
        for(;;){
            ulTaskNotifyTake(pdTRUE,portMAX_DELAY);
            if(owner.job_state_.load()!=JobState::Queued)continue;
            owner.job_state_=JobState::Running;
            const auto& job=owner.job_;ddns::Config config;
            config.server.port=job.settings.port;
            config.zone=job.settings.zone;config.ttlSeconds=job.settings.ttl_seconds;
            config.timeoutMs=job.settings.timeout_ms;config.protocol=job.settings.tcp?ddns::Protocol::Tcp:ddns::Protocol::Udp;
            config.allowUnsignedUpdates=job.settings.allow_unsigned_updates;
            ddns::Result result{ddns::Error::InvalidAddress};
            if(ddns::parseAddress(job.settings.server,config.server.address)) {
                ddns::Update update;update.hostname=job.settings.hostname;update.ipv4.action=ddns::Action::Replace;
                update.ipv4.address.family=ddns::Family::IPv4;
                std::copy(job.network.ipv4.begin(),job.network.ipv4.end(),update.ipv4.address.bytes.begin());
                result=owner.ddns_client_.publish(config,update);
            }
            const auto error=result?ESP_OK:result.error==ddns::Error::Timeout?ESP_ERR_TIMEOUT:ESP_FAIL;
            owner.job_result_=error;owner.job_state_=JobState::Complete;
            if(result)ESP_LOGI(tag,"ESP_OS_DDNS_UPDATED: A record refreshed");
            else ESP_LOGW(tag,"DDNS attempt failed: %.*s (rcode=%u); retry scheduled",
                static_cast<int>(ddns::errorName(result.error).size()),ddns::errorName(result.error).data(),result.rcode);
        }
    }
#endif
#if ESPOS_UPNP_ENABLED
    upnp::UdpSocket upnp_socket_;
    upnp::Device upnp_device_;
    upnp::DescriptionServer description_;
    std::array<char,37> uuid_{};
#endif
    static void event(void*,esp_event_base_t base,std::int32_t id,void* payload) noexcept {
        if(base==WIFI_EVENT && id==WIFI_EVENT_STA_DISCONNECTED)++network_generation;
        else if(base==IP_EVENT && (id==IP_EVENT_STA_GOT_IP || id==IP_EVENT_STA_LOST_IP)) {
            const auto* data=static_cast<const ip_event_got_ip_t*>(payload);
            if(data && data->esp_netif==watched_netif.load())++network_generation;
        }
    }
public:
    esp_err_t initialize() noexcept {
        watched_netif=esp_netif_get_handle_from_ifkey("WIFI_STA_DEF");
        if(!ip_handler_) {
            const auto result=esp_event_handler_instance_register(IP_EVENT,ESP_EVENT_ANY_ID,event,nullptr,&ip_handler_);
            if(result!=ESP_OK)return result;
        }
        if(!disconnect_handler_) {
            const auto result=esp_event_handler_instance_register(WIFI_EVENT,WIFI_EVENT_STA_DISCONNECTED,event,nullptr,&disconnect_handler_);
            if(result!=ESP_OK)return result;
        }
#if ESPOS_UPNP_ENABLED
        std::array<std::uint8_t,6> mac{};const auto read=esp_read_mac(mac.data(),ESP_MAC_WIFI_STA);
        if(read!=ESP_OK)return read;
        hardware_uuid(mac,uuid_);
#endif
#if ESPOS_DDNS_ENABLED
        if(!ddns_task_) {
            ddns_task_=xTaskCreateStaticPinnedToCore(dns_task,"espos_ddns",sizeof(ddns_stack_),this,
                tskIDLE_PRIORITY+1,ddns_stack_,&ddns_control_,0);
            if(!ddns_task_)return ESP_ERR_NO_MEM;
        }
        if(!ddns_entered_.load())return ESP_ERR_NOT_FINISHED;
#endif
        return ESP_OK;
    }
    Network network() noexcept {
        Network result;result.generation=network_generation.load();
        if(!startup::wifi_station_has_ip())return result;
        auto* netif=watched_netif.load();esp_netif_ip_info_t address{};
        if(!netif || !esp_netif_is_netif_up(netif) || esp_netif_get_ip_info(netif,&address)!=ESP_OK ||
            esp_netif_get_netif_impl_name(netif,result.interface_name.data())!=ESP_OK)return result;
        std::memcpy(result.ipv4.data(),&address.ip.addr,4);result.usable=address.ip.addr!=0;
        return result;
    }
    esp_err_t shutdown() noexcept {
        esp_err_t first=ESP_OK;
        if(disconnect_handler_){const auto result=esp_event_handler_instance_unregister(WIFI_EVENT,WIFI_EVENT_STA_DISCONNECTED,disconnect_handler_);
            if(result==ESP_OK)disconnect_handler_=nullptr;else first=result;}
        if(ip_handler_){const auto result=esp_event_handler_instance_unregister(IP_EVENT,ESP_EVENT_ANY_ID,ip_handler_);
            if(result==ESP_OK)ip_handler_=nullptr;else if(first==ESP_OK)first=result;}
        if(first==ESP_OK)watched_netif=nullptr;
        return first;
    }
    esp_err_t submit_ddns(const DdnsSettings& settings,const Network& network) noexcept override {
#if ESPOS_DDNS_ENABLED
        if(job_state_.load()!=JobState::Idle)return ESP_ERR_INVALID_STATE;
        job_={settings,network};job_result_=ESP_ERR_NOT_FINISHED;job_state_=JobState::Queued;xTaskNotifyGive(ddns_task_);return ESP_OK;
#else
        (void)settings;(void)network;return ESP_ERR_NOT_SUPPORTED;
#endif
    }
    esp_err_t poll_ddns() noexcept override {
#if ESPOS_DDNS_ENABLED
        if(job_state_.load()!=JobState::Complete)return ESP_ERR_NOT_FINISHED;
        const auto result=job_result_.load();job_state_=JobState::Idle;return result;
#else
        return ESP_ERR_NOT_SUPPORTED;
#endif
    }
    esp_err_t start_upnp(const UpnpSettings& settings,const Network& network,std::uint64_t now) noexcept override {
#if ESPOS_UPNP_ENABLED
        std::array<char,256> location{};std::size_t bytes{};
        auto result=upnp::makeLocation({network.ipv4,settings.http_port},location,bytes);
        if(result)result=description_.start({uuid_.data(),settings.device_name,"ESP-OS","ESP-OS Basic Device"},
            {settings.http_port,network.interface_name.data()});
        if(result)result=upnp_socket_.open({network.ipv4,1900,true});
        if(result)result=upnp_device_.start(upnp_socket_,{uuid_.data(),{location.data(),bytes},settings.max_age_seconds},now,esp_random());
        if(!result){ESP_LOGW(tag,"UPnP start failed: %s; retry scheduled",result.message);return ESP_FAIL;}
        ESP_LOGI(tag,"ESP_OS_UPNP_READY: %s",location.data());return ESP_OK;
#else
        (void)settings;(void)network;(void)now;return ESP_ERR_NOT_SUPPORTED;
#endif
    }
    esp_err_t poll_upnp(std::uint64_t now) noexcept override {
#if ESPOS_UPNP_ENABLED
        const auto result=upnp_device_.poll(now);return result?ESP_OK:ESP_FAIL;
#else
        (void)now;return ESP_ERR_NOT_SUPPORTED;
#endif
    }
    esp_err_t stop_upnp() noexcept override {
#if ESPOS_UPNP_ENABLED
        // Byebye is best effort if the interface is already down. The socket
        // and protocol can always be retired; failed HTTP shutdown is retained.
        const auto notify=upnp_device_.stop();if(!notify)ESP_LOGW(tag,"UPnP withdrawal: %s",notify.message);
        upnp_socket_.close();const auto result=description_.stop();
        if(!result){ESP_LOGW(tag,"UPnP HTTP cleanup retained: %s",result.message);return ESP_FAIL;}
#endif
        return ESP_OK;
    }
} backend;
detail::Controller controller{backend};
Settings configured_settings() noexcept {
    Settings result;
    result.ddns={ESPOS_DDNS_ENABLED,ESPOS_DDNS_SERVER,ESPOS_DDNS_ZONE,ESPOS_DDNS_HOSTNAME,ESPOS_DDNS_PORT,
        ESPOS_DDNS_TTL_SECONDS,ESPOS_DDNS_REFRESH_SECONDS,ESPOS_DDNS_TIMEOUT_MS,ESPOS_DDNS_PROTOCOL==1,ESPOS_DDNS_ALLOW_UNSIGNED_UPDATES};
    result.upnp={ESPOS_UPNP_ENABLED,ESPOS_UPNP_DEVICE_NAME,ESPOS_UPNP_HTTP_PORT,ESPOS_UPNP_MAX_AGE_SECONDS};
    return result;
}
void publish() noexcept {
    const auto current=controller.snapshot();portENTER_CRITICAL(&snapshot_lock);published=current;portEXIT_CRITICAL(&snapshot_lock);
}
void run(void*) noexcept {
    bool initialized=false,started=false;
    for(;;) {
        if(requested.load()) {
            if(!initialized){const auto result=backend.initialize();
                if(result==ESP_ERR_NOT_FINISHED){vTaskDelay(1);continue;}
                if(result!=ESP_OK){startup_status=result;requested=false;continue;}
                initialized=true;}
            if(!started){const auto result=controller.begin(configured_settings());
                if(result!=ESP_OK){startup_status=result;requested=false;continue;}
                started=true;startup_status=ESP_OK;ESP_LOGI(tag,"ESP_OS_NETWORK_SERVICES_READY: background workers running");}
            controller.step(now_ms(),backend.network());publish();
        } else {
            if(started){controller.request_stop();controller.step(now_ms(),backend.network());publish();}
            if(!started || controller.stopped()) {
                const auto result=backend.shutdown();
                if(result==ESP_OK){initialized=started=false;retired=true;ulTaskNotifyTake(pdTRUE,portMAX_DELAY);continue;}
                ESP_LOGW(tag,"Network event cleanup retained: %s",esp_err_to_name(result));
                vTaskDelay(pdMS_TO_TICKS(1000)?pdMS_TO_TICKS(1000):1);
            }
        }
        ulTaskNotifyTake(pdTRUE,pdMS_TO_TICKS(10)?pdMS_TO_TICKS(10):1);
    }
}
}
esp_err_t begin() noexcept {
    if(requested.load())return ESP_OK;
    if(!retired.load())return ESP_ERR_INVALID_STATE;
    retired=false;startup_status=ESP_ERR_NOT_FINISHED;requested=true;
    if(!network_task){network_task=xTaskCreateStaticPinnedToCore(run,"espos_network",sizeof(network_stack),nullptr,
        tskIDLE_PRIORITY+1,network_stack,&network_control,0);
        if(!network_task){requested=false;retired=true;startup_status=ESP_ERR_NO_MEM;return ESP_ERR_NO_MEM;}}
    xTaskNotifyGive(network_task);return ESP_OK;
}
esp_err_t poll() noexcept {return startup_status.load();}
esp_err_t stop(std::uint32_t timeout_ms) noexcept {
    requested=false;if(network_task)xTaskNotifyGive(network_task);
    const auto deadline=after(now_ms(),timeout_ms);
    while(!retired.load()) {if(now_ms()>=deadline)return ESP_ERR_TIMEOUT;vTaskDelay(1);}
    startup_status=ESP_ERR_INVALID_STATE;return ESP_OK;
}
Snapshot snapshot() noexcept {portENTER_CRITICAL(&snapshot_lock);const auto result=published;portEXIT_CRITICAL(&snapshot_lock);return result;}
} // namespace espos::network_services
#endif
