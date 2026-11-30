#include "lvgl_runtime.h"
#include "lv_advanced_keyboard.h"
#include <Serialization/Protobuf.h>
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
unsigned checks;
#define CHECK(value) do {++checks;if(!(value))throw std::runtime_error("Line "+std::to_string(__LINE__)+": " #value);}while(0)
using Runtime=std::unique_ptr<lvgl_runtime_t,decltype(&lvgl_runtime_destroy)>;
std::vector<std::uint8_t> read(const char* path) {
    std::ifstream file(path,std::ios::binary);CHECK(bool(file));
    return {(std::istreambuf_iterator<char>(file)),{}};
}
std::vector<std::uint32_t> frame;
void flush(lv_display_t* display,const lv_area_t* area,std::uint8_t* pixels) {
    const auto w=lv_display_get_horizontal_resolution(display),h=lv_display_get_vertical_resolution(display);
    if(frame.size()!=std::size_t(w)*h)frame.assign(std::size_t(w)*h,0);
    const auto stride=lv_draw_buf_width_to_stride(lv_area_get_width(area),LV_COLOR_FORMAT_XRGB8888);
    for(int y=area->y1;y<=area->y2;++y)
        std::memcpy(frame.data()+std::size_t(y)*w+area->x1,pixels+std::size_t(y-area->y1)*stride,
                    std::size_t(lv_area_get_width(area))*4);
    lv_display_flush_ready(display);
}
void advance(unsigned ms=240) {
    for(unsigned elapsed=0;elapsed<ms;elapsed+=20) {lv_tick_inc(20);lv_timer_handler();}
}
lv_obj_t* keyboard(lv_obj_t* root) {
    if(lv_advanced_keyboard_is_instance(root))return root;
    for(std::uint32_t i=0;i<lv_obj_get_child_count(root);++i)
        if(auto* result=keyboard(lv_obj_get_child(root,static_cast<int>(i))))return result;
    return nullptr;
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
    const int w=lv_display_get_horizontal_resolution(display),h=lv_display_get_vertical_resolution(display);
    pointer_data={};pointer_data.point.x=(bounds.x1+bounds.x2)/2;pointer_data.point.y=(bounds.y1+bounds.y2)/2;
    lv_obj_transform_point(object,&pointer_data.point,LV_OBJ_POINT_TRANSFORM_FLAG_RECURSIVE);
    CHECK(pointer_data.point.x>=0&&pointer_data.point.y>=0&&pointer_data.point.x<w&&pointer_data.point.y<h);
    tap_point(display,pointer_data.point);
}
lv_area_t glyph_pixels(lv_display_t* display,lv_obj_t* field) {
    lv_obj_invalidate(lv_obj_get_screen(field));advance();lv_refr_now(display);
    auto* label=lv_textarea_get_label(field);lv_area_t area;lv_obj_get_coords(label,&area);
    lv_obj_get_transformed_area(label,&area,LV_OBJ_POINT_TRANSFORM_FLAG_RECURSIVE);
    const auto w=lv_display_get_horizontal_resolution(display),h=lv_display_get_vertical_resolution(display);
    lv_area_t found{w,h,0,0};bool any=false;
    for(int y=(std::max)(0,area.y1);y<=(std::min)(h-1,area.y2);++y)
        for(int x=(std::max)(0,area.x1);x<=(std::min)(w-1,area.x2);++x) {
            const auto pixel=frame[std::size_t(y)*w+x];
            if(((pixel>>16)&255)>80||((pixel>>8)&255)>80||(pixel&255)>80)continue;
            any=true;found.x1=(std::min)(found.x1,x);found.y1=(std::min)(found.y1,y);
            found.x2=(std::max)(found.x2,x);found.y2=(std::max)(found.y2,y);
        }
    CHECK(any);return found;
}
void bounds(lvgl_runtime_t* runtime,lv_display_t* display,lv_obj_t* kb,lv_obj_t* field) {
    auto* screen=lvgl_runtime_screen(runtime,0);lv_obj_update_layout(screen);
    const int w=lv_display_get_horizontal_resolution(display),h=lv_display_get_vertical_resolution(display);
    lv_area_t area,target;lv_obj_get_coords(kb,&area);lv_obj_get_coords(field,&target);
    lv_obj_get_transformed_area(kb,&area,LV_OBJ_POINT_TRANSFORM_FLAG_RECURSIVE);
    lv_obj_get_transformed_area(field,&target,LV_OBJ_POINT_TRANSFORM_FLAG_RECURSIVE);
    lv_area_t canvas;lv_obj_get_coords(screen,&canvas);
    lv_obj_get_transformed_area(screen,&canvas,LV_OBJ_POINT_TRANSFORM_FLAG_RECURSIVE);
    std::printf("viewport %dx%d keyboard [%d,%d..%d,%d] target [%d,%d..%d,%d]\n",w,h,
                area.x1,area.y1,area.x2,area.y2,target.x1,target.y1,target.x2,target.y2);
    CHECK(!lv_obj_is_hidden(kb)&&lv_advanced_keyboard_get_textarea(kb)==field);
    CHECK(area.x1>=-1&&area.y1>=-1&&area.x2<=w&&area.y2<=h);
    CHECK(std::abs(lv_area_get_width(&area)-lv_area_get_width(&canvas))<=2&&lv_area_get_height(&area)>0);
    CHECK(target.x1>=-1&&target.y1>=-1&&target.x2<=w&&target.y2<area.y1);
    int authored_w=0,authored_h=0;CHECK(lvgl_runtime_screen_size(runtime,0,&authored_w,&authored_h));
    CHECK(authored_w==1024&&authored_h==600);
    const auto fit=(std::min)(w*256/authored_w,h*256/authored_h);
    CHECK(lv_obj_get_style_transform_scale_x(screen,LV_PART_MAIN)==fit);
    CHECK(lv_obj_get_style_transform_scale_y(screen,LV_PART_MAIN)==fit);
    CHECK(lv_obj_get_width(screen)==1024&&lv_obj_get_height(screen)==600);
}
void open(lvgl_runtime_t* runtime,lv_display_t* display,lv_obj_t* kb,lv_obj_t* field) {
    CHECK(lv_obj_send_event(field,LV_EVENT_CLICKED,nullptr)==LV_RESULT_OK);advance();
    bounds(runtime,display,kb,field);
}
void actual_project(const std::vector<std::uint8_t>& bytes,int width,int height) {
    auto* display=lv_display_create(width,height);CHECK(display);
    std::vector<std::uint32_t> draw(1024*40);
    lv_display_set_color_format(display,LV_COLOR_FORMAT_XRGB8888);
    lv_display_set_buffers(display,draw.data(),nullptr,static_cast<std::uint32_t>(draw.size()*4),LV_DISPLAY_RENDER_MODE_PARTIAL);
    lv_display_set_flush_cb(display,flush);
    lvgl_runtime_options_t options{display,16*1024*1024,true};
    lvgl_runtime_t* loaded=nullptr;char error[512]{};
    if(!lvgl_runtime_load_memory_ex(bytes.data(),bytes.size(),&options,LVGL_RUNTIME_BORROW_ASSETS,&loaded,error,sizeof error))
        throw std::runtime_error(error);
    Runtime runtime(loaded,lvgl_runtime_destroy);
    CHECK(lvgl_runtime_screen_count(runtime.get())==1);
    auto* screen=lvgl_runtime_screen(runtime.get(),0);CHECK(screen);
    auto* field=lvgl_runtime_object(runtime.get(),0,0);CHECK(field&&lv_obj_has_class(field,&lv_textarea_class));
    auto* kb=keyboard(screen);CHECK(kb&&lv_obj_is_hidden(kb));
    CHECK(lv_advanced_keyboard_get_predictor(kb));
    open(runtime.get(),display,kb,field);
    lv_textarea_set_text(field,"WWWWWWWW");
    const auto cursor_opacity=lv_obj_get_style_opa(field,LV_PART_CURSOR);
    lv_obj_set_style_opa(field,LV_OPA_TRANSP,LV_PART_CURSOR);
    lv_display_set_resolution(display,1024,600);advance();const auto original_font=glyph_pixels(display,field);
    lv_display_set_resolution(display,width,height);advance();const auto scaled_font=glyph_pixels(display,field);
    if(width!=1024||height!=600) {
        CHECK(lv_area_get_width(&scaled_font)<lv_area_get_width(&original_font));
        CHECK(lv_area_get_height(&scaled_font)<lv_area_get_height(&original_font));
    }
    std::printf("Actual PB font pixels %dx%d -> %dx%d\n",lv_area_get_width(&original_font),lv_area_get_height(&original_font),
        lv_area_get_width(&scaled_font),lv_area_get_height(&scaled_font));
    lv_obj_set_style_opa(field,cursor_opacity,LV_PART_CURSOR);
    auto* label=lv_textarea_get_label(field);lv_point_t caret;lv_label_get_letter_pos(label,5,&caret);
    lv_area_t label_area;lv_obj_get_coords(label,&label_area);caret.x+=label_area.x1+3;
    caret.y+=label_area.y1+lv_font_get_line_height(lv_obj_get_style_text_font(label,LV_PART_MAIN))/2;
    lv_obj_transform_point(label,&caret,LV_OBJ_POINT_TRANSFORM_FLAG_RECURSIVE);tap_point(display,caret);
    CHECK(lv_textarea_get_cursor_pos(field)==5);
    lv_textarea_set_text(field,"");
    tap(display,button(lv_advanced_keyboard_get_keyboard(kb),"t"));
    tap(display,button(lv_advanced_keyboard_get_keyboard(kb),"h"));
    CHECK(std::strcmp(lv_textarea_get_text(field),"th")==0);
    advance(100); // The production suggestion bar debounces text edits for 45ms.
    auto* suggestions=lv_obj_get_child(kb,0);CHECK(suggestions);
    lv_obj_t* suggestion=nullptr;std::string completion;
    for(std::uint32_t i=0;i<LV_ADVANCED_KEYBOARD_SUGGESTION_COUNT;++i) {
        auto* candidate=lv_obj_get_child(suggestions,static_cast<int>(i));
        if(lv_obj_has_state(candidate,LV_STATE_DISABLED)||!lv_obj_get_child_count(candidate))continue;
        auto* label=lv_obj_get_child(candidate,0);
        if(lv_obj_has_class(label,&lv_label_class)&&lv_label_get_text(label)[0]) {
            suggestion=candidate;completion=lv_label_get_text(label);break;
        }
    }
    CHECK(suggestion&&!completion.empty());tap(display,suggestion);
    std::printf("suggestion '%s' produced '%s'\n",completion.c_str(),lv_textarea_get_text(field));
    CHECK(std::string(lv_textarea_get_text(field)).find(completion)==0);
    auto* enter=button(kb,"\xe2\x86\xb5");if(!enter)enter=button(kb,"Enter");
    tap(display,enter);CHECK(lv_obj_is_hidden(kb));
    lv_display_set_resolution(display,640,480);advance();
    CHECK(lv_obj_is_hidden(kb)&&!lv_advanced_keyboard_get_textarea(kb));
    lv_display_set_resolution(display,width,height);advance();CHECK(lv_obj_is_hidden(kb));
    for(unsigned repeat=0;repeat<3;++repeat) {
        open(runtime.get(),display,kb,field);lv_advanced_keyboard_close(kb);advance();CHECK(lv_obj_is_hidden(kb));
    }
    // Move only a temporary live object to create real screen scroll; the
    // caller's authored Protobuf/JSON and saved canvas dimensions stay intact.
    auto* spacer=lv_obj_create(screen);CHECK(spacer);lv_obj_set_pos(spacer,0,900);lv_obj_set_size(spacer,1,1);
    lv_obj_set_scrollable(screen,true);lv_obj_update_layout(screen);
    lv_obj_scroll_to_y(screen,80,LV_ANIM_OFF);CHECK(lv_obj_get_scroll_y(screen)>0);
    open(runtime.get(),display,kb,field);lv_advanced_keyboard_close(kb);advance();
    open(runtime.get(),display,kb,field);
    lv_display_set_resolution(display,800,480);advance();bounds(runtime.get(),display,kb,field);
    lv_display_set_rotation(display,LV_DISPLAY_ROTATION_90);advance();bounds(runtime.get(),display,kb,field);
    lv_display_set_rotation(display,LV_DISPLAY_ROTATION_0);advance();bounds(runtime.get(),display,kb,field);
    lv_display_set_resolution(display,1024,600);advance();bounds(runtime.get(),display,kb,field);
    lv_advanced_keyboard_close(kb);advance();CHECK(lv_obj_is_hidden(kb));
    open(runtime.get(),display,kb,field);
    runtime.reset();lv_display_set_resolution(display,900,500);advance();lv_display_delete(display);
}

void manual_keyboard() {
    using json=lvjson::Json;
    const json document={{"canvas",{{"width",1024},{"height",600}}},{"variables",json::array()},
        {"obj",json::array({
            {{"oid",0},{"par",-1},{"base",{{"coords",{{"x",0},{"y",0},{"width",160},{"height",40}}}}},
             {"textarea",{{"text",""},{"oneLine",true}}}},
            {{"oid",1},{"par",-1},{"base",{{"coords",{{"x",60},{"y",180},{"width",320},{"height",140}}}}},
             {"advancedKeyboard",{{"screenManaged",false},{"targetOid",0},{"autoFocus",true},{"trieId",""}}}}
        })}};
    const auto bytes=Serialization::Protobuf::Encode(Serialization::EntityKind::Project,"project",document);
    auto* display=lv_display_create(800,480);CHECK(display);
    lvgl_runtime_options_t options{display,16*1024*1024,true};
    lvgl_runtime_t* loaded=nullptr;char error[512]{};
    if(!lvgl_runtime_load_memory(bytes.data(),bytes.size(),&options,&loaded,error,sizeof error))throw std::runtime_error(error);
    Runtime runtime(loaded,lvgl_runtime_destroy);
    auto* kb=lvgl_runtime_object(runtime.get(),0,1);auto* field=lvgl_runtime_object(runtime.get(),0,0);CHECK(kb&&field);
    const auto unchanged=[&] {
        lv_obj_update_layout(kb);
        CHECK(lv_obj_get_x(kb)==60&&lv_obj_get_y(kb)==180&&lv_obj_get_width(kb)==320&&lv_obj_get_height(kb)==140);
    };
    unchanged();lv_obj_send_event(field,LV_EVENT_CLICKED,nullptr);advance();unchanged();
    lv_display_set_resolution(display,1024,600);advance();unchanged();
    lv_advanced_keyboard_close(kb);lv_display_set_resolution(display,640,480);advance();
    CHECK(lv_obj_is_hidden(kb));unchanged();
    lv_obj_send_event(field,LV_EVENT_CLICKED,nullptr);advance();unchanged();
    runtime.reset();lv_display_set_resolution(display,800,480);advance();lv_display_delete(display);
    std::puts("Explicit manual keyboard retained authored position/size through focus and resize.");
}

void lazy_reload(const std::vector<std::uint8_t>& original) {
    using json=lvjson::Json;
    auto document=Serialization::Protobuf::Decode(original.data(),original.size()).data;
    const auto source=document.contains("screens")?document.at("screens").at(0):document;
    const json screen={{"canvas",source.at("canvas")},{"obj",source.at("obj")}};
    document.erase("canvas");document.erase("obj");document["screens"]=json::array({screen,screen});document["activeScreen"]=0;
    const auto bytes=Serialization::Protobuf::Encode(Serialization::EntityKind::Project,"project",document);
    auto* display=lv_display_create(800,200);CHECK(display);
    lvgl_runtime_options_t options{display,16*1024*1024,true};lvgl_runtime_t* loaded=nullptr;char error[512]{};
    if(!lvgl_runtime_load_memory_ex(bytes.data(),bytes.size(),&options,
        LVGL_RUNTIME_LAZY_SCREENS|LVGL_RUNTIME_UNLOAD_INACTIVE|LVGL_RUNTIME_BORROW_ASSETS,&loaded,error,sizeof error))
        throw std::runtime_error(error);
    Runtime runtime(loaded,lvgl_runtime_destroy);
    auto* kb=keyboard(lvgl_runtime_screen(runtime.get(),0));CHECK(kb&&lv_obj_get_height(kb)==240);
    auto* field=lvgl_runtime_object(runtime.get(),0,0);open(runtime.get(),display,kb,field);
    CHECK(lvgl_runtime_show_screen(runtime.get(),1));advance();
    CHECK(lvgl_runtime_loaded_screen_count(runtime.get())==1);
    lv_display_set_resolution(display,800,480);advance();
    CHECK(lvgl_runtime_show_screen(runtime.get(),0));advance();
    kb=keyboard(lvgl_runtime_screen(runtime.get(),0));field=lvgl_runtime_object(runtime.get(),0,0);
    CHECK(kb&&lv_obj_is_hidden(kb)&&lv_obj_get_height(kb)==240);
    open(runtime.get(),display,kb,field);
    const auto line_height=lv_font_get_line_height(lv_obj_get_style_text_font(field,LV_PART_MAIN));
    for(unsigned repeat=0;repeat<3;++repeat) {
        CHECK(lvgl_runtime_show_screen(runtime.get(),1));advance();
        lv_display_set_resolution(display,1024,600);advance();
        CHECK(lvgl_runtime_show_screen(runtime.get(),0));advance();
        kb=keyboard(lvgl_runtime_screen(runtime.get(),0));field=lvgl_runtime_object(runtime.get(),0,0);
        open(runtime.get(),display,kb,field);
        CHECK(lv_obj_get_style_transform_scale_x(lvgl_runtime_screen(runtime.get(),0),LV_PART_MAIN)==256);
        CHECK(lv_font_get_line_height(lv_obj_get_style_text_font(field,LV_PART_MAIN))==line_height);
        CHECK(lvgl_runtime_show_screen(runtime.get(),1));advance();
        lv_display_set_resolution(display,800,480);advance();
        CHECK(lvgl_runtime_show_screen(runtime.get(),0));advance();
        kb=keyboard(lvgl_runtime_screen(runtime.get(),0));field=lvgl_runtime_object(runtime.get(),0,0);
        open(runtime.get(),display,kb,field);
        CHECK(lv_obj_get_style_transform_scale_x(lvgl_runtime_screen(runtime.get(),0),LV_PART_MAIN)==200);
        CHECK(lv_font_get_line_height(lv_obj_get_style_text_font(field,LV_PART_MAIN))==line_height);
    }
    runtime.reset();lv_display_set_resolution(display,900,500);advance();lv_display_delete(display);
    std::puts("Lazy unload/reload preserved authored geometry and stable 200/256 fit factors across repeated viewport changes.");
}
}

int main(int argc,char** argv) {
    try {
        CHECK(argc==3);const auto original=read(argv[1]);CHECK(!original.empty());
        int width=0,height=0;CHECK(std::sscanf(argv[2],"%dx%d",&width,&height)==2);
        lv_init();actual_project(original,width,height);manual_keyboard();lazy_reload(original);lv_deinit();
        CHECK(read(argv[1])==original);
        std::printf("Managed keyboard unchanged project.pb: %u checks passed\n",checks);
        return 0;
    } catch(const std::exception& error) {std::fprintf(stderr,"Managed viewport test: %s\n",error.what());return 1;}
}
