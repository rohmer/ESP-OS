#include "lvgl.h"
#include "src/draw/lv_draw_buf_private.h"
#include "lv_advanced_keyboard.h"
#include "espos_keyboard/detail/LvglMemory.h"
#include "espos_keyboard/detail/LvglDrawMemory.h"
#include "ManagedKeyboardViewport.h"
#include "ScreenViewport.h"
#include "src/widgets/buttonmatrix/lv_buttonmatrix_private.h"
#include "src/widgets/table/lv_table_private.h"
#include <grasp/Allocation.h>
#include <algorithm>
#include <array>
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <vector>

namespace {
int width=800,height=480,scale=200,top=5;
std::vector<std::uint16_t> captured;
void flush(lv_display_t* display,const lv_area_t* area,std::uint8_t* bytes) {
    const auto stride=lv_draw_buf_width_to_stride(lv_area_get_width(area),LV_COLOR_FORMAT_RGB565);
    for(int y=area->y1;y<=area->y2;++y)
        std::memcpy(captured.data()+std::size_t(y)*width+area->x1,bytes+std::size_t(y-area->y1)*stride,
                    std::size_t(lv_area_get_width(area))*2);
    lv_display_flush_ready(display);
}
void advance(unsigned ms=100) {
    for(unsigned elapsed=0;elapsed<ms;elapsed+=20) {lv_tick_inc(20);lv_timer_handler();}
}
void render(lv_display_t* display) {lv_obj_invalidate(lv_display_get_screen_active(display));advance();lv_refr_now(display);}
int scaled(int value) {return value*scale/256;}
unsigned clicked;
void on_click(lv_event_t*) {++clicked;}
lv_indev_data_t pointer_data;
void read_pointer(lv_indev_t*,lv_indev_data_t* out) {*out=pointer_data;}
void tap(lv_display_t* display,int x,int y) {
    auto* pointer=lv_indev_create();assert(pointer);lv_indev_set_type(pointer,LV_INDEV_TYPE_POINTER);
    lv_indev_set_display(pointer,display);lv_indev_set_read_cb(pointer,read_pointer);
    pointer_data={};pointer_data.point={x,y};pointer_data.state=LV_INDEV_STATE_PRESSED;lv_indev_read(pointer);
    pointer_data.state=LV_INDEV_STATE_RELEASED;lv_indev_read(pointer);lv_indev_delete(pointer);advance();
}
lv_area_t bright_bounds(int x1,int y1,int x2,int y2) {
    lv_area_t result{x2,y2,x1,y1};bool found=false;
    for(int y=y1;y<=y2;++y)for(int x=x1;x<=x2;++x) {
        auto color=captured[std::size_t(y)*width+x];
        if((color&0xf800)<0xc000||(color&0x07e0)<0x0600||(color&0x001f)<24)continue;
        found=true;result.x1=(std::min)(result.x1,x);result.y1=(std::min)(result.y1,y);
        result.x2=(std::max)(result.x2,x);result.y2=(std::max)(result.y2,y);
    }
    assert(found);return result;
}
void bitmap(const char* path) {
    std::ofstream out(path,std::ios::binary);assert(out);
    const auto write=[&](const auto& value){out.write(reinterpret_cast<const char*>(&value),sizeof value);};
    const std::uint16_t signature=0x4d42,planes=1,bits=24;
    const std::uint32_t size=54+width*height*3,zero=0,offset=54,header=40;const std::int32_t w=width,h=-height;
    write(signature);write(size);write(zero);write(offset);write(header);write(w);write(h);write(planes);write(bits);
    for(unsigned i=0;i<6;++i)write(zero);
    for(auto pixel:captured) {
        const unsigned char rgb[]{static_cast<unsigned char>((pixel&31)*255/31),
            static_cast<unsigned char>(((pixel>>5)&63)*255/63),static_cast<unsigned char>(((pixel>>11)&31)*255/31)};
        out.write(reinterpret_cast<const char*>(rgb),3);
    }
}
lv_area_t physical_area(lv_obj_t* object) {
    lv_area_t area;lv_obj_get_coords(object,&area);
    lv_obj_get_transformed_area(object,&area,LV_OBJ_POINT_TRANSFORM_FLAG_RECURSIVE);return area;
}
lv_obj_t* find_button(lv_obj_t* root,const char* text) {
    if(lv_obj_has_class(root,&lv_button_class))
        for(std::uint32_t i=0;i<lv_obj_get_child_count(root);++i) {
            auto* child=lv_obj_get_child(root,static_cast<int>(i));
            if(lv_obj_has_class(child,&lv_label_class)&&std::strcmp(lv_label_get_text(child),text)==0)return root;
        }
    for(std::uint32_t i=0;i<lv_obj_get_child_count(root);++i)
        if(auto* found=find_button(lv_obj_get_child(root,static_cast<int>(i)),text))return found;
    return nullptr;
}
lv_point_t physical_point(lv_obj_t* object,lv_point_t point) {
    lv_obj_transform_point(object,&point,LV_OBJ_POINT_TRANSFORM_FLAG_RECURSIVE);return point;
}
void tap_object(lv_display_t* display,lv_obj_t* object,lv_point_t logical) {
    const auto point=physical_point(object,logical);tap(display,point.x,point.y);
}
struct TableSelection {std::uint32_t row=99,column=99;unsigned events=0;};
void table_selected(lv_event_t* event) {
    auto& selected=*static_cast<TableSelection*>(lv_event_get_user_data(event));
    lv_table_get_selected_cell(lv_event_get_target_obj(event),&selected.row,&selected.column);++selected.events;
}
bool controls(lv_display_t* display,lv_obj_t* root) {
    auto* slider=lv_slider_create(root);assert(slider);lv_obj_set_pos(slider,20,160);lv_obj_set_size(slider,200,20);
    lv_slider_set_range(slider,0,100);lv_slider_set_value(slider,0,LV_ANIM_OFF);
    auto* matrix=lv_buttonmatrix_create(root);assert(matrix);lv_obj_set_pos(matrix,280,40);lv_obj_set_size(matrix,240,100);
    static const char* map[]{"A","B","\n","C","D",""};lv_buttonmatrix_set_map(matrix,map);
    lv_buttonmatrix_set_button_ctrl_all(matrix,LV_BUTTONMATRIX_CTRL_CHECKABLE);
    auto* table=lv_table_create(root);assert(table);lv_obj_set_pos(table,280,200);
    lv_table_set_row_count(table,2);lv_table_set_column_count(table,2);
    lv_table_set_column_width(table,0,110);lv_table_set_column_width(table,1,110);
    for(unsigned row=0;row<2;++row)for(unsigned column=0;column<2;++column)lv_table_set_cell_value(table,row,column,"Cell");
    auto* dropdown=lv_dropdown_create(root);assert(dropdown);lv_obj_set_pos(dropdown,560,40);lv_obj_set_width(dropdown,200);
    lv_dropdown_set_options(dropdown,"One\nTwo\nThree");lv_dropdown_set_selected(dropdown,0);
    auto* arc=lv_arc_create(root);assert(arc);lv_obj_set_pos(arc,820,40);lv_obj_set_size(arc,120,120);
    lv_arc_set_rotation(arc,0);lv_arc_set_bg_angles(arc,0,180);lv_arc_set_range(arc,0,100);lv_arc_set_value(arc,0);
    render(display);
    lv_area_t area;lv_obj_get_coords(slider,&area);
    tap_object(display,slider,{area.x1+150,(area.y1+area.y2)/2});
    const int slider_value=lv_slider_get_value(slider);const bool slider_ok=slider_value>=70&&slider_value<=85;
    auto* matrix_state=reinterpret_cast<lv_buttonmatrix_t*>(matrix);const auto cell=matrix_state->button_areas[1];
    lv_obj_get_coords(matrix,&area);tap_object(display,matrix,{area.x1+(cell.x1+cell.x2)/2,area.y1+(cell.y1+cell.y2)/2});
    const auto matrix_id=lv_buttonmatrix_get_selected_button(matrix);const bool matrix_ok=matrix_id==1;
    auto* table_state=reinterpret_cast<lv_table_t*>(table);lv_obj_get_content_coords(table,&area);
    TableSelection selected;
    lv_obj_add_event_cb(table,table_selected,LV_EVENT_VALUE_CHANGED,&selected);
    tap_object(display,table,{area.x1+table_state->col_w[0]+table_state->col_w[1]/2,
                             area.y1+table_state->row_h[0]+table_state->row_h[1]/2});
    lv_obj_remove_event_cb_with_user_data(table,table_selected,&selected);
    const auto row=selected.row,column=selected.column;const bool table_ok=selected.events&&row==1&&column==1;
    lv_obj_get_coords(dropdown,&area);tap_object(display,dropdown,{(area.x1+area.x2)/2,(area.y1+area.y2)/2});
    assert(lv_dropdown_is_open(dropdown));auto* list=lv_dropdown_get_list(dropdown);lv_obj_update_layout(list);
    auto* label=lv_obj_get_child(list,0);assert(label);lv_point_t option;lv_label_get_letter_pos(label,8,&option);
    lv_obj_get_coords(label,&area);option.x+=area.x1+3;
    option.y+=area.y1+lv_font_get_line_height(lv_obj_get_style_text_font(label,LV_PART_MAIN))/2;
    tap_object(display,label,option);const auto option_id=lv_dropdown_get_selected(dropdown);const bool dropdown_ok=option_id==2;
    lv_dropdown_close(dropdown);
    lv_obj_get_coords(arc,&area);const auto arc_point=physical_point(arc,{(area.x1+area.x2)/2,area.y1+105});
    auto* input=lv_indev_create();assert(input);lv_indev_set_type(input,LV_INDEV_TYPE_POINTER);
    lv_indev_set_display(input,display);lv_indev_set_read_cb(input,read_pointer);
    pointer_data={};pointer_data.point=arc_point;pointer_data.state=LV_INDEV_STATE_PRESSED;lv_indev_read(input);
    for(unsigned elapsed=0;elapsed<160;elapsed+=20) {lv_tick_inc(20);lv_indev_read(input);lv_timer_handler();}
    pointer_data.state=LV_INDEV_STATE_RELEASED;lv_indev_read(input);lv_indev_delete(input);
    const auto arc_value=lv_arc_get_value(arc);const bool arc_ok=arc_value>=47&&arc_value<=53;
    std::printf("Transformed controls: slider=%d matrix=%u table=[%u,%u] dropdown=%u arc=%d => %s\n",
        slider_value,unsigned(matrix_id),unsigned(row),unsigned(column),unsigned(option_id),int(arc_value),
        slider_ok&&matrix_ok&&table_ok&&dropdown_ok&&arc_ok?"PASS":"FAIL");
    return slider_ok&&matrix_ok&&table_ok&&dropdown_ok&&arc_ok;
}
}

int main(int argc,char** argv) {
    std::setvbuf(stdout,nullptr,_IONBF,0);
    if(argc==2&&std::strcmp(argv[1],"--portrait")==0) {width=480;height=800;scale=120;top=259;}
    else assert(argc==1);
    captured.resize(std::size_t(width)*height);
    static_assert(LV_MEM_SIZE==65536&&LV_MEM_POOL_EXPAND_SIZE==0);
    espos::keyboard::detail::LvglMemoryPool pool;
    espos::keyboard::detail::LvglDrawMemory draw_memory;
    lv_init();lv_mem_monitor_t initial{};lv_mem_monitor(&initial);assert(initial.total_size<=65536);
    assert(pool.attach(grasp::Placement::Internal));
    const auto saved_handlers=*lv_draw_buf_get_handlers();
    assert(draw_memory.attach(grasp::Placement::Internal));
    assert(lv_draw_buf_get_handlers()->buf_copy_cb==saved_handlers.buf_copy_cb);
    assert(lv_draw_buf_get_handlers()->align_pointer_cb==saved_handlers.align_pointer_cb);
    assert(lv_draw_buf_get_handlers()->width_to_stride_cb==saved_handlers.width_to_stride_cb);
    assert(lv_draw_buf_get_handlers()->invalidate_cache_cb==saved_handlers.invalidate_cache_cb);
    assert(lv_draw_buf_get_handlers()->flush_cache_cb==saved_handlers.flush_cache_cb);
    auto* display=lv_display_create(width,height);assert(display);
    // Exactly the board's64000-byte allocation:40landscape rows become66
    // portrait rows, which must be measured rather than silently reduced.
    std::array<std::uint16_t,800*40> draw{};
    lv_display_set_color_format(display,LV_COLOR_FORMAT_RGB565);
    lv_display_set_buffers(display,draw.data(),nullptr,sizeof draw,LV_DISPLAY_RENDER_MODE_PARTIAL);
    lv_display_set_flush_cb(display,flush);
    auto* root=lv_display_get_screen_active(display);assert(root);
    lv_obj_remove_style_all(root);lv_obj_set_pos(root,0,0);lv_obj_set_size(root,1024,600);
    assert(lvgl_runtime_screen_logical_size(root,1024,600));
    lv_obj_set_style_bg_color(root,lv_color_hex(0x091722),0);lv_obj_set_style_bg_opa(root,LV_OPA_COVER,0);
    lv_obj_set_scrollable(root,false);
    auto* label=lv_label_create(root);assert(label);lv_label_set_text(label,"UI FONT SCALE WWW");
    lv_obj_set_pos(label,20,20);lv_obj_set_style_text_font(label,&lv_font_montserrat_14,0);
    lv_obj_set_style_text_color(label,lv_color_white(),0);
    std::array<std::uint16_t,64*48> image_pixels;
    for(unsigned y=0;y<48;++y)for(unsigned x=0;x<64;++x)
        image_pixels[y*64+x]=y<24?(x<32?0xf800:0x07e0):(x<32?0x001f:0xffff);
    lv_image_dsc_t image{};image.header.magic=LV_IMAGE_HEADER_MAGIC;image.header.cf=LV_COLOR_FORMAT_RGB565;
    image.header.w=64;image.header.h=48;image.header.stride=128;image.data_size=sizeof image_pixels;
    image.data=reinterpret_cast<const std::uint8_t*>(image_pixels.data());
    auto* picture=lv_image_create(root);assert(picture);lv_image_set_src(picture,&image);lv_obj_set_pos(picture,600,200);
    auto* button=lv_button_create(root);assert(button);lv_obj_set_pos(button,920,530);lv_obj_set_size(button,88,56);
    lv_obj_set_style_bg_color(button,lv_color_hex(0xff0000),0);lv_obj_set_style_bg_opa(button,LV_OPA_COVER,0);
    lv_obj_add_event_cb(button,on_click,LV_EVENT_CLICKED,nullptr);
    render(display);const auto unscaled=bright_bounds(20,20,250,50);
    lvgl_runtime_screen_viewport_t viewport{};assert(lvgl_runtime_fit_screen_viewport(root,&viewport,1024,600));render(display);
    const auto font=bright_bounds(scaled(20),top+scaled(20),scaled(250),top+scaled(50));
    assert(lv_area_get_width(&font)<lv_area_get_width(&unscaled));
    assert(lv_area_get_height(&font)<lv_area_get_height(&unscaled));
    for(unsigned quadrant=0;quadrant<4;++quadrant) {
        const int x=scaled(600+(quadrant%2?48:16)),y=top+scaled(200+(quadrant/2?36:12));
        constexpr std::uint16_t expected[]{0xf800,0x07e0,0x001f,0xffff};assert(captured[std::size_t(y)*width+x]==expected[quadrant]);
    }
    tap(display,scaled(964),top+scaled(558));assert(clicked==1);
    bitmap(width==800?"scaled-ui.bmp":"scaled-ui-portrait.bmp");
    std::printf("Font pixels %dx%d -> %dx%d; far-edge button hit passed; image quadrants passed.\n",
        lv_area_get_width(&unscaled),lv_area_get_height(&unscaled),lv_area_get_width(&font),lv_area_get_height(&font));
    const auto scene_stats=draw_memory.statistics();
    std::printf("Scene scratch max=%zu peak=%zu live=%zu\n",scene_stats.max_allocation_bytes,scene_stats.peak_bytes,scene_stats.live_bytes);
    const bool controls_ok=controls(display,root);
    auto* field=lv_textarea_create(root);assert(field);lv_obj_set_pos(field,20,70);lv_obj_set_size(field,300,50);
    auto* kb=lv_advanced_keyboard_create(root);assert(kb);
    assert(lvgl_runtime_fit_managed_keyboard_viewport(kb,240));lv_obj_update_layout(root);
    assert(lv_advanced_keyboard_set_textarea(kb,field));advance();render(display);
    const auto fitted=physical_area(kb);
    assert(fitted.x1>=-1&&fitted.y1>=-1&&fitted.x2<=width&&fitted.y2<=height);
    assert(lv_area_get_width(&fitted)>=width-1&&lv_area_get_width(&fitted)<=width+2);
    bitmap(width==800?"scaled-ui-keyboard.bmp":"scaled-ui-keyboard-portrait.bmp");
    std::printf("Production managed helper physical bounds [%d,%d..%d,%d] width=%d\n",fitted.x1,fitted.y1,fitted.x2,fitted.y2,lv_area_get_width(&fitted));

    // Click the physical rendering of character index5. The logical label
    // coordinates are transformed independently into the input-device point.
    lv_textarea_set_text(field,"WWWWWWWW");lv_textarea_set_cursor_pos(field,0);render(display);
    auto* field_label=lv_textarea_get_label(field);lv_point_t letter;
    lv_label_get_letter_pos(field_label,5,&letter);lv_area_t label_area;lv_obj_get_coords(field_label,&label_area);
    letter.x+=label_area.x1+3;letter.y+=label_area.y1+lv_font_get_line_height(lv_obj_get_style_text_font(field_label,LV_PART_MAIN))/2;
    const auto caret_point=physical_point(field_label,letter);tap(display,caret_point.x,caret_point.y);
    const auto actual_caret=lv_textarea_get_cursor_pos(field);const bool caret_ok=actual_caret==5;
    std::printf("Transformed textarea caret: expected5 actual%u at physical%d,%d => %s\n",unsigned(actual_caret),caret_point.x,caret_point.y,caret_ok?"PASS":"FAIL");

    lv_textarea_set_text_selection(field,true);lv_textarea_clear_selection(field);
    const auto character_point=[&](unsigned index) {
        lv_point_t point;lv_label_get_letter_pos(field_label,index,&point);
        // Stay inside the character cell after subpixel scale quantization;
        // A one-pixel logical offset can round onto the preceding glyph.
        point.x+=label_area.x1+3;point.y+=label_area.y1+lv_font_get_line_height(lv_obj_get_style_text_font(field_label,LV_PART_MAIN))/2;
        return physical_point(field_label,point);
    };
    auto* selection_input=lv_indev_create();assert(selection_input);lv_indev_set_type(selection_input,LV_INDEV_TYPE_POINTER);
    lv_indev_set_display(selection_input,display);lv_indev_set_read_cb(selection_input,read_pointer);
    pointer_data={};pointer_data.point=character_point(2);pointer_data.state=LV_INDEV_STATE_PRESSED;lv_indev_read(selection_input);
    pointer_data.point=character_point(6);lv_indev_read(selection_input);
    pointer_data.state=LV_INDEV_STATE_RELEASED;lv_indev_read(selection_input);lv_indev_delete(selection_input);
    const auto selection_start=lv_label_get_text_selection_start(field_label),selection_end=lv_label_get_text_selection_end(field_label);
    const bool selection_ok=selection_start==2&&selection_end==6;
    std::printf("Transformed textarea selection: expected[2,6] actual[%u,%u] => %s\n",unsigned(selection_start),unsigned(selection_end),selection_ok?"PASS":"FAIL");

    lv_textarea_set_text(field,"");
    auto* key=find_button(lv_advanced_keyboard_get_keyboard(kb),"a");if(!key)key=find_button(lv_advanced_keyboard_get_keyboard(kb),"A");assert(key);
    lv_area_t key_logical;lv_obj_get_coords(key,&key_logical);const auto anchor=physical_area(key);
    const auto key_point=physical_point(key,{(key_logical.x1+key_logical.x2)/2,(key_logical.y1+key_logical.y2)/2});
    auto* input=lv_indev_create();assert(input);lv_indev_set_type(input,LV_INDEV_TYPE_POINTER);
    lv_indev_set_display(input,display);lv_indev_set_read_cb(input,read_pointer);
    pointer_data={};pointer_data.point=key_point;pointer_data.state=LV_INDEV_STATE_PRESSED;lv_indev_read(input);
    for(unsigned elapsed=0;elapsed<1100;elapsed+=20) {lv_tick_inc(20);lv_indev_read(input);lv_timer_handler();}
    auto* overlay=lv_obj_get_child(lv_display_get_layer_top(display),-1);assert(overlay);
    auto* popup=lv_obj_get_child(overlay,0);assert(popup);lv_area_t popup_area;lv_obj_get_coords(popup,&popup_area);
    const auto anchor_middle=(anchor.y1+anchor.y2)/2;
    // All seven A variants fit beside this physical left-hand key in one row.
    // A popup sized from untransformed key coordinates incorrectly uses two.
    const bool popup_aligned=lv_area_get_height(&popup_area)<=(std::max)(36,lv_area_get_height(&anchor))+9&&
        std::abs((popup_area.y1+popup_area.y2)/2-anchor_middle)<=1&&std::abs(popup_area.x1-anchor.x2-5)<=1;
    std::printf("Variant anchor physical[%d,%d..%d,%d], popup[%d,%d..%d,%d] => %s\n",anchor.x1,anchor.y1,anchor.x2,anchor.y2,
        popup_area.x1,popup_area.y1,popup_area.x2,popup_area.y2,popup_aligned?"PASS":"FAIL");
    auto* variant=find_button(popup,"\xc3\xa1");const char* variant_text="\xc3\xa1";
    if(!variant) {variant=find_button(popup,"\xc3\x81");variant_text="\xc3\x81";}assert(variant);
    lv_area_t choice;lv_obj_get_coords(variant,&choice);pointer_data.point={(choice.x1+choice.x2)/2,(choice.y1+choice.y2)/2};
    lv_indev_read(input);advance(60);const bool highlighted=lv_obj_has_state(variant,LV_STATE_PRESSED);
    pointer_data.state=LV_INDEV_STATE_RELEASED;lv_indev_read(input);lv_indev_delete(input);advance();
    const bool selected=std::strcmp(lv_textarea_get_text(field),variant_text)==0;
    std::printf("Variant slide highlight=%s release='%s' => %s\n",highlighted?"PASS":"FAIL",lv_textarea_get_text(field),selected?"PASS":"FAIL");
    lv_deinit();
    const auto stats=draw_memory.statistics();
    std::printf("Pixel scratch requests=%zu max=%zu peak_live=%zu remaining=%zu failures=%zu (64KiB TLSF +512KiB sliced widget pool).\n",
        stats.allocations,stats.max_allocation_bytes,stats.peak_bytes,stats.live_bytes,stats.failures);
    assert(stats.live_bytes==0&&stats.live_allocations==0&&stats.failures==0&&stats.allocations==stats.frees&&stats.allocations>0);
    assert(stats.max_allocation_bytes<1024u*600u*2u); // No full authored-frame surface.
    return controls_ok&&caret_ok&&selection_ok&&popup_aligned&&highlighted&&selected?0:2;
}
