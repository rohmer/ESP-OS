#include "ProjectCreatorUI.h"
#include "ServiceConfiguration.h"
#include <charconv>
#include <stdexcept>
namespace espos::creator {
namespace {
void checked(lv_obj_t* field, bool value) { if (value) lv_obj_add_state(field,LV_STATE_CHECKED); else lv_obj_remove_state(field,LV_STATE_CHECKED); }
lv_obj_t* label(lv_obj_t* parent,const char* text,const lv_font_t* font=&lv_font_montserrat_14) {
    auto* o=lv_label_create(parent); lv_label_set_text(o,text); lv_obj_set_width(o,LV_PCT(100));
    lv_obj_set_style_text_font(o,font,0); lv_obj_set_style_text_color(o,lv_color_hex(0x17283e),0); return o;
}
lv_obj_t* group(lv_obj_t* parent,lv_flex_flow_t flow) {
    auto* o=lv_obj_create(parent); lv_obj_remove_style_all(o); lv_obj_set_size(o,LV_PCT(100),LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(o,flow); lv_obj_set_style_pad_row(o,10,0); lv_obj_set_style_pad_column(o,14,0); lv_obj_set_scrollable(o,false); return o;
}
}
void ProjectCreatorUI::build_services() {
    services_tab_=lv_tabview_add_tab(tabs_,"Services");
    lv_obj_set_flex_flow(services_tab_,LV_FLEX_FLOW_COLUMN); lv_obj_set_style_pad_all(services_tab_,16,0); lv_obj_set_style_pad_row(services_tab_,12,0);
    label(services_tab_,"Device services",&lv_font_montserrat_20);
    label(services_tab_,"Configure startup and limits for components selected in Libraries.");
    service_pages_=lv_tabview_create(services_tab_); lv_tabview_set_tab_bar_size(service_pages_,36);
    lv_obj_set_size(service_pages_,LV_PCT(100),0); lv_obj_set_flex_grow(service_pages_,1);
    lv_obj_set_style_text_font(lv_tabview_get_tab_bar(service_pages_),&lv_font_montserrat_14,0);
    const char* titles[]={"OTA","Settings","Diagnostics","State","mDNS","HTTP","Outbox"};
    const char* notes[]={
        "Downloads start on an explicit application or authenticated administration request. Declare the actual flash size; two update slots preserve data partitions. Signed updates require the corresponding ESP-IDF signing configuration.",
        "Settings use a versioned NVS store. Encryption must be provisioned by the device owner before enabling the encryption requirement; this option never formats or erases NVS.",
        "Metrics include heap, reset and task health. Watchdog timeout 0 leaves watchdog policy to your application. Flash core dumps reserve 64 KiB; the flash size field on the OTA page also applies when updates are disabled.",
        "A bounded dispatcher delivers application changes to registered consumers. UI subscriptions use the display task adapter, keeping LVGL work on its owning task.",
        "The hostname resolves as hostname.local after Wi-Fi receives an IP address. Only listening local services are advertised; an outbound MQTT broker connection is not a local MQTT server.",
        "The optional server requires a private administrator token file (32 to 96 ASCII bytes without spaces). HTTP sends bearer credentials over the LAN; enable HTTPS with a certificate and key when transport confidentiality is needed. Client streaming APIs remain available without starting a server.",
        "Automatic draining requires a configured FAT mount and automatic MQTTAgent. Caller-started mode supports an application-mounted filesystem. QoS 1 delivery can repeat after power loss; subscribers should deduplicate application message IDs."};
    const auto checkbox=[&](lv_obj_t* p,const char* caption) {
        auto* o=lv_checkbox_create(p); lv_checkbox_set_text(o,caption); lv_obj_set_style_text_font(o,&lv_font_montserrat_14,0);
        lv_obj_add_event_cb(o,service_changed,LV_EVENT_VALUE_CHANGED,this); controls_.push_back(o); lv_group_add_obj(input_group_,o); return o;
    };
    const auto field=[&](lv_obj_t* p,const char* caption,bool numeric) {
        auto* c=group(p,LV_FLEX_FLOW_COLUMN); lv_obj_set_width(c,LV_PCT(47)); label(c,caption);
        auto* o=lv_textarea_create(c); lv_textarea_set_one_line(o,true); lv_textarea_set_max_length(o,numeric?10:1024);
        if(numeric) lv_textarea_set_accepted_chars(o,"0123456789");
        lv_obj_set_size(o,LV_PCT(100),40); lv_obj_set_style_pad_all(o,8,0); lv_obj_set_style_text_font(o,&lv_font_montserrat_14,0);
        lv_obj_add_event_cb(o,service_changed,LV_EVENT_VALUE_CHANGED,this); lv_obj_add_event_cb(o,textarea_focus,LV_EVENT_FOCUSED,this);
        controls_.push_back(o); lv_group_add_obj(input_group_,o); return o;
    };
    for(std::size_t n=0;n<detail::service_libraries.size();++n) {
        const auto& lib=detail::service_libraries[n]; auto* page=lv_tabview_add_tab(service_pages_,titles[n]);
        lv_obj_set_flex_flow(page,LV_FLEX_FLOW_COLUMN); lv_obj_set_style_pad_all(page,12,0); lv_obj_set_style_pad_row(page,12,0); lv_obj_set_scroll_dir(page,LV_DIR_VER);
        label(page,lib.label,&lv_font_montserrat_16); label(page,notes[n]);
        for(std::size_t i=0;i<detail::service_booleans.size();++i) if(std::string(detail::service_booleans[i].section)==lib.key) service_booleans_[i]=checkbox(page,detail::service_booleans[i].label);
        auto* fields=group(page,LV_FLEX_FLOW_ROW_WRAP);
        for(std::size_t i=0;i<detail::service_texts.size();++i) if(std::string(detail::service_texts[i].section)==lib.key) service_texts_[i]=field(fields,detail::service_texts[i].label,false);
        for(std::size_t i=0;i<detail::service_numbers.size();++i) if(std::string(detail::service_numbers[i].section)==lib.key) service_numbers_[i]=field(fields,detail::service_numbers[i].label,true);
        if(n==0 || n==5) {
            const auto first=n==0?0u:1u,last=n==0?1u:4u;
            const char* captions[]={"OTA trust CA certificate (public PEM)","HTTPS server certificate (public PEM)","HTTPS private key source file (project-local)","Administrator token source file (project-local)"};
            for(unsigned i=first;i<last;++i) {
                auto* row=group(page,LV_FLEX_FLOW_ROW_WRAP); service_paths_[i]=field(row,captions[i],false);
                auto* browse=lv_button_create(row); service_browse_[i]=browse; lv_obj_set_size(browse,LV_SIZE_CONTENT,40);
                auto* caption=lv_label_create(browse); lv_label_set_text(caption,"Browse file"); lv_obj_center(caption);
                lv_obj_set_user_data(browse,service_paths_[i]); lv_obj_add_event_cb(browse,service_browse,LV_EVENT_CLICKED,this);
                controls_.push_back(browse); lv_group_add_obj(input_group_,browse);
                if(i>=2) lv_textarea_set_placeholder_text(service_paths_[i],"Leave unchanged to retain the project private file");
                if(i>=2) {
                    auto* clear=lv_button_create(page); service_clear_private_[i-2]=clear; auto* text=lv_label_create(clear);
                    lv_label_set_text(text,i==2?"Clear project private key":"Clear project administrator token"); lv_obj_center(text);
                    lv_obj_set_user_data(clear,service_paths_[i]); lv_obj_add_event_cb(clear,service_clear_private,LV_EVENT_CLICKED,this);
                    controls_.push_back(clear); lv_group_add_obj(input_group_,clear);
                }
            }
            if(n==5) label(page,"Private source paths and contents are never saved in global preferences, YAML, metadata or logs. Editing a source field to blank explicitly clears that private file on regeneration; unchanged blank fields preserve it.");
        }
    }
    auto* footer=group(services_tab_,LV_FLEX_FLOW_ROW); lv_obj_set_flex_align(footer,LV_FLEX_ALIGN_START,LV_FLEX_ALIGN_CENTER,LV_FLEX_ALIGN_START);
    auto* load=lv_button_create(footer); auto* caption=lv_label_create(load); lv_label_set_text(caption,"Load project service settings"); lv_obj_center(caption);
    lv_obj_add_event_cb(load,service_load,LV_EVENT_CLICKED,this); controls_.push_back(load); lv_group_add_obj(input_group_,load);
    services_status_=label(footer,""); lv_obj_set_width(services_status_,0); lv_obj_set_flex_grow(services_status_,1); set_service_values(initial_);
}
void ProjectCreatorUI::set_service_values(const Options& o) {
    updating_services_=true;
    for(std::size_t i=0;i<service_libraries_.size();++i) checked(service_libraries_[i],o.*detail::service_libraries[i].member);
    for(std::size_t i=0;i<service_booleans_.size();++i) checked(service_booleans_[i],o.*detail::service_booleans[i].member);
    for(std::size_t i=0;i<service_texts_.size();++i) lv_textarea_set_text(service_texts_[i],(o.*detail::service_texts[i].member).c_str());
    for(std::size_t i=0;i<service_numbers_.size();++i) lv_textarea_set_text(service_numbers_[i],std::to_string(o.*detail::service_numbers[i].member).c_str());
    const fs::path paths[]={o.ota_ca_certificate,o.http_server_certificate,o.http_private_key_file,o.http_token_file};
    for(std::size_t i=0;i<service_paths_.size();++i) lv_textarea_set_text(service_paths_[i],paths[i].u8string().c_str());
    http_key_edited_=o.http_private_key_provided; http_token_edited_=o.http_token_provided; updating_services_=false;
}
void ProjectCreatorUI::read_service_values(Options& o) const {
    for(std::size_t i=0;i<service_libraries_.size();++i) o.*detail::service_libraries[i].member=lv_obj_has_state(service_libraries_[i],LV_STATE_CHECKED);
    for(std::size_t i=0;i<service_booleans_.size();++i) o.*detail::service_booleans[i].member=lv_obj_has_state(service_booleans_[i],LV_STATE_CHECKED);
    for(std::size_t i=0;i<service_texts_.size();++i) o.*detail::service_texts[i].member=lv_textarea_get_text(service_texts_[i]);
    for(std::size_t i=0;i<service_numbers_.size();++i) {
        const std::string value=lv_textarea_get_text(service_numbers_[i]); unsigned n=0; const auto p=std::from_chars(value.data(),value.data()+value.size(),n);
        o.*detail::service_numbers[i].member=p.ec==std::errc{} && p.ptr==value.data()+value.size()?n:~0u;
    }
    o.ota_ca_certificate=fs::u8path(lv_textarea_get_text(service_paths_[0])); o.http_server_certificate=fs::u8path(lv_textarea_get_text(service_paths_[1]));
    o.http_private_key_file=fs::u8path(lv_textarea_get_text(service_paths_[2])); o.http_token_file=fs::u8path(lv_textarea_get_text(service_paths_[3]));
    o.http_private_key_provided=http_key_edited_; o.http_token_provided=http_token_edited_;
}
void ProjectCreatorUI::update_services() {
    if(!services_status_ || updating_services_) return;
    const auto o=options();
    const auto enable=[&](lv_obj_t* obj,bool active) { if(!busy_&&active) lv_obj_remove_state(obj,LV_STATE_DISABLED); else lv_obj_add_state(obj,LV_STATE_DISABLED); };
    for(const auto& lib:detail::service_libraries) {
        const bool selected=o.*lib.member;
        for(std::size_t i=0;i<service_booleans_.size();++i) if(std::string(detail::service_booleans[i].section)==lib.key) enable(service_booleans_[i],selected);
        for(std::size_t i=0;i<service_texts_.size();++i) if(std::string(detail::service_texts[i].section)==lib.key) enable(service_texts_[i],selected);
        for(std::size_t i=0;i<service_numbers_.size();++i) if(std::string(detail::service_numbers[i].section)==lib.key) enable(service_numbers_[i],selected);
    }
    for(unsigned i=0;i<4;++i) { const bool active=i==0?o.ota_manager:o.http_service; enable(service_paths_[i],active); enable(service_browse_[i],active); }
    enable(service_numbers_[0],o.ota_manager || (o.diagnostics && o.diagnostics_core_dump));
    const auto problem=validate_service_configuration(o);
    lv_label_set_text(services_status_,problem.empty()?"Generate or regenerate to apply service settings. OTA requires an explicit request; HTTP requires an administrator token.":problem.c_str());
    lv_obj_set_style_text_color(services_status_,lv_color_hex(problem.empty()?0x60748a:0xae482c),0);
}
void ProjectCreatorUI::service_changed(lv_event_t* event) {
    auto* self=static_cast<ProjectCreatorUI*>(lv_event_get_user_data(event)); if(self->updating_services_) return;
    const auto target=lv_event_get_target(event);
    if(target==self->service_paths_[2]) self->http_key_edited_=true;
    if(target==self->service_paths_[3]) self->http_token_edited_=true;
    changed(event);
}
void ProjectCreatorUI::service_browse(lv_event_t* event) {
    auto* self=static_cast<ProjectCreatorUI*>(lv_event_get_user_data(event));
    self->choose_folder(static_cast<lv_obj_t*>(lv_obj_get_user_data(static_cast<lv_obj_t*>(lv_event_get_target(event)))),true);
}
void ProjectCreatorUI::service_load(lv_event_t* event) {
    auto* self=static_cast<ProjectCreatorUI*>(lv_event_get_user_data(event)); auto o=self->options();
    if(load_service_configuration(o.output_parent/o.project_name,o)) { self->set_service_values(o); self->update_preview(); }
    else lv_label_set_text(self->services_status_,"No valid service settings were found in the selected project.");
}
void ProjectCreatorUI::service_clear_private(lv_event_t* event) {
    auto* self=static_cast<ProjectCreatorUI*>(lv_event_get_user_data(event));
    auto* field=static_cast<lv_obj_t*>(lv_obj_get_user_data(static_cast<lv_obj_t*>(lv_event_get_target(event))));
    if(field==self->service_paths_[2]) self->http_key_edited_=true; else self->http_token_edited_=true;
    lv_textarea_set_text(field,""); changed(event);
}
void ProjectCreatorUI::show_services(unsigned page) {
    lv_tabview_set_active(service_pages_,page<7?page:0,LV_ANIM_OFF);
    auto* content=lv_tabview_get_content(tabs_); for(unsigned i=0;i<lv_obj_get_child_count(content);++i) if(lv_obj_get_child(content,i)==services_tab_) {
        lv_tabview_set_active(tabs_,i,LV_ANIM_OFF); lv_obj_update_layout(tabs_);
        auto* button=lv_obj_get_child(lv_tabview_get_tab_bar(tabs_),i); if(button) lv_obj_scroll_to_view(button,LV_ANIM_OFF); break;
    }
}
void ProjectCreatorUI::services_open_clicked(lv_event_t* event) { static_cast<ProjectCreatorUI*>(lv_event_get_user_data(event))->show_services(); }
void ProjectCreatorUI::verify_service_interactions() {
    const auto original=options();
    for(const auto& lib:detail::service_libraries) {
        auto single=original; single.*lib.member=true; single.*lib.automatic=false; set_service_values(single); update_preview();
        if(!(options().*lib.member) || !options().grasp || !lv_obj_has_state(grasp_,LV_STATE_DISABLED)) throw std::runtime_error("Optional service checkbox failed to include its Grasp dependency");
    }
    auto test=original; test.app_state=true; test.mdns_service=true; test.mdns_auto_start=true; test.http_auto_start=false;
    test.mdns_hostname="fixture-device"; test.state_queue_capacity=17; set_service_values(test); update_preview();
    if(!options().grasp || (target_info(test.board).wifi && !options().wifi) || options().state_queue_capacity!=17 || options().mdns_hostname!="fixture-device")
        throw std::runtime_error("Service controls did not select dependencies or preserve configured values");
    test.mdns_hostname="bad.local"; set_service_values(test); if(validate_service_configuration(options()).empty()) throw std::runtime_error("Invalid .local hostname passed service validation");
    set_service_values(original); set_sntp_values(original); checked(wifi_,original.wifi); checked(grasp_,original.grasp); checked(task_scheduler_,original.task_scheduler); update_preview();
    if(!detail::same_service_configuration(options(),original)) throw std::runtime_error("Service UI verification did not restore configured values");
}
}
