#pragma once

// Verbindt met WiFi (blijft daarna automatisch opnieuw verbinden).
bool net_connect(const char *ssid, const char *password, int timeout_ms);

bool net_is_connected();

// Start SNTP en wacht tot de klok gesynchroniseerd is.
bool net_sync_time(int timeout_ms);
