#include "ConfiguredDrivers.h"
#include "ngram_trie/esp_runtime.h"

#ifdef ESPOS_START_KEYBOARD
#include "espos_keyboard/Startup.h"
#endif

#ifdef ESPOS_USE_WIFI
void start_wifi();
#endif

extern "C" void app_main(void)
{
    espos::initialize_configured_drivers();
#ifdef ESPOS_START_KEYBOARD
    ngram_trie::StartTrieRuntime();
    espos::keyboard::start_keyboard();
#ifdef ESPOS_USE_WIFI
    start_wifi();
#endif
#else
#ifdef ESPOS_USE_WIFI
    start_wifi();
#endif
    ngram_trie::StartTrieRuntime();
#endif
}
