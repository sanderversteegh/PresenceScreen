#pragma once

#include "settings.h"

// Start het instelportaal: een eigen WiFi-netwerk (PresenceScreen-XXXX) met een
// webpagina om WiFi en agenda-URL in te stellen. Komt nooit terug: na opslaan
// herstart het scherm. Met `retry_after_minutes` > 0 herstart het ook als er
// zo lang niemand met het portaal verbonden is geweest, zodat het opnieuw
// probeert met het bekende netwerk te verbinden (bijv. na een stroomstoring
// waarbij de router later opstart).
// `reason` staat in de statusregel (bijv. waarom het portaal open is).
[[noreturn]] void portal_run(const Settings &current, int retry_after_minutes, const char *reason);
