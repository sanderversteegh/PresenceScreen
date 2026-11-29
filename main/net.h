#pragma once

#include <string>
#include <vector>

// Eenmalig: netif, event loop en WiFi-driver opzetten.
void net_init();

// Verbindt met WiFi (blijft daarna automatisch opnieuw verbinden).
bool net_connect(const char *ssid, const char *password, int timeout_ms);

bool net_is_connected();

// Start SNTP en wacht tot de klok gesynchroniseerd is.
bool net_sync_time(int timeout_ms);

// Stopt het automatisch opnieuw verbinden en zoekt WiFi-netwerken in de buurt
// (sterkste eerst, zonder dubbele en verborgen netwerken).
std::vector<std::string> net_scan();

// Schakelt over naar een eigen access point (WPA2) voor het instelportaal.
void net_start_ap(const char *ssid, const char *password);

// Aantal apparaten dat met het eigen access point verbonden is.
int net_ap_client_count();
