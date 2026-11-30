# Application state and LVGL bindings

Enable **Application state / LVGL bindings** in Project Creator. The optional
`app_state` component provides a bounded thread-safe producer queue, exact or
terminal `/#` subscriptions, latest-value coalescing, and a single consumer.
Owned queue storage uses Grasp `PreferExternal`; capacity is 1–128 events.
Keys are at most 127 UTF-8 bytes and values at most 511 bytes. Oversize, invalid
UTF-8 and full queues return explicit errors. Binary MQTT payloads are not
automatically converted to text. No API is ISR safe.

With automatic state and MQTT startup enabled, incoming textual MQTT topics
become state keys. Network callbacks only copy data into the queue. Register
`espos::state::LvglBindings` on the display task; its LVGL timer drains events
and updates labels, bars, sliders and switches. Registration, dispatch,
unregistration, widget deletion and binding destruction belong to that same
task. Subscriber contexts must outlive unregistration. Publishers may run on
other tasks. A callback may unregister itself; views expire on return.

```cpp
#include <espos/LvglBindings.h>
// Keep this owner alive until the widgets are deleted, on the LVGL task.
static espos::state::LvglBindings bindings;
void connect_widgets(lv_obj_t* temperature, lv_obj_t* level, lv_obj_t* relay) {
    using espos::state::WidgetKind;
    (void)bindings.bind(temperature, WidgetKind::Label, "room/temperature");
    (void)bindings.bind(level, WidgetKind::Slider, "room/level", "room/level/set");
    (void)bindings.bind(relay, WidgetKind::Switch, "room/relay", "room/relay/set");
}
```

Switches accept `true`, `false`, `1`, `0`, `ON` and `OFF`. Bars/sliders accept
signed integer text; LVGL applies its configured range. Remote updates do not
echo commands. Commands go to a nonblocking sink; configured startup queues
them for its worker and MQTT Agent. This RAM acceptance is not a broker ACK or
a durable filesystem commit. Use the outbox's explicit `enqueue` from a worker
when durable acceptance is required. Check status counters for dropped values
or rejected commands. No widget names or generated designs are changed.

In library-only mode call `Bus::begin`, attach a command sink and call
`dispatch` from your consumer task. The portable queue works without LVGL.
The native suite covers overflow, UTF-8 limits, concurrent producers,
coalescing, self-unsubscription, command ordering, restart and real LVGL widgets.
