#include "ui.h"
#include "lv_advanced_keyboard.h"
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
unsigned checks;
#define CHECK(value) do { ++checks; if (!(value)) throw std::runtime_error("Line " + std::to_string(__LINE__) + ": " #value); } while (0)
std::string read(const std::string& path) {
    std::ifstream file(path,std::ios::binary);CHECK(bool(file));
    return {std::istreambuf_iterator<char>(file),{}};
}
void flush(lv_display_t* display,const lv_area_t*,std::uint8_t*) {lv_display_flush_ready(display);}
void advance(unsigned ms=240) {
    for(unsigned elapsed=0;elapsed<ms;elapsed+=20) {lv_tick_inc(20);lv_timer_handler();}
}
lv_obj_t* button(lv_obj_t* root,const char* text) {
    if(lv_obj_has_class(root,&lv_button_class)&&!lv_obj_is_hidden(root))
        for(std::uint32_t i=0;i<lv_obj_get_child_count(root);++i) {
            auto* child=lv_obj_get_child(root,static_cast<int>(i));
            if(lv_obj_has_class(child,&lv_label_class)&&std::strcmp(lv_label_get_text(child),text)==0)return root;
        }
    for(std::uint32_t i=0;i<lv_obj_get_child_count(root);++i)
        if(auto* result=button(lv_obj_get_child(root,static_cast<int>(i)),text))return result;
    return nullptr;
}
lv_indev_data_t pointer_data;
void pointer_read(lv_indev_t*,lv_indev_data_t* out) {*out=pointer_data;}
void tap_point(lv_display_t* display,lv_point_t point) {
    pointer_data={};pointer_data.point=point;
    auto* input=lv_indev_create();CHECK(input);lv_indev_set_type(input,LV_INDEV_TYPE_POINTER);
    lv_indev_set_display(input,display);lv_indev_set_read_cb(input,pointer_read);
    pointer_data.state=LV_INDEV_STATE_PRESSED;lv_indev_read(input);
    pointer_data.state=LV_INDEV_STATE_RELEASED;lv_indev_read(input);
    lv_indev_delete(input);advance(40);
}
void tap(lv_display_t* display,lv_obj_t* object) {
    CHECK(object&&!lv_obj_has_state(object,LV_STATE_DISABLED));
    lv_obj_update_layout(object);lv_area_t bounds;lv_obj_get_coords(object,&bounds);
    lv_obj_get_transformed_area(object,&bounds,LV_OBJ_POINT_TRANSFORM_FLAG_RECURSIVE);
    CHECK(bounds.x1>=-1&&bounds.y1>=-1&&bounds.x2<=lv_display_get_horizontal_resolution(display)&&
          bounds.y2<=lv_display_get_vertical_resolution(display));
    pointer_data={};pointer_data.point.x=(bounds.x1+bounds.x2)/2;pointer_data.point.y=(bounds.y1+bounds.y2)/2;
    auto* input=lv_indev_create();CHECK(input);lv_indev_set_type(input,LV_INDEV_TYPE_POINTER);
    lv_indev_set_display(input,display);lv_indev_set_read_cb(input,pointer_read);
    pointer_data.state=LV_INDEV_STATE_PRESSED;lv_indev_read(input);
    pointer_data.state=LV_INDEV_STATE_RELEASED;lv_indev_read(input);
    lv_indev_delete(input);advance(40);
}
void bounds(lv_display_t* display,lv_obj_t* keyboard,lv_obj_t* field,bool opened=true) {
    lv_obj_update_layout(ui_get_screen(0));
    const int width=lv_display_get_horizontal_resolution(display),height=lv_display_get_vertical_resolution(display);
    lv_area_t area,target;lv_obj_get_coords(keyboard,&area);lv_obj_get_coords(field,&target);
    lv_obj_get_transformed_area(keyboard,&area,LV_OBJ_POINT_TRANSFORM_FLAG_RECURSIVE);
    lv_obj_get_transformed_area(field,&target,LV_OBJ_POINT_TRANSFORM_FLAG_RECURSIVE);
    std::printf("compiled C viewport %dx%d keyboard [%d,%d..%d,%d] target [%d,%d..%d,%d]\n",
        width,height,area.x1,area.y1,area.x2,area.y2,target.x1,target.y1,target.x2,target.y2);
    const int qx=width*256/1024,qy=height*256/600,q=qx<qy?qx:qy;
    const int fitted_width=(1024*q+255)/256,fitted_height=(600*q+255)/256;
    const int left=(width-fitted_width)/2,top=(height-fitted_height)/2;
    const int keyboard_top=top+(360*q+128)/256;
    CHECK(area.x1>=left-1&&area.x1<=left+1&&area.x2>=left+fitted_width-2&&area.x2<=left+fitted_width+1);
    CHECK(area.y1>=keyboard_top-2&&area.y1<=keyboard_top+2&&area.y2<=top+fitted_height+1);
    CHECK(lv_obj_get_width(keyboard)==1024&&lv_obj_get_height(keyboard)==240);
    CHECK(lv_obj_get_width(ui_get_screen(0))==1024&&lv_obj_get_height(ui_get_screen(0))==600);
    CHECK(lv_obj_get_style_transform_scale_x(ui_get_screen(0),LV_PART_MAIN)==q);
    CHECK(lv_obj_get_style_transform_scale_y(ui_get_screen(0),LV_PART_MAIN)==q);
    if(opened) {
        CHECK(!lv_obj_is_hidden(keyboard)&&lv_advanced_keyboard_get_textarea(keyboard)==field);
        CHECK(target.x1>=0&&target.y1>=0&&target.x2<width&&target.y2<area.y1);
    }
}
void open(lv_display_t* display,lv_obj_t* keyboard,lv_obj_t* field) {
    CHECK(lv_obj_send_event(field,LV_EVENT_CLICKED,nullptr)==LV_RESULT_OK);advance();
    bounds(display,keyboard,field);
}
void actual_project(int width,int height) {
    auto* display=lv_display_create(width,height);CHECK(display);
    std::vector<std::uint32_t> draw(1024*40);
    lv_display_set_color_format(display,LV_COLOR_FORMAT_XRGB8888);
    lv_display_set_buffers(display,draw.data(),nullptr,static_cast<std::uint32_t>(draw.size()*4),LV_DISPLAY_RENDER_MODE_PARTIAL);
    lv_display_set_flush_cb(display,flush);
    const auto original_events=lv_display_get_event_count(display);
    auto* bottom=lv_display_get_layer_bottom(display);CHECK(bottom);
    const auto original_bottom_children=lv_obj_get_child_count(bottom);
    const auto original_bottom_color=lv_obj_get_style_bg_color(bottom,LV_PART_MAIN);
    CHECK(ui_init());CHECK(ui_screen_count()==1);
    CHECK(lv_obj_get_child_count(bottom)==original_bottom_children+1);
    auto* backdrop=lv_obj_get_child(bottom,-1);CHECK(backdrop&&!lv_obj_is_hidden(backdrop));
    lv_obj_update_layout(backdrop);
    CHECK(lv_obj_get_width(backdrop)==width&&lv_obj_get_height(backdrop)==height);
    CHECK(lv_color_eq(lv_obj_get_style_bg_color(backdrop,LV_PART_MAIN),lv_obj_get_style_bg_color(ui_get_screen(0),LV_PART_MAIN)));
    CHECK(lv_display_get_event_count(display)==original_events+1);
    CHECK(ui_init());CHECK(lv_display_get_event_count(display)==original_events+1);
    auto* field=ui_get_object(0,0);CHECK(field&&lv_obj_has_class(field,&lv_textarea_class));
    auto* keyboard=ui_get_object(0,1);CHECK(keyboard&&lv_advanced_keyboard_is_instance(keyboard));
    CHECK(lv_obj_is_hidden(keyboard));CHECK(lv_advanced_keyboard_get_predictor(keyboard));
    open(display,keyboard,field);
    lv_textarea_set_text(field,"WWWWWWWW");lv_textarea_set_cursor_pos(field,0);
    auto* field_label=lv_textarea_get_label(field);CHECK(field_label);
    lv_point_t letter;lv_label_get_letter_pos(field_label,5,&letter);
    lv_area_t label_area;lv_obj_get_coords(field_label,&label_area);
    letter.x+=label_area.x1+3;
    letter.y+=label_area.y1+lv_font_get_line_height(lv_obj_get_style_text_font(field_label,LV_PART_MAIN))/2;
    lv_obj_transform_point(field_label,&letter,LV_OBJ_POINT_TRANSFORM_FLAG_RECURSIVE);
    tap_point(display,letter);
    std::printf("compiled C transformed caret expected5 actual%u\n",unsigned(lv_textarea_get_cursor_pos(field)));
    CHECK(lv_textarea_get_cursor_pos(field)==5);
    lv_textarea_set_text(field,"");
    tap(display,button(lv_advanced_keyboard_get_keyboard(keyboard),"t"));
    tap(display,button(lv_advanced_keyboard_get_keyboard(keyboard),"h"));
    CHECK(std::strcmp(lv_textarea_get_text(field),"th")==0);advance(100);
    auto* bar=lv_obj_get_child(keyboard,0);CHECK(bar);
    lv_obj_t* suggestion=nullptr;std::string completion;
    for(std::uint32_t i=0;i<LV_ADVANCED_KEYBOARD_SUGGESTION_COUNT;++i) {
        auto* item=lv_obj_get_child(bar,static_cast<int>(i));
        if(lv_obj_has_state(item,LV_STATE_DISABLED)||!lv_obj_get_child_count(item))continue;
        auto* label=lv_obj_get_child(item,0);
        if(lv_obj_has_class(label,&lv_label_class)&&lv_label_get_text(label)[0]) {
            suggestion=item;completion=lv_label_get_text(label);break;
        }
    }
    CHECK(suggestion&&!completion.empty()&&completion!="X");tap(display,suggestion);
    std::printf("compiled C suggestion '%s' produced '%s'\n",completion.c_str(),lv_textarea_get_text(field));
    CHECK(std::string(lv_textarea_get_text(field)).find(completion)==0);
    lv_textarea_set_text(field,"");
    auto* a=button(lv_advanced_keyboard_get_keyboard(keyboard),"a");
    if(!a)a=button(lv_advanced_keyboard_get_keyboard(keyboard),"A");CHECK(a);
    lv_area_t anchor;lv_obj_get_coords(a,&anchor);
    lv_point_t key_point{(anchor.x1+anchor.x2)/2,(anchor.y1+anchor.y2)/2};
    lv_obj_transform_point(a,&key_point,LV_OBJ_POINT_TRANSFORM_FLAG_RECURSIVE);
    auto* input=lv_indev_create();CHECK(input);lv_indev_set_type(input,LV_INDEV_TYPE_POINTER);
    lv_indev_set_display(input,display);lv_indev_set_read_cb(input,pointer_read);
    pointer_data={};pointer_data.point=key_point;pointer_data.state=LV_INDEV_STATE_PRESSED;lv_indev_read(input);
    for(unsigned elapsed=0;elapsed<1100;elapsed+=20){lv_tick_inc(20);lv_indev_read(input);lv_timer_handler();}
    auto* overlay=lv_obj_get_child(lv_display_get_layer_top(display),-1);CHECK(overlay);
    auto* popup=lv_obj_get_child(overlay,0);CHECK(popup);
    lv_area_t popup_area;lv_obj_get_coords(popup,&popup_area);
    CHECK(popup_area.x1>=0&&popup_area.y1>=0&&popup_area.x2<width&&popup_area.y2<height);
    auto* variant=button(popup,"\xc3\xa1");const char* variant_text="\xc3\xa1";
    if(!variant){variant=button(popup,"\xc3\x81");variant_text="\xc3\x81";}CHECK(variant);
    lv_area_t choice;lv_obj_get_coords(variant,&choice);pointer_data.point={(choice.x1+choice.x2)/2,(choice.y1+choice.y2)/2};
    lv_indev_read(input);advance(60);CHECK(lv_obj_has_state(variant,LV_STATE_PRESSED));
    pointer_data.state=LV_INDEV_STATE_RELEASED;lv_indev_read(input);lv_indev_delete(input);advance();
    CHECK(std::strcmp(lv_textarea_get_text(field),variant_text)==0);
    std::printf("compiled C transformed Unicode slide/release '%s' passed\n",lv_textarea_get_text(field));
    tap(display,button(keyboard,"\xe2\x86\xb5"));CHECK(lv_obj_is_hidden(keyboard));
    for(unsigned cycle=0;cycle<3;++cycle) {open(display,keyboard,field);lv_advanced_keyboard_close(keyboard);advance();CHECK(lv_obj_is_hidden(keyboard));}
    open(display,keyboard,field);
    lv_display_set_resolution(display,800,480);advance();bounds(display,keyboard,field);
    lv_display_set_rotation(display,LV_DISPLAY_ROTATION_90);advance();bounds(display,keyboard,field);
    lv_display_set_rotation(display,LV_DISPLAY_ROTATION_0);advance();bounds(display,keyboard,field);
    lv_display_set_resolution(display,1024,600);advance();bounds(display,keyboard,field);
    lv_advanced_keyboard_close(keyboard);advance();CHECK(lv_obj_is_hidden(keyboard));
    lv_display_set_rotation(display,LV_DISPLAY_ROTATION_90);advance();CHECK(lv_obj_is_hidden(keyboard));
    lv_display_set_rotation(display,LV_DISPLAY_ROTATION_0);advance();CHECK(lv_obj_is_hidden(keyboard));
    open(display,keyboard,field);
    ui_deinit();CHECK(lv_display_get_event_count(display)==original_events);
    CHECK(lv_obj_get_child_count(bottom)==original_bottom_children);
    CHECK(lv_color_eq(lv_obj_get_style_bg_color(bottom,LV_PART_MAIN),original_bottom_color));
    CHECK(!ui_get_object(0,1));
    lv_display_set_resolution(display,800,480);advance();
    CHECK(ui_init());CHECK(lv_display_get_event_count(display)==original_events+1);
    ui_deinit();ui_deinit();CHECK(lv_display_get_event_count(display)==original_events);
    lv_display_delete(display);
}
}
int main(int argc,char** argv) {
    try {
        CHECK(argc==2);int width=0,height=0;CHECK(std::sscanf(argv[1],"%dx%d",&width,&height)==2);
        const std::string directory=GENERATED_UI_FIXTURE;
        const auto authored=read(directory+"/project.json"),code=read(directory+"/ui.c"),assets=read(directory+"/ui_assets.c");
        lv_init();actual_project(width,height);lv_deinit();
        CHECK(read(directory+"/project.json")==authored&&read(directory+"/ui.c")==code&&read(directory+"/ui_assets.c")==assets);
        std::printf("Compiled C unchanged project: %u checks passed\n",checks);return 0;
    } catch(const std::exception& error) {std::fprintf(stderr,"Compiled C viewport test: %s\n",error.what());return 1;}
}
