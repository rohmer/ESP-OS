#pragma once
#include "StartupController.h"
#include "lvgl.h"
#include <algorithm>
#include <cstdio>

namespace espos::keyboard::detail {
// LVGL owns these objects. This small non-owning view lives on the display task
// and must never be called from an Aspect callback or another thread.
class BootScreen final {
public:
    bool create(lv_display_t* display) {
        display_=display;
        root_=lv_obj_create(lv_display_get_layer_top(display));
        if(!root_) return false;
        lv_obj_remove_style_all(root_);
        lv_obj_set_size(root_,lv_pct(100),lv_pct(100));
        lv_obj_set_style_bg_color(root_,lv_color_hex(0x091722),0);
        lv_obj_set_style_bg_opa(root_,LV_OPA_COVER,0);
#if LV_FONT_MONTSERRAT_14
        lv_obj_set_style_text_font(root_,&lv_font_montserrat_14,0);
#else
        lv_obj_set_style_text_font(root_,LV_FONT_DEFAULT,0);
#endif
        lv_obj_add_flag(root_,LV_OBJ_FLAG_CLICKABLE);
        lv_obj_clear_flag(root_,LV_OBJ_FLAG_SCROLLABLE);
        title_=lv_label_create(root_);caption_=lv_label_create(root_);
        status_=lv_label_create(root_);percent_=lv_label_create(root_);
        rail_=lv_obj_create(root_);
        if(!title_||!caption_||!status_||!percent_||!rail_) return false;
        fill_=lv_obj_create(rail_);
        if(!fill_) return false;
        lv_label_set_text(title_,"ESP-OS");
#if LV_FONT_MONTSERRAT_28
        lv_obj_set_style_text_font(title_,&lv_font_montserrat_28,0);
#else
        lv_obj_set_style_text_font(title_,LV_FONT_DEFAULT,0);
#endif
        lv_obj_set_style_text_color(title_,lv_color_hex(0xf1f7fb),0);
        lv_obj_set_style_text_letter_space(title_,4,0);
        lv_obj_set_style_text_color(caption_,lv_color_hex(0x7e9aa9),0);
        lv_label_set_text(caption_,"SYSTEM STARTUP");
        lv_obj_set_style_text_letter_space(caption_,2,0);
        lv_obj_set_style_text_color(status_,lv_color_hex(0xd4e0e8),0);
        lv_obj_set_style_text_align(status_,LV_TEXT_ALIGN_CENTER,0);
        lv_label_set_long_mode(status_,LV_LABEL_LONG_MODE_WRAP);
        lv_obj_set_style_text_color(percent_,lv_color_hex(0x61d9c2),0);
        lv_obj_remove_style_all(rail_);lv_obj_remove_style_all(fill_);
        lv_obj_clear_flag(rail_,LV_OBJ_FLAG_SCROLLABLE);lv_obj_clear_flag(fill_,LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_style_bg_color(rail_,lv_color_hex(0x203542),0);
        lv_obj_set_style_bg_opa(rail_,LV_OPA_COVER,0);
        lv_obj_set_style_radius(rail_,8,0);
        lv_obj_set_style_bg_color(fill_,lv_color_hex(0x45cdb1),0);
        lv_obj_set_style_bg_opa(fill_,LV_OPA_COVER,0);
        lv_obj_set_style_radius(fill_,8,0);
        lv_obj_set_height(fill_,12);
        lv_obj_set_pos(fill_,0,0);
        width_=height_=0;revision_=UINT32_MAX;
        return true;
    }
    bool visible() const {return root_!=nullptr;}
    void apply(const BootProgress& progress) {
        // Authored initialization may add top-layer popups or load screens.
        // Keep the modal boot overlay above them until explicit handover.
        lv_obj_move_to_index(root_,-1);
        const auto width=lv_display_get_horizontal_resolution(display_);
        const auto height=lv_display_get_vertical_resolution(display_);
        if(width!=width_||height!=height_) {
            width_=width;height_=height;
            rail_width_=std::max<std::int32_t>(80,std::min<std::int32_t>(520,width_-64));
            lv_obj_align(title_,LV_ALIGN_CENTER,0,-96);
            lv_obj_align(caption_,LV_ALIGN_CENTER,0,-52);
            lv_obj_set_width(status_,rail_width_);
            lv_obj_align(status_,LV_ALIGN_CENTER,0,8);
            lv_obj_set_size(rail_,rail_width_,12);
            lv_obj_align(rail_,LV_ALIGN_CENTER,0,60);
            lv_obj_align(percent_,LV_ALIGN_CENTER,0,96);
            revision_=UINT32_MAX;
        }
        if(revision_==progress.revision) return;
        revision_=progress.revision;
        lv_label_set_text(status_,progress.text);
        char number[16];std::snprintf(number,sizeof(number),"%u%%",progress.percent);
        lv_label_set_text(percent_,number);
        lv_obj_set_width(fill_,static_cast<int>(progress.percent)*rail_width_/100);
        const auto color=lv_color_hex(progress.failed?0xf17979:0x45cdb1);
        lv_obj_set_style_bg_color(fill_,color,0);
        lv_obj_set_style_text_color(percent_,color,0);
        lv_label_set_text(caption_,progress.failed?"STARTUP FAILED":"SYSTEM STARTUP");
    }
    void hide() {if(root_) lv_obj_delete(root_);root_=nullptr;}
private:
    lv_display_t* display_=nullptr;
    lv_obj_t* root_=nullptr;lv_obj_t* title_=nullptr;lv_obj_t* caption_=nullptr;
    lv_obj_t* status_=nullptr;lv_obj_t* percent_=nullptr;lv_obj_t* rail_=nullptr;lv_obj_t* fill_=nullptr;
    std::int32_t width_=0,height_=0,rail_width_=0;
    std::uint32_t revision_=UINT32_MAX;
};
}
