# TWAI example

Add `example.cpp` to your ESP-OS application sources, add `Drivers` to its
`PRIV_REQUIRES`, declare `void twai_example();` and call it once from an
application task. The function receives indefinitely. Replace GPIO 4/5 with
free board pins wired to an external CAN transceiver and use a terminated bus
with a second node at 500 kbit/s. It sends one standard frame and logs received
identifiers. No host/QEMU traffic test substitutes for that hardware setup.

See the [controller guide](../../components/Drivers/TWAI/TwaiController/README.md)
for filters, explicit self-test, recovery, error handling and shutdown.
