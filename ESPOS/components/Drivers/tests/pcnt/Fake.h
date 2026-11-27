#pragma once
#include "driver/pulse_cnt.h"
#include <cstddef>
namespace fake {
enum class Op { Create, Delete, Enable, Disable, Start, Stop, ChannelCreate, ChannelDelete,
                Edge, Level, Filter, Callback, WatchAdd, WatchRemove, Clear, Read, End };
void reset();
// Each operation can fail independently; nth is relative to this call.
void fail_next(Op, esp_err_t error = ESP_FAIL, bool mutate = false, unsigned nth = 1);
unsigned calls(Op);
std::size_t recorded_count();
Op recorded(std::size_t);
bool allocated();
unsigned live_channels();
pcnt_unit_config_t config();
pcnt_chan_config_t channel_config(unsigned index);
std::uint32_t filter_ns();
void channel_capacity(unsigned);
void watch_capacity(unsigned);
bool fire_watch(int value);
void pulse(int edge_gpio, bool rising, bool level_high = false);
} // namespace fake
